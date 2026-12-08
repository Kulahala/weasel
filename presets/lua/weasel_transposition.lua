local M = {}
local NS = "weasel_transposition"
local MAX_QUERIES = 2

function M.init(env)
  local cfg = env.engine.schema.config
  if not cfg:get_bool(NS .. "/enabled") then return end
  local data = cfg:get_string(NS .. "/syllables")
  if not data then return end
  env.syllables = {}
  for s in data:gmatch("[a-z]+") do env.syllables[s] = true end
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
  return last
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
                (c.type == "sentence" or c.type == "phrase") and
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

function M.tags_match(seg, env)
  if not env.native or seg.start ~= 0 or not seg:has_tag("abc") then
    return false
  end
  local ctx = env.engine.context
  local raw = ctx.input
  return #raw >= 8 and #raw <= 32 and seg._end == #raw
      and ctx.caret_pos == #raw and raw:match("^[a-z]+$") ~= nil
end

function M.func(input, env)
  local raw = env.engine.context.input
  local checked = false
  for c in input:iter() do
    if not checked then
      checked = true
      -- Keep the original first choice, including any English match.
      yield(c)
      if c.text:lower():gsub("[^a-z]", "") ~= raw then
        local result = recover(raw, env)
        if result and result.text ~= c.text then yield(result) end
      end
    else
      yield(c)
    end
  end
  if not checked then
    local result = recover(raw, env)
    if result then yield(result) end
  end
end
return M
