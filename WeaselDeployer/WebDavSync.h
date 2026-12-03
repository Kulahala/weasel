#pragma once

#include <cstdint>
#include <string>

class Configurator;

struct WebDavSettings {
  bool enabled = false;
  std::wstring url;
  std::wstring username;
  std::wstring password;
  DWORD interval_hours = 6;
  int64_t last_sync_time = 0;
  std::wstring last_status;
};

struct WebDavSyncResult {
  bool ok = false;
  int shared_uploaded = 0;
  int shared_downloaded = 0;
  int userdb_uploaded = 0;
  int userdb_downloaded = 0;
  bool deployed = false;
  std::wstring message;
};

WebDavSettings LoadWebDavSettings();
bool SaveWebDavSettings(const WebDavSettings& settings);
std::wstring FormatUnixTimestampLocal(int64_t unix_seconds);
WebDavSyncResult RunWebDavSync(Configurator& configurator);
