-- tam/cli.lua: Lightweight argparse-style command-line parser.
local M = {}

-- spec: {
--   flags = { check = true, ["dry-run"] = true, ... }, -- boolean flags (no value)
--   options = { root = true, output = true, ... },     -- options taking 1 argument
--   multi = { scope = true, ... },                     -- options repeatable into list
--   shorts = { q = "quiet", v = "verbose", h = "help" },
-- }
function M.parse(argv, spec)
    spec = spec or {}
    local flags = spec.flags or {}
    local options = spec.options or {}
    local multi = spec.multi or {}
    local shorts = spec.shorts or {}

    local res = { positional = {} }
    for k in pairs(multi) do res[k] = {} end

    local i = 1
    local n = #argv
    local end_opts = false
    while i <= n do
        local a = argv[i]
        if end_opts or a == "-" or a:sub(1, 1) ~= "-" then
            res.positional[#res.positional + 1] = a
            i = i + 1
        elseif a == "--" then
            end_opts = true
            i = i + 1
        elseif a:sub(1, 2) == "--" then
            local eq = a:find("=", 3, true)
            local name, val
            if eq then
                name = a:sub(3, eq - 1)
                val = a:sub(eq + 1)
            else
                name = a:sub(3)
            end
            if flags[name] then
                if eq then error("flag --" .. name .. " does not take a value") end
                res[name] = true
                i = i + 1
            elseif options[name] then
                if not eq then
                    i = i + 1
                    if i > n then error("option --" .. name .. " requires a value") end
                    val = argv[i]
                end
                res[name] = val
                i = i + 1
            elseif multi[name] then
                if not eq then
                    i = i + 1
                    if i > n then error("option --" .. name .. " requires a value") end
                    val = argv[i]
                end
                res[name][#res[name] + 1] = val
                i = i + 1
            else
                error("unknown option: --" .. name)
            end
        else
            -- Short option(s), e.g. -q or -v
            local ch = a:sub(2, 2)
            local long = shorts[ch]
            if not long then error("unknown option: " .. a) end
            if flags[long] then
                res[long] = true
                i = i + 1
            elseif options[long] then
                local val = #a > 2 and a:sub(3) or nil
                if not val then
                    i = i + 1
                    if i > n then error("option -" .. ch .. " requires a value") end
                    val = argv[i]
                end
                res[long] = val
                i = i + 1
            elseif multi[long] then
                local val = #a > 2 and a:sub(3) or nil
                if not val then
                    i = i + 1
                    if i > n then error("option -" .. ch .. " requires a value") end
                    val = argv[i]
                end
                res[long][#res[long] + 1] = val
                i = i + 1
            else
                error("unknown option: -" .. ch)
            end
        end
    end
    return res
end

return M
