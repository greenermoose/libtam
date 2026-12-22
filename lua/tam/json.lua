-- tam/json.lua: RFC 8259 JSON encoder and decoder for tam-moon (needs bit).
-- Supports sort_keys, custom separators, indent, empty-array sentinel,
-- duplicate-key rejection, and max nesting depth enforcement.

local bit = require("bit")
local M = {}

M.null = setmetatable({}, { __tostring = function() return "null" end })

local array_mt = { __json_array = true }
function M.array(t)
    return setmetatable(t or {}, array_mt)
end

function M.is_array(t)
    if type(t) ~= "table" then return false end
    local mt = getmetatable(t)
    if mt and mt.__json_array then return true end
    local n = #t
    local count = 0
    for k in pairs(t) do
        if type(k) ~= "number" or k < 1 or k > n or math.floor(k) ~= k then
            return false
        end
        count = count + 1
    end
    return count > 0 and count == n
end

local ESC = {
    ['"']  = '\\"',
    ['\\'] = '\\\\',
    ['\b'] = '\\b',
    ['\f'] = '\\f',
    ['\n'] = '\\n',
    ['\r'] = '\\r',
    ['\t'] = '\\t',
}

local function encode_utf8_escape(s, ensure_ascii)
    if not ensure_ascii and not s:find('[%z\1-\31"\\]') then
        return '"' .. s .. '"'
    end
    local out = { '"' }
    local i, len = 1, #s
    while i <= len do
        local c = s:sub(i, i)
        local b = s:byte(i)
        local e = ESC[c]
        if e then
            out[#out + 1] = e
            i = i + 1
        elseif b < 0x20 then
            out[#out + 1] = string.format("\\u%04x", b)
            i = i + 1
        elseif ensure_ascii and b >= 0x80 then
            local cp, step
            if b < 0xe0 then
                cp = bit.bor(bit.lshift(bit.band(b, 0x1f), 6), bit.band(s:byte(i + 1) or 0, 0x3f))
                step = 2
            elseif b < 0xf0 then
                cp = bit.bor(bit.lshift(bit.band(b, 0x0f), 12),
                    bit.lshift(bit.band(s:byte(i + 1) or 0, 0x3f), 6),
                    bit.band(s:byte(i + 2) or 0, 0x3f))
                step = 3
            else
                cp = bit.bor(bit.lshift(bit.band(b, 0x07), 18),
                    bit.lshift(bit.band(s:byte(i + 1) or 0, 0x3f), 12),
                    bit.lshift(bit.band(s:byte(i + 2) or 0, 0x3f), 6),
                    bit.band(s:byte(i + 3) or 0, 0x3f))
                step = 4
            end
            if cp <= 0xffff then
                out[#out + 1] = string.format("\\u%04x", cp)
            else
                local u = cp - 0x10000
                out[#out + 1] = string.format("\\u%04x\\u%04x",
                    0xd800 + bit.rshift(u, 10), 0xdc00 + bit.band(u, 0x3ff))
            end
            i = i + step
        else
            out[#out + 1] = c
            i = i + 1
        end
    end
    out[#out + 1] = '"'
    return table.concat(out)
end

local function encode_val(v, opts, depth)
    if v == nil or v == M.null then return "null" end
    local tv = type(v)
    if tv == "boolean" then return v and "true" or "false" end
    if tv == "number" then
        if v ~= v or v == math.huge or v == -math.huge then
            error("json.encode: non-finite number")
        end
        if math.floor(v) == v and math.abs(v) < 2^53 then
            return string.format("%.0f", v)
        end
        local s = tostring(v)
        if tonumber(s) == v then return s end
        s = string.format("%.15g", v)
        if tonumber(s) == v then return s end
        return string.format("%.17g", v)
    end
    if tv == "string" then
        return encode_utf8_escape(v, opts.ensure_ascii)
    end
    if tv ~= "table" then
        error("json.encode: unsupported type " .. tv)
    end

    local indent = opts.indent
    local item_sep = opts.item_sep or (indent and "," or ", ")
    local kv_sep = opts.kv_sep or ": "

    if M.is_array(v) then
        local n = #v
        if n == 0 then return "[]" end
        local parts = {}
        local pad = indent and ("\n" .. string.rep(" ", indent * (depth + 1))) or ""
        local close_pad = indent and ("\n" .. string.rep(" ", indent * depth)) or ""
        for i = 1, n do
            parts[i] = pad .. encode_val(v[i], opts, depth + 1)
        end
        return "[" .. table.concat(parts, item_sep) .. close_pad .. "]"
    else
        local keys = {}
        for k in pairs(v) do
            if type(k) ~= "string" then error("json.encode: non-string object key") end
            keys[#keys + 1] = k
        end
        if #keys == 0 then return "{}" end
        if opts.sort_keys then table.sort(keys) end
        local parts = {}
        local pad = indent and ("\n" .. string.rep(" ", indent * (depth + 1))) or ""
        local close_pad = indent and ("\n" .. string.rep(" ", indent * depth)) or ""
        for i = 1, #keys do
            local k = keys[i]
            parts[i] = pad .. encode_utf8_escape(k, opts.ensure_ascii) .. kv_sep .. encode_val(v[k], opts, depth + 1)
        end
        return "{" .. table.concat(parts, item_sep) .. close_pad .. "}"
    end
end

function M.encode(val, opts)
    opts = opts or {}
    if opts.compact then
        opts = {
            sort_keys = opts.sort_keys,
            ensure_ascii = opts.ensure_ascii,
            item_sep = ",",
            kv_sep = ":",
        }
    end
    return encode_val(val, opts, 0)
end

local function utf8_from_cp(cp)
    if cp < 0x80 then return string.char(cp) end
    if cp < 0x800 then
        return string.char(0xc0 + bit.rshift(cp, 6), 0x80 + bit.band(cp, 0x3f))
    end
    if cp < 0x10000 then
        return string.char(
            0xe0 + bit.rshift(cp, 12),
            0x80 + bit.band(bit.rshift(cp, 6), 0x3f),
            0x80 + bit.band(cp, 0x3f))
    end
    return string.char(
        0xf0 + bit.rshift(cp, 18),
        0x80 + bit.band(bit.rshift(cp, 12), 0x3f),
        0x80 + bit.band(bit.rshift(cp, 6), 0x3f),
        0x80 + bit.band(cp, 0x3f))
end

local UNESC = { ['"'] = '"', ['\\'] = '\\', ['/'] = '/', b = '\b', f = '\f', n = '\n', r = '\r', t = '\t' }

function M.decode(str, opts)
    if type(str) ~= "string" then error("json.decode: expected string") end
    opts = opts or {}
    local max_depth = opts.max_depth or 128
    local strict_keys = opts.strict_keys
    local object_order = opts.object_order
    local len = #str
    local pos = 1

    local function skip_ws()
        while pos <= len do
            local b = str:byte(pos)
            if b == 32 or b == 9 or b == 10 or b == 13 then pos = pos + 1 else break end
        end
    end

    local parse_value

    local function parse_string()
        pos = pos + 1
        local out = {}
        local start = pos
        while pos <= len do
            local b = str:byte(pos)
            if b == 34 then
                if pos > start then out[#out + 1] = str:sub(start, pos - 1) end
                pos = pos + 1
                return table.concat(out)
            elseif b == 92 then
                if pos > start then out[#out + 1] = str:sub(start, pos - 1) end
                pos = pos + 1
                if pos > len then error("json.decode: unterminated escape") end
                local c = str:sub(pos, pos)
                if c == "u" then
                    local hex = str:sub(pos + 1, pos + 4)
                    if not hex:match("^[0-9a-fA-F][0-9a-fA-F][0-9a-fA-F][0-9a-fA-F]$") then
                        error("json.decode: invalid \\u escape")
                    end
                    local cp = tonumber(hex, 16)
                    pos = pos + 5
                    if cp >= 0xd800 and cp <= 0xdbff and str:sub(pos, pos + 1) == "\\u" then
                        local hex2 = str:sub(pos + 2, pos + 5)
                        local lo = tonumber(hex2, 16)
                        if lo and lo >= 0xdc00 and lo <= 0xdfff then
                            cp = 0x10000 + (cp - 0xd800) * 1024 + (lo - 0xdc00)
                            pos = pos + 6
                        end
                    end
                    out[#out + 1] = utf8_from_cp(cp)
                elseif UNESC[c] then
                    out[#out + 1] = UNESC[c]
                    pos = pos + 1
                else
                    error("json.decode: invalid escape \\" .. c)
                end
                start = pos
            elseif b < 0x20 then
                error("json.decode: unescaped control character in string")
            else
                pos = pos + 1
            end
        end
        error("json.decode: unterminated string")
    end

    local function parse_number()
        local s = str:match("^-?%d+%.?%d*[eE]?[+-]?%d*", pos)
        if not s or not (s:match("^-?0$") or s:match("^-?0[%.eE]") or s:match("^-?[1-9]")) then
            error("json.decode: invalid number at " .. pos)
        end
        local n = tonumber(s)
        if not n then error("json.decode: invalid number " .. s) end
        pos = pos + #s
        return n
    end

    local function parse_array(depth)
        if depth > max_depth then error("json.decode: nesting depth exceeded") end
        pos = pos + 1
        skip_ws()
        local arr = M.array()
        if str:byte(pos) == 93 then pos = pos + 1; return arr end
        while true do
            arr[#arr + 1] = parse_value(depth + 1)
            skip_ws()
            local b = str:byte(pos)
            if b == 93 then pos = pos + 1; return arr end
            if b ~= 44 then error("json.decode: expected ',' or ']' at " .. pos) end
            pos = pos + 1
            skip_ws()
        end
    end

    local function parse_object(depth)
        if depth > max_depth then error("json.decode: nesting depth exceeded") end
        pos = pos + 1
        skip_ws()
        local obj = {}
        local keys = object_order and {}
        if keys then object_order[obj] = keys end
        if str:byte(pos) == 125 then pos = pos + 1; return obj end
        while true do
            if str:byte(pos) ~= 34 then error("json.decode: expected string key at " .. pos) end
            local k = parse_string()
            if strict_keys and obj[k] ~= nil then
                error("json.decode: duplicate key " .. k)
            end
            if keys and obj[k] == nil then keys[#keys + 1] = k end
            skip_ws()
            if str:byte(pos) ~= 58 then error("json.decode: expected ':' at " .. pos) end
            pos = pos + 1
            skip_ws()
            obj[k] = parse_value(depth + 1)
            skip_ws()
            local b = str:byte(pos)
            if b == 125 then pos = pos + 1; return obj end
            if b ~= 44 then error("json.decode: expected ',' or '}' at " .. pos) end
            pos = pos + 1
            skip_ws()
        end
    end

    parse_value = function(depth)
        skip_ws()
        if pos > len then error("json.decode: unexpected end of input") end
        local b = str:byte(pos)
        if b == 34 then return parse_string()
        elseif b == 123 then return parse_object(depth)
        elseif b == 91 then return parse_array(depth)
        elseif b == 116 and str:sub(pos, pos + 3) == "true" then pos = pos + 4; return true
        elseif b == 102 and str:sub(pos, pos + 4) == "false" then pos = pos + 5; return false
        elseif b == 110 and str:sub(pos, pos + 3) == "null" then pos = pos + 4; return opts.null_as_nil and nil or M.null
        elseif b == 45 or (b >= 48 and b <= 57) then return parse_number()
        else error("json.decode: unexpected character at " .. pos) end
    end

    local val = parse_value(1)
    skip_ws()
    if pos <= len then error("json.decode: trailing data at " .. pos) end
    return val
end

return M
