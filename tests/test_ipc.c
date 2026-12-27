#include "test.h"
#include "ipc.h"

#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>

static int connect_unix(const char *path) {
    int fd = socket(AF_UNIX, SOCK_STREAM, 0);
    if (fd < 0) return -1;
    struct sockaddr_un addr;
    memset(&addr, 0, sizeof(addr));
    addr.sun_family = AF_UNIX;
    memcpy(addr.sun_path, path, strlen(path) + 1);
    if (connect(fd, (struct sockaddr *)&addr, sizeof(addr)) < 0) {
        close(fd);
        return -1;
    }
    return fd;
}

TEST(test_ipc_ping_write_read_eval_and_events) {
    const char *sock_path = "/tmp/mori_test_ipc.sock";
    unlink(sock_path);

    MoriEditor ed;
    editor_init(&ed, 20, 60);

    MoriIpc *ipc = ipc_open(sock_path);
    ASSERT(ipc != NULL);

    /* Subscriber client */
    int sub = connect_unix(sock_path);
    ASSERT(sub >= 0);
    ASSERT(write(sub, "SUBSCRIBE\n", 10) == 10);
    ipc_service(ipc, &ed);
    char sbuf[256];
    ssize_t sn = read(sub, sbuf, sizeof(sbuf) - 1);
    ASSERT(sn > 0);
    sbuf[sn] = '\0';
    ASSERT(strstr(sbuf, "OK subscribed") != NULL);

    /* Control client */
    int cli = connect_unix(sock_path);
    ASSERT(cli >= 0);

    /* PING */
    ASSERT(write(cli, "PING\n", 5) == 5);
    ipc_service(ipc, &ed);
    char rbuf[512];
    ssize_t rn = read(cli, rbuf, sizeof(rbuf) - 1);
    ASSERT(rn > 0);
    rbuf[rn] = '\0';
    ASSERT(strstr(rbuf, "OK pong") != NULL);

    /* WRITE full buffer */
    const char *wcmd = "WRITE 10\nhello ipc\n";
    ASSERT(write(cli, wcmd, strlen(wcmd)) == (ssize_t)strlen(wcmd));
    ipc_service(ipc, &ed);
    rn = read(cli, rbuf, sizeof(rbuf) - 1);
    ASSERT(rn > 0);
    rbuf[rn] = '\0';
    ASSERT(strstr(rbuf, "OK") != NULL);

    /* READ buffer back */
    ASSERT(write(cli, "READ\n", 5) == 5);
    ipc_service(ipc, &ed);
    rn = read(cli, rbuf, sizeof(rbuf) - 1);
    ASSERT(rn > 0);
    rbuf[rn] = '\0';
    ASSERT(strstr(rbuf, "OK 10\nhello ipc\n") != NULL);

    /* Emit event -> subscriber receives it */
    ipc_emit_event(ipc, "buf-save", 1, "test.txt");
    sn = read(sub, sbuf, sizeof(sbuf) - 1);
    ASSERT(sn > 0);
    sbuf[sn] = '\0';
    ASSERT(strstr(sbuf, "EVENT buf-save 1 test.txt") != NULL);

    close(cli);
    close(sub);
    ipc_close(ipc);
    editor_free(&ed);
    unlink(sock_path);
}

void run_ipc_tests(void) {
    RUN_TEST(test_ipc_ping_write_read_eval_and_events);
}
