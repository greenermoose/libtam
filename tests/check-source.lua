local dir = arg[0]:match("^(.*)/[^/]+$") or "."
package.path = dir .. "/?/init.lua;" .. dir .. "/?.lua;" .. package.path
local T = require("tam_test")
local process = require("tam_test.process")

local function checked(argv)
    local result = process.run(argv)
    T.eq(result.code, 0, result.stdout .. result.stderr)
    return result.stdout
end

local mode = table.remove(arg, 1)
local S = T.suite(mode)
if mode == "man" then
    local version = assert(table.remove(arg, 1))
    local groff = process.run({ "sh", "-c", "command -v groff" }).code == 0
    T.ok(#arg > 0, "no man/man3 pages")
    S.test("include/tam.h version", function()
        T.contains(process.read("include/tam.h"), "TAM_VERSION_STRING \"" .. version .. "\"")
        -- The Makefile compiles only these again for a new version.
        local users = checked({ "find", "src", "tests", "-name", "*.[ch]", "-exec",
            "grep", "-l", "TAM_VERSION_", "{}", "+" })
        local names = {}
        for name in users:gmatch("[^\n]+") do names[#names + 1] = name end
        table.sort(names)
        T.eq(table.concat(names, " "), "src/tam_version.c tests/test_tam.c")
    end)
    for _, page in ipairs(arg) do
        S.test(page, function()
            local stamp = '.TH ' .. ".*" .. ' 3 "libtam ' .. version:gsub("%p", "%%%0") .. '"'
            T.match(process.read(page):match("^[^\n]*"), "^" .. stamp)
            if groff then
                local result = process.run({ "groff", "-man", "-Tascii", "-ww", "-z", page })
                T.eq(result.code, 0, result.stderr)
                T.eq(result.stdout .. result.stderr, "")
            end
        end)
    end
    if not groff then print("man pages: groff not found; checking version stamps") end
elseif mode == "deps" then
    for _, path in ipairs(arg) do
        S.test(path, function()
            for lib in checked({ "readelf", "-d", path }):gmatch("%(NEEDED%)[^\n]-%[([^%]]+)%]") do
                T.ok(lib == "libc.so" or lib:match("^libc%.so%.%d+$") or lib:match("^libc%.musl%-[^.]+%.so%.%d+$")
                    or lib:match("^ld%-linux") or lib:match("^ld%-musl%-")
                    or lib:match("^libasan%.so%.%d+$") or lib:match("^libubsan%.so%.%d+$")
                    or lib:match("^libgcc_s%.so%.%d+$"), path .. " needs " .. lib)
            end
        end)
    end
elseif mode == "headers" then
    local compiler = {}
    for token in (os.getenv("CC") or "cc"):gmatch("%S+") do compiler[#compiler + 1] = token end
    local function start(source, standard, feature)
        local argv = {}
        for _, token in ipairs(compiler) do argv[#argv + 1] = token end
        for _, token in ipairs({ standard, feature, "-Wall", "-Wextra", "-Wpedantic", "-Werror", "-Iinclude" }) do
            if token ~= "" then argv[#argv + 1] = token end
        end
        for _, token in ipairs(arg) do argv[#argv + 1] = token end
        for _, token in ipairs({ "-fsyntax-only", "-x", "c", "-" }) do argv[#argv + 1] = token end
        return process.spawn(argv, { stdin = source })
    end
    local function compile(...)
        local handle = start(...)
        handle:wait(process.now() + 30)
        return handle:finish()
    end
    local files = checked({ "find", "include", "-maxdepth", "1", "-name", "*.h", "-print" })
    local headers = {}
    for name in files:gmatch("include/([^\n]+)") do headers[#headers + 1] = name end
    table.sort(headers)
    local only = arg[1] and arg[1]:match("^c(%d+)$")
    if only then table.remove(arg, 1) end
    for _, std in ipairs(only and { only } or { "17", "23" }) do
        local strict, gnu = "-std=c" .. std, "-std=gnu" .. std
        for _, name in ipairs(headers) do
            S.test(name .. " C" .. std, function()
                local source = "#include <" .. name .. ">\n"
                local started = {}
                for _, flags in ipairs({ { strict, "-D_POSIX_C_SOURCE=200809L" }, { strict, "-D_GNU_SOURCE" },
                        { gnu, "" }, { strict, "" } }) do
                    if name ~= "tam_tty.h" or flags[1] ~= strict or flags[2] ~= "" then
                        started[#started + 1] = { flags = flags, handle = start(source, flags[1], flags[2]) }
                    end
                end
                local deadline = process.now() + 30
                for _, job in ipairs(started) do
                    job.handle:wait(deadline)
                    job.result = job.handle:finish()
                end
                for _, job in ipairs(started) do
                    T.eq(job.result.code, 0, table.concat(job.flags, " ") .. "\n" .. job.result.stderr)
                end
            end)
        end
        S.test("negative checks C" .. std, function()
            T.contains(compile("#include <tam_tty.h>\n", strict, "").stderr, "needs POSIX.1-2008")
            local wrong = compile("#include <tam_chk.h>\nsize_t f(int *p) { return TAM_ARRAY_LEN(p); }\n", strict, "")
            T.ok(wrong.code ~= 0, "TAM_ARRAY_LEN accepted a pointer")
        end)
    end
else
    error("usage: check-source.lua man|headers|deps ...")
end
local ok = S.run({ quiet = true })
if ok then print(mode .. " checks passed") end
os.exit(ok and 0 or 1)
