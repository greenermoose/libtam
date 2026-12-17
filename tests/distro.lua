local source = arg[0]:match("^(.*)/[^/]+$") or "."
package.path = source .. "/?/init.lua;" .. source .. "/?.lua;" .. package.path
local T = require("tam_test")
local P = require("tam_test.process")
local profile = assert(arg[1], "expected distro profile")
local src = assert(arg[2], "expected read-only source directory")

local function checked(argv, opts)
    local r = P.run(argv, opts)
    T.eq(r.code, 0, r.stderr)
    return r.stdout
end

T.with_tempdir(function(dir)
    local archive, tree = dir .. "/tree.tar", dir .. "/tree"
    checked({ "mkdir", tree })
    checked({ "tar", "-C", src, "--exclude=./build", "--exclude=./.git", "-cf", archive, "." })
    checked({ "tar", "-C", tree, "-xf", archive })
    local sanitizers = profile == "void-glibc" and { "address,undefined", "undefined" } or { "undefined" }
    local flags = ""
    for _, kind in ipairs(sanitizers) do
        local flag = "-fsanitize=" .. kind
        local r = P.run({ "cc", flag, "-fno-omit-frame-pointer", "-x", "c", "-", "-o", dir .. "/probe" },
            { stdin = "int main(void){return 0;}\n" })
        if r.code == 0 then flags = flag .. " -fno-omit-frame-pointer"; break end
    end
    local jobs = tonumber(P.run({ "nproc" }).stdout) or 1
    print(("%s: jobs=%d SAN_FLAGS=%q"):format(profile, jobs, flags))
    local r = P.run({ "make", "-j" .. jobs, "all", "test-c", "LUA=tam-moon", "SAN_FLAGS=" .. flags },
        { cwd = tree, timeout = 900 })
    io.stdout:write(r.stdout)
    io.stderr:write(r.stderr)
    T.eq(r.code, 0)
end)
