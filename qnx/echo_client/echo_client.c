// echo_client.c: QNX 8.0 TCP client for the CA2 link test against the ESP32-S3 echo server.
// Connects to <host> <port>, sends <count> numbered lines, checks each echo byte for byte, and
// exits 0 only if every line came back intact before a 3 s receive timeout.
#include <arpa/inet.h>
#include <errno.h>
#include <netinet/in.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <unistd.h>

static int recv_exact(int fd, char *buf, size_t len) {
    size_t got = 0;
    while (got < len) {
        ssize_t n = recv(fd, buf + got, len - got, 0);
        if (n <= 0) return -1;
        got += (size_t)n;
    }
    return 0;
}

int main(int argc, char **argv) {
    if (argc < 3) {
        fprintf(stderr, "usage: %s <host> <port> [count]\n", argv[0]);
        return 2;
    }
    const char *host = argv[1];
    int port = atoi(argv[2]);
    int count = argc > 3 ? atoi(argv[3]) : 5;

    struct sockaddr_in addr;
    memset(&addr, 0, sizeof addr);
    addr.sin_family = AF_INET;
    addr.sin_port = htons((unsigned short)port);
    if (inet_pton(AF_INET, host, &addr.sin_addr) != 1) {
        fprintf(stderr, "echo_client: bad IPv4 address %s\n", host);
        return 2;
    }

    int fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0) { perror("socket"); return 1; }
    struct timeval tv = { .tv_sec = 3, .tv_usec = 0 };
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);

    if (connect(fd, (struct sockaddr *)&addr, sizeof addr) < 0) {
        fprintf(stderr, "echo_client: connect %s:%d failed: %s\n", host, port, strerror(errno));
        close(fd);
        return 1;
    }
    printf("echo_client: connected to %s:%d\n", host, port);

    int ok = 0;
    for (int i = 1; i <= count; i++) {
        char out[64], in[64];
        int len = snprintf(out, sizeof out, "qnx-ping %d\n", i);
        if (send(fd, out, (size_t)len, 0) != len) { perror("send"); break; }
        if (recv_exact(fd, in, (size_t)len) < 0) {
            fprintf(stderr, "echo_client: no echo for line %d (%s)\n", i, strerror(errno));
            break;
        }
        if (memcmp(in, out, (size_t)len) != 0) {
            fprintf(stderr, "echo_client: line %d came back different\n", i);
            break;
        }
        printf("echo_client: line %d echoed intact\n", i);
        ok++;
    }
    close(fd);
    printf("echo_client: %d/%d lines echoed\n", ok, count);
    return ok == count ? 0 : 1;
}
