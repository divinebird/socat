/* Integrated usbip-win2 virtual COM address. GPL-2.0-only. */
#include "xiosysincludes.h"
#include "xioopen.h"
#include "xio-vcom.h"
#include "vcom-usbip.h"
#include "vcom-win32.h"

struct vcom_endpoint {
   struct vcom_usbip *usbip;
   struct vcom_win32 *windows;
};

/* Endpoint lifetime is managed by socat's main thread, never the USB worker. */
static unsigned int active_endpoints;

int xio_vcom_active(void) {
   return active_endpoints != 0;
}

static int xioopen_vcom(int argc, const char *argv[], struct opt *opts,
                        int xioflags, xiofile_t *xfd,
                        const struct addrdesc *addrdesc);

const struct addrdesc xioaddr_vcom = {
   "VCOM", 3, xioopen_vcom, GROUP_FD, 0, 0, 0 HELP(":<serial-id>")
};
const struct addrdesc xioaddr_vcom_usbip = {
   "VCOM-USBIP", 3, xioopen_vcom, GROUP_FD, 1, 0, 0 HELP(":<serial-id>")
};

void xio_vcom_close(struct single *sfd) {
   struct vcom_endpoint *endpoint = sfd->vcom_context;
   if (endpoint == NULL)
      return;
   sfd->vcom_context = NULL;
   /* The USB emulator must answer Windows requests until detach completes. */
   if (endpoint->windows != NULL)
      vcom_win32_detach(endpoint->windows);
   if (endpoint->usbip != NULL)
      vcom_usbip_stop(endpoint->usbip);
   --active_endpoints;
   free(endpoint);
}

static int valid_identity(const char *id) {
   size_t n = strlen(id), i;
   if (n == 0 || n > 15)
      return 0;
   for (i = 0; i < n; ++i) {
      unsigned char c = (unsigned char)id[i];
      if (!((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') ||
            (c >= '0' && c <= '9')))
         return 0;
   }
   return 1;
}

static int xioopen_vcom(int argc, const char *argv[], struct opt *opts,
                        int xioflags, xiofile_t *xfd,
                        const struct addrdesc *addrdesc) {
   struct single *sfd = &xfd->stream;
   struct vcom_endpoint *endpoint;
   unsigned short usbip_port;
   char diagnostic[512], com_name[64];
   int result, i, saved_errno;

   (void)xioflags;
   if (argc != 2) {
      xio_syntax(argv[0], 1, argc - 1, addrdesc->syntax);
      return STAT_NORETRY;
   }
   if (!valid_identity(argv[1])) {
      Error("VCOM serial-id must contain 1 to 15 ASCII alphanumeric characters");
      return STAT_NORETRY;
   }
   if (applyopts_single(sfd, opts, PH_INIT) < 0)
      return STAT_NORETRY;
   applyopts(sfd, -1, opts, PH_INIT);
   applyopts(sfd, -1, opts, PH_EARLY);
   endpoint = calloc(1, sizeof(*endpoint));
   if (endpoint == NULL) {
      Error1("VCOM allocation: %s", strerror(errno));
      return STAT_NORETRY;
   }
   if (vcom_usbip_start(argv[1], &endpoint->usbip, &sfd->fd,
                         &usbip_port) < 0) {
      saved_errno = errno;
      free(endpoint);
      Error1("VCOM emulator startup: %s", strerror(saved_errno));
      return STAT_NORETRY;
   }
   sfd->vcom_context = endpoint;
   ++active_endpoints;
   sfd->dtype = XIODATA_STREAM;
   if (sfd->howtoend == END_UNSPEC)
      sfd->howtoend = END_CLOSE;
   if (sfd->howtoshut == XIOSHUT_UNSPEC)
      sfd->howtoshut = XIOSHUT_DOWN;
   applyopts_cloexec(sfd->fd, opts);
   applyopts(sfd, sfd->fd, opts, PH_FD);
   result = _xio_openlate(sfd, opts);
   if (result < 0) {
      xio_vcom_close(sfd);
      Close(sfd->fd);
      sfd->fd = -1;
      return result;
   }
   if (addrdesc->arg1) {
      Notice2("VCOM-USBIP serial=%s USB/IP_PORT=%u (no Windows attachment)",
               argv[1], (unsigned)usbip_port);
      return STAT_OK;
   }
   if (vcom_win32_attach(argv[1], usbip_port, &endpoint->windows,
                          diagnostic, sizeof(diagnostic)) < 0) {
      xio_vcom_close(sfd);
      Close(sfd->fd);
      sfd->fd = -1;
      Error1("VCOM attachment failed: %s", diagnostic);
      return STAT_NORETRY;
   }
   result = 0;
   for (i = 0; i < 100; ++i) {
      result = vcom_win32_find_com(argv[1], com_name, sizeof(com_name));
      if (result != 0)
         break;
      usleep(100000);
   }
   if (result != 1) {
      xio_vcom_close(sfd);
      Close(sfd->fd);
      sfd->fd = -1;
      Error("VCOM attached, but Windows did not enumerate its COM port within 10 seconds");
      return STAT_NORETRY;
   }
   Notice3("VCOM serial=%s COM_PORT=%s USB/IP_PORT=%u",
             argv[1], com_name, (unsigned)usbip_port);
   return STAT_OK;
}
