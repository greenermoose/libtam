-- tam/re.lua: tam-moon FFI wrapper for libpcre2-8 with PCRE2 JIT enabled.
-- Provides Python-compatible regex semantics (lookbehinds, alternation,
-- backreferences, \b, I/M/S/UTF flags) at native JIT speed.

local ffi = require("ffi")
local bit = require("bit")

ffi.cdef[[
typedef struct pcre2_real_code_8 pcre2_code_8;
typedef struct pcre2_real_match_data_8 pcre2_match_data_8;

pcre2_code_8 *pcre2_compile_8(
    const unsigned char *pattern, size_t length, uint32_t options,
    int *errorcode, size_t *erroroffset, void *ccontext);
int pcre2_jit_compile_8(pcre2_code_8 *code, uint32_t options);
void pcre2_code_free_8(pcre2_code_8 *code);

pcre2_match_data_8 *pcre2_match_data_create_from_pattern_8(
    const pcre2_code_8 *code, void *gcontext);
void pcre2_match_data_free_8(pcre2_match_data_8 *match_data);

int pcre2_match_8(
    const pcre2_code_8 *code, const unsigned char *subject, size_t length,
    size_t startoffset, uint32_t options, pcre2_match_data_8 *match_data,
    void *mcontext);
size_t *pcre2_get_ovector_pointer_8(pcre2_match_data_8 *match_data);
uint32_t pcre2_get_ovector_count_8(pcre2_match_data_8 *match_data);
int pcre2_get_error_message_8(int errorcode, unsigned char *buffer, size_t bufflen);
]]

local pcre2 = ffi.load("pcre2-8")

local M = {
    I = 0x00000008, -- PCRE2_CASELESS
    M = 0x00000400, -- PCRE2_MULTILINE
    S = 0x00000020, -- PCRE2_DOTALL
    UTF = 0x00080000, -- PCRE2_UTF
    UCP = 0x00020000, -- PCRE2_UCP
}

local PCRE2_JIT_COMPLETE = 0x00000001
local PCRE2_ANCHORED     = 0x80000000
local PCRE2_ENDANCHORED  = 0x20000000
local PCRE2_UNSET        = ffi.cast("size_t", -1)

local Match = {}
Match.__index = Match

function Match:group(n)
    n = n or 0
    local span = self._spans[n]
    if not span then return nil end
    return self._subj:sub(span[1], span[2])
end

function Match:span(n)
    n = n or 0
    local span = self._spans[n]
    if not span then return nil, nil end
    return span[1], span[2]
end

function Match:start(n)
    local s = self:span(n)
    return s
end

function Match:finish(n)
    local _, e = self:span(n)
    return e
end

function Match:groups()
    local out = {}
    for i = 1, self._ngroups do
        out[i] = self:group(i)
    end
    return out
end

local Regex = {}
Regex.__index = Regex

local function run_match(self, subject, start_1based, extra_opts)
    local len = #subject
    local off = (start_1based or 1) - 1
    if off < 0 then off = 0 end
    if off > len then return nil end
    local rc = pcre2.pcre2_match_8(
        self._code, subject, len, off, extra_opts or 0, self._mdata, nil
    )
    if rc < 0 then return nil end
    local ov = pcre2.pcre2_get_ovector_pointer_8(self._mdata)
    local ng = rc - 1
    local spans = {}
    for i = 0, ng do
        local s = ov[2 * i]
        local e = ov[2 * i + 1]
        if s ~= PCRE2_UNSET and e ~= PCRE2_UNSET then
            spans[i] = { tonumber(s) + 1, tonumber(e) }
        end
    end
    return setmetatable({
        _subj = subject,
        _spans = spans,
        _ngroups = ng,
    }, Match)
end

function Regex:search(subject, init)
    return run_match(self, subject, init or 1, 0)
end

function Regex:match(subject, init)
    return run_match(self, subject, init or 1, PCRE2_ANCHORED)
end

function Regex:fullmatch(subject)
    return run_match(self, subject, 1, bit.bor(PCRE2_ANCHORED, PCRE2_ENDANCHORED))
end

function Regex:finditer(subject, init)
    local pos = init or 1
    local len = #subject
    local done = false
    return function()
        if done or pos > len + 1 then return nil end
        local m = run_match(self, subject, pos, 0)
        if not m then
            done = true
            return nil
        end
        local s, e = m:span(0)
        if e < s then
            -- Zero-width match: advance by 1 byte to avoid infinite loop
            pos = e + 2
        else
            pos = e + 1
        end
        return m
    end
end

function Regex:findall(subject)
    local out = {}
    for m in self:finditer(subject) do
        if m._ngroups == 0 then
            out[#out + 1] = m:group(0)
        elseif m._ngroups == 1 then
            out[#out + 1] = m:group(1) or ""
        else
            local row = {}
            for i = 1, m._ngroups do row[i] = m:group(i) or "" end
            out[#out + 1] = row
        end
    end
    return out
end

local function expand_template(tmpl, m)
    return (tmpl:gsub("\\([0-9\\nrt])", function(c)
        if c == "\\" then return "\\" end
        if c == "n" then return "\n" end
        if c == "r" then return "\r" end
        if c == "t" then return "\t" end
        local idx = tonumber(c)
        return m:group(idx) or ""
    end))
end

function Regex:sub(repl, subject, count)
    local is_fn = type(repl) == "function"
    local out = {}
    local last = 1
    local n = 0
    for m in self:finditer(subject) do
        if count and count > 0 and n >= count then break end
        local s, e = m:span(0)
        out[#out + 1] = subject:sub(last, s - 1)
        if is_fn then
            out[#out + 1] = repl(m) or ""
        else
            out[#out + 1] = expand_template(repl, m)
        end
        last = e + 1
        n = n + 1
    end
    out[#out + 1] = subject:sub(last)
    return table.concat(out), n
end

function Regex:split(subject, maxsplit)
    local out = {}
    local last = 1
    local n = 0
    for m in self:finditer(subject) do
        if maxsplit and maxsplit > 0 and n >= maxsplit then break end
        local s, e = m:span(0)
        out[#out + 1] = subject:sub(last, s - 1)
        last = e + 1
        n = n + 1
    end
    out[#out + 1] = subject:sub(last)
    return out
end

local cache = {}

function M.compile(pattern, flags)
    flags = flags or 0
    local key = tostring(flags) .. "\0" .. pattern
    if cache[key] then return cache[key] end
    local opts = bit.bor(flags, M.UTF)
    local errcode = ffi.new("int[1]")
    local erroff = ffi.new("size_t[1]")
    local code = pcre2.pcre2_compile_8(pattern, #pattern, opts, errcode, erroff, nil)
    if code == nil then
        local buf = ffi.new("unsigned char[256]")
        pcre2.pcre2_get_error_message_8(errcode[0], buf, 256)
        error(string.format("re.compile failed at offset %d: %s (pattern: %s)",
            tonumber(erroff[0]), ffi.string(buf), pattern))
    end
    ffi.gc(code, pcre2.pcre2_code_free_8)
    pcre2.pcre2_jit_compile_8(code, PCRE2_JIT_COMPLETE)
    local mdata = pcre2.pcre2_match_data_create_from_pattern_8(code, nil)
    ffi.gc(mdata, pcre2.pcre2_match_data_free_8)
    local obj = setmetatable({
        _code = code,
        _mdata = mdata,
        pattern = pattern,
        flags = flags,
    }, Regex)
    cache[key] = obj
    return obj
end

function M.search(pattern, subject, flags) return M.compile(pattern, flags):search(subject) end
function M.match(pattern, subject, flags) return M.compile(pattern, flags):match(subject) end
function M.fullmatch(pattern, subject, flags) return M.compile(pattern, flags):fullmatch(subject) end
function M.sub(pattern, repl, subject, count, flags) return M.compile(pattern, flags):sub(repl, subject, count) end
function M.findall(pattern, subject, flags) return M.compile(pattern, flags):findall(subject) end
function M.finditer(pattern, subject, flags) return M.compile(pattern, flags):finditer(subject) end
function M.split(pattern, subject, maxsplit, flags) return M.compile(pattern, flags):split(subject, maxsplit) end

function M.escape(s)
    return (s:gsub("([%^%$%(%)%%%.%[%]%*%+%-%?\\|{}])", "\\%1"))
end

return M
