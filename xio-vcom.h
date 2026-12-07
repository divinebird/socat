/* Integrated usbip-win2 virtual COM address. GPL-2.0-only. */
#ifndef XIO_VCOM_H
#define XIO_VCOM_H

extern const struct addrdesc xioaddr_vcom;
extern const struct addrdesc xioaddr_vcom_usbip;
void xio_vcom_close(struct single *sfd);
int xio_vcom_active(void);

#endif
