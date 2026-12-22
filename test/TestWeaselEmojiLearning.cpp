#include <rime_api.h>
#include <iostream>
#include <string>
#include <chrono>
int main(int argc, char** argv) {
  if (argc != 3)
    return 2;
  auto a = rime_get_api();
  RIME_STRUCT(RimeTraits, t);
  t.app_name = "rime.emoji.isolated";
  t.shared_data_dir = argv[1];
  t.user_data_dir = argv[2];
  t.min_log_level = 2;
  a->setup(&t);
  a->initialize(nullptr);
  a->start_maintenance(True);
  a->join_maintenance_thread();
  auto s = a->create_session();
  if (!s || !a->select_schema(s, "rime_ice"))
    return 3;
  a->set_option(s, "emoji", True);
  for (std::string line; std::getline(std::cin, line);) {
    if (line == "off") {
      a->set_option(s, "emoji", False);
      continue;
    }
    if (line == "on") {
      a->set_option(s, "emoji", True);
      continue;
    }
    auto split = line.find('\t');
    std::string raw = line.substr(0, split);
    std::string target =
        split == std::string::npos ? "" : line.substr(split + 1);
    a->clear_composition(s);
    auto start = std::chrono::steady_clock::now();
    for (unsigned char c : raw)
      a->process_key(s, c, 0);
    RimeCandidateListIterator it = {};
    int idx = 0, found = -1;
    std::cout << raw;
    if (a->candidate_list_begin(s, &it)) {
      while (idx < 40 && a->candidate_list_next(&it)) {
        std::string c = it.candidate.text;
        if (c == target)
          found = idx;
        std::cout << "\t" << c;
        idx++;
      }
      a->candidate_list_end(&it);
    }
    std::cout << "\tMS="
              << std::chrono::duration<double, std::milli>(
                     std::chrono::steady_clock::now() - start)
                     .count()
              << "\n";
    if (!target.empty()) {
      if (found < 0 || !a->select_candidate(s, found)) {
        std::cout << "NOT_FOUND\n";
        continue;
      }
      a->commit_composition(s);
      RIME_STRUCT(RimeCommit, c);
      if (a->get_commit(s, &c)) {
        std::cout << "COMMIT\t" << c.text << "\n";
        a->free_commit(&c);
      }
    }
  }
  a->destroy_session(s);
  a->finalize();
  return 0;
}
