#ifndef VCOM_USBIP_H
#define VCOM_USBIP_H

struct vcom_usbip;

/* The caller owns stream_fd_out. The server owns the peer and loopback listener. */
int vcom_usbip_start(const char *serial, struct vcom_usbip **ctx_out,
                     int *stream_fd_out, unsigned short *tcp_port_out);
void vcom_usbip_stop(struct vcom_usbip *ctx);

#endif
