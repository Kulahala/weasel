#include <rime_api.h>
#include <chrono>
#include <iostream>
#include <string>
#include <vector>
int main(int argc, char** argv) {
  if (argc != 3)
    return 2;
  auto a = rime_get_api();
  RIME_STRUCT(RimeTraits, t);
  t.app_name = "rime.quality.isolated";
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
  for (std::string text; std::getline(std::cin, text);) {
    a->clear_composition(s);
    double last = 0;
    for (unsigned char c : text) {
      auto tick = std::chrono::steady_clock::now();
      bool handled = a->process_key(s, c, 0);
      RIME_STRUCT(RimeContext, ctx);
      bool ok = a->get_context(s, &ctx);
      if (ok)
        a->free_context(&ctx);
      last = std::chrono::duration<double, std::milli>(
                 std::chrono::steady_clock::now() - tick)
                 .count();
      std::cout << "KEY\t" << last << "\t" << (handled ? 1 : 0) << "\n";
    }
    std::cout << "FINAL\t" << text;
    RimeCandidateListIterator it = {};
    int idx = 0;
    if (a->candidate_list_begin(s, &it)) {
      while (idx < 10 && a->candidate_list_next(&it)) {
        std::cout << "\t" << it.candidate.text;
        idx++;
      }
      a->candidate_list_end(&it);
    }
    std::cout << "\n";
    // A matching candidate is not necessarily a full-input correction:
    // inspect the remaining composition after selecting each first-page item.
    std::cout << "FULL\t" << text;
    RIME_STRUCT(RimeContext, context);
    if (a->get_context(s, &context)) {
      for (int i = 0; i < context.menu.num_candidates; ++i) {
        RIME_STRUCT(RimeCandidatePreview, preview);
        a->highlight_candidate_on_current_page(s, i);
        if (a->get_candidate_preview(s, &preview)) {
          if (!preview.text_after_selection || !*preview.text_after_selection)
            std::cout << "\t" << context.menu.candidates[i].text;
          else
            std::cout << "\t";
          a->free_candidate_preview(&preview);
        } else {
          std::cout << "\t";
        }
      }
      a->free_context(&context);
    }
    std::cout << "\n";
    a->process_key(s, 0xff0d, 0);
    RIME_STRUCT(RimeCommit, c);
    const bool ok = a->get_commit(s, &c);
    std::cout << "RAW\t" << (ok ? c.text : "") << "\n";
    if (ok)
      a->free_commit(&c);
  }
  a->destroy_session(s);
  a->finalize();
  return 0;
}
