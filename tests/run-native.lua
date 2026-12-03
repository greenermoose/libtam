local dir = arg[0]:match("^(.*)/[^/]+$") or "."
package.path = dir .. "/?/init.lua;" .. dir .. "/?.lua;" .. package.path
local T = require("tam_test")
local process = require("tam_test.process")
local S = T.suite("native")
local function checked(argv, opts)
    local result = process.run(argv, opts)
    io.stdout:write(result.stdout)
    io.stderr:write(result.stderr)
    T.eq(result.code, 0, table.concat(argv, " "))
end

local mode = table.remove(arg, 1)
if mode == "bus" then
    local portal, client = assert(arg[1]), assert(arg[2])
    S.test("portal private session", function()
        if process.run({ "sh", "-c", "command -v dbus-run-session" }).code ~= 0 then
            T.skip("dbus-run-session is unavailable")
        end
        checked({ "dbus-run-session", "--", portal, "--bus" },
            { env = { TAM_PORTAL_TEST_BUS = "private" } })
    end)
    S.test("D-Bus transport loss", function()
        T.with_tempdir(function(scratch)
            local daemon = process.spawn({ "dbus-daemon", "--session", "--nofork",
                "--address=unix:tmpdir=" .. scratch, "--print-address=1" })
            local ok, err = pcall(function()
                local address
                local deadline = process.now() + 1
                repeat
                    address = process.read(daemon.out_path):match("^([^\n]+)\n")
                    if address then break end
                    process.sleep(0.01)
                until daemon:poll() ~= nil or process.now() >= deadline
                checked({ client }, { env = { DBUS_SESSION_BUS_ADDRESS = assert(address, "no private bus address"),
                    TAM_TEST_DBUS_PID = tostring(daemon.pid) } })
            end)
            daemon:finish()
            if not ok then error(err, 0) end
        end)
    end)
elseif mode == "bins" then
    for _, bin in ipairs(arg) do
        S.test(bin, function() checked({ bin }, { timeout = 300 }) end)
    end
else
    error("usage: run-native.lua bins BINARY... | bus PORTAL CLIENT")
end
local ok = S.run()
os.exit(ok and 0 or 1)
