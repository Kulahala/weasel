#include <rime_api.h>

#include <algorithm>
#include <cstdlib>
#include <iostream>
#include <string>
#include <vector>

namespace {

void Require(bool ok, const char* message) {
  if (!ok) {
    std::cerr << message << '\n';
    std::exit(1);
  }
}

std::vector<std::string> Compose(RimeApi* api,
                                 RimeSessionId session,
                                 const char* raw,
                                 int max_pages = 1) {
  api->clear_composition(session);
  for (const unsigned char c : std::string(raw))
    Require(api->process_key(session, c, 0), "Rime did not accept a key");
  Require(std::string(api->get_input(session)) == raw, "Raw input was changed");
  std::vector<std::string> result;
  for (int page = 0; page < max_pages; ++page) {
    RIME_STRUCT(RimeContext, ctx);
    Require(api->get_context(session, &ctx), "Cannot read Rime context");
    for (int i = 0; i < ctx.menu.num_candidates; ++i)
      result.emplace_back(ctx.menu.candidates[i].text);
    const bool last = ctx.menu.is_last_page;
    api->free_context(&ctx);
    if (last || page + 1 == max_pages ||
        !api->process_key(session, 0xff56, 0))  // Page Down
      break;
  }
  return result;
}

bool HasCandidate(RimeApi* api,
                  RimeSessionId session,
                  const char* raw,
                  const char* expected,
                  int max_pages = 10) {
  auto candidates = Compose(api, session, raw, max_pages);
  if (std::find(candidates.begin(), candidates.end(), expected) !=
      candidates.end())
    return true;
  std::cerr << "Missing candidate for " << raw << ": " << expected << '\n';
  return false;
}

void CheckSingleLetterCandidates(RimeApi* api, RimeSessionId session) {
  RimeConfig config = {};
  Require(api->schema_open("rime_ice", &config), "Cannot read packaged schema");
  const char* first = api->config_get_cstring(&config, "engine/filters/@0");
  const bool early =
      first && std::string(first) == "lua_filter@*single_char_han_first";
  api->config_close(&config);
  Require(early, "Discard excess completions before running other filters");

  // The mixed-script table can arrive after hundreds of English completions.
  const auto words = Compose(api, session, "a", 6);
  auto mixed = std::find(words.begin(), words.end(), u8"阿Q");
  auto english = std::find(words.begin(), words.end(), "am");
  Require(mixed < english && english != words.end(),
          "Late mixed-script entries must still precede English completions");
}

void CheckBundledSymbols(RimeApi* api, RimeSessionId session) {
  const auto left = Compose(api, session, "zuo", 2);
  Require(!left.empty() && left.front() == u8"做",
          "Bundled symbols should not displace the default first choice");
  Require(std::find(left.begin(), left.end(), u8"←") != left.end(),
          "Plain left arrow should appear within two pages");
  const auto check = [api, session](const char* pinyin, const char* symbol) {
    Require(HasCandidate(api, session, pinyin, symbol),
            "Cannot find bundled symbol in the candidate menu");
  };
  check("you", u8"→");
  check("shang", u8"↑");
  check("xia", u8"↓");
  check("zuoshang", u8"↖");
  check("youshang", u8"↗");
  check("zuoxia", u8"↙");
  check("youxia", u8"↘");
  check("dui", u8"✓");
  check("gou", u8"✓");
  check("duigou", u8"✓");
  check("wuxian", u8"∞");
  check("chenghao", u8"×");
  check("chuhao", u8"÷");
}

}  // namespace

int main(int argc, char** argv) {
  Require(argc == 3 || argc == 4, "Usage: smoke shared user [legacy|override]");
  const std::string mode = argc == 4 ? argv[3] : "fresh";
  Require(mode == "fresh" || mode == "legacy" || mode == "override",
          "Unknown symbol fixture mode");
  auto api = rime_get_api();
  RIME_STRUCT(RimeTraits, traits);
  const char* modules[] = {"default", "lua", nullptr};
  traits.shared_data_dir = argv[1];
  traits.user_data_dir = argv[2];
  traits.app_name = "rime.weasel.smoke";
  traits.min_log_level = 2;
  traits.modules = modules;
  api->setup(&traits);
  api->initialize(&traits);
  api->start_maintenance(True);
  api->join_maintenance_thread();

  auto session = api->create_session();
  Require(session != 0 && api->select_schema(session, "rime_ice"),
          "Cannot initialize packaged rime_ice");
  const auto greeting = Compose(api, session, "nihao");
  Require(!greeting.empty() && greeting.front() == u8"你好",
          "Clean dictionary must return the basic greeting");
  CheckSingleLetterCandidates(api, session);
  if (mode == "override") {
    Require(HasCandidate(api, session, "zuo", u8"◇"),
            "Local dictionary must override the shared symbol dictionary");
    const auto candidates = Compose(api, session, "zuo", 10);
    Require(std::find(candidates.begin(), candidates.end(), u8"←") ==
                candidates.end(),
            "Shared dictionary must not be merged into the local override");
  } else {
    CheckBundledSymbols(api, session);
  }

  auto clean = Compose(api, session, "nihaoshijie");
  Require(!clean.empty() && clean.front() == u8"你好世界",
          "Clean input must keep its first choice");
  auto english = Compose(api, session, "javascript");
  Require(!english.empty() && english.front() == "JavaScript",
          "English candidate order changed");

  const auto short_typo = Compose(api, session, "nhiao");
  Require(short_typo.size() > 1 && short_typo.front() == u8"女孩哦" &&
              short_typo[1] == u8"你好",
          "Expected a short word after the original first choice");
  RIME_STRUCT(RimeCommit, short_commit);
  Require(api->process_key(session, '2', 0) &&
              api->get_commit(session, &short_commit) &&
              std::string(short_commit.text) == u8"你好",
          "Selecting the second short candidate must commit the whole word");
  api->free_commit(&short_commit);

  auto typo = Compose(api, session, "nhiaoshijie");
  auto match = std::find(typo.begin(), typo.end(), u8"你好世界");
  Require(typo.size() > 1 && match == typo.begin() + 1,
          "Expected corrected second choice without replacing first");

  Require(api->process_key(session, 0xff0d, 0),
          "Enter did not commit raw input");
  RIME_STRUCT(RimeCommit, raw);
  Require(
      api->get_commit(session, &raw) && std::string(raw.text) == "nhiaoshijie",
      "Enter must preserve the original letter sequence");
  api->free_commit(&raw);

  Compose(api, session, "javascript");
  Require(api->process_key(session, 0xff0d, 0), "Enter did not accept English");
  Require(
      api->get_commit(session, &raw) && std::string(raw.text) == "javascript",
      "Enter must preserve raw English and case");
  api->free_commit(&raw);

  Compose(api, session, "nhiaoshijie");
  Require(api->select_candidate_on_current_page(session, 1),
          "Failed to select the corrected candidate");
  const char* remaining = api->get_input(session);
  if (remaining && *remaining)
    api->commit_composition(session);
  RIME_STRUCT(RimeCommit, commit);
  Require(api->get_commit(session, &commit) &&
              std::string(commit.text) == u8"你好世界",
          "Wrong corrected text was committed");
  api->free_commit(&commit);

  api->destroy_session(session);
  api->finalize();
  std::cout << "Pinyin, symbols and raw Enter checks passed (" << mode
            << ").\n";
}
