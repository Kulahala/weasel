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

struct AutoPairRulesSettings {
  bool enabled = false;
  int rules_version = 0;
  int64_t last_sync_time = 0;
  std::wstring last_status;
};

struct AutoPairRulesSyncResult {
  bool ok = false;
  int version = 0;
  size_t excluded_count = 0;
  size_t pairs_count = 0;
  std::wstring message;
};

enum class SharedSyncAction { Skip, Push, Pull };

SharedSyncAction DecideSharedConfigSync(bool has_local,
                                        bool local_empty,
                                        const std::string& local_hash,
                                        double local_mtime,
                                        bool has_remote,
                                        uint64_t remote_size,
                                        const std::string& remote_hash,
                                        double remote_updated_at,
                                        const std::string& base_hash);

WebDavSettings LoadWebDavSettings();
bool SaveWebDavSettings(const WebDavSettings& settings);
std::wstring FormatUnixTimestampLocal(int64_t unix_seconds);
WebDavSyncResult RunWebDavSync(Configurator& configurator);

AutoPairRulesSettings LoadAutoPairRulesSettings();
void SaveAutoPairRulesSyncEnabled(bool enabled);
AutoPairRulesSyncResult RunAutoPairRulesSync();
