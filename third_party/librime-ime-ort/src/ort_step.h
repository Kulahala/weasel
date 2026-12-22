#include <onnxruntime_cxx_api.h>
#include <algorithm>
#include <chrono>
#include <cmath>
#include <iostream>
#include <map>
#include <vector>
using I=int64_t; using Seq=std::vector<I>;
struct Run {
 Ort::Env env{ORT_LOGGING_LEVEL_ERROR,"trial"};
 Ort::SessionOptions opt;
 Ort::Session session{nullptr};
 Ort::MemoryInfo mem=Ort::MemoryInfo::CreateCpu(OrtArenaAllocator,OrtMemTypeDefault);
 std::vector<Ort::Value> cache;
 Seq context; std::vector<Seq> prefixes;
 static constexpr I H=8,D=56,L=8,W=448,MAX=512;
 explicit Run(const wchar_t* p) {
  opt.SetIntraOpNumThreads(2);opt.SetInterOpNumThreads(1);
  session=Ort::Session(env,p,opt);
 }
 template<class T> Ort::Value input(std::vector<T>& v,const Seq& s) {
  static T empty{};return Ort::Value::CreateTensor<T>(mem,v.empty()?&empty:v.data(),v.size(),s.data(),s.size());
 }
 std::vector<float> step(Seq nodes,Seq pos,const std::vector<unsigned char>& vis,Seq bodies,Seq steps,Seq sizes,I width,I memory) {
  auto count=static_cast<I>(nodes.size()), b=static_cast<I>(sizes.size());
  auto mask=std::make_unique<bool[]>(std::max<size_t>(1,vis.size()));
  for(size_t i=0;i<vis.size();i++) mask[i]=vis[i]!=0;
  Seq shape{count,memory+count};
  std::vector<Ort::Value> in; in.swap(cache);
  in.push_back(input(nodes,{count}));in.push_back(input(pos,{count}));
  in.push_back(Ort::Value::CreateTensor<bool>(mem,mask.get(),vis.size(),shape.data(),2));
  in.push_back(input(bodies,{b,width}));in.push_back(input(steps,{b,width}));in.push_back(input(sizes,{b}));
  const char* names[]={"cache_k","cache_v","cache_h","cache_z","nodes","positions","visible","candidates","steps","lengths"};
  const char* outputs[]={"scores","next_k","next_v","next_h","next_z"};
  auto out=session.Run(Ort::RunOptions{nullptr},names,in.data(),10,outputs,5);
  auto p=out[0].GetTensorData<float>();std::vector<float> score(p,p+b);
  for(auto f:score)if(!std::isfinite(f))throw std::runtime_error("invalid scores");
  for(int i=1;i<5;i++)cache.push_back(std::move(out[i]));
  return score;
 }
 void reset(Seq c) {
  if(c.empty()||c.size()>65)throw std::invalid_argument("context");
  cache.clear();prefixes.clear();context=std::move(c);
  std::vector<float> empty;
  for(const Seq& dims:std::vector<Seq>{{L,H,0,D},{L,H,0,D},{0,W},{0}}) cache.push_back(input(empty,dims));
  I n=context.size();Seq pos(n);std::vector<unsigned char> v(n*n);
  for(I i=0;i<n;i++){pos[i]=i;for(I j=0;j<=i;j++)v[i*n+j]=1;}
  step(context,std::move(pos),v,{context[0]},{0},{1},1,0);
 }
 std::vector<float> score(const std::vector<Seq>& seqs) {
  if(context.empty()||seqs.empty()||seqs.size()>9)throw std::invalid_argument("batch");
  I width=0,n=context.size();
  for(auto& s:seqs){if(s.empty()||s.size()>32)throw std::invalid_argument("length");width=std::max<I>(width,s.size());}
  if(prefixes.size()+seqs.size()*(width-1)>MAX)reset(context);
  const I old=prefixes.size();
  std::map<Seq,I> indices;
  for(I j=0;j<old;j++)indices.emplace(prefixes[j],n+j);
  Seq nodes,pos,flat(seqs.size()*width),steps(flat.size()),lengths;
  for(I i=0;i<static_cast<I>(seqs.size());i++){
   auto& s=seqs[i];lengths.push_back(s.size());Seq pre;
   for(I j=0;j<static_cast<I>(s.size());j++){
    flat[i*width+j]=s[j];
    if(j==0)steps[i*width+j]=n-1;
    else{
     pre.push_back(s[j-1]);auto [it,added]=indices.emplace(pre,n+prefixes.size());
     if(added){prefixes.push_back(pre);nodes.push_back(pre.back());pos.push_back(n+j-1);}
     steps[i*width+j]=it->second;
    }
   }
  }
  I m=n+prefixes.size();std::vector<unsigned char> vis(nodes.size()*m);
  for(I i=0;i<static_cast<I>(nodes.size());i++){
   auto& p=prefixes[old+i];for(I j=0;j<n;j++)vis[i*m+j]=1;
   for(I j=0;j<static_cast<I>(prefixes.size());j++){auto& q=prefixes[j];vis[i*m+n+j]=q.size()<=p.size()&&std::equal(q.begin(),q.end(),p.begin());}
  }
  return step(std::move(nodes),std::move(pos),vis,std::move(flat),std::move(steps),std::move(lengths),width,n+old);
 }
};
