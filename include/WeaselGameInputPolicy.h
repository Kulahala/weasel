#pragma once

namespace weasel_game {

enum class KeyAction { ToRime, PassThrough, Toggle, Consume };

struct InputPolicy {
  bool enabled = false;
  bool toggle_down = false;

  KeyAction HandleKey(bool ascii,
                      bool toggle_key,
                      bool toggle_chord,
                      bool release,
                      bool mode_modifier) {
    if (!enabled)
      return KeyAction::ToRime;
    if (toggle_key) {
      if (toggle_down) {
        if (release)
          toggle_down = false;
        return KeyAction::Consume;
      }
      if (!release && toggle_chord) {
        toggle_down = true;
        return KeyAction::Toggle;
      }
    }
    // Shift is commonly sprint in games; do not use bare modifiers to switch.
    return ascii || mode_modifier ? KeyAction::PassThrough : KeyAction::ToRime;
  }

  void FocusOut() { toggle_down = false; }
};

template <typename Sessions, typename Operation>
void ForSharedAsciiSessions(Sessions& sessions,
                            unsigned long except,
                            Operation operation) {
  for (auto& pair : sessions) {
    if (pair.first && pair.first != except && !pair.second.game_input.enabled)
      operation(pair.second);
  }
}

}  // namespace weasel_game
