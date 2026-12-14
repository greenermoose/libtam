-- tam/sha256.lua: Pure LuaJIT SHA-256 using bit library and prime-root constants.
local bit = require("bit")
local band, bor, bxor, bnot, rshift, ror = bit.band, bit.bor, bit.bxor, bit.bnot, bit.rshift, bit.ror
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
    local v = math.floor(f * 4294967296.0)
    if v >= 2147483648 then v = v - 4294967296 end
    return bit.tobit(v)
end

local PRIMES = first_primes(64)
local H0, K = {}, {}
for i = 1, 8 do H0[i] = frac32(PRIMES[i] ^ (1 / 2)) end
for i = 1, 64 do K[i] = frac32(PRIMES[i] ^ (1 / 3)) end

local M = {}

function M.hex(msg)
    local len = #msg
    local pad_len = (55 - len) % 64
    local bit_hi = math.floor(len / 536870912) -- len * 8 / 2^32
    local bit_lo = (len * 8) % 4294967296
    local padded = msg .. "\x80" .. string.rep("\0", pad_len)
        .. char(
            band(rshift(bit_hi, 24), 0xff), band(rshift(bit_hi, 16), 0xff),
            band(rshift(bit_hi, 8), 0xff), band(bit_hi, 0xff),
            band(rshift(bit_lo, 24), 0xff), band(rshift(bit_lo, 16), 0xff),
            band(rshift(bit_lo, 8), 0xff), band(bit_lo, 0xff)
        )

    local h1, h2, h3, h4, h5, h6, h7, h8 = H0[1], H0[2], H0[3], H0[4], H0[5], H0[6], H0[7], H0[8]
    local w = {}

    for off = 1, #padded, 64 do
        for i = 0, 15 do
            local p = off + i * 4
            local a, b, c, d = byte(padded, p, p + 3)
            w[i + 1] = bor(bit.lshift(a, 24), bit.lshift(b, 16), bit.lshift(c, 8), d)
        end
        for i = 17, 64 do
            local v15, v2 = w[i - 15], w[i - 2]
            local s0 = bxor(ror(v15, 7), ror(v15, 18), rshift(v15, 3))
            local s1 = bxor(ror(v2, 17), ror(v2, 19), rshift(v2, 10))
            w[i] = bit.tobit(w[i - 16] + s0 + w[i - 7] + s1)
        end

        local a, b, c, d, e, f, g, h = h1, h2, h3, h4, h5, h6, h7, h8
        for i = 1, 64 do
            local S1 = bxor(ror(e, 6), ror(e, 11), ror(e, 25))
            local ch = bxor(band(e, f), band(bnot(e), g))
            local t1 = bit.tobit(h + S1 + ch + K[i] + w[i])
            local S0 = bxor(ror(a, 2), ror(a, 13), ror(a, 22))
            local maj = bxor(band(a, b), band(a, c), band(b, c))
            local t2 = bit.tobit(S0 + maj)
            h = g; g = f; f = e; e = bit.tobit(d + t1)
            d = c; c = b; b = a; a = bit.tobit(t1 + t2)
        end

        h1 = bit.tobit(h1 + a); h2 = bit.tobit(h2 + b)
        h3 = bit.tobit(h3 + c); h4 = bit.tobit(h4 + d)
        h5 = bit.tobit(h5 + e); h6 = bit.tobit(h6 + f)
        h7 = bit.tobit(h7 + g); h8 = bit.tobit(h8 + h)
    end

    local function u32(x)
        if x < 0 then return x + 4294967296 end
        return x
    end
    return format("%08x%08x%08x%08x%08x%08x%08x%08x",
        u32(h1), u32(h2), u32(h3), u32(h4), u32(h5), u32(h6), u32(h7), u32(h8))
end

function M.file(path)
    local f, err = io.open(path, "rb")
    if not f then return nil, err end
    local data = f:read("*a")
    f:close()
    return M.hex(data)
end

return M
