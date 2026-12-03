#!/usr/bin/env luajit
local dir = arg[0]:match("^(.*)/[^/]+$") or "."
local root = dir .. "/.."
package.path = root .. "/tests/?.lua;" .. root .. "/tests/?/init.lua;" .. package.path
local process = require("tam_test.process")
local checking = arg[1] == "--check"
if checking then table.remove(arg, 1) end
local repo, requested = arg[1], arg[2]
assert(repo and #arg <= 2, "usage: sync-tam-test.lua [--check] REPO [LIBTAM_REV]")
local target = repo .. "/tests/vendor/tam_test"
local function git(...)
    local result = process.run({ "git", "-C", root, ... })
    assert(result.code == 0, result.stderr)
    return result.stdout
end
local revision = requested or (checking and process.read(target .. "/REVISION"):match("^(%x+)\n$") or "HEAD")
local pin = git("rev-parse", "--verify", "--end-of-options", revision .. "^{commit}"):match("^(%x+)\n$")
local prefix = "tests/tam_test/"
local listing = git("ls-tree", "-r", "--name-only", pin, "--", prefix)
local files = { REVISION = pin .. "\n" }
for path in listing:gmatch("[^\n]+") do
    files[path:sub(#prefix + 1)] = git("show", pin .. ":" .. path)
end
assert(files["init.lua"] and files["run.lua"], "revision has no complete framework")
if not checking then
    assert(process.run({ "mkdir", "-p", target }).code == 0)
    for name, data in pairs(files) do process.write(target .. "/" .. name, data) end
end
local installed = process.run({ "find", target, "-mindepth", "1", "-maxdepth", "1", "-print" })
assert(installed.code == 0, installed.stderr)
for path in installed.stdout:gmatch("[^\n]+") do
    assert(files[path:match("[^/]+$")], "unexpected snapshot file: " .. path)
end
for name, data in pairs(files) do
    assert(process.read(target .. "/" .. name) == data, "snapshot differs: " .. name)
end
print("tam_test " .. pin .. " verified in " .. repo)
