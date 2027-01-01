/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "tam_tty.h"
#include <assert.h>
#include <fcntl.h>
#include <poll.h>
#include <stdlib.h>
#include <sys/ioctl.h>
#include <sys/wait.h>
#include <unistd.h>

int main(void)
{
    pid_t pid = fork();
    assert(pid >= 0);
    if (pid == 0) {
        assert(setsid() >= 0);
        int master = posix_openpt(O_RDWR | O_NOCTTY);
        assert(master >= 0 && !grantpt(master) && !unlockpt(master));
        int slave = open(ptsname(master), O_RDWR);
        assert(slave >= 0 && tcgetpgrp(slave) == getpgrp());
        tam_tty_t tty;
        assert(!tam_tty_open(&tty, slave, slave));
        assert(!tam_tty_raw(&tty, true));
        assert(!tam_tty_guide_request(master));
        assert(tam_tty_guide_watch(&tty) >= 0);
        assert(tam_tty_guide_request(master));
        struct pollfd input = {.fd = slave, .events = POLLIN};
        assert(!poll(&input, 1, 0));
        assert(tam_tty_guide_take(&tty));
        assert(!tam_tty_guide_take(&tty));
        assert(tam_tty_guide_request(master));
        char c;
        assert(tam_tty_read(&tty, &c, 1, 50) == 1 && c == 7);
        tam_tty_close(&tty);
        assert(!tam_tty_guide_request(master));
        assert(!poll(&input, 1, 0));
        _exit(0);
    }
    int status;
    assert(waitpid(pid, &status, 0) == pid);
    assert(WIFEXITED(status) && !WEXITSTATUS(status));
    return 0;
}
