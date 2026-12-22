local M = {}
local eligible = require("emoji_dynamic_codes")
function M.init(env)
    env.translator = Component.Translator(env.engine, "emoji_dynamic_engine", "script_translator")
    local filters = env.engine.schema.config:get_list("engine/filters")
    env.has_rank = false
    if filters then
        for i=0,filters.size-1 do
            if filters:get_value_at(i).value == "lua_filter@*emoji_dynamic_rank" then env.has_rank = true end
        end
    end
end
function M.func(input, seg, env)
    if not env.engine.context:get_option("emoji") or not env.translator then return end
    if #input > 48 or not eligible[(input:gsub("[ ']", ""))] then return end
    local tr = env.translator:query(input, seg)
    if not tr then return end
    local first = seg.start == 0 and seg._end == #env.engine.context.input
    for cand in tr:iter() do
        if cand.start == seg.start and cand._end == seg._end and cand.type ~= "sentence" then
            local learned = cand.type == "user_phrase"
            local kind = learned and "emoji_dynamic_learned" or "emoji_dynamic_cold"
            if env.has_rank and first then
                kind = learned and "emoji_dynamic_reserve_learned" or "emoji_dynamic_reserve_cold"
            end
            local sh = ShadowCandidate(cand, kind, cand.text, "", false)
            if env.has_rank and first then sh.quality = 1000 end
            yield(sh)
            first = false
        end
    end
end
function M.fini(env)
    env.translator = nil
end
return M
