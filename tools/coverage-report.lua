local here = arg[0]:match("^(.*)/[^/]+$") or "."
package.path = here .. "/../tests/?.lua;" .. here .. "/../tests/?/init.lua;" .. package.path
local P = require("tam_test.process")
local T = require("tam_test")
local out = "build/cov/gcov"
local gcov = os.getenv("GCOV") or "gcov"
local function run(argv, opts)
    local r = P.run(argv, opts)
    T.eq(r.code, 0, r.stderr)
    return r.stdout
end
local function gcov_files(dir)
    return run({ "find", dir, "-maxdepth", "1", "-type", "f", "-name", "*.gcov", "-print0" })
end
run({ "mkdir", "-p", out })
for file in gcov_files(out):gmatch("([^%z]+)%z") do assert(os.remove(file)) end
local rows = {}
local total = { lines = 0, hit = 0, branches = 0, executed = 0, taken = 0 }
for _, src in ipairs(arg) do
    local objdir = src:match("^src/render/") and "build/cov-render" or "build/cov"
    local base = src:match("([^/]+)%.c$")
    if base and P.run({ "test", "-f", objdir .. "/" .. base .. ".gcno" }).code == 0 then
        local reader = run({ gcov, "-b", "-o", objdir, src })
        for file in gcov_files("."):gmatch("([^%z]+)%z") do
            assert(os.rename(file, out .. "/" .. file:match("[^/]+$")))
        end
        local matched, lines, branches, line_pct, br_exec, br_taken = false, 0, 0, nil, 0, 0
        for line in reader:gmatch("[^\n]+") do
            local name = line:match("^File '(.+)'$")
            if name then
                matched = name == src or name:sub(-#src - 1) == "/" .. src
            elseif matched then
                local percent, count = line:match("^Lines executed:([%d.]+)%% of (%d+)$")
                if percent then line_pct, lines = tonumber(percent), tonumber(count) end
                percent, count = line:match("^Branches executed:([%d.]+)%% of (%d+)$")
                if percent then br_exec, branches = tonumber(percent), tonumber(count) end
                percent = line:match("^Taken at least once:([%d.]+)%% of %d+$")
                if percent then br_taken = tonumber(percent) end
            end
        end
        if line_pct then
            total.lines = total.lines + lines
            total.hit = total.hit + math.floor(lines * line_pct / 100 + 0.5)
            total.branches = total.branches + branches
            total.executed = total.executed + math.floor(branches * br_exec / 100 + 0.5)
            total.taken = total.taken + math.floor(branches * br_taken / 100 + 0.5)
            rows[#rows + 1] = { src = src, lines = lines, branches = branches, line_pct = line_pct,
                br_exec = br_exec, br_taken = br_taken }
        end
    end
end
table.sort(rows, function(a, b)
    if a.br_taken ~= b.br_taken then return a.br_taken < b.br_taken end
    if a.line_pct ~= b.line_pct then return a.line_pct < b.line_pct end
    return a.src < b.src
end)
print(("%-30s %8s %6s %8s %8s %6s"):format("Source", "Lines", "(n)", "BrExec", "BrTaken", "(n)"))
local function row(src, line_pct, lines, br_exec, br_taken, branches)
    print(("%-30s %7.1f%% %6d %7.1f%% %7.1f%% %6d"):format(src, line_pct, lines, br_exec, br_taken, branches))
end
print(string.rep("-", 72))
for _, r in ipairs(rows) do row(r.src, r.line_pct, r.lines, r.br_exec, r.br_taken, r.branches) end
print(string.rep("-", 72))
local function percent(hit, count) return count == 0 and 0 or 100 * hit / count end
row("TOTAL", percent(total.hit, total.lines), total.lines, percent(total.executed, total.branches),
    percent(total.taken, total.branches), total.branches)
print("\nDetailed .gcov files written to " .. out .. "/")
