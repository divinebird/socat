#ifndef SOCAT_VCOM_WIN32_H
#define SOCAT_VCOM_WIN32_H

#include <stddef.h>

struct vcom_win32;

/* Returns 0 with an owned attachment context or -1 with a diagnostic. */
int vcom_win32_attach(const char *serial, unsigned short tcp_port,
                     struct vcom_win32 **ctx_out, char *message, size_t message_size);

/* Releases an attachment. The local USB/IP connection should remain open. */
void vcom_win32_detach(struct vcom_win32 *ctx);

/* Returns 1 with a ready COM name, 0 while it is absent or starting, or -1 on error. */
int vcom_win32_find_com(const char *serial, char *name, size_t name_size);

#endif
