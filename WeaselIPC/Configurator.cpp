#include "stdafx.h"
#include "Deserializer.h"
#include "Configurator.h"

using namespace weasel;

Deserializer::Ptr Configurator::Create(ResponseParser* pTarget) {
  return Deserializer::Ptr(new Configurator(pTarget));
}

Configurator::Configurator(ResponseParser* pTarget) : Deserializer(pTarget) {}

Configurator::~Configurator() {}

void Configurator::Store(Deserializer::KeyType const& key,
                         std::wstring const& value) {
  if (!m_pTarget->p_config || key.size() < 2)
    return;
  bool bool_value = (!value.empty() && value != L"0");
  if (key[1] == L"inline_preedit") {
    m_pTarget->p_config->inline_preedit = bool_value;
  } else if (key[1] == L"auto_pair") {
    m_pTarget->p_config->auto_pair = bool_value;
  } else if (key[1] == L"auto_pair_pairs") {
    m_pTarget->p_config->auto_pair_pairs = value;
  } else if (key[1] == L"quote_key") {
    if (value == L"single")
      m_pTarget->p_config->quote_key = QuoteKey::Single;
    else if (value == L"double")
      m_pTarget->p_config->quote_key = QuoteKey::Double;
    else
      m_pTarget->p_config->quote_key = QuoteKey::None;
  }
}
