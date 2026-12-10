#pragma once

#include <string_view>

// Called before the normal Deployer initialization/mutex; accepts only
// the exact single-purpose installer and Windows COM command arguments.
bool IsUpdateToastIdentityCommand(std::wstring_view arg);
int RunUpdateToastIdentityCommand(std::wstring_view arg);
