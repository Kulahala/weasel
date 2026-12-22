-- Preserve original candidate identity for native learning. The reserve marker
-- ensures an exact emoji is available without scanning a long candidate stream.
local M = {}
local eligible = require("emoji_dynamic_codes")
local function cold(c)
    return c.type == "emoji_dynamic_cold" or c.type == "emoji_dynamic_reserve_cold"
end
local function reserve(c)
    return c.type == "emoji_dynamic_reserve_learned" or c.type == "emoji_dynamic_reserve_cold"
end
function M.init(env)
    local page = env.engine.schema.config:get_int("menu/page_size") or 5
    env.limit = math.max(2,math.min(18,2*page))
    env.normal_min = math.min(3, page)
end
local function before(a,b)
    if a.start ~= b.start then return a.start < b.start end
    if a._end ~= b._end then return a._end > b._end end
    return a.quality > b.quality
end
function M.func(input,env)
    local ctx = env.engine.context
    local raw = ctx.input:gsub("[ ']", "")
    if not ctx:get_option("emoji") or #raw>48 or not eligible[raw] then
        for c in input:iter() do yield(c) end
        return
    end
    local head, held, mark = {}, {}, nil
    local normal = 0
    local iter, state, control = input:iter()
    -- Pull no more than two pages plus the small cold-candidate buffer.
    for c in iter, state, control do
        if reserve(c) and not mark then
            c.quality = c:get_genuine().quality
            mark = c
        elseif cold(c) and normal < env.normal_min then
            held[#held+1]=c
        else
            head[#head+1]=c
            if not cold(c) and not reserve(c) and c.type ~= "emoji_dynamic_learned" then normal=normal+1 end
        end
        if #head+#held+(mark and 1 or 0) >= env.limit+env.normal_min and (mark or #raw ~= 1 or #head+#held >= 512) then break end
    end
    -- Keep cold candidates behind the first few ordinary candidates; restore
    -- the reserve's natural score, but make it reachable within two pages.
    if mark then held[#held+1]=mark end
    table.sort(held,function(a,b) return before(a,b) end)
    for _,c in ipairs(held) do
        local at=#head+1
        local nonemoji=0
        for i,item in ipairs(head) do
            if not cold(item) and not reserve(item) and item.type~="emoji_dynamic_learned" then nonemoji=nonemoji+1 end
            if before(c,item) and (not cold(c) or nonemoji>env.normal_min) then at=i; break end
        end
        if reserve(c) then at=math.min(at, env.limit) end
        table.insert(head,at,c)
    end
    for _,c in ipairs(head) do yield(c) end
    for c in iter, state, control do
        if reserve(c) then c.quality=c:get_genuine().quality end
        yield(c)
    end
end
return M
