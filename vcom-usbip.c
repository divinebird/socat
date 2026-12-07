/* In-process full-speed CDC-ACM device for the VCOM address.
 * USB/IP wire format: https://docs.kernel.org/usb/usbip_protocol.html
 * Network headers are big endian. USB descriptors and setup fields are little endian.
 */
#include "vcom-usbip.h"
#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <poll.h>
#include <pthread.h>
#include <signal.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

enum {
    URB_HEADER = 48, MAX_TRANSFER = 65536, MAX_PENDING = 128,
    MAX_OUT_BYTES = 128 * 1024, EP_NOTIFY = 1, EP_BULK = 2,
    DEVICE_ID = 0x10001, USBIP_VERSION = 0x0111
};

/* USB/IP status always uses Linux errno numbers, including on MSYS. */
enum { USB_STALL = -32, USB_NO_SPACE = -28, USB_CANCELLED = -104, USB_SHUTDOWN = -108 };

struct transfer {
    uint32_t seq;
    size_t length, done;
    unsigned ep, in;
    unsigned char *data;
};

struct vcom_usbip {
    int listener, wake[2], stream, client;
    int stream_read_eof;
    pthread_t thread;
    char serial[16];
    unsigned char line[7], configuration;
    struct transfer pending[MAX_PENDING];
    size_t count, out_bytes;
    /* Together with pending OUT buffers, at most 256 KiB of transfer data. */
    unsigned char packet[URB_HEADER + MAX_TRANSFER], in_data[MAX_TRANSFER];
    size_t used, target;
};

static const unsigned char device_descriptor[] = {
    18,1, 0x00,0x02, 0xef,2,1,64, 0x09,0x12, 0x01,0, 0,1, 1,2,3,1
};
static const unsigned char configuration_descriptor[] = {
    9,2, 75,0, 2,1,0,0x80,50,
    8,11, 0,2, 2,2,1,0,          /* interface association */
    9,4, 0,0,1, 2,2,1,0,         /* communications interface */
    5,0x24,0, 0x10,0x01,         /* CDC 1.10 header */
    5,0x24,1, 0,1,               /* call management, data interface 1 */
    4,0x24,2, 0x06,              /* line controls and SEND_BREAK */
    5,0x24,6, 0,1,               /* union of control and data interfaces */
    7,5,0x81,3, 16,0,16,
    9,4, 1,0,2, 0x0a,0,0,0,      /* data interface */
    7,5,0x02,2, 64,0,0,
    7,5,0x82,2, 64,0,0
};

static uint32_t be32(const unsigned char *p)
{
    return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) |
           ((uint32_t)p[2] << 8) | p[3];
}

static unsigned le16(const unsigned char *p)
{
    return p[0] | ((unsigned)p[1] << 8);
}

static void put32(unsigned char *p, uint32_t v)
{
    p[0] = v >> 24;
    p[1] = v >> 16;
    p[2] = v >> 8;
    p[3] = v;
}

static int prepare_fd(int fd, int nonblocking)
{
    if (fcntl(fd, F_SETFD, FD_CLOEXEC) < 0)
        return -1;
    if (nonblocking) {
        int flags = fcntl(fd, F_GETFL);
        if (flags < 0 || fcntl(fd, F_SETFL, flags | O_NONBLOCK) < 0)
            return -1;
    }
    return 0;
}

static int transient(void)
{
    return errno == EINTR || errno == EAGAIN || errno == EWOULDBLOCK;
}

/* Every wait includes the stop pipe, even during incomplete protocol frames
 * or when the client has stopped reading replies. */
static int wait_fds(struct vcom_usbip *ctx, struct pollfd *fds, nfds_t n)
{
    int result;
    fds[0] = (struct pollfd){ctx->wake[0], POLLIN, 0};
    do {
        result = poll(fds, n, -1);
    } while (result < 0 && errno == EINTR);
    return result > 0 && !fds[0].revents ? 0 : -1;
}

static int wait_fd(struct vcom_usbip *ctx, int fd, short events)
{
    struct pollfd fds[2] = {{0}, {fd, events, 0}};
    return wait_fds(ctx, fds, 2);
}

static int send_all(struct vcom_usbip *ctx, const unsigned char *p, size_t n)
{
    while (n) {
        ssize_t size = send(ctx->client, p, n, 0);
        if (size > 0) {
            p += size;
            n -= (size_t)size;
        } else if (size == 0 || !transient() ||
                   wait_fd(ctx, ctx->client, POLLOUT) < 0) {
            return -1;
        }
    }
    return 0;
}

static int read_exact(struct vcom_usbip *ctx, unsigned char *p, size_t n)
{
    while (n) {
        ssize_t size = recv(ctx->client, p, n, 0);
        if (size > 0) {
            p += size;
            n -= (size_t)size;
        } else if (size == 0 || !transient() ||
                   wait_fd(ctx, ctx->client, POLLIN) < 0) {
            return -1;
        }
    }
    return 0;
}

static void device_record(unsigned char *p)
{
    static const unsigned char ids[] = {
        0x12,0x09, 0,1, 1,0, 0xef,2,1,1,1,2
    };
    memcpy(p, "/virtual/socat/1-1", sizeof("/virtual/socat/1-1"));
    memcpy(p + 256, "1-1", 4);
    put32(p + 288, 1);
    put32(p + 292, 1);
    put32(p + 296, 2); /* USB_SPEED_FULL */
    memcpy(p + 300, ids, sizeof(ids));
}

/* Return 1 only when this connection owns the device. */
static int handshake(struct vcom_usbip *ctx)
{
    unsigned char request[8], busid[32], reply[12 + 312 + 8] = {0};
    static const unsigned char expected_id[32] = "1-1";
    if (read_exact(ctx, request, sizeof(request)) < 0 ||
        request[0] != (USBIP_VERSION >> 8) || request[1] != (USBIP_VERSION & 255) ||
        request[2] != 0x80 || be32(request + 4) != 0)
        return 0;
    memcpy(reply, request, 4);
    reply[2] = 0;
    if (request[3] == 5) {
        static const unsigned char interfaces[] = {2,2,1,0, 10,0,0,0};
        put32(reply + 8, 1);
        device_record(reply + 12);
        memcpy(reply + 12 + 312, interfaces, sizeof(interfaces));
        send_all(ctx, reply, sizeof(reply));
    } else if (request[3] == 3 && read_exact(ctx, busid, sizeof(busid)) == 0) {
        if (memcmp(busid, expected_id, sizeof(busid)) == 0) {
            device_record(reply + 8);
            return send_all(ctx, reply, 8 + 312) == 0;
        }
        put32(reply + 4, 1);
        send_all(ctx, reply, 8);
    }
    return 0;
}

static int reply_urb(struct vcom_usbip *ctx, unsigned command, uint32_t seq,
                     int status, size_t count, const unsigned char *data)
{
    unsigned char h[URB_HEADER] = {0};
    put32(h, command);
    put32(h + 4, seq);
    put32(h + 20, (uint32_t)status);
    put32(h + 24, (uint32_t)count);
    if (command == 3)
        put32(h + 32, UINT32_MAX); /* non-isochronous transfer */
    if (send_all(ctx, h, sizeof(h)) < 0)
        return -1;
    return data ? send_all(ctx, data, count) : 0;
}

static size_t string_descriptor(struct vcom_usbip *ctx, unsigned index,
                                unsigned language, unsigned char *buf)
{
    const char *strings[] = {"", "socat", "Virtual Serial Port", ctx->serial};
    if (index == 0) {
        memcpy(buf, "\x04\x03\x09\x04", 4);
        return 4;
    }
    if (index >= sizeof(strings) / sizeof(strings[0]) || language != 0x0409)
        return 0;
    size_t size = strlen(strings[index]);
    buf[0] = 2 + size * 2;
    buf[1] = 3;
    for (size_t i = 0; i < size; i++) {
        buf[2 + 2*i] = strings[index][i];
        buf[3 + 2*i] = 0;
    }
    return buf[0];
}

static int control(struct vcom_usbip *ctx, uint32_t seq, unsigned in, size_t length)
{
    const unsigned char *s = ctx->packet + 40;
    unsigned value = le16(s + 2), index = le16(s + 4), wlength = le16(s + 6);
    unsigned char local[64] = {0};
    const unsigned char *result = local;
    size_t count = 0;
    if ((s[0] >> 7) != in || (!in && length != wlength))
        goto stall;
    switch (((unsigned)s[0] << 8) | s[1]) {
    case 0x8006: /* GET_DESCRIPTOR */
        if (value == 0x0100) {
            result = device_descriptor;
            count = sizeof(device_descriptor);
        } else if (value == 0x0200) {
            result = configuration_descriptor;
            count = sizeof(configuration_descriptor);
        } else if ((value >> 8) == 3) {
            count = string_descriptor(ctx, value & 255, index, local);
            if (!count)
                goto stall;
        } else {
            goto stall;
        }
        break;
    case 0x8000: case 0x8100: case 0x8200: /* GET_STATUS */
        count = 2;
        break;
    case 0x8008: /* GET_CONFIGURATION */
        local[0] = ctx->configuration;
        count = 1;
        break;
    case 0x0009: /* SET_CONFIGURATION */
        if (value > 1 || index || wlength)
            goto stall;
        ctx->configuration = value;
        break;
    case 0x810a: /* GET_INTERFACE */
        if (index > 1)
            goto stall;
        count = 1;
        break;
    case 0x010b: /* SET_INTERFACE, alternate setting 0 */
        if (value || index > 1 || wlength)
            goto stall;
        break;
    case 0x0201: /* CLEAR_FEATURE(ENDPOINT_HALT) */
        if (value || wlength || (index != 2 && index != 0x82 && index != 0x81))
            goto stall;
        break;
    case 0x0005: /* SET_ADDRESS, maintained by the virtual host controller */
        if (value > 127 || index || wlength)
            goto stall;
        break;
    case 0x2120: /* SET_LINE_CODING */
        if (index || value || wlength != 7)
            goto stall;
        memcpy(ctx->line, ctx->packet + URB_HEADER, 7);
        count = 7;
        break;
    case 0xa121: /* GET_LINE_CODING */
        if (index || value)
            goto stall;
        result = ctx->line;
        count = 7;
        break;
    case 0x2122: case 0x2123: /* host DTR/RTS and BREAK: raw stream has no signals */
        if (index || wlength)
            goto stall;
        break;
    default:
        goto stall;
    }
    if (count > wlength)
        count = wlength;
    if (count > length)
        count = length;
    return reply_urb(ctx, 3, seq, 0, count, in ? result : NULL);
stall:
    return reply_urb(ctx, 3, seq, USB_STALL, 0, NULL);
}

static void remove_transfer(struct vcom_usbip *ctx, size_t i)
{
    struct transfer *t = &ctx->pending[i];
    if (t->data) {
        ctx->out_bytes -= t->length;
        free(t->data);
    }
    memmove(t, t + 1, (ctx->count - i - 1) * sizeof(*t));
    ctx->count--;
}

static int handle_packet(struct vcom_usbip *ctx)
{
    const unsigned char *h = ctx->packet;
    uint32_t seq = be32(h + 4);
    unsigned in = be32(h + 12), ep = be32(h + 16);
    size_t length = be32(h + 24);
    if (be32(h) == 2) { /* CMD_UNLINK */
        uint32_t target = be32(h + 20);
        for (size_t i = 0; i < ctx->count; i++) {
            if (ctx->pending[i].seq == target) {
                remove_transfer(ctx, i);
                return reply_urb(ctx, 4, seq, USB_CANCELLED, 0, NULL);
            }
        }
        return reply_urb(ctx, 4, seq, 0, 0, NULL);
    }
    for (size_t i = 0; i < ctx->count; i++) {
        if (ctx->pending[i].seq == seq)
            return -1;
    }
    if (ep == 0)
        return control(ctx, seq, in, length);
    if (ep != EP_BULK && !(in && ep == EP_NOTIFY))
        return reply_urb(ctx, 3, seq, USB_STALL, 0, NULL);
    if (!length)
        return reply_urb(ctx, 3, seq, 0, 0, NULL);
    if (ctx->count == MAX_PENDING || (!in && length > MAX_OUT_BYTES - ctx->out_bytes))
        return reply_urb(ctx, 3, seq, USB_NO_SPACE, 0, NULL);
    struct transfer t = {seq, length, 0, ep, in, NULL};
    if (!in) {
        t.data = malloc(length);
        if (!t.data)
            return reply_urb(ctx, 3, seq, USB_NO_SPACE, 0, NULL);
        memcpy(t.data, h + URB_HEADER, length);
        ctx->out_bytes += length;
    }
    ctx->pending[ctx->count++] = t;
    return 0;
}

static int receive_packet(struct vcom_usbip *ctx)
{
    unsigned char *h = ctx->packet;
    ssize_t n = recv(ctx->client, h + ctx->used, ctx->target - ctx->used, 0);
    if (n <= 0)
        return n < 0 && transient() ? 0 : -1;
    ctx->used += (size_t)n;
    if (ctx->used != ctx->target)
        return 0;
    if (ctx->target == URB_HEADER) {
        uint32_t command = be32(h), in = be32(h + 12);
        uint32_t length = be32(h + 24), packets = be32(h + 32);
        if (be32(h + 8) != DEVICE_ID || in > 1 || be32(h + 16) > 15)
            return -1;
        if (command == 1) {
            if (length > MAX_TRANSFER || (packets != 0 && packets != UINT32_MAX))
                return -1;
            if (!in && length) {
                ctx->target += length;
                return 0;
            }
        } else if (command != 2 || be32(h + 16) != 0) {
            return -1;
        }
    }
    ctx->used = 0;
    ctx->target = URB_HEADER;
    return handle_packet(ctx);
}

/* Preserve the submission order on each bulk pipe. Notification reads stay
 * pending until UNLINK because this byte-stream device has no modem inputs. */
static size_t first_bulk(const struct vcom_usbip *ctx, unsigned in)
{
    for (size_t i = 0; i < ctx->count; i++) {
        if (ctx->pending[i].ep == EP_BULK && ctx->pending[i].in == in)
            return i;
    }
    return ctx->count;
}

static int service_bulk(struct vcom_usbip *ctx, unsigned in)
{
    size_t i = first_bulk(ctx, in);
    if (i == ctx->count)
        return 0;
    struct transfer *t = &ctx->pending[i];
    ssize_t size;
    if (in)
        size = recv(ctx->stream, ctx->in_data, t->length, 0);
    else
        size = send(ctx->stream, t->data + t->done, t->length - t->done, 0);
    if (size < 0 && transient())
        return 0;
    if (size <= 0) {
        if (in) {
            /* A socat write-half shutdown leaves the other direction open.
             * USB has no stream EOF. Leave IN requests pending for UNLINK. */
            ctx->stream_read_eof = 1;
            return 0;
        }
        int result = reply_urb(ctx, 3, t->seq, USB_SHUTDOWN, t->done, NULL);
        remove_transfer(ctx, i);
        return result;
    }
    t->done += (size_t)size;
    if (!in && t->done != t->length)
        return 0;
    int result = reply_urb(ctx, 3, t->seq, 0, t->done, in ? ctx->in_data : NULL);
    remove_transfer(ctx, i);
    return result;
}

static void serve(struct vcom_usbip *ctx)
{
    ctx->target = URB_HEADER;
    for (;;) {
        short events = 0;
        if (!ctx->stream_read_eof && first_bulk(ctx, 1) < ctx->count)
            events |= POLLIN;
        if (first_bulk(ctx, 0) < ctx->count)
            events |= POLLOUT;
        struct pollfd fds[] = {{0}, {ctx->client, POLLIN, 0},
                               {events ? ctx->stream : -1, events, 0}};
        if (wait_fds(ctx, fds, 3) < 0)
            break;
        /* HUP and ERR can accompany buffered data. Attempt only the
         * requested directions so the actual recv/send result decides. */
        short stream_events = fds[2].revents;
        if ((events & POLLOUT) && (stream_events & (POLLOUT | POLLHUP | POLLERR)) &&
            service_bulk(ctx, 0) < 0)
            break;
        if ((events & POLLIN) && (stream_events & (POLLIN | POLLHUP | POLLERR)) &&
            service_bulk(ctx, 1) < 0)
            break;
        if (fds[1].revents & POLLIN && receive_packet(ctx) < 0)
            break;
        if ((fds[1].revents & (POLLERR | POLLHUP | POLLNVAL)) ||
            (stream_events & POLLNVAL))
            break;
    }
    while (ctx->count)
        remove_transfer(ctx, ctx->count - 1);
}

static void *worker(void *argument)
{
    struct vcom_usbip *ctx = argument;
    sigset_t blocked;
    sigemptyset(&blocked);
    sigaddset(&blocked, SIGPIPE);
    pthread_sigmask(SIG_BLOCK, &blocked, NULL);
    while (wait_fd(ctx, ctx->listener, POLLIN) == 0) {
        ctx->client = accept(ctx->listener, NULL, NULL);
        if (ctx->client < 0) {
            if (transient())
                continue;
            break;
        }
        int one = 1;
        setsockopt(ctx->client, IPPROTO_TCP, TCP_NODELAY, &one, sizeof(one));
        int attached = prepare_fd(ctx->client, 1) == 0 && handshake(ctx);
        if (attached)
            serve(ctx);
        close(ctx->client);
        if (attached)
            break;
    }
    shutdown(ctx->stream, SHUT_RDWR);
    return NULL;
}

static int valid_serial(const char *s)
{
    size_t i = 0;
    if (!s || !*s)
        return 0;
    for (; s[i]; i++) {
        unsigned char c = s[i];
        if (i == 15 || !((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
                         (c >= '0' && c <= '9')))
            return 0;
    }
    return 1;
}

int vcom_usbip_start(const char *serial, struct vcom_usbip **ctx_out,
                     int *stream_fd_out, unsigned short *tcp_port_out)
{
    if (!valid_serial(serial) || !ctx_out || !stream_fd_out || !tcp_port_out) {
        errno = EINVAL;
        return -1;
    }
    struct vcom_usbip *ctx = calloc(1, sizeof(*ctx));
    if (!ctx)
        return -1;
    int stream_pair[2] = {-1, -1}, error;
    ctx->listener = ctx->wake[0] = ctx->wake[1] = -1;
    memcpy(ctx->serial, serial, strlen(serial) + 1);
    memcpy(ctx->line, "\x00\xc2\x01\x00\x00\x00\x08", 7); /* 115200 8N1 */
    ctx->configuration = 1; /* the exported device is already configured */
    ctx->listener = socket(AF_INET, SOCK_STREAM, 0);
    struct sockaddr_in addr = {0};
    socklen_t addrlen = sizeof(addr);
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    if (ctx->listener < 0 || prepare_fd(ctx->listener, 1) < 0 ||
        bind(ctx->listener, (struct sockaddr *)&addr, sizeof(addr)) < 0 ||
        listen(ctx->listener, 1) < 0 ||
        getsockname(ctx->listener, (struct sockaddr *)&addr, &addrlen) < 0 ||
        pipe(ctx->wake) < 0 ||
        prepare_fd(ctx->wake[0], 0) < 0 || prepare_fd(ctx->wake[1], 0) < 0 ||
        socketpair(AF_UNIX, SOCK_STREAM, 0, stream_pair) < 0 ||
        prepare_fd(stream_pair[0], 1) < 0 || prepare_fd(stream_pair[1], 0) < 0)
        goto failed;
    ctx->stream = stream_pair[0];
    error = pthread_create(&ctx->thread, NULL, worker, ctx);
    if (error) {
        errno = error;
        goto failed;
    }
    *ctx_out = ctx;
    *stream_fd_out = stream_pair[1];
    *tcp_port_out = ntohs(addr.sin_port);
    return 0;
failed:
    error = errno;
    if (ctx->listener >= 0)
        close(ctx->listener);
    for (int i = 0; i < 2; i++) {
        if (ctx->wake[i] >= 0)
            close(ctx->wake[i]);
        if (stream_pair[i] >= 0)
            close(stream_pair[i]);
    }
    free(ctx);
    errno = error;
    return -1;
}

void vcom_usbip_stop(struct vcom_usbip *ctx)
{
    if (!ctx)
        return;
    close(ctx->wake[1]); /* wake all protocol and listener waits with POLLHUP */
    pthread_join(ctx->thread, NULL);
    close(ctx->wake[0]);
    close(ctx->stream);
    close(ctx->listener);
    free(ctx);
}
