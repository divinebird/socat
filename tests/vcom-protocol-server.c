/* Test-only raw serial echo peer. EOF on stdin stops the USB/IP server. */
#include "vcom-usbip.h"
#include <errno.h>
#include <pthread.h>
#include <signal.h>
#include <stdio.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

static void *echo_stream(void *argument)
{
    int fd = *(int *)argument;
    char buf[65536];
    for (;;) {
        ssize_t size = read(fd, buf, sizeof(buf));
        if (size < 0 && errno == EINTR)
            continue;
        if (size <= 0)
            break;
        for (ssize_t done = 0; done < size;) {
            ssize_t n = write(fd, buf + done, size - done);
            if (n < 0 && errno == EINTR)
                continue;
            if (n <= 0)
                return NULL;
            done += n;
        }
    }
    return NULL;
}

int main(int argc, char **argv)
{
    struct vcom_usbip *ctx;
    unsigned short port;
    int fd;
    pthread_t echo;
    signal(SIGPIPE, SIG_IGN);
    int half_close = argc == 3 && strcmp(argv[2], "--half-close") == 0;
    if ((!half_close && argc != 2) || vcom_usbip_start(argv[1], &ctx, &fd, &port) < 0)
        return 1;
    if (!half_close && pthread_create(&echo, NULL, echo_stream, &fd) != 0)
        return 1;
    printf("%u\n", (unsigned)port);
    fflush(stdout);
    int command;
    while ((command = getchar()) != EOF) {
        if (half_close && command == 'H') {
            if (shutdown(fd, SHUT_WR) != 0)
                return 1;
            putchar('H');
            fflush(stdout);
        } else if (half_close && command == 'R') {
            unsigned char byte;
            if (read(fd, &byte, 1) != 1)
                return 1;
            putchar(byte);
            fflush(stdout);
        }
    }
    vcom_usbip_stop(ctx);
    if (!half_close)
        pthread_join(echo, NULL);
    close(fd);
    return 0;
}
