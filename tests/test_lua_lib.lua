-- tests/test_lua_lib.lua: Unit tests for libtam's shared tam.* Lua 5.5 library.
local T = require("tam_test")

local script_dir = debug.getinfo(1, "S").source:sub(2):match("^(.*)/[^/]+$") or "."
local lua_root = os.getenv("TAM_LUA_PATH") or (script_dir .. "/../lua")
package.path = lua_root .. "/?.lua;" .. package.path

local json   = require("tam.json")
local posix  = require("tam.posix")
local proc   = require("tam.proc")
local cli    = require("tam.cli")
local sha256 = require("tam.sha256")
local toml   = require("tam.toml")
local re     = require("tam.re")

local S = T.suite("tam_lua_lib")

S.test("json_roundtrip", function()
    local obj = { a = 1, b = "hello\n\"world\"", c = json.array({ 1, 2, 3 }), d = true, e = json.null, f = 3.14 }
    local encoded = json.encode(obj, { sort_keys = true })
    local decoded = json.decode(encoded)
    T.eq(decoded.a, 1)
    T.eq(decoded.b, "hello\n\"world\"")
    T.eq(decoded.c, { 1, 2, 3 })
    T.eq(decoded.d, true)
    T.eq(decoded.e, json.null)
    T.eq(decoded.f, 3.14)
    T.eq(json.encode(json.array({})), "[]")
end)

S.test("json_errors", function()
    T.raises(function() json.decode("{invalid") end)
    T.raises(function() json.decode('{"a":1,"a":2}', { strict_keys = true }) end)
end)

S.test("posix_fs_and_atomic_write", function()
    T.with_tempdir(function(dir)
        local sub = posix.join(dir, "a", "b")
        T.ok(posix.makedirs(sub))
        T.ok(posix.is_dir(sub))
        local f = posix.join(sub, "hello.txt")
        T.ok(posix.atomic_write(f, "world\n", tonumber("640", 8)))
        T.ok(posix.is_file(f))
        T.eq(posix.read_file(f), "world\n")
        local st = posix.stat(f)
        T.eq(st.perm, tonumber("640", 8))
        T.eq(posix.dirname(f), sub)
        T.eq(posix.basename(f), "hello.txt")
        T.eq(posix.relpath(f, dir), "a/b/hello.txt")

        local walked = posix.walk_files(dir)
        T.eq(#walked, 1)
        T.eq(walked[1].rel, "a/b/hello.txt")

        local locked = posix.with_flock(posix.join(dir, "test.lock"), function()
            return 42
        end)
        T.eq(locked, 42)
        T.ok(posix.hostname() ~= nil and #posix.hostname() > 0)
    end, "tam-lua-posix")
end)

S.test("posix_stat_matches_stat_c_and_open_flags", function()
    local bit = require("bit")
    T.with_tempdir(function(dir)
        local f = posix.join(dir, "sample.txt")
        T.ok(posix.write_file(f, "hello stat\n"))
        T.ok(posix.chmod(f, tonumber("640", 8)))
        -- As root, own the file as uid 1234 / gid 567 so a wrong struct
        -- layout cannot hide behind uid == gid == the caller's ids.
        if posix.geteuid() == 0 then
            T.eq(posix.C.chown(f, 1234, 567), 0)
        end
        local r = posix.run({ "stat", "-c", "%s %f %u %g %Y", f })
        T.eq(r.code, 0, "stat -c failed: " .. tostring(r.stderr))
        local size, mode_hex, uid, gid, mtime =
            r.stdout:match("^(%d+) (%x+) (%d+) (%d+) (%d+)")
        T.ok(size ~= nil, "unparseable stat -c output: " .. r.stdout)
        local st = posix.stat(f)
        T.ok(st ~= nil)
        T.eq(st.size, tonumber(size))
        T.eq(st.mode, tonumber(mode_hex, 16))
        T.eq(st.uid, tonumber(uid))
        T.eq(st.gid, tonumber(gid))
        T.eq(st.mtime_sec, tonumber(mtime))
        T.ok(st.is_file)

        local link = posix.join(dir, "link")
        T.ok(posix.symlink("sample.txt", link))
        T.ok(posix.lstat(link).is_link)
        local fd = posix.C.open(link, bit.bor(posix.O_RDONLY, posix.O_NOFOLLOW))
        T.ok(fd < 0, "O_NOFOLLOW must refuse a symbolic link")

        local dfd = posix.C.open(dir, bit.bor(posix.O_RDONLY, posix.O_DIRECTORY))
        T.ok(dfd >= 0, "O_DIRECTORY must open a folder")
        posix.C.close(dfd)
        local ffd = posix.C.open(f, bit.bor(posix.O_RDONLY, posix.O_DIRECTORY))
        T.ok(ffd < 0, "O_DIRECTORY must refuse a file")
    end, "tam-lua-posix-stat")
end)

S.test("proc_run_pool", function()
    local specs, got = {}, {}
    for i = 1, 12 do specs[i] = { argv = { "/bin/sh", "-c", "echo out-" .. i .. "; echo err >&2; exit " .. i % 3 }, tag = i } end
    specs[13] = { argv = { "sh", "-c", "echo $ONLY" }, env = { PATH = "/nonexistent:/usr/bin:/bin", ONLY = "mine" }, tag = 13 }
    specs[14] = { argv = { "pwd" }, cwd = "/usr", tag = 14 }
    specs[15] = { argv = { "/nonexistent/program" }, tag = 15 }
    T.eq(proc.run_pool(specs, 4, function(spec, res) got[spec.tag] = res end), true)
    for i = 1, 12 do T.eq({ got[i].code, got[i].stdout }, { i % 3, "out-" .. i .. "\nerr\n" }) end
    T.eq({ got[13].code, got[13].stdout }, { 0, "mine\n" })
    T.eq({ got[14].code, got[14].stdout }, { 0, "/usr\n" })
    T.eq({ got[15].code, got[15].stdout }, { 127, "" })
    -- The first error stops new work and is returned.
    local seen = 0
    local ok, err = proc.run_pool(specs, 1, function() seen = seen + 1; return false, "stop" end)
    T.eq({ ok, err, seen }, { false, "stop", 1 })
end)

S.test("proc_run_shlex_and_pty", function()
    local r = proc.run({ "/bin/echo", "hello" }, { capture = true })
    T.eq(r.code, 0)
    T.eq(r.stdout, "hello\n")

    local r2 = proc.run({ "/bin/cat" }, { capture = true, stdin = "abc123" })
    T.eq(r2.code, 0)
    T.eq(r2.stdout, "abc123")

    local r3 = posix.run({ "/bin/echo", "compat" })
    T.eq(r3.code, 0)
    T.eq(r3.stdout, "compat\n")

    T.eq(proc.shell_quote("a b'c"), "'a b'\\''c'")
    T.eq(proc.shlex_split("rm -rf '/tmp/a b' \"c\\$d\" e\\ f"), { "rm", "-rf", "/tmp/a b", "c$d", "e f" })
    local bad, err = proc.shlex_split("unterminated 'quote")
    T.eq(bad, nil)
    T.contains(err, "unterminated")

    local pty = proc.pty_spawn({ "/bin/sh", "-c", "printf 'hi-pty\\n'" })
    local out = pty:read_available(2.0, 0.05)
    local rc = pty:close(1.0)
    T.eq(rc, 0)
    T.contains(out, "hi-pty")
end)

S.test("cli_parse", function()
    local parsed = cli.parse({ "-v", "--root=/tmp", "--tag", "a", "--tag", "b", "--", "-pos" }, {
        flags = { verbose = true },
        options = { root = true },
        multi = { tag = true },
        shorts = { v = "verbose" },
    })
    T.eq(parsed.verbose, true)
    T.eq(parsed.root, "/tmp")
    T.eq(parsed.tag, { "a", "b" })
    T.eq(parsed.positional, { "-pos" })
    T.raises(function() cli.parse({ "--unknown" }, {}) end)
end)

S.test("sha256_known_vectors", function()
    T.eq(sha256.hex(""), "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855")
    T.eq(sha256.hex("abc"), "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad")
    T.eq(sha256.hex("abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq"),
        "248d6a61d20638b8e5c026930c3e6039a33ce45964ff2167f6ecedd419db06c1")
    T.with_tempdir(function(dir)
        local p = posix.join(dir, "f")
        posix.write_file(p, "abc")
        T.eq(sha256.file(p), "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad")
    end, "tam-lua-sha")
end)

S.test("write_file reports a full device", function()
    -- A short write sits in the stdio buffer and only fails at close.
    for _, size in ipairs({ 10, 1000000 }) do
        local ok, err = posix.write_file("/dev/full", ("x"):rep(size))
        T.eq(ok, false)
        T.eq(type(err), "string")
    end
end)

S.test("toml_decode", function()
    local doc = toml.decode([[
title = "Tamlinux"
[section]
count = 42
enabled = true
tags = ["a", "b"]
]])
    T.eq(doc.title, "Tamlinux")
    T.eq(doc.section.count, 42)
    T.eq(doc.section.enabled, true)
    T.eq(doc.section.tags, { "a", "b" })
end)

S.test("re_pcre2", function()
    local m = re.search([[\b(\w+)=(\d+)\b]], "foo=123 bar=456")
    T.ok(m ~= nil)
    T.eq(m:group(1), "foo")
    T.eq(m:group(2), "123")
    T.eq(re.sub([[\d+]], "X", "a1b22c"), "aXbXc")
end)

return S
