-- 单字母输入时优先展示中文候选，把英文补全与字母前缀词延后，
-- 以便主翻译器与 pin_cand_filter / userdb 动态调频正常生效。
local M = {}

local function has_han(text)
    return text:find('[\xe4-\xe9][\x80-\xbf][\x80-\xbf]') ~= nil
end

function M.func(input, env)
    local code = env.engine.context.input
    if #code ~= 1 or not code:match('^[a-z]$') then
        for cand in input:iter() do
            yield(cand)
        end
        return
    end

    local deferred = {}
    local deferred_limit = 300
    for cand in input:iter() do
        if cand.type:match('^emoji_dynamic_') or (has_han(cand.text) and not cand.text:match('^[A-Za-z0-9]')) then
            yield(cand)
        elseif #deferred < deferred_limit then
            table.insert(deferred, cand)
        end
    end

    for _, cand in ipairs(deferred) do
        yield(cand)
    end
end

return M
