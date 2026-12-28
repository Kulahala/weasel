local M = {}
local NS = "weasel_transposition"
local MAX_QUERIES = 2
local MIN_SENTENCE_LENGTH = 8
local MAX_SHORT_QUERIES = 3
-- The native dictionary reports log(weight / 1e8) plus spelling penalties.
local MIN_WORD_WEIGHT = math.log(10000 / 1e8)

function M.init(env)
  local cfg = env.engine.schema.config
  local data = cfg:get_string(NS .. "/syllables")
  if not data then return end
  env.syllables = {}
  for s in data:gmatch("[a-z]+") do env.syllables[s] = true end
  -- The enhanced package exposes dictionary lookup and spelling verification.
  -- Leave the existing swap filter in place when either index is unavailable.
  local dict = cfg:get_string("melt_eng/dictionary")
  if cfg:get_bool("translator/enable_long_correction") and
      not cfg:get_bool("translator/enable_correction") and
      cfg:get_string("translator/dictionary") == cfg:get_string(NS .. "/dictionary") and
      not cfg:get_list("translator/canonicalize") and
      not cfg:get_list("translator/dictionary_exclude") and
      dict and dict ~= "" and Component.TableTranslator and Component.ScriptTranslator then
    local en = Component.TableTranslator(env.engine, "melt_eng", "table_translator")
    if en and en.dict and en.dict.loaded then
      local cn = Component.ScriptTranslator(env.engine, NS, "script_translator")
      if cn and cn.dict and cn.dict.loaded then
        env.english, env.native = en, cn
        return
      end
    end
  end
  env.native = Component.Translator(env.engine, NS, "script_translator")
end

-- Do not count fuzzy, abbreviated or completion edges as full spellings.
local function reached(s, syllables)
  local n, last = #s, 0
  local ok = {[0] = true}
  for i = 0, n - 1 do
    if ok[i] then
      for j = i + 1, math.min(i + 6, n) do
        if syllables[s:sub(i + 1, j)] then
          ok[j] = true
          if j > last then last = j end
        end
      end
      if last == n then break end
    end
  end
  return last, ok
end

local function has_boundary(preedit, at)
  local length = 0
  for syllable in preedit:gmatch("[a-z]+") do
    length = length + #syllable
    if length >= at then return length == at end
  end
  return false
end

local function recover(raw, env)
  local n = #raw
  local last = reached(raw, env.syllables)
  if last == n then return end
  local seg = Segment(0, n)
  seg.tags = Set({"abc"})
  local queries = 0
  for i = math.max(1, last - 3), math.min(n - 1, last + 3) do
    local a, b = raw:sub(i, i), raw:sub(i + 1, i + 1)
    if a ~= b then
      local fixed = raw:sub(1, i - 1) .. b .. a .. raw:sub(i + 2)
      if reached(fixed, env.syllables) == n then
        queries = queries + 1
        local t = env.native:query(fixed, seg)
        if t then
          local attempts = 0
          for c in t:iter() do
            attempts = attempts + 1
            if c.start == 0 and c._end == n and
                (c.type == "phrase" or
                 (n >= MIN_SENTENCE_LENGTH and c.type == "sentence")) and
                c.text:match("[\194-\244]") and
                c.preedit:gsub("[^a-z]", "") == fixed and
                has_boundary(c.preedit, i) then
              -- Keep display and the user's raw code; do not learn the typo.
              return Candidate("weasel_transposition", 0, n, c.text, "↔ " .. fixed)
            end
            if attempts == 4 then break end
          end
        end
        if queries == MAX_QUERIES then break end
      end
    end
  end
end

-- A single abbreviated syllable among full spellings is ordinary mixed input.
local function mixed(raw, syllables, prefixes)
  for i = 1, #raw do
    if prefixes[i - 1] and raw:sub(i, i):match("[bpmfdtnlgkhjqxzcsryw]") then
      if reached(raw:sub(i + 1), syllables) == #raw - i then return true end
      if raw:sub(i, i + 1):match("^[zcs]h$") and
          reached(raw:sub(i + 2), syllables) == #raw - i - 1 then return true end
    end
  end
  return false
end

-- Two trailing initials can also be a reversed syllable, e.g. shen e m.
-- A spelled-out single vowel in a word such as yao a y is intentional.
local function reversed_tail(first, env, n)
  if first.type ~= "phrase" or first._end ~= n or
      not first.preedit:match(" [aeo] [a-z]$") then return false end
  local word = first:to_phrase()
  if not word or word.lang_name ~= env.native.lang_name then return false end
  local parts = env.native.dict:decode(word.code)
  return #parts == 3 and #parts[2] > 1 and #parts[3] > 1
end

local function short_word(raw, env, first)
  local n, syllables = #raw, env.syllables
  if raw:match("(.)%1") or raw:match("[jqxy]v") then return end
  local last, prefixes = reached(raw, syllables)
  if last == n then return end
  local abbreviated = mixed(raw, syllables, prefixes)
  if abbreviated and not reversed_tail(first, env, n) then return end
  local en = env.english.dict
  -- Protect words, their prefixes, and identifiers with a one-letter prefix or suffix.
  if not en:lookup_words(raw, true, 1).exhausted or
      (n >= 5 and (not en:lookup_words(raw:sub(1, -2), false, 1).exhausted or
                   not en:lookup_words(raw:sub(2), false, 1).exhausted)) then
    return
  end

  local best, hint, weight, queries = nil, nil, MIN_WORD_WEIGHT, 0
  local function try(fixed, mark)
    if queries >= MAX_SHORT_QUERIES or reached(fixed, syllables) ~= #fixed then return end
    queries = queries + 1
    local seg = Segment(0, #fixed)
    seg.tags = Set({"abc"})
    local t = env.native:query(fixed, seg)
    if not t then return end
    -- Inspect just the best match. Preedit can hide a fuzzy spelling.
    for c in t:iter() do
      if c.type ~= "phrase" or c.start ~= 0 or c._end ~= #fixed then return end
      local p = c:to_phrase()
      if not p or p.weight <= weight then return end
      local parts = env.native.dict:decode(p.code)
      if #parts < 2 or #parts > 3 or table.concat(parts) ~= fixed then return end
      for _, part in ipairs(parts) do
        if #part < 2 or not syllables[part] then return end
      end
      best, hint, weight = c.text, mark .. fixed, p.weight
      return
    end
  end

  for i = abbreviated and n - 1 or 1, n - 1 do
    try(raw:sub(1, i - 1) .. raw:sub(i + 1, i + 1) .. raw:sub(i, i) ..
        raw:sub(i + 2), "↔ ")
  end
  if not abbreviated then
    for i = 2, n - 1 do
      try(raw:sub(1, i - 1) .. raw:sub(i + 1), "− ")
    end
  end
  if best and best ~= first.text then
    return Candidate("weasel_short_correction", 0, n, best, hint)
  end
end

function M.tags_match(seg, env)
  if not env.native or seg.start ~= 0 or not seg:has_tag("abc") then
    return false
  end
  local ctx = env.engine.context
  local raw = ctx.input
  return #raw >= 4 and #raw <= 32 and seg._end == #raw
      and ctx.caret_pos == #raw and raw:match("^[a-z]+$") ~= nil
end

function M.func(input, env)
  local raw = env.engine.context.input
  local first, count, active = nil, 0, env.english and #raw <= 9
  local other_whole
  local function offer()
    active = false
    local result = short_word(raw, env, first)
    if result and not (other_whole and other_whole[result.text]) then yield(result) end
  end
  for c in input:iter() do
    -- Keep the first choice and all whole words. Do not compete with
    -- user entries, English, Emoji, or a longer dictionary abbreviation.
    if active then
      if count >= 5 or (c.type ~= "phrase" and c.type ~= "sentence") or
          (c.type == "phrase" and c._end == #raw and
           c.preedit:match("^[a-z]+ [a-z]+ [a-z]+ ")) then
        active = false
      elseif first and c._end < #raw then
        offer()
      elseif first then
        -- The first choice is checked by short_word. A partial match with
        -- the same label still has a different action and must stay selectable.
        other_whole = other_whole or {}
        other_whole[c.text] = true
      end
      count = count + 1
    end
    if not first then
      first = c
      yield(c)
      if (#raw >= MIN_SENTENCE_LENGTH or c._end < #raw or c.type == "sentence")
          and c.text:lower():gsub("[^a-z]", "") ~= raw then
        local result = recover(raw, env)
        if result and result.text ~= c.text then
          active = false
          yield(result)
        end
      end
    else
      yield(c)
    end
  end
  if not first then
    local result = recover(raw, env)
    if result then yield(result) end
  elseif active and count < 5 then
    offer()
  end
end
return M
