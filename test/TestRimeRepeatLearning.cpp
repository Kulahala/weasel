#include <rime_api.h>
#include <algorithm>
#include <cassert>
#include <iostream>
#include <string>
#include <vector>

static RimeApi* api = rime_get_api();
static RimeSessionId s;

static std::vector<std::string> query(const char* code) {
  api->clear_composition(s);
  for (; *code; ++code)
    assert(api->process_key(s, *code, 0));
  RimeCandidateListIterator i{};
  std::vector<std::string> result;
  assert(api->candidate_list_begin(s, &i));
  while (api->candidate_list_next(&i) && result.size() < 30)
    result.emplace_back(i.candidate.text);
  api->candidate_list_end(&i);
  return result;
}

static void choose(const char* code, const char* text) {
  auto c = query(code);
  auto found = std::find(c.begin(), c.end(), text);
  if (found == c.end()) {
    std::cerr << "missing " << text << " for " << code << '\n';
    std::abort();
  }
  assert(api->select_candidate(s, static_cast<size_t>(found - c.begin())));
  RIME_STRUCT(RimeCommit, r);
  if (!api->get_commit(s, &r)) {
    assert(api->commit_composition(s));
    assert(api->get_commit(s, &r));
  }
  assert(r.text && std::string(r.text) == text);
  api->free_commit(&r);
}
int main(int argc, char** argv) {
  if (argc != 3)
    return 1;
  RIME_STRUCT(RimeTraits, t);
  t.shared_data_dir = argv[1];
  t.user_data_dir = argv[1];
  t.app_name = "rime.repeat_lab";
  t.min_log_level = 3;
  api->setup(&t);
  api->initialize(&t);
  for (const char* module : {"lua", "octagram", "predict"}) {
    if (!RimeFindModule(module)) {
      std::cerr << "Bundled module missing: " << module << '\n';
      return 2;
    }
  }
  assert(api->start_maintenance(True));
  api->join_maintenance_thread();
  s = api->create_session();
  assert(s && api->select_schema(s, "repeat_lab"));
  std::string mode = argv[2];
  if (mode == "burst" || mode == "gap4" || mode == "gap8" || mode == "mixed" ||
      mode == "cancel") {
    for (int n = 0; n < 10; n++) {
      if (n > 0 && (mode == "gap4" || (mode == "mixed" && n == 3)))
        choose("sigehanzi", u8"四个汉字");
      if (n > 0 && mode == "gap8")
        choose("bagehanzifangzaiyiqi", u8"八个汉字放在一起");
      if (mode == "cancel") {
        query("zuo");
        api->clear_composition(s);
      }
      choose("zuo", u8"←");
    }
  } else if (mode == "undo") {
    choose("zuo", u8"←");
    api->process_key(s, 0xff08, 0);
    choose("zuo", u8"←");
  } else if (mode == "rank" || mode == "cold") {
    if (mode == "rank") {
      for (int n = 0; n < 6; n++) {
        choose("zuo", u8"做");
        choose("sigehanzi", u8"四个汉字");
      }
    }
    for (int n = 0; n < 14; n++) {
      choose("zuo", u8"←");
      auto got = query("zuo");
      std::cout << n + 1 << '\t' << got.front() << '\n';
    }
  }
  api->destroy_session(s);
  api->finalize();
}
