-- tam/toml.lua: Strict, bounded TOML 1.0 parser for tam-moon (needs bit).
-- Rejects invalid UTF-8, duplicate keys, excessive nesting, and >4300-digit integers.

local bit = require("bit")
local M = {}

M.huge_pos_int = setmetatable({ sign = 1 }, { __tostring = function() return "huge_pos_int" end })
M.huge_neg_int = setmetatable({ sign = -1 }, { __tostring = function() return "huge_neg_int" end })

local function valid_utf8(s)
  local i, len = 1, #s
  while i <= len do
    local b = s:byte(i)
    if b < 0x80 then
      i = i + 1
    elseif b >= 0xc2 and b <= 0xdf then
      local b2 = s:byte(i + 1)
      if not b2 or b2 < 0x80 or b2 > 0xbf then return false end
      i = i + 2
    elseif b >= 0xe0 and b <= 0xef then
      local b2, b3 = s:byte(i + 1, i + 2)
      if not b2 or not b3 or b2 < 0x80 or b2 > 0xbf or b3 < 0x80 or b3 > 0xbf then return false end
      if b == 0xe0 and b2 < 0xa0 then return false end
      if b == 0xed and b2 > 0x9f then return false end
      i = i + 3
    elseif b >= 0xf0 and b <= 0xf4 then
      local b2, b3, b4 = s:byte(i + 1, i + 3)
      if not b2 or not b3 or not b4
          or b2 < 0x80 or b2 > 0xbf or b3 < 0x80 or b3 > 0xbf or b4 < 0x80 or b4 > 0xbf then
        return false
      end
      if b == 0xf0 and b2 < 0x90 then return false end
      if b == 0xf4 and b2 > 0x8f then return false end
      i = i + 4
    else
      return false
    end
  end
  return true
end

local function utf8_from_cp(cp)
  if cp < 0 or cp > 0x10ffff or (cp >= 0xd800 and cp <= 0xdfff) then
    error("invalid unicode scalar", 0)
  end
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

local ESC = { b = "\b", t = "\t", n = "\n", f = "\f", r = "\r", ['"'] = '"', ["\\"] = "\\" }

function M.decode(str, opts)
  if type(str) ~= "string" then error("toml.decode: expected string", 0) end
  if not valid_utf8(str) then error("toml.decode: invalid UTF-8", 0) end
  opts = opts or {}
  local max_depth = opts.max_depth or 128
  local len = #str
  local pos = 1

  local function peek(off)
    return str:byte(pos + (off or 0))
  end

  local function skip_ws()
    while pos <= len do
      local b = str:byte(pos)
      if b == 32 or b == 9 then pos = pos + 1 else break end
    end
  end

  local function skip_comment()
    if str:byte(pos) == 35 then -- '#'
      while pos <= len do
        local b = str:byte(pos)
        if b == 10 then break end
        if (b < 0x20 and b ~= 9) or b == 0x7f then error("control char in comment", 0) end
        pos = pos + 1
      end
    end
  end

  local function skip_ws_and_newlines()
    while pos <= len do
      local b = str:byte(pos)
      if b == 32 or b == 9 or b == 10 or b == 13 then
        pos = pos + 1
      elseif b == 35 then
        skip_comment()
      else
        break
      end
    end
  end

  local function expect_eol()
    skip_ws()
    skip_comment()
    if pos > len then return end
    local b = str:byte(pos)
    if b == 10 then pos = pos + 1; return end
    if b == 13 and str:byte(pos + 1) == 10 then pos = pos + 2; return end
    error("unexpected token at " .. pos, 0)
  end

  local function parse_basic_string(multiline)
    local quote_len = multiline and 3 or 1
    pos = pos + quote_len
    if multiline then
      if str:byte(pos) == 10 then pos = pos + 1
      elseif str:byte(pos) == 13 and str:byte(pos + 1) == 10 then pos = pos + 2 end
    end
    local out = {}
    while pos <= len do
      local b = str:byte(pos)
      if multiline and str:sub(pos, pos + 2) == '"""' then
        pos = pos + 3
        -- Up to 2 extra quotes allowed inside closing delimiter
        local extra = 0
        while str:byte(pos) == 34 and extra < 2 do
          out[#out + 1] = '"'
          pos = pos + 1
          extra = extra + 1
        end
        return table.concat(out)
      elseif not multiline and b == 34 then
        pos = pos + 1
        return table.concat(out)
      elseif b == 92 then
        pos = pos + 1
        if pos > len then error("unterminated escape", 0) end
        local c = str:sub(pos, pos)
        if multiline and (c == " " or c == "\t" or c == "\n" or c == "\r") then
          while pos <= len and (str:byte(pos) == 32 or str:byte(pos) == 9) do pos = pos + 1 end
          if str:byte(pos) == 13 and str:byte(pos + 1) == 10 then pos = pos + 2
          elseif str:byte(pos) == 10 then pos = pos + 1
          else error("invalid line-ending backslash", 0) end
          while pos <= len do
            local nb = str:byte(pos)
            if nb == 32 or nb == 9 or nb == 10 or nb == 13 then pos = pos + 1 else break end
          end
        elseif ESC[c] then
          out[#out + 1] = ESC[c]
          pos = pos + 1
        elseif c == "u" or c == "U" then
          local nhex = c == "u" and 4 or 8
          local hex = str:sub(pos + 1, pos + nhex)
          if #hex ~= nhex or not hex:match("^%x+$") then error("invalid unicode escape", 0) end
          out[#out + 1] = utf8_from_cp(tonumber(hex, 16))
          pos = pos + 1 + nhex
        else
          error("invalid escape \\" .. c, 0)
        end
      elseif not multiline and (b == 10 or b == 13) then
        error("newline in basic string", 0)
      elseif (b < 0x20 and b ~= 9 and not (multiline and (b == 10 or b == 13))) or b == 0x7f then
        error("control character in string", 0)
      else
        out[#out + 1] = str:sub(pos, pos)
        pos = pos + 1
      end
    end
    error("unterminated string", 0)
  end

  local function parse_literal_string(multiline)
    local quote_len = multiline and 3 or 1
    pos = pos + quote_len
    if multiline then
      if str:byte(pos) == 10 then pos = pos + 1
      elseif str:byte(pos) == 13 and str:byte(pos + 1) == 10 then pos = pos + 2 end
    end
    local start = pos
    while pos <= len do
      local b = str:byte(pos)
      if multiline and str:sub(pos, pos + 2) == "'''" then
        local body = str:sub(start, pos - 1)
        pos = pos + 3
        local extra = 0
        while str:byte(pos) == 39 and extra < 2 do
          body = body .. "'"
          pos = pos + 1
          extra = extra + 1
        end
        return body
      elseif not multiline and b == 39 then
        local body = str:sub(start, pos - 1)
        pos = pos + 1
        return body
      elseif not multiline and (b == 10 or b == 13) then
        error("newline in literal string", 0)
      elseif (b < 0x20 and b ~= 9 and not (multiline and (b == 10 or b == 13))) or b == 0x7f then
        error("control character in literal string", 0)
      else
        pos = pos + 1
      end
    end
    error("unterminated literal string", 0)
  end

  local function parse_key_part()
    skip_ws()
    local b = str:byte(pos)
    if b == 34 then return parse_basic_string(false)
    elseif b == 39 then return parse_literal_string(false)
    else
      local start = pos
      while pos <= len do
        local c = str:byte(pos)
        if (c >= 65 and c <= 90) or (c >= 97 and c <= 122)
            or (c >= 48 and c <= 57) or c == 45 or c == 95 then
          pos = pos + 1
        else
          break
        end
      end
      if pos == start then error("expected key at " .. pos, 0) end
      return str:sub(start, pos - 1)
    end
  end

  local function parse_key()
    local parts = { parse_key_part() }
    while true do
      skip_ws()
      if str:byte(pos) == 46 then -- '.'
        pos = pos + 1
        parts[#parts + 1] = parse_key_part()
      else
        break
      end
    end
    return parts
  end

  local parse_value

  local function parse_array(depth)
    if depth > max_depth then error("nesting depth exceeded", 0) end
    pos = pos + 1 -- '['
    local arr = {}
    while true do
      skip_ws_and_newlines()
      if str:byte(pos) == 93 then pos = pos + 1; return arr end
      arr[#arr + 1] = parse_value(depth + 1)
      skip_ws_and_newlines()
      local b = str:byte(pos)
      if b == 93 then pos = pos + 1; return arr end
      if b ~= 44 then error("expected ',' or ']' in array at " .. pos, 0) end
      pos = pos + 1
    end
  end

  local function parse_inline_table(depth)
    if depth > max_depth then error("nesting depth exceeded", 0) end
    pos = pos + 1 -- '{'
    local tbl = {}
    skip_ws()
    if str:byte(pos) == 125 then pos = pos + 1; return tbl end
    while true do
      local kparts = parse_key()
      skip_ws()
      if str:byte(pos) ~= 61 then error("expected '=' in inline table", 0) end
      pos = pos + 1
      skip_ws()
      local val = parse_value(depth + 1)
      local cur = tbl
      for i = 1, #kparts - 1 do
        local seg = kparts[i]
        if cur[seg] == nil then cur[seg] = {}
        elseif type(cur[seg]) ~= "table" then error("key conflict in inline table", 0) end
        cur = cur[seg]
      end
      if cur[kparts[#kparts]] ~= nil then error("duplicate key in inline table", 0) end
      cur[kparts[#kparts]] = val
      skip_ws()
      local b = str:byte(pos)
      if b == 125 then pos = pos + 1; return tbl end
      if b ~= 44 then error("expected ',' or '}' in inline table", 0) end
      pos = pos + 1
      skip_ws()
    end
  end

  local function parse_number_or_bool()
    local start = pos
    while pos <= len do
      local b = str:byte(pos)
      if b == 32 or b == 9 or b == 10 or b == 13 or b == 35 or b == 44 or b == 93 or b == 125 then
        break
      end
      pos = pos + 1
    end
    local tok = str:sub(start, pos - 1)
    if tok == "true" then return true end
    if tok == "false" then return false end
    if tok == "inf" or tok == "+inf" then return math.huge end
    if tok == "-inf" then return -math.huge end
    if tok == "nan" or tok == "+nan" or tok == "-nan" then return 0/0 end

    -- Base-prefixed integers (0x, 0o, 0b)
    if tok:match("^0[xob]") then
      local base_char = tok:sub(2, 2)
      local digits = tok:sub(3)
      if digits == "" or digits:sub(1, 1) == "_" or digits:sub(-1) == "_" or digits:find("__", 1, true) then
        error("invalid integer: " .. tok, 0)
      end
      digits = digits:gsub("_", "")
      local base = base_char == "x" and 16 or (base_char == "o" and 8 or 2)
      local n = tonumber(digits, base)
      if not n then error("invalid integer: " .. tok, 0) end
      return n
    end

    -- Date/time literal (kept as string)
    if tok:match("^%d%d%d%d%-%d%d%-%d%d") or tok:match("^%d%d:%d%d:%d%d") then
      return tok
    end

    -- Decimal integer or float
    if tok:find("__", 1, true) or tok:sub(-1) == "_" or tok:match("^[+-]?_") or tok:match("%._") or tok:match("_%.") then
      error("invalid number: " .. tok, 0)
    end
    local clean = tok:gsub("_", "")
    local is_float = clean:find("[.eE]") ~= nil
    if not is_float then
      local sign, digs = clean:match("^([+-]?)(%d+)$")
      if not digs then error("invalid value: " .. tok, 0) end
      if #digs > 1 and digs:sub(1, 1) == "0" then error("leading zero in integer: " .. tok, 0) end
      if #digs > 4300 then error("integer exceeds 4300-digit limit", 0) end
      local n = tonumber(clean)
      if n == math.huge then return M.huge_pos_int end
      if n == -math.huge then return M.huge_neg_int end
      return n
    else
      if not clean:match("^[+-]?%d+%.%d+[eE]?[+-]?%d*$") and not clean:match("^[+-]?%d+[eE][+-]?%d+$") then
        error("invalid float: " .. tok, 0)
      end
      local int_part = clean:match("^[+-]?(%d+)")
      if #int_part > 1 and int_part:sub(1, 1) == "0" then error("leading zero in float: " .. tok, 0) end
      local n = tonumber(clean)
      if not n then error("invalid float: " .. tok, 0) end
      return n
    end
  end

  parse_value = function(depth)
    skip_ws()
    if pos > len then error("expected value at EOF", 0) end
    local b = str:byte(pos)
    if b == 34 then
      return parse_basic_string(str:sub(pos, pos + 2) == '"""')
    elseif b == 39 then
      return parse_literal_string(str:sub(pos, pos + 2) == "'''")
    elseif b == 91 then
      return parse_array(depth)
    elseif b == 123 then
      return parse_inline_table(depth)
    else
      return parse_number_or_bool()
    end
  end

  local root = {}
  local cur_table = root
  local defined_tables = {}

  while true do
    skip_ws_and_newlines()
    if pos > len then break end
    local b = str:byte(pos)
    if b == 91 then -- '[' table header
      local is_array = str:byte(pos + 1) == 91
      pos = pos + (is_array and 2 or 1)
      local kparts = parse_key()
      skip_ws()
      if is_array then
        if str:sub(pos, pos + 1) ~= "]]" then error("expected ']]' at " .. pos, 0) end
        pos = pos + 2
      else
        if str:byte(pos) ~= 93 then error("expected ']' at " .. pos, 0) end
        pos = pos + 1
      end
      expect_eol()
      local t = root
      for i = 1, #kparts - 1 do
        local seg = kparts[i]
        if t[seg] == nil then t[seg] = {} end
        t = t[seg]
        if type(t) ~= "table" then error("table conflict on " .. seg, 0) end
        if #t > 0 and type(t[#t]) == "table" then t = t[#t] end
      end
      local last = kparts[#kparts]
      if is_array then
        if t[last] == nil then t[last] = {} end
        if type(t[last]) ~= "table" then error("array-of-tables conflict", 0) end
        local elem = {}
        t[last][#t[last] + 1] = elem
        cur_table = elem
      else
        local full_key = table.concat(kparts, "\0")
        if defined_tables[full_key] then error("duplicate table header", 0) end
        defined_tables[full_key] = true
        if t[last] == nil then t[last] = {}
        elseif type(t[last]) ~= "table" then error("table conflict on " .. last, 0) end
        cur_table = t[last]
      end
    else
      local kparts = parse_key()
      skip_ws()
      if str:byte(pos) ~= 61 then error("expected '=' at " .. pos, 0) end
      pos = pos + 1
      skip_ws()
      local val = parse_value(1)
      expect_eol()
      local t = cur_table
      for i = 1, #kparts - 1 do
        local seg = kparts[i]
        if t[seg] == nil then t[seg] = {}
        elseif type(t[seg]) ~= "table" then error("key conflict on " .. seg, 0) end
        t = t[seg]
      end
      local last = kparts[#kparts]
      if t[last] ~= nil then error("duplicate key: " .. last, 0) end
      t[last] = val
    end
  end

  return root
end

return M
