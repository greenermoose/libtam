-- tam/proc.lua: Subprocess execution, parallel worker pool, PTY driver,
-- and POSIX shell quoting/tokenization.
local ffi = require("ffi")
local bit = require("bit")
local posix = require("tam.posix")
local C = posix.C

local M = {}

ffi.cdef[=[
int posix_spawn(int *pid, const char *path, const void *actions, const void *attr,
                char *const argv[], char *const envp[]);
int posix_spawn_file_actions_init(void *actions);
int posix_spawn_file_actions_adddup2(void *actions, int fd, int target);
int posix_spawn_file_actions_destroy(void *actions);
]=]

local function make_c_strarray(list)
    local n = #list
    local arr = ffi.new("char*[?]", n + 1)
    local keep = {}
    for i = 1, n do
        local s = tostring(list[i])
        local buf = ffi.new("char[?]", #s + 1)
        ffi.copy(buf, s)
        keep[i] = buf
        arr[i - 1] = buf
    end
    arr[n] = nil
    return arr, keep
end

local function make_envp(env_tbl)
    local list = {}
    for k, v in pairs(env_tbl) do
        if v ~= nil then
            list[#list + 1] = tostring(k) .. "=" .. tostring(v)
        end
    end
    return make_c_strarray(list)
end

local F_SETFD, FD_CLOEXEC = 2, 1

local function set_nonblock(fd)
    local fl = C.fcntl(fd, posix.F_GETFL, 0)
    if fl >= 0 then
        C.fcntl(fd, posix.F_SETFL, ffi.cast("int", bit.bor(fl, posix.O_NONBLOCK)))
    end
end

local function decode_wait_status(st)
    local sig = bit.band(st, 0x7f)
    if sig == 0 then
        return bit.rshift(bit.band(st, 0xff00), 8)
    end
    return -sig
end

local function exec_child(argv, env, cwd)
    if cwd then
        if C.chdir(cwd) ~= 0 then C._exit(127) end
    end
    local cargv, keep_argv = make_c_strarray(argv)
    if env then
        local cenvp, keep_env = make_envp(env)
        if argv[1]:find("/", 1, true) then
            C.execve(argv[1], cargv, cenvp)
        else
            local path_str = env.PATH or "/usr/bin:/bin"
            for dir in path_str:gmatch("[^:]+") do
                C.execve(dir .. "/" .. argv[1], cargv, cenvp)
            end
        end
        local _ = keep_env
    else
        if argv[1]:find("/", 1, true) then
            C.execv(argv[1], cargv)
        else
            C.execvp(argv[1], cargv)
        end
    end
    local _ = keep_argv
    C._exit(127)
end

M.which = posix.which

function M.shell_quote(s)
    s = tostring(s)
    if s == "" then return "''" end
    if s:match("^[%w_%-%./:@+=,]+$") then return s end
    return "'" .. s:gsub("'", "'\\''") .. "'"
end

-- POSIX shlex-like splitter (handles single/double quotes and backslash escapes).
-- Returns tokens table, or nil + error message on unterminated quote.
function M.shlex_split(s)
    local tokens = {}
    local cur = nil
    local i, n = 1, #s
    local quote = nil -- nil, "'", or '"'
    while i <= n do
        local ch = s:sub(i, i)
        if quote == "'" then
            if ch == "'" then
                quote = nil
            else
                cur = (cur or "") .. ch
            end
            i = i + 1
        elseif quote == '"' then
            if ch == '"' then
                quote = nil
                i = i + 1
            elseif ch == "\\" and i < n then
                local nxt = s:sub(i + 1, i + 1)
                if nxt == '"' or nxt == "\\" or nxt == "$" or nxt == "`" or nxt == "\n" then
                    cur = (cur or "") .. nxt
                    i = i + 2
                else
                    cur = (cur or "") .. ch
                    i = i + 1
                end
            else
                cur = (cur or "") .. ch
                i = i + 1
            end
        else
            if ch == "'" or ch == '"' then
                quote = ch
                if cur == nil then cur = "" end
                i = i + 1
            elseif ch == "\\" then
                if i < n then
                    local nxt = s:sub(i + 1, i + 1)
                    if nxt ~= "\n" then
                        cur = (cur or "") .. nxt
                    end
                    i = i + 2
                else
                    cur = (cur or "") .. ch
                    i = i + 1
                end
            elseif ch:match("%s") then
                if cur ~= nil then
                    tokens[#tokens + 1] = cur
                    cur = nil
                end
                i = i + 1
            else
                cur = (cur or "") .. ch
                i = i + 1
            end
        end
    end
    if quote then
        return nil, "unterminated quote: " .. quote
    end
    if cur ~= nil then
        tokens[#tokens + 1] = cur
    end
    return tokens
end

-- Run a subprocess with optional capture, stream, stdin, env, cwd, timeout.
-- opts: { capture=true/false, stream=true/false, merge_stderr=false, stdin=string,
--         env=table, cwd=string, timeout=sec, check=false, inherit_env=false }
function M.run(argv, opts)
    opts = opts or {}
    local stream = opts.stream or false
    local capture = opts.capture or stream
    local env = opts.env
    if env and opts.inherit_env then
        local merged = posix.environ()
        for k, v in pairs(env) do merged[k] = v end
        env = merged
    end

    local in_pipe, out_pipe, err_pipe
    if opts.stdin ~= nil then
        in_pipe = ffi.new("int[2]")
        assert(C.pipe(in_pipe) == 0, "pipe failed")
    end
    if capture then
        out_pipe = ffi.new("int[2]")
        assert(C.pipe(out_pipe) == 0, "pipe failed")
        if not opts.merge_stderr then
            err_pipe = ffi.new("int[2]")
            assert(C.pipe(err_pipe) == 0, "pipe failed")
        end
    end

    local pid = C.fork()
    if pid < 0 then
        error("fork failed: " .. posix.strerror())
    elseif pid == 0 then
        if in_pipe then
            C.close(in_pipe[1])
            C.dup2(in_pipe[0], 0)
            C.close(in_pipe[0])
        end
        if capture then
            C.close(out_pipe[0])
            C.dup2(out_pipe[1], 1)
            if opts.merge_stderr then
                C.dup2(out_pipe[1], 2)
            else
                C.close(err_pipe[0])
                C.dup2(err_pipe[1], 2)
                C.close(err_pipe[1])
            end
            C.close(out_pipe[1])
        end
        exec_child(argv, env, opts.cwd)
    end

    if in_pipe then C.close(in_pipe[0]); set_nonblock(in_pipe[1]) end
    if out_pipe then C.close(out_pipe[1]); set_nonblock(out_pipe[0]) end
    if err_pipe then C.close(err_pipe[1]); set_nonblock(err_pipe[0]) end

    local stdout_chunks, stderr_chunks = {}, {}
    local stdin_data = opts.stdin
    local stdin_off = 0
    local in_fd = in_pipe and in_pipe[1] or -1
    local out_fd = out_pipe and out_pipe[0] or -1
    local err_fd = err_pipe and err_pipe[0] or -1
    local deadline = opts.timeout and (posix.monotonic() + opts.timeout) or nil
    local timed_out = false
    local buf = ffi.new("char[65536]")

    if capture or stdin_data ~= nil then
        if stdin_data == "" and in_fd >= 0 then
            C.close(in_fd); in_fd = -1
        end
        local pfds = ffi.new("struct pollfd[3]")
        while in_fd >= 0 or out_fd >= 0 or err_fd >= 0 do
            local nfds = 0
            local idx_in, idx_out, idx_err = -1, -1, -1
            if in_fd >= 0 then
                idx_in = nfds
                pfds[nfds].fd = in_fd
                pfds[nfds].events = posix.POLLOUT
                pfds[nfds].revents = 0
                nfds = nfds + 1
            end
            if out_fd >= 0 then
                idx_out = nfds
                pfds[nfds].fd = out_fd
                pfds[nfds].events = posix.POLLIN
                pfds[nfds].revents = 0
                nfds = nfds + 1
            end
            if err_fd >= 0 then
                idx_err = nfds
                pfds[nfds].fd = err_fd
                pfds[nfds].events = posix.POLLIN
                pfds[nfds].revents = 0
                nfds = nfds + 1
            end
            local wait_ms = -1
            if deadline then
                local rem = deadline - posix.monotonic()
                if rem <= 0 then
                    timed_out = true
                    break
                end
                wait_ms = math.max(1, math.floor(rem * 1000))
            end
            local rc = C.poll(pfds, nfds, wait_ms)
            if rc < 0 then
                if ffi.errno() ~= posix.EINTR then break end
            elseif rc == 0 then
                timed_out = true
                break
            else
                if idx_in >= 0 and pfds[idx_in].revents ~= 0 then
                    if bit.band(pfds[idx_in].revents, bit.bor(posix.POLLERR, posix.POLLHUP, posix.POLLNVAL)) ~= 0 then
                        C.close(in_fd); in_fd = -1
                    else
                        local ptr = ffi.cast("const char *", stdin_data) + stdin_off
                        local n = tonumber(C.write(in_fd, ptr, #stdin_data - stdin_off))
                        if n > 0 then
                            stdin_off = stdin_off + n
                            if stdin_off >= #stdin_data then
                                C.close(in_fd); in_fd = -1
                            end
                        elseif n < 0 and ffi.errno() ~= posix.EAGAIN and ffi.errno() ~= posix.EINTR then
                            C.close(in_fd); in_fd = -1
                        end
                    end
                end
                if idx_out >= 0 and pfds[idx_out].revents ~= 0 then
                    local n = tonumber(C.read(out_fd, buf, 65536))
                    if n > 0 then
                        local chunk = ffi.string(buf, n)
                        stdout_chunks[#stdout_chunks + 1] = chunk
                        if stream then
                            io.stdout:write(chunk)
                            io.stdout:flush()
                        end
                    elseif n == 0 or (n < 0 and ffi.errno() ~= posix.EAGAIN and ffi.errno() ~= posix.EINTR) then
                        C.close(out_fd); out_fd = -1
                    end
                end
                if idx_err >= 0 and pfds[idx_err].revents ~= 0 then
                    local n = tonumber(C.read(err_fd, buf, 65536))
                    if n > 0 then
                        local chunk = ffi.string(buf, n)
                        stderr_chunks[#stderr_chunks + 1] = chunk
                        if stream then
                            io.stderr:write(chunk)
                            io.stderr:flush()
                        end
                    elseif n == 0 or (n < 0 and ffi.errno() ~= posix.EAGAIN and ffi.errno() ~= posix.EINTR) then
                        C.close(err_fd); err_fd = -1
                    end
                end
            end
        end
        if in_fd >= 0 then C.close(in_fd) end
        if out_fd >= 0 then C.close(out_fd) end
        if err_fd >= 0 then C.close(err_fd) end
    end

    local status = ffi.new("int[1]")
    if timed_out then
        C.kill(pid, posix.SIGKILL)
        C.waitpid(pid, status, 0)
        return {
            code = -9,
            stdout = table.concat(stdout_chunks),
            stderr = table.concat(stderr_chunks),
            timed_out = true,
        }
    end

    if deadline and not capture and stdin_data == nil then
        while true do
            local r = C.waitpid(pid, status, posix.WNOHANG)
            if r == pid then break end
            if posix.monotonic() >= deadline then
                C.kill(pid, posix.SIGKILL)
                C.waitpid(pid, status, 0)
                return { code = -9, stdout = "", stderr = "", timed_out = true }
            end
            posix.sleep(0.01)
        end
    else
        while C.waitpid(pid, status, 0) < 0 and ffi.errno() == posix.EINTR do end
    end

    local code = decode_wait_status(status[0])
    local res = {
        code = code,
        stdout = table.concat(stdout_chunks),
        stderr = table.concat(stderr_chunks),
        timed_out = false,
    }
    if opts.check and code ~= 0 then
        error(string.format("command failed (exit %d): %s\n%s",
            code, table.concat(argv, " "), res.stderr))
    end
    return res
end

-- Start argv with its output on fd and return the pid, or nil when nothing
-- could be started. Unlike fork, posix_spawn does not copy the page tables of
-- this process, which costs milliseconds each time once Lua holds much data.
local function spawn_child(argv, env, fd)
    env = env or posix.environ()
    local cargv, keep_argv = make_c_strarray(argv)
    local cenvp, keep_env = make_envp(env)
    local actions = ffi.new("uint64_t[64]") -- posix_spawn_file_actions_t is smaller
    assert(C.posix_spawn_file_actions_init(actions) == 0, "posix_spawn setup failed")
    assert(C.posix_spawn_file_actions_adddup2(actions, fd, 1) == 0
        and C.posix_spawn_file_actions_adddup2(actions, fd, 2) == 0, "posix_spawn setup failed")
    local pid, started = ffi.new("int[1]"), false
    if argv[1]:find("/", 1, true) then
        started = C.posix_spawn(pid, argv[1], actions, nil, cargv, cenvp) == 0
    else
        for dir in (env.PATH or "/usr/bin:/bin"):gmatch("[^:]+") do
            started = C.posix_spawn(pid, dir .. "/" .. argv[1], actions, nil, cargv, cenvp) == 0
            if started then break end
        end
    end
    C.posix_spawn_file_actions_destroy(actions)
    local _ = keep_argv, keep_env
    return started and pid[0] or nil
end

-- Parallel batch execution of subprocesses using posix_spawn + poll.
function M.run_pool(specs, max_workers, callback)
    max_workers = math.max(1, max_workers or posix.cpu_count())
    local total = #specs
    local next_idx = 1
    local active = {}
    local buf = ffi.new("char[65536]")
    local first_err = nil

    local function spawn_one(spec)
        local p = ffi.new("int[2]")
        assert(C.pipe(p) == 0, "pipe failed")
        local pid
        if spec.cwd then
            pid = C.fork()
            if pid < 0 then error("fork failed") end
            if pid == 0 then
                C.close(p[0])
                C.dup2(p[1], 1)
                C.dup2(p[1], 2)
                C.close(p[1])
                exec_child(spec.argv, spec.env, spec.cwd)
            end
        else
            -- No other child may hold this pipe open.
            C.fcntl(p[0], F_SETFD, ffi.cast("int", FD_CLOEXEC))
            C.fcntl(p[1], F_SETFD, ffi.cast("int", FD_CLOEXEC))
            pid = spawn_child(spec.argv, spec.env, p[1])
        end
        C.close(p[1])
        set_nonblock(p[0])
        active[#active + 1] = { pid = pid, fd = p[0], chunks = {}, spec = spec }
    end

    while (next_idx <= total and not first_err) or #active > 0 do
        while not first_err and next_idx <= total and #active < max_workers do
            spawn_one(specs[next_idx])
            next_idx = next_idx + 1
        end
        if #active == 0 then break end
        local pfds = ffi.new("struct pollfd[?]", #active)
        for i = 1, #active do
            pfds[i - 1].fd = active[i].fd
            pfds[i - 1].events = posix.POLLIN
            pfds[i - 1].revents = 0
        end
        local rc = C.poll(pfds, #active, -1)
        if rc > 0 then
            local i = 1
            while i <= #active do
                local job = active[i]
                local rev = pfds[i - 1].revents
                local done = false
                if rev ~= 0 then
                    while true do
                        local n = tonumber(C.read(job.fd, buf, 65536))
                        if n > 0 then
                            job.chunks[#job.chunks + 1] = ffi.string(buf, n)
                        elseif n == 0 then
                            done = true
                            break
                        else
                            local e = ffi.errno()
                            if e == posix.EAGAIN or e == posix.EINTR then break end
                            done = true
                            break
                        end
                    end
                end
                if done then
                    C.close(job.fd)
                    local st = ffi.new("int[1]")
                    while job.pid and C.waitpid(job.pid, st, 0) < 0 and ffi.errno() == posix.EINTR do end
                    local res = {
                        code = job.pid and decode_wait_status(st[0]) or 127,
                        stdout = table.concat(job.chunks),
                    }
                    table.remove(active, i)
                    if not first_err and callback then
                        local ok, err = callback(job.spec, res)
                        if ok == false then first_err = err or "worker failed" end
                    end
                else
                    i = i + 1
                end
            end
        end
    end
    return first_err == nil, first_err
end

-- PTY session controller for interactive terminal tests.
local Pty = {}
Pty.__index = Pty

function M.pty_spawn(argv, opts)
    opts = opts or {}
    local rows = opts.rows or 24
    local cols = opts.cols or 80
    local master = C.posix_openpt(bit.bor(posix.O_RDWR, posix.O_NOCTTY))
    assert(master >= 0, "posix_openpt failed: " .. posix.strerror())
    assert(C.grantpt(master) == 0, "grantpt failed")
    assert(C.unlockpt(master) == 0, "unlockpt failed")
    local slave_name_ptr = C.ptsname(master)
    assert(slave_name_ptr ~= nil, "ptsname failed")
    local slave_name = ffi.string(slave_name_ptr)

    local ws = ffi.new("struct winsize", { rows, cols, 0, 0 })
    C.ioctl(master, posix.TIOCSWINSZ, ws)

    local env = opts.env
    if env and opts.inherit_env then
        local merged = posix.environ()
        for k, v in pairs(env) do merged[k] = v end
        env = merged
    end

    local pid = C.fork()
    if pid < 0 then
        C.close(master)
        error("fork failed: " .. posix.strerror())
    elseif pid == 0 then
        C.close(master)
        C.setsid()
        local slave = C.open(slave_name, posix.O_RDWR)
        if slave < 0 then C._exit(127) end
        C.ioctl(slave, posix.TIOCSCTTY, ffi.cast("int", 0))
        C.ioctl(slave, posix.TIOCSWINSZ, ws)
        C.dup2(slave, 0)
        C.dup2(slave, 1)
        C.dup2(slave, 2)
        if slave > 2 then C.close(slave) end
        exec_child(argv, env, opts.cwd)
    end

    set_nonblock(master)
    return setmetatable({ pid = pid, fd = master, closed = false }, Pty)
end

function Pty:resize(rows, cols)
    local ws = ffi.new("struct winsize", { rows, cols, 0, 0 })
    C.ioctl(self.fd, posix.TIOCSWINSZ, ws)
    C.kill(self.pid, posix.SIGWINCH)
end

function Pty:write(data)
    local ptr = ffi.cast("const char *", data)
    local off, rem = 0, #data
    while rem > 0 do
        local n = tonumber(C.write(self.fd, ptr + off, rem))
        if n > 0 then
            off = off + n
            rem = rem - n
        elseif n < 0 and (ffi.errno() == posix.EAGAIN or ffi.errno() == posix.EINTR) then
            posix.sleep(0.002)
        else
            return false
        end
    end
    return true
end

function Pty:read_available(timeout_sec, idle_sec)
    timeout_sec = timeout_sec or 1.5
    idle_sec = idle_sec or 0.08
    local chunks = {}
    local buf = ffi.new("char[65536]")
    local deadline = posix.monotonic() + timeout_sec
    local pfd = ffi.new("struct pollfd[1]")
    pfd[0].fd = self.fd
    pfd[0].events = posix.POLLIN
    local got_any = false
    while true do
        local now = posix.monotonic()
        if now >= deadline then break end
        local wait_s = got_any and math.min(idle_sec, deadline - now) or (deadline - now)
        local rc = C.poll(pfd, 1, math.max(1, math.floor(wait_s * 1000)))
        if rc > 0 then
            local n = tonumber(C.read(self.fd, buf, 65536))
            if n > 0 then
                chunks[#chunks + 1] = ffi.string(buf, n)
                got_any = true
            elseif n == 0 then
                break
            elseif ffi.errno() ~= posix.EAGAIN and ffi.errno() ~= posix.EINTR then
                break
            end
        elseif rc == 0 then
            if got_any then break end
        elseif ffi.errno() ~= posix.EINTR then
            break
        end
    end
    return table.concat(chunks)
end

function Pty:close(wait_sec)
    if self.closed then return self.exit_code or 0 end
    self.closed = true
    local st = ffi.new("int[1]")
    local deadline = posix.monotonic() + (wait_sec or 1.0)
    local reaped = false
    while posix.monotonic() < deadline do
        local r = C.waitpid(self.pid, st, posix.WNOHANG)
        if r == self.pid then reaped = true; break end
        posix.sleep(0.01)
    end
    if not reaped then
        C.kill(self.pid, posix.SIGTERM)
        posix.sleep(0.05)
        if C.waitpid(self.pid, st, posix.WNOHANG) ~= self.pid then
            C.kill(self.pid, posix.SIGKILL)
            C.waitpid(self.pid, st, 0)
        end
    end
    C.close(self.fd)
    self.exit_code = decode_wait_status(st[0])
    return self.exit_code
end

return M
