-- tam/sha256.lua: Pure Lua 5.5 SHA-256 using native bitwise operators and prime-root constants.
local byte, char, format = string.byte, string.char, string.format

local function first_primes(n)
    local out, cand = {}, 2
    while #out < n do
        local ok = true
        for i = 1, #out do
            local p = out[i]
            if p * p > cand then break end
            if cand % p == 0 then ok = false; break end
        end
        if ok then out[#out + 1] = cand end
        cand = cand + 1
    end
    return out
end

local function frac32(x)
    local f = x - math.floor(x)
    return math.floor(f * 4294967296.0) & 0xffffffff
end

local PRIMES = first_primes(64)
local H0, K = {}, {}
for i = 1, 8 do H0[i] = frac32(PRIMES[i] ^ (1 / 2)) end
for i = 1, 64 do K[i] = frac32(PRIMES[i] ^ (1 / 3)) end

local M = {}

function M.hex(msg)
    local len = #msg
    local pad_len = (55 - len) % 64
    local bit_hi = len >> 29 -- len * 8 / 2^32
    local bit_lo = (len << 3) & 0xffffffff
    local padded = msg .. "\x80" .. string.rep("\0", pad_len)
        .. char(
            (bit_hi >> 24) & 0xff, (bit_hi >> 16) & 0xff,
            (bit_hi >> 8) & 0xff, bit_hi & 0xff,
            (bit_lo >> 24) & 0xff, (bit_lo >> 16) & 0xff,
            (bit_lo >> 8) & 0xff, bit_lo & 0xff
        )

    local h1, h2, h3, h4, h5, h6, h7, h8 = H0[1], H0[2], H0[3], H0[4], H0[5], H0[6], H0[7], H0[8]
    local w = {}

    for off = 1, #padded, 64 do
        for i = 0, 15 do
            local p = off + i * 4
            local a, b, c, d = byte(padded, p, p + 3)
            w[i + 1] = (a << 24) | (b << 16) | (c << 8) | d
        end
        for i = 17, 64 do
            local v15, v2 = w[i - 15], w[i - 2]
            local d15 = v15 | (v15 << 32)
            local d2 = v2 | (v2 << 32)
            local s0 = ((d15 >> 7) ~ (d15 >> 18) ~ (v15 >> 3)) & 0xffffffff
            local s1 = ((d2 >> 17) ~ (d2 >> 19) ~ (v2 >> 10)) & 0xffffffff
            w[i] = (w[i - 16] + s0 + w[i - 7] + s1) & 0xffffffff
        end

        local a, b, c, d, e, f, g, h = h1, h2, h3, h4, h5, h6, h7, h8
        for i = 1, 64 do
            local de = e | (e << 32)
            local S1 = ((de >> 6) ~ (de >> 11) ~ (de >> 25)) & 0xffffffff
            local ch = ((e & f) ~ ((~e & 0xffffffff) & g)) & 0xffffffff
            local t1 = (h + S1 + ch + K[i] + w[i]) & 0xffffffff
            local da = a | (a << 32)
            local S0 = ((da >> 2) ~ (da >> 13) ~ (da >> 22)) & 0xffffffff
            local maj = ((a & b) ~ (a & c) ~ (b & c)) & 0xffffffff
            local t2 = (S0 + maj) & 0xffffffff
            h = g; g = f; f = e; e = (d + t1) & 0xffffffff
            d = c; c = b; b = a; a = (t1 + t2) & 0xffffffff
        end

        h1 = (h1 + a) & 0xffffffff; h2 = (h2 + b) & 0xffffffff
        h3 = (h3 + c) & 0xffffffff; h4 = (h4 + d) & 0xffffffff
        h5 = (h5 + e) & 0xffffffff; h6 = (h6 + f) & 0xffffffff
        h7 = (h7 + g) & 0xffffffff; h8 = (h8 + h) & 0xffffffff
    end

    return format("%08x%08x%08x%08x%08x%08x%08x%08x",
        h1, h2, h3, h4, h5, h6, h7, h8)
end

function M.file(path)
    local f, err = io.open(path, "rb")
    if not f then return nil, err end
    local data = f:read("*a")
    f:close()
    return M.hex(data)
end

return M
