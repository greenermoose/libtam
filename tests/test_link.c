/* Tests for tam_link: messages over a socketpair, and a side that breaks the
 * rules, stops reading or goes away. */
#include "tam.h"

#include <assert.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

struct side {
    tam_link_t *link;
    int messages, ends, error;
    char name[64], text[128];
    long number;
    bool free_on_message, free_on_end;
};

static tam_loop_t *loop;

static void on_msg(tam_link_t *link, const tam_link_msg_t *msg, void *data)
{
    struct side *s = data;
    s->messages++;
    snprintf(s->name, sizeof s->name, "%s", msg->name);
    const char *text = tam_link_get(msg, "text");
    snprintf(s->text, sizeof s->text, "%s", text ? text : "(none)");
    s->number = tam_link_long(msg, "n", -10, 1000, -99);
    if (s->free_on_message) {
        tam_link_free(link);
        s->link = NULL;
    }
}

static void on_end(tam_link_t *link, int error, void *data)
{
    struct side *s = data;
    s->ends++;
    s->error = error;
    if (s->free_on_end) {
        tam_link_free(link);
        s->link = NULL;
    }
}

static void turn(int times)
{
    while (times-- > 0) assert(tam_loop_iterate(loop, 0) == 0);
}

static int open_side(struct side *s)
{
    int sv[2];
    assert(socketpair(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0, sv) == 0);
    *s = (struct side){0};
    s->link = tam_link_new(loop, sv[0], on_msg, on_end, s);
    assert(s->link != NULL);
    return sv[1];
}

static void test_parse(void)
{
    char good[] = "open\toutput=DP-1\tx=a\\\\b\\tc\\nd=e\tempty=";
    tam_link_msg_t m;
    assert(tam_link_parse(good, strlen(good), &m) == 0);
    assert(strcmp(m.name, "open") == 0 && m.count == 3);
    assert(strcmp(tam_link_get(&m, "output"), "DP-1") == 0);
    assert(strcmp(tam_link_get(&m, "x"), "a\\b\tc\nd=e") == 0);
    assert(strcmp(tam_link_get(&m, "empty"), "") == 0);
    assert(tam_link_get(&m, "missing") == NULL);

    static const char *const bad[] = {
        "", "\tx=1", "na=me", "open\t", "open\tx", "open\t=1", "open\tx=\\q",
        "open\tx=\\", "open\tx=\x01", "open\tx=\x7f", "open\tx=\xff", "o\\n",
    };
    for (size_t i = 0; i < TAM_ARRAY_LEN(bad); i++) {
        char line[32];
        snprintf(line, sizeof line, "%s", bad[i]);
        errno = 0;
        assert(tam_link_parse(line, strlen(line), &m) == -1 && errno == EPROTO);
    }
    char zero[] = "open\tx=a\0b";
    assert(tam_link_parse(zero, sizeof zero - 1, &m) == -1);
    char many[256] = "open";
    for (int i = 0; i <= TAM_LINK_FIELDS; i++) strcat(many, "\ta=1");
    assert(tam_link_parse(many, strlen(many), &m) == -1);
}

static void test_talk(void)
{
    struct side a, b = {0};
    int fd = open_side(&a);
    b.link = tam_link_new(loop, fd, on_msg, on_end, &b);
    assert(b.link != NULL);
    assert(tam_link_send(a.link, "open", "text", "a\tb\\c\n\xc3\xa9", "n", "42", NULL) == 0);
    assert(tam_link_send(a.link, "close", (char *)NULL) == 0);
    turn(1);
    assert(b.messages == 2 && strcmp(b.name, "close") == 0);
    assert(tam_link_send(b.link, "item", "text", "x\ty", "n", "5000", NULL) == 0);
    turn(1);
    assert(a.messages == 1 && strcmp(a.text, "x\ty") == 0 && a.number == -99);

    /* What cannot be sent changes nothing. */
    assert(tam_link_send(a.link, "", (char *)NULL) == -1 && errno == EINVAL);
    assert(tam_link_send(a.link, "a", "k=", "v", NULL) == -1 && errno == EINVAL);
    assert(tam_link_send(a.link, "a", "k", "\x02", NULL) == -1 && errno == EINVAL);
    assert(tam_link_send(a.link, "a", "k", "\xff", NULL) == -1 && errno == EINVAL);
    char *big = malloc(TAM_LINK_LINE + 1);
    assert(big != NULL);
    memset(big, 'x', TAM_LINK_LINE);
    big[TAM_LINK_LINE] = '\0';
    assert(tam_link_send(a.link, "a", "k", big, NULL) == -1 && errno == EMSGSIZE);
    /* The longest line does arrive, in pieces. */
    big[TAM_LINK_LINE - 5] = '\0';
    assert(tam_link_send(a.link, "a", "k", big, NULL) == 0);
    free(big);
    turn(40);
    assert(b.messages == 3 && b.ends == 0 && tam_link_waiting(a.link) == 0);

    /* The last message arrives before the end, and the end comes once. */
    assert(tam_link_send(a.link, "bye", (char *)NULL) == 0);
    tam_link_free(a.link);
    turn(3);
    assert(b.messages == 4 && strcmp(b.name, "bye") == 0);
    assert(b.ends == 1 && b.error == 0);
    assert(tam_link_send(b.link, "a", (char *)NULL) == -1 && errno == EPIPE);
    tam_link_free(b.link);
    tam_link_free(NULL);
}

static void test_bad_side(void)
{
    struct side a;
    int fd = open_side(&a);
    assert(write(fd, "ok\nbad line\n\nlater\n", 19) == 19);
    turn(3);
    assert(a.messages == 2 && a.ends == 1 && a.error == EPROTO);
    tam_link_free(a.link);
    close(fd);

    /* A line that never ends stops at the limit. */
    fd = open_side(&a);
    char chunk[4096];
    memset(chunk, 'x', sizeof chunk);
    for (int i = 0; i < 40 && a.ends == 0; i++) {
        (void)send(fd, chunk, sizeof chunk, MSG_DONTWAIT | MSG_NOSIGNAL);
        turn(1);
    }
    assert(a.messages == 0 && a.ends == 1 && a.error == EPROTO);
    tam_link_free(a.link);
    close(fd);

    /* A side that does not read: the end is reported from the loop. */
    fd = open_side(&a);
    memset(chunk, 'y', sizeof chunk);
    chunk[sizeof chunk - 1] = '\0';
    int sent = 0;
    while (tam_link_send(a.link, "item", "text", chunk, NULL) == 0) {
        assert(++sent < 10000);
        turn(1);
    }
    assert(errno == ENOBUFS && a.ends == 0);
    assert(tam_link_waiting(a.link) <= TAM_LINK_QUEUE);
    turn(1);
    assert(a.ends == 1 && a.error == ENOBUFS);
    tam_link_free(a.link);
    close(fd);

    /* Freed between the failure and its report. */
    fd = open_side(&a);
    while (tam_link_send(a.link, "item", "text", chunk, NULL) == 0) {}
    tam_link_free(a.link);
    turn(2);
    assert(a.ends == 0);
    close(fd);
}

static void test_free_inside(void)
{
    struct side a;
    int fd = open_side(&a);
    a.free_on_message = true;
    assert(write(fd, "one\ntwo\n", 8) == 8);
    turn(2);
    assert(a.messages == 1 && a.ends == 0 && a.link == NULL);
    close(fd);

    fd = open_side(&a);
    a.free_on_end = true;
    close(fd);
    turn(2);
    assert(a.ends == 1 && a.error == 0 && a.link == NULL);
}

int main(void)
{
    loop = tam_loop_new();
    assert(loop != NULL);
    assert(tam_link_new(NULL, 0, on_msg, on_end, NULL) == NULL && errno == EINVAL);
    test_parse();
    test_talk();
    test_bad_side();
    test_free_inside();
    tam_loop_free(loop);
    puts("test_link: ok");
    return 0;
}
