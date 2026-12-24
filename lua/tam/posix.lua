-- tam/posix.lua: FFI bindings to Linux POSIX APIs for tam-moon (needs ffi, bit).
-- Unified foundation module for Tamlinux Lua tools and scripts.
-- Zero external LuaRocks dependencies.

local ffi = require("ffi")
local bit = require("bit")

ffi.cdef[[
typedef long time_t;
typedef long suseconds_t;
typedef long ssize_t;
typedef unsigned int mode_t;
typedef int pid_t;
typedef unsigned int uid_t;
typedef unsigned int gid_t;
typedef unsigned long dev_t;
typedef unsigned long ino_t;
typedef long off_t;
typedef long blkcnt_t;

struct timespec {
    time_t tv_sec;
    long tv_nsec;
};

struct dirent {
    ino_t d_ino;
    off_t d_off;
    unsigned short d_reclen;
    unsigned char d_type;
    char d_name[256];
};

struct pollfd {
    int fd;
    short events;
    short revents;
};

struct winsize {
    unsigned short ws_row;
    unsigned short ws_col;
    unsigned short ws_xpixel;
    unsigned short ws_ypixel;
};

struct sockaddr_in {
    unsigned short sin_family;
    unsigned short sin_port;
    unsigned int sin_addr;
    unsigned char sin_zero[8];
};

typedef void DIR;

int stat(const char *path, struct stat *buf);
int lstat(const char *path, struct stat *buf);
int fstat(int fd, struct stat *buf);
int open(const char *path, int flags, ...);
int close(int fd);
ssize_t read(int fd, void *buf, size_t count);
ssize_t write(int fd, const void *buf, size_t count);
int fsync(int fd);
off_t lseek(int fd, off_t offset, int whence);
int mkdir(const char *path, mode_t mode);
int rmdir(const char *path);
int unlink(const char *path);
int rename(const char *oldpath, const char *newpath);
int chmod(const char *path, mode_t mode);
int fchmod(int fd, mode_t mode);
int chown(const char *path, uid_t owner, gid_t group);
int lchown(const char *path, uid_t owner, gid_t group);
int symlink(const char *target, const char *linkpath);
ssize_t readlink(const char *path, char *buf, size_t bufsiz);
char *realpath(const char *path, char *resolved_path);
char *getcwd(char *buf, size_t size);
int chdir(const char *path);
int access(const char *path, int mode);
mode_t umask(mode_t mask);
int utimensat(int dirfd, const char *pathname, const struct timespec times[2], int flags);
int isatty(int fd);
int gethostname(char *name, size_t len);

DIR *opendir(const char *name);
struct dirent *readdir(DIR *dirp);
int closedir(DIR *dirp);

char *mkdtemp(char *template);
int mkstemp(char *template);

int flock(int fd, int operation);
int fcntl(int fd, int cmd, ...);
int ioctl(int fd, unsigned long request, ...);
int poll(struct pollfd *fds, unsigned long nfds, int timeout);

int pipe(int pipefd[2]);
int dup(int oldfd);
int dup2(int oldfd, int newfd);
pid_t fork(void);
pid_t setsid(void);
int setpgid(pid_t pid, pid_t pgid);
void _exit(int status);
int execv(const char *path, char *const argv[]);
int execvp(const char *file, char *const argv[]);
int execve(const char *path, char *const argv[], char *const envp[]);
pid_t waitpid(pid_t pid, int *status, int options);
int kill(pid_t pid, int sig);
pid_t getpid(void);
uid_t getuid(void);
uid_t geteuid(void);
gid_t getgid(void);
gid_t getegid(void);

int posix_openpt(int flags);
int grantpt(int fd);
int unlockpt(int fd);
char *ptsname(int fd);

int clock_gettime(int clk_id, struct timespec *tp);
int nanosleep(const struct timespec *req, struct timespec *rem);
long sysconf(int name);
int setenv(const char *name, const char *value, int overwrite);
int unsetenv(const char *name);
char *getenv(const char *name);
extern char **environ;

int wcwidth(int ucs);
char *setlocale(int category, const char *locale);

int socket(int domain, int type, int protocol);
int connect(int sockfd, const void *addr, unsigned int addrlen);
unsigned short htons(unsigned short hostshort);
int inet_pton(int af, const char *src, void *dst);

char *strerror(int errnum);
void free(void *ptr);
]]

-- struct stat differs by architecture (musl and glibc agree on both):
-- x86-64 is 144 bytes, ARM64 is 128, and nlink_t/blksize_t are 4 bytes
-- on ARM64 where they are 8 on x86-64. Keep the x86-64 declarations
-- exactly as they were before ARM64 support.
if ffi.arch == "x64" then
    ffi.cdef[[
typedef unsigned long nlink_t;
typedef long blksize_t;

struct stat {
    dev_t st_dev;
    ino_t st_ino;
    nlink_t st_nlink;
    mode_t st_mode;
    uid_t st_uid;
    gid_t st_gid;
    int __pad0;
    dev_t st_rdev;
    off_t st_size;
    blksize_t st_blksize;
    blkcnt_t st_blocks;
    struct timespec st_atim;
    struct timespec st_mtim;
    struct timespec st_ctim;
    long __glibc_reserved[3];
};
]]
elseif ffi.arch == "arm64" then
    ffi.cdef[[
typedef unsigned int nlink_t;
typedef int blksize_t;

struct stat {
    dev_t st_dev;
    ino_t st_ino;
    mode_t st_mode;
    nlink_t st_nlink;
    uid_t st_uid;
    gid_t st_gid;
    dev_t st_rdev;
    unsigned long long __pad;
    off_t st_size;
    blksize_t st_blksize;
    int __pad2;
    blkcnt_t st_blocks;
    struct timespec st_atim;
    struct timespec st_mtim;
    struct timespec st_ctim;
    unsigned int __unused[2];
};
]]
else
    error("tam.posix: unsupported architecture '" .. tostring(ffi.arch) ..
        "': need x64 or arm64")
end

local C = ffi.C
local M = { C = C }

-- Constants (verified on x86_64 Linux; O_DIRECTORY and O_NOFOLLOW
-- differ on ARM64, where the x86-64 values mean O_DIRECT and a no-op)
M.O_RDONLY    = 0
M.O_WRONLY    = 1
M.O_RDWR      = 2
M.O_CREAT     = 64
M.O_EXCL      = 128
M.O_NOCTTY    = 256
M.O_TRUNC     = 512
M.O_APPEND    = 1024
M.O_NONBLOCK  = 2048
if ffi.arch == "arm64" then
    M.O_DIRECTORY = 0x4000
    M.O_NOFOLLOW  = 0x8000
else
    M.O_DIRECTORY = 65536
    M.O_NOFOLLOW  = 131072
end
M.O_CLOEXEC   = 524288

M.F_GETFL = 3
M.F_SETFL = 4
M.LOCK_SH = 1
M.LOCK_EX = 2
M.LOCK_NB = 4
M.LOCK_UN = 8

M.POLLIN   = 0x0001
M.POLLOUT  = 0x0004
M.POLLERR  = 0x0008
M.POLLHUP  = 0x0010
M.POLLNVAL = 0x0020

M.TIOCSWINSZ = 0x5414
M.TIOCSCTTY  = 0x540e

M.CLOCK_REALTIME  = 0
M.CLOCK_MONOTONIC = 1
M._SC_CLK_TCK          = 2
M._SC_NPROCESSORS_ONLN = 84

M.AF_INET     = 2
M.SOCK_STREAM = 1

M.SIGHUP   = 1
M.SIGINT   = 2
M.SIGKILL  = 9
M.SIGTERM  = 15
M.SIGWINCH = 28
M.WNOHANG  = 1

M.S_IFMT  = 0xf000
M.S_IFDIR = 0x4000
M.S_IFREG = 0x8000
M.S_IFLNK = 0xa000

M.AT_FDCWD            = -100
M.AT_SYMLINK_NOFOLLOW = 0x100
M.ENOENT              = 2
M.EINTR               = 4
M.EAGAIN              = 11
M.EEXIST              = 17

function M.strerror(err)
    return ffi.string(C.strerror(err or ffi.errno()))
end

function M.monotonic()
    local ts = ffi.new("struct timespec")
    C.clock_gettime(M.CLOCK_MONOTONIC, ts)
    return tonumber(ts.tv_sec) + tonumber(ts.tv_nsec) * 1e-9
end

function M.sleep(sec)
    if sec <= 0 then return end
    local s = math.floor(sec)
    local ns = math.floor((sec - s) * 1e9)
    local req = ffi.new("struct timespec", { s, ns })
    C.nanosleep(req, nil)
end

function M.cpu_count()
    local n = tonumber(C.sysconf(M._SC_NPROCESSORS_ONLN))
    return (n and n > 0) and n or 2
end

function M.getpid() return tonumber(C.getpid()) end
function M.getuid() return tonumber(C.getuid()) end
function M.geteuid() return tonumber(C.geteuid()) end
function M.getgid() return tonumber(C.getgid()) end
function M.getegid() return tonumber(C.getegid()) end

function M.hostname()
    local buf = ffi.new("char[256]")
    if C.gethostname(buf, 255) ~= 0 then
        return nil, M.strerror()
    end
    buf[255] = 0
    return ffi.string(buf)
end

function M.getcwd()
    local buf = ffi.new("char[4096]")
    if C.getcwd(buf, 4096) == nil then
        return nil, M.strerror()
    end
    return ffi.string(buf)
end

function M.chdir(p)
    if C.chdir(p) ~= 0 then return false, M.strerror() end
    return true
end

function M.isatty(fd)
    return C.isatty(fd or 0) == 1
end

function M.realpath(p)
    local r = C.realpath(p, nil)
    if r == nil then return nil, M.strerror() end
    local s = ffi.string(r)
    C.free(r)
    return s
end

local function stat_impl(fn, p)
    local st = ffi.new("struct stat")
    if fn(p, st) ~= 0 then return nil, ffi.errno() end
    local m = tonumber(st.st_mode)
    local fmt = bit.band(m, M.S_IFMT)
    return {
        mode = m,
        perm = bit.band(m, 0xfff),
        uid = tonumber(st.st_uid),
        gid = tonumber(st.st_gid),
        dev = tonumber(st.st_dev),
        ino = tonumber(st.st_ino),
        size = tonumber(st.st_size),
        mtime = tonumber(st.st_mtim.tv_sec) + tonumber(st.st_mtim.tv_nsec) * 1e-9,
        mtime_sec = tonumber(st.st_mtim.tv_sec),
        mtime_nsec = tonumber(st.st_mtim.tv_nsec),
        atime_sec = tonumber(st.st_atim.tv_sec),
        atime_nsec = tonumber(st.st_atim.tv_nsec),
        is_file = fmt == M.S_IFREG,
        is_dir = fmt == M.S_IFDIR,
        is_link = fmt == M.S_IFLNK,
    }
end

function M.stat(p) return stat_impl(C.stat, p) end
function M.lstat(p) return stat_impl(C.lstat, p) end

function M.exists(p) return M.stat(p) ~= nil end
function M.lexists(p) return M.lstat(p) ~= nil end
function M.is_file(p) local s = M.stat(p); return s ~= nil and s.is_file end
function M.is_dir(p) local s = M.stat(p); return s ~= nil and s.is_dir end
function M.is_link(p) local s = M.lstat(p); return s ~= nil and s.is_link end

function M.dirname(p)
    p = p:gsub("/+$", "")
    if p == "" then return "/" end
    local d = p:match("^(.*)/[^/]+$")
    if not d then return "." end
    return d == "" and "/" or d
end

function M.basename(p)
    p = p:gsub("/+$", "")
    if p == "" then return "/" end
    return p:match("([^/]+)$") or p
end

function M.join(...)
    local parts = { ... }
    local out = nil
    for i = 1, #parts do
        local s = parts[i]
        if s and s ~= "" then
            if s:sub(1, 1) == "/" then
                out = s
            elseif not out or out == "" then
                out = s
            elseif out:sub(-1) == "/" then
                out = out .. s
            else
                out = out .. "/" .. s
            end
        end
    end
    return out or ""
end

function M.normpath(p)
    if p == "" then return "." end
    local abs = p:sub(1, 1) == "/"
    local stack = {}
    for seg in p:gmatch("[^/]+") do
        if seg == "." then
            -- skip
        elseif seg == ".." then
            if #stack > 0 and stack[#stack] ~= ".." then
                stack[#stack] = nil
            elseif not abs then
                stack[#stack + 1] = ".."
            end
        else
            stack[#stack + 1] = seg
        end
    end
    local res = table.concat(stack, "/")
    if abs then return "/" .. res end
    return res == "" and "." or res
end

function M.abspath(p)
    if p:sub(1, 1) == "/" then return M.normpath(p) end
    return M.normpath(M.join(M.getcwd(), p))
end

function M.relpath(path, start)
    local a = M.abspath(path)
    local b = M.abspath(start or ".")
    local ap, bp = {}, {}
    for s in a:gmatch("[^/]+") do ap[#ap + 1] = s end
    for s in b:gmatch("[^/]+") do bp[#bp + 1] = s end
    local i = 1
    while i <= #ap and i <= #bp and ap[i] == bp[i] do i = i + 1 end
    local res = {}
    for _ = i, #bp do res[#res + 1] = ".." end
    for j = i, #ap do res[#res + 1] = ap[j] end
    return #res == 0 and "." or table.concat(res, "/")
end

function M.mkdir(p, mode)
    if C.mkdir(p, mode or tonumber("755", 8)) == 0 then return true end
    return false, ffi.errno()
end

function M.makedirs(p, mode)
    mode = mode or tonumber("755", 8)
    if M.is_dir(p) then return true end
    local parent = M.dirname(p)
    if parent ~= p and parent ~= "." and parent ~= "/" and not M.is_dir(parent) then
        local ok, err = M.makedirs(parent, mode)
        if not ok then return false, err end
    end
    local ok, err = M.mkdir(p, mode)
    if not ok and err ~= M.EEXIST then
        return false, M.strerror(err)
    end
    return true
end

function M.listdir(p)
    local dir = C.opendir(p)
    if dir == nil then return nil, M.strerror() end
    local out = {}
    while true do
        local ent = C.readdir(dir)
        if ent == nil then break end
        local name = ffi.string(ent.d_name)
        if name ~= "." and name ~= ".." then
            out[#out + 1] = name
        end
    end
    C.closedir(dir)
    table.sort(out)
    return out
end

function M.walk_files(root, opts)
    opts = opts or {}
    local files = {}
    local function rec(dir, rel)
        local entries = M.listdir(dir)
        if not entries then return end
        for i = 1, #entries do
            local name = entries[i]
            local full = dir .. "/" .. name
            local r = rel == "" and name or (rel .. "/" .. name)
            local st = opts.follow_symlinks and M.stat(full) or M.lstat(full)
            if st then
                if st.is_dir then
                    if not (opts.skip_dir and opts.skip_dir(name, full, r)) then
                        rec(full, r)
                    end
                elseif st.is_file or (opts.include_links and st.is_link) then
                    files[#files + 1] = { path = full, rel = r, stat = st }
                end
            end
        end
    end
    rec(root, "")
    return files
end

function M.rmtree(p)
    local st = M.lstat(p)
    if not st then return true end
    if st.is_dir and not st.is_link then
        local entries = M.listdir(p)
        if entries then
            for i = 1, #entries do
                M.rmtree(p .. "/" .. entries[i])
            end
        end
        if C.rmdir(p) ~= 0 then return false, M.strerror() end
    else
        if C.unlink(p) ~= 0 then return false, M.strerror() end
    end
    return true
end

function M.read_file(p)
    local f, err = io.open(p, "rb")
    if not f then return nil, err end
    local data = f:read("*a")
    f:close()
    return data
end

function M.write_file(p, data)
    local f, err = io.open(p, "wb")
    if not f then return false, err end
    local ok, werr = f:write(data)
    local closed, cerr = f:close()
    if not ok then return false, werr end
    if not closed then return false, cerr end
    return true
end

function M.copy_file(src, dst, preserve_stat)
    local data, err = M.read_file(src)
    if not data then return false, err end
    local ok, werr = M.write_file(dst, data)
    if not ok then return false, werr end
    if preserve_stat then
        local st = M.stat(src)
        if st then
            C.chmod(dst, st.perm)
            local ts = ffi.new("struct timespec[2]", {
                { st.atime_sec, st.atime_nsec },
                { st.mtime_sec, st.mtime_nsec },
            })
            C.utimensat(M.AT_FDCWD, dst, ts, 0)
        end
    end
    return true
end

function M.copytree(src, dst, ignore_fn)
    M.makedirs(dst)
    local entries, err = M.listdir(src)
    if not entries then return false, err end
    for i = 1, #entries do
        local name = entries[i]
        if not (ignore_fn and ignore_fn(name, src)) then
            local sp = src .. "/" .. name
            local dp = dst .. "/" .. name
            local st = M.lstat(sp)
            if st then
                if st.is_link then
                    local target = M.readlink(sp)
                    if target then C.symlink(target, dp) end
                elseif st.is_dir then
                    local ok, cerr = M.copytree(sp, dp, ignore_fn)
                    if not ok then return false, cerr end
                else
                    local ok, cerr = M.copy_file(sp, dp, true)
                    if not ok then return false, cerr end
                end
            end
        end
    end
    return true
end

function M.readlink(p)
    local buf = ffi.new("char[4096]")
    local n = tonumber(C.readlink(p, buf, 4095))
    if n < 0 then return nil, M.strerror() end
    return ffi.string(buf, n)
end

function M.symlink(target, linkpath)
    if C.symlink(target, linkpath) ~= 0 then return false, M.strerror() end
    return true
end

function M.chmod(p, mode)
    if C.chmod(p, mode) ~= 0 then return false, M.strerror() end
    return true
end

function M.unlink(p)
    if C.unlink(p) ~= 0 then return false, M.strerror() end
    return true
end

function M.rename(a, b)
    if C.rename(a, b) ~= 0 then return false, M.strerror() end
    return true
end

function M.mkdtemp(prefix, dir)
    dir = dir or os.getenv("TMPDIR") or "/tmp"
    prefix = prefix or "tam-"
    local tmpl = dir .. "/" .. prefix .. "XXXXXX"
    local buf = ffi.new("char[?]", #tmpl + 1)
    ffi.copy(buf, tmpl)
    if C.mkdtemp(buf) == nil then
        return nil, M.strerror()
    end
    return ffi.string(buf)
end

function M.atomic_write(path, data, mode, opts)
    opts = opts or {}
    if opts.skip_identical and M.read_file(path) == data then return true end
    local parent = M.dirname(path)
    local ok_dir, merr = M.makedirs(parent)
    if not ok_dir then return false, merr end
    local tmpl = parent .. "/." .. M.basename(path) .. ".XXXXXX"
    local buf = ffi.new("char[?]", #tmpl + 1)
    ffi.copy(buf, tmpl)
    local fd = C.mkstemp(buf)
    if fd < 0 then return false, M.strerror() end
    local tmp = ffi.string(buf)
    local ptr = ffi.cast("const char *", data)
    local remaining = #data
    local offset = 0
    while remaining > 0 do
        local n = tonumber(C.write(fd, ptr + offset, remaining))
        if n < 0 then
            if ffi.errno() ~= M.EINTR then
                local err = M.strerror()
                C.close(fd)
                C.unlink(tmp)
                return false, err
            end
        else
            offset = offset + n
            remaining = remaining - n
        end
    end
    C.fchmod(fd, mode or tonumber("644", 8))
    if opts.fsync ~= false then C.fsync(fd) end
    C.close(fd)
    if C.rename(tmp, path) ~= 0 then
        local err = M.strerror()
        C.unlink(tmp)
        return false, err
    end
    return true
end

function M.with_flock(lock_path, fn, opts)
    opts = opts or {}
    local ok_dir, merr = M.makedirs(M.dirname(lock_path))
    if not ok_dir then error("cannot create lock dir: " .. tostring(merr)) end
    local fd = C.open(lock_path, bit.bor(M.O_CREAT, M.O_RDWR, M.O_CLOEXEC), ffi.cast("int", tonumber("644", 8)))
    if fd < 0 then error("cannot open lock " .. lock_path .. ": " .. M.strerror()) end
    local op = opts.shared and M.LOCK_SH or M.LOCK_EX
    if opts.nonblock then op = bit.bor(op, M.LOCK_NB) end
    if C.flock(fd, op) ~= 0 then
        local err = M.strerror()
        C.close(fd)
        if opts.nonblock then return false, err end
        error("flock failed on " .. lock_path .. ": " .. err)
    end
    local ok, res = pcall(fn)
    C.flock(fd, M.LOCK_UN)
    C.close(fd)
    if not ok then error(res, 0) end
    return res
end

function M.environ()
    local env = {}
    local p = C.environ
    if p == nil then return env end
    local i = 0
    while p[i] ~= nil do
        local s = ffi.string(p[i])
        local k, v = s:match("^([^=]+)=(.*)$")
        if k then env[k] = v end
        i = i + 1
    end
    return env
end

function M.which(name, path_str)
    if not name or name == "" then return nil end
    if name:find("/", 1, true) then
        if M.is_file(name) and C.access(name, 1) == 0 then return name end
        return nil
    end
    path_str = path_str or os.getenv("PATH") or "/usr/bin:/bin"
    for dir in path_str:gmatch("[^:]+") do
        local cand = dir .. "/" .. name
        if M.is_file(cand) and C.access(cand, 1) == 0 then return cand end
    end
    return nil
end

function M.tcp_probe(host, port, timeout_sec)
    timeout_sec = timeout_sec or 1.0
    local fd = C.socket(M.AF_INET, bit.bor(M.SOCK_STREAM, M.O_NONBLOCK), 0)
    if fd < 0 then return false end
    local addr = ffi.new("struct sockaddr_in")
    addr.sin_family = M.AF_INET
    addr.sin_port = C.htons(port)
    if C.inet_pton(M.AF_INET, host, ffi.cast("char *", addr) + 4) ~= 1 then
        C.close(fd)
        return false
    end
    local rc = C.connect(fd, addr, ffi.sizeof(addr))
    if rc == 0 then
        C.close(fd)
        return true
    end
    local pfd = ffi.new("struct pollfd[1]")
    pfd[0].fd = fd
    pfd[0].events = M.POLLOUT
    local prc = C.poll(pfd, 1, math.floor(timeout_sec * 1000))
    local ok = prc > 0 and bit.band(pfd[0].revents, bit.bor(M.POLLERR, M.POLLHUP, M.POLLNVAL)) == 0
    C.close(fd)
    return ok
end

local locale_initialized = false
function M.wcwidth(cp)
    if not locale_initialized then
        C.setlocale(0, "") -- LC_CTYPE = 0
        locale_initialized = true
    end
    return tonumber(C.wcwidth(cp))
end

local function wait_pid(pid, options)
    local status = ffi.new("int[1]")
    local rc
    repeat rc = C.waitpid(pid, status, options)
    until rc >= 0 or ffi.errno() ~= M.EINTR
    if rc <= 0 then return nil end
    local sig = bit.band(status[0], 127)
    return sig == 0 and bit.rshift(status[0], 8) or -sig
end

-- Safe argument-array subprocess execution with optional stdin, cwd, env, timeout.
-- Never invokes a shell. (Compatible with tam_stem.posix.run.)
function M.run(argv, opts)
    opts = opts or {}
    assert(type(argv) == "table" and #argv > 0, "empty subprocess argv")
    local cmd = {}
    if opts.env then
        cmd[#cmd + 1] = "/usr/bin/env"
        if opts.clear_env then cmd[#cmd + 1] = "-i" end
        cmd[#cmd + 1] = "--"
        for k, v in pairs(opts.env) do
            assert(type(k) == "string" and k ~= "" and not k:find("=", 1, true), "invalid env key")
            cmd[#cmd + 1] = k .. "=" .. tostring(v)
        end
    end
    for i = 1, #argv do cmd[#cmd + 1] = tostring(argv[i]) end
    local cargv = ffi.new("char *[?]", #cmd + 1)
    for i = 1, #cmd do
        local s = cmd[i]
        assert(type(s) == "string" and not s:find("\0", 1, true), "invalid subprocess argument")
        cargv[i - 1] = ffi.cast("char *", s)
    end
    cargv[#cmd] = nil

    local dir, derr = M.mkdtemp("tam-proc-")
    if not dir then error("mkdtemp failed: " .. tostring(derr)) end
    local in_path = dir .. "/stdin"
    local out_path = dir .. "/stdout"
    local err_path = opts.merge_stderr and out_path or (dir .. "/stderr")
    local prep_ok, prep_err = pcall(function()
        if opts.stdin ~= nil then assert(M.write_file(in_path, opts.stdin)) end
        assert(M.write_file(out_path, ""))
        if not opts.merge_stderr then assert(M.write_file(err_path, "")) end
    end)
    if not prep_ok then M.rmtree(dir); error(prep_err, 0) end

    local pid = C.fork()
    if pid == 0 then
        C.setpgid(0, 0)
        local paths = { opts.stdin ~= nil and in_path or "/dev/null", out_path, err_path }
        for i = 1, 3 do
            local flags = i == 1 and M.O_RDONLY or bit.bor(M.O_WRONLY, M.O_APPEND)
            local fd = C.open(paths[i], flags)
            if fd < 0 or C.dup2(fd, i - 1) < 0 then C._exit(127) end
            if fd ~= i - 1 then C.close(fd) end
        end
        if opts.cwd and C.chdir(opts.cwd) ~= 0 then C._exit(127) end
        C.execvp(cmd[1], cargv)
        C._exit(127)
    end
    if pid < 0 then M.rmtree(dir); error("fork failed: " .. M.strerror()) end
    C.setpgid(pid, pid)

    local timeout = opts.timeout or 60
    local deadline = M.monotonic() + timeout
    local code = nil
    local timed_out = false
    while true do
        code = wait_pid(pid, M.WNOHANG)
        if code ~= nil then break end
        if M.monotonic() >= deadline then
            timed_out = true
            C.kill(-pid, M.SIGTERM)
            M.sleep(0.05)
            code = wait_pid(pid, M.WNOHANG)
            if code == nil then
                C.kill(-pid, M.SIGKILL)
                code = wait_pid(pid, 0)
            end
            break
        end
        M.sleep(0.005)
    end
    local stdout = M.read_file(out_path) or ""
    local stderr = opts.merge_stderr and "" or (M.read_file(err_path) or "")
    M.rmtree(dir)
    return { code = code, stdout = stdout, stderr = stderr, timed_out = timed_out }
end

return M
