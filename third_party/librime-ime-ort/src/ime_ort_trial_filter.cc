// Experimental ORT backend using structure derived from chinese-ime-lm's Apache-2.0 Rime filter.
// Copyright 2026 chinese-ime-lm contributors. Preserve its LICENSE and attribution.
// Isolated experimental candidate reranker; no out-of-composition text.
#include <windows.h>
#include <rime_api.h>
#include "ort_step.h"
#include <rime/candidate.h>
#include <rime/composition.h>
#include <rime/context.h>
#include <rime/engine.h>
#include <rime/deployer.h>
#include <rime/service.h>
#include <rime/filter.h>
#include <rime/config.h>
#include <rime/schema.h>
#include <rime/translation.h>
#include <rime/component.h>
#include <rime/registry.h>
#include <rime_api.h>
#include <filesystem>
#include <fstream>

namespace rime {
namespace {
bool InitializeOrt() {
  static const bool ready = [] {
    std::wstring exe(32768,L'\0');
    const DWORD count=GetModuleFileNameW(nullptr,exe.data(),static_cast<DWORD>(exe.size()));
    if(!count||count>=exe.size())return false;
    exe.resize(count);
    const auto dll=std::filesystem::path(exe).parent_path()/L"ime-ort-runtime"/L"onnxruntime.dll";
    const auto handle=LoadLibraryExW(dll.c_str(),nullptr,LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR|LOAD_LIBRARY_SEARCH_SYSTEM32);
    if(!handle)return false;
    auto get=reinterpret_cast<decltype(&OrtGetApiBase)>(GetProcAddress(handle,"OrtGetApiBase"));
    auto api=get?get()->GetApi(ORT_API_VERSION):nullptr;
    if(!api){FreeLibrary(handle);return false;}
    Ort::InitApi(api);
    // Retain handle for process lifetime: existing ORT objects need its vtable.
    return true;
  }();
  return ready;
}

constexpr size_t MaxReadAhead=32, MaxCandidates=9;
bool isHan(I ch) {
  return (ch>=0x3400&&ch<=0x4dbf)||(ch>=0x4e00&&ch<=0x9fff)
    ||(ch>=0x20000&&ch<=0x323af);
}
struct TextEncoder {
  std::map<I,I> ids;
  explicit TextEncoder(const std::filesystem::path& p) {
    std::ifstream f(p); I ch,id;
    while(f>>ch>>id) if(ch>0&&ch<=0x10ffff&&id>=0&&id<12288) ids.emplace(ch,id);
    if(ids.size()<10000) throw std::runtime_error("missing model vocab");
  }
  Seq encode(const std::string& s,bool hanOnly) const {
    Seq out;
    for(size_t i=0;i<s.size();) {
      unsigned char h=s[i++]; I ch=h; int n=0;
      if(h>=0xf0){n=3;ch=h&7;}else if(h>=0xe0){n=2;ch=h&15;}else if(h>=0xc0){n=1;ch=h&31;}else if(h>=0x80)return {};
      for(int j=0;j<n;j++){if(i==s.size())return {};unsigned char c=s[i++];if((c&0xc0)!=0x80)return {};ch=(ch<<6)|(c&63);}
      if(hanOnly&&!isHan(ch))return {};
      auto found=ids.find(ch);
      if(hanOnly&&found==ids.end())return {};
      out.push_back(found==ids.end()?1:found->second);
    }
    return out;
  }
};
class OrtTranslation : public PrefetchTranslation {
 public:
  template<class Score>
  OrtTranslation(an<Translation> input,size_t start,size_t end,const TextEncoder& enc,Score score)
      : PrefetchTranslation(input) {
    vector<an<Candidate>> seen;
    std::vector<Seq> pool;
    std::vector<size_t> indices;
    while(!translation_->exhausted()&&seen.size()<MaxReadAhead&&pool.size()<MaxCandidates){
      auto c=translation_->Peek(); if(!c)break;
      auto g=Candidate::GetGenuineCandidate(c);
      // Keep correction candidates independent until their original span provenance is verified.
      if(c->start()!=start||c->end()!=end||!g||g->type()!="sentence") break;
      auto seq=enc.encode(c->text(),true);
      if(seq.size()<4||seq.size()>32)break;
      indices.push_back(seen.size());seen.push_back(c);translation_->Next();pool.push_back(std::move(seq));
    }
    if(pool.size()>1&&indices.front()==0) {
      try {
        auto scores=score(pool);
        if(scores.size()==pool.size()) {
          auto j=std::distance(scores.begin(),std::max_element(scores.begin(),scores.end()));
          if(j>0&&scores[j]>scores[0]+.08f) {
            auto idx=indices[j];auto candidate=seen[idx];
            seen.erase(seen.begin()+idx);seen.insert(seen.begin(),candidate);
          }
        }
      } catch(...) {} // Failed scoring must not drop already-read candidates.
    }
    cache_.insert(cache_.end(),seen.begin(),seen.end());
  }
};
class OrtTrialFilter : public Filter {
 public:
  explicit OrtTrialFilter(const Ticket& ticket):Filter(ticket) {
    string model;
    if(!ticket.schema||!ticket.schema->config()->GetString(name_space_+"/model",&model)||model.empty())return;
    try {
      auto p=std::filesystem::u8path(model);
      if(!p.is_absolute()) {
        if(p!=std::filesystem::path(L"ime-ort-model/lm_step.ort"))return;
        p=Service::instance().deployer().shared_data_dir / p;
      }
      if(!InitializeOrt())return;
      encoder_=std::make_unique<TextEncoder>(p.parent_path()/"vocab.tsv");
      runtime_=std::make_unique<Run>(p.c_str());
      auto* ctx=engine_->context();
      auto clear=[this](Context*){ Clear(); };
      commit_=ctx->commit_notifier().connect(clear);
      abort_=ctx->abort_notifier().connect(clear);
      deleted_=ctx->delete_notifier().connect(clear);
    } catch(...) {runtime_.reset();}
  }
  an<Translation> Apply(an<Translation> input,CandidateList*) override {
    if(!runtime_||!input||input->exhausted()){ Clear(); return input; }
    const auto first=input->Peek();if(!first)return input;
    const auto genuine=Candidate::GetGenuineCandidate(first);
    auto* ctx=engine_->context();
    auto raw=ctx->input();const auto start=first->start();
    // Prototype: only unambiguously Chinese generated sentences; exact dictionaries and all English untouched.
    if(!genuine||genuine->type()!="sentence"||ctx->caret_pos()!=raw.size()||!std::all_of(raw.begin(),raw.end(),[](char c){return c>='a'&&c<='z';})){ Clear(); return input; }
    const auto& c=ctx->composition();
    const Segment* seg=nullptr;
    for(const auto& s:c)if(s.start==start){seg=&s;break;}
    if(!seg||seg->end!=raw.size()||first->end()!=seg->end||!seg->HasTag("abc")){ Clear(); return input; }
    // Selected preceding segments only; no commit history or surrounding text capture.
    auto context=encoder_->encode(c.GetTextBefore(start),false);
    if(context.size()>64)context.erase(context.begin(),context.end()-64);
    context.insert(context.begin(),2);
    return New<OrtTranslation>(input,start,seg->end,*encoder_,[&](const std::vector<Seq>& pool){
      try {
        if(runtime_->context!=context||start!=last_start_||
           last_input_.empty()||raw.compare(0,last_input_.size(),last_input_)!=0)
          runtime_->reset(context);
        auto values=runtime_->score(pool);
        last_input_=raw;last_start_=start;
        return values;
      } catch(...) { Clear(); throw; }
    });
  }
 private:
  void Clear() {
    last_input_.clear();
    if(runtime_){runtime_->context.clear();runtime_->prefixes.clear();runtime_->cache.clear();}
  }
  string last_input_;
  size_t last_start_=0;
  boost::signals2::scoped_connection commit_, abort_, deleted_;
  std::unique_ptr<TextEncoder> encoder_;
  std::unique_ptr<Run> runtime_;
};
}
}
static void rime_ime_ort_trial_initialize(){
 rime::Registry::instance().Register("ime_ort_trial_filter",new rime::Component<rime::OrtTrialFilter>);
}
static void rime_ime_ort_trial_finalize(){}
RIME_REGISTER_MODULE(ime_ort_trial)
