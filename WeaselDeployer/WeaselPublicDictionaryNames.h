#pragma once
#include <algorithm>
#include <array>
#include <string>
#include <string_view>
namespace weasel::public_dictionary {
inline constexpr std::array<std::string_view, 5> kNames{
    "8105.dict.yaml", "base.dict.yaml", "ext.dict.yaml", "tencent.dict.yaml",
    "others.dict.yaml"};
using Digests = std::array<std::string, kNames.size()>;

inline bool IsBlobId(std::string_view id) {
  return id.size() == 40 && std::all_of(id.begin(), id.end(), [](char c) {
           return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f');
         });
}

}  // namespace weasel::public_dictionary
