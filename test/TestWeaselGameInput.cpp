#include "../include/WeaselGameInputPolicy.h"

#include <cstdlib>
#include <iostream>
#include <map>

namespace {

void Check(bool result, const char* message) {
  if (!result) {
    std::cerr << message << '\n';
    std::exit(1);
  }
}

struct Session {
  weasel_game::InputPolicy game_input;
  bool shared = false;
};

}  // namespace

int main() {
  using weasel_game::InputPolicy;
  using weasel_game::KeyAction;
  InputPolicy ordinary;
  Check(ordinary.HandleKey(true, true, true, false, false) == KeyAction::ToRime,
        "Non-game sessions must preserve existing hotkeys");

  InputPolicy game;
  game.enabled = true;
  Check(game.HandleKey(true, false, false, false, false) ==
            KeyAction::PassThrough,
        "Ordinary gameplay key must pass through");
  Check(
      game.HandleKey(true, false, false, true, true) == KeyAction::PassThrough,
      "Shift release must not toggle while playing");
  Check(
      game.HandleKey(true, true, false, false, false) == KeyAction::PassThrough,
      "Standalone F12 is reserved for the game or launcher");
  Check(game.HandleKey(true, true, true, false, false) == KeyAction::Toggle,
        "Explicit game shortcut must toggle once");
  Check(game.HandleKey(false, true, true, false, false) == KeyAction::Consume,
        "Holding the shortcut must not repeat the toggle");
  Check(game.HandleKey(false, true, false, true, false) == KeyAction::Consume,
        "Release of the consumed key must not leak even after modifiers lift");
  Check(game.HandleKey(false, false, false, false, false) == KeyAction::ToRime,
        "Chinese chat keys must reach Rime");
  Check(
      game.HandleKey(false, false, false, true, true) == KeyAction::PassThrough,
      "Bare mode modifiers must not change chat mode");
  Check(game.HandleKey(false, true, true, false, false) == KeyAction::Toggle,
        "Shortcut must return from chat to gameplay");
  game.FocusOut();
  Check(game.HandleKey(true, true, true, false, false) == KeyAction::Toggle,
        "Focus loss must clear the toggle latch");

  std::map<unsigned long, Session> sessions;
  sessions[2].game_input.enabled = true;
  sessions[0] = sessions[1] = sessions[3] = sessions[4] = Session{};
  weasel_game::ForSharedAsciiSessions(
      sessions, 1, [](Session& session) { session.shared = true; });
  Check(!sessions[0].shared && !sessions[1].shared && !sessions[2].shared &&
            sessions[3].shared && sessions[4].shared,
        "Global ASCII changes must skip game sessions and their source");

  std::cout << "Weasel game input policy regression passed.\n";
}
