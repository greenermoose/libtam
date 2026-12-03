local T = require("tam_test")
local process = require("tam_test.process")
local suite = T.suite("framework")

suite.test("argv, cwd and binary streams", function()
    T.with_tempdir(function(dir)
        local data = "one\0two\n"
        local result = process.run({ "cat" }, { cwd = dir, stdin = data })
        T.eq(result.stdout, data)
        result = process.run({ "printf", "%s", "a ' b\n" })
        T.eq(result.stdout, "a ' b\n")
        T.eq(result.code, 0)
    end, "tam-test ' fixture")
end)

suite.test("times out and reaps the child", function()
    local result = process.run({ "sleep", "30" }, { timeout = 0.04 })
    T.eq(result.timed_out, true)
    T.eq(result.code, -9)
end)

suite.test("cleanup after an assertion", function()
    local dir
    T.raises(function()
        T.with_tempdir(function(path)
            dir = path
            process.write(path .. "/fixture", "")
            error("expected failure")
        end)
    end, "expected failure")
    T.eq(process.run({ "test", "-e", dir }).code, 1)
end)

suite.test("captures terminal output and status", function()
    local pty = require("tam_test.pty")
    local result = pty.capture({ "sh", "-c", "test -t 1 && printf 'terminal\\n'; exit 3" })
    T.eq(result.code, 3)
    T.eq(result.output, "terminal\r\n")
end)

return suite
