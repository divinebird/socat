/* socat's Windows USB/IP controller and COM port discovery. */

#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <cfg.h>
#include <cfgmgr32.h>
#include <setupapi.h>
#include <winioctl.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>

#include "vcom-win32.h"

/* Controller ABI adapted from usbip-win2 v.0.9.8.1, include/usbip/vhci.h
 * and include/usbip/consts.h, https://github.com/vadimgrn/usbip-win2.
 *
 * Copyright (c) 2021-2026, Vadym Hrynchyshyn <vadimgrn@gmail.com>
 *
 * Redistribution and use in source and binary forms, with or without
 * modification, are permitted provided that the following conditions are met:
 *
 * 1. Redistributions of source code must retain the above copyright notice, this
 *    list of conditions and the following disclaimer.
 * 2. Redistributions in binary form must reproduce the above copyright notice,
 *    this list of conditions and the following disclaimer in the documentation
 *    and/or other materials provided with the distribution.
 * THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND CONTRIBUTORS "AS IS"
 * AND ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE
 * IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR PURPOSE ARE
 * DISCLAIMED. IN NO EVENT SHALL THE COPYRIGHT HOLDER OR CONTRIBUTORS BE LIABLE
 * FOR ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL, EXEMPLARY, OR CONSEQUENTIAL
 * DAMAGES (INCLUDING, BUT NOT LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS OR
 * SERVICES; LOSS OF USE, DATA, OR PROFITS; OR BUSINESS INTERRUPTION) HOWEVER
 * CAUSED AND ON ANY THEORY OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY,
 * OR TORT (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE
 * OF THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.
 */
static const GUID vhci_interface = {
   0xb4030c06, 0xdc5f, 0x4fcc, {0x87, 0xeb, 0xe5, 0x51, 0x5a, 0x09, 0x35, 0xc0}
};

#define VHCI_IOCTL(function) \
   CTL_CODE(FILE_DEVICE_UNKNOWN, function, METHOD_BUFFERED, FILE_READ_DATA | FILE_WRITE_DATA)
#define VHCI_PLUGOUT_HARDWARE VHCI_IOCTL(0x801)
#define VHCI_GET_IMPORTED_DEVICES VHCI_IOCTL(0x802)
#define VHCI_PLUGIN_HARDWARE_ONCE VHCI_IOCTL(0x806)

enum { USBIP_SERIAL_SIZE = 16, USBIP_MAX_HUB_PORTS = 255 };

struct vhci_location {
   INT port;
   ULONG location_hash;
   char busid[32];
   char service[32];
   char host[1025];
};

struct vhci_attach {
   ULONG size;
   struct vhci_location location;
   char serial[USBIP_SERIAL_SIZE];
   UCHAR wsk_events;
};

struct vhci_port {
   ULONG size;
   INT port;
};

struct vhci_imported_device {
   struct vhci_location location;
   UINT32 devid;
   INT speed;
   UINT16 vendor;
   UINT16 product;
   char serial[USBIP_SERIAL_SIZE];
   UCHAR iserial;
   UCHAR wsk_events;
};

struct vhci_imported_devices {
   ULONG size;
   struct vhci_imported_device devices[USBIP_MAX_HUB_PORTS];
};

_Static_assert(sizeof(struct vhci_location) == 1100, "usbip-win2 location ABI");
_Static_assert(sizeof(struct vhci_attach) == 1124, "usbip-win2 attach ABI");
_Static_assert(offsetof(struct vhci_attach, location.port) == 4, "usbip-win2 attach port offset");
_Static_assert(offsetof(struct vhci_attach, location.busid) == 12, "usbip-win2 busid offset");
_Static_assert(offsetof(struct vhci_attach, location.service) == 44, "usbip-win2 service offset");
_Static_assert(offsetof(struct vhci_attach, location.host) == 76, "usbip-win2 host offset");
_Static_assert(offsetof(struct vhci_attach, serial) == 1104, "usbip-win2 serial offset");
_Static_assert(offsetof(struct vhci_attach, wsk_events) == 1120, "usbip-win2 receive flag offset");
_Static_assert(sizeof(struct vhci_port) == 8, "usbip-win2 detach and attach reply ABI");
_Static_assert(sizeof(struct vhci_imported_device) == 1132, "usbip-win2 imported device ABI");
_Static_assert(offsetof(struct vhci_imported_device, vendor) == 1108, "usbip-win2 VID offset");
_Static_assert(offsetof(struct vhci_imported_devices, devices) == 4, "usbip-win2 device list ABI");

static const GUID ports_class = {
   0x4d36e978, 0xe325, 0x11ce, {0xbf, 0xc1, 0x08, 0x00, 0x2b, 0xe1, 0x03, 0x18}
};
static const char loopback[] = "127.0.0.1";
static const char busid[] = "1-1";

struct vcom_win32 {
   HANDLE controller;
   HANDLE serial_lock;
   INT port;
   char service[6];
};

static void release_io(OVERLAPPED *io) {
   CloseHandle(io->hEvent);
   HeapFree(GetProcessHeap(), 0, io);
}

static void CALLBACK completed_io(PTP_CALLBACK_INSTANCE instance, void *context,
                                  PTP_WAIT wait, TP_WAIT_RESULT result) {
   (void)instance;
   (void)result;
   CloseThreadpoolWait(wait);
   release_io(context);
}

/* CancelIoEx requests cancellation without waiting for the driver. If the
 * request is still in flight, its event, buffers and OVERLAPPED must survive. */
static DWORD controller_ioctl(HANDLE controller, DWORD code, const void *input,
                              DWORD input_size, void *output, DWORD output_size,
                              DWORD *bytes, DWORD timeout) {
   DWORD size = input_size > output_size ? input_size : output_size;
   OVERLAPPED *io = HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, sizeof(*io) + size);
   void *buffer;
   PTP_WAIT cleanup;
   DWORD error;

   if (!io) return ERROR_NOT_ENOUGH_MEMORY;
   buffer = io + 1;
   io->hEvent = CreateEventW(NULL, TRUE, FALSE, NULL);
   if (!io->hEvent) {
      error = GetLastError();
      HeapFree(GetProcessHeap(), 0, io);
      return error;
   }
   cleanup = CreateThreadpoolWait(completed_io, io, NULL);
   if (!cleanup) {
      error = GetLastError();
      release_io(io);
      return error;
   }
   memcpy(buffer, input, input_size);
   if (DeviceIoControl(controller, code, buffer, input_size,
                       output_size ? buffer : NULL, output_size, NULL, io)) {
      error = ERROR_SUCCESS;
   } else {
      error = GetLastError();
   }
   if (error == ERROR_SUCCESS || error == ERROR_IO_PENDING) {
      if (GetOverlappedResultEx(controller, io, bytes, timeout, FALSE)) {
         error = ERROR_SUCCESS;
      } else {
         error = GetLastError();
      }
   }
   if (error == WAIT_TIMEOUT || error == ERROR_IO_INCOMPLETE) {
      CancelIoEx(controller, io);
      SetThreadpoolWait(cleanup, io->hEvent, NULL);
      return ERROR_TIMEOUT;
   }
   if (error == ERROR_SUCCESS && *bytes > output_size) error = ERROR_INVALID_DATA;
   if (error == ERROR_SUCCESS && *bytes) memcpy(output, buffer, *bytes);

   CloseThreadpoolWait(cleanup);
   release_io(io);
   return error;
}

static DWORD open_controller(HANDLE *controller) {
   HDEVINFO devices = SetupDiGetClassDevsW(&vhci_interface, NULL, NULL,
                                          DIGCF_PRESENT | DIGCF_DEVICEINTERFACE);
   SP_DEVICE_INTERFACE_DATA iface = {.cbSize = sizeof(iface)};
   SP_DEVICE_INTERFACE_DETAIL_DATA_W *detail = NULL;
   DWORD size = 0;
   DWORD error = ERROR_SUCCESS;

   if (devices == INVALID_HANDLE_VALUE) return GetLastError();
   if (!SetupDiEnumDeviceInterfaces(devices, NULL, &vhci_interface, 0, &iface)) {
      error = GetLastError();
   } else {
      SetupDiGetDeviceInterfaceDetailW(devices, &iface, NULL, 0, &size, NULL);
      error = GetLastError();
      if (error == ERROR_INSUFFICIENT_BUFFER && size >= sizeof(*detail)) {
         detail = malloc(size);
         error = ERROR_NOT_ENOUGH_MEMORY;
      }
      if (detail) {
         detail->cbSize = sizeof(*detail);
         if (!SetupDiGetDeviceInterfaceDetailW(devices, &iface, detail, size, NULL, NULL)) {
            error = GetLastError();
         } else {
            *controller = CreateFileW(detail->DevicePath, GENERIC_READ | GENERIC_WRITE,
                                      FILE_SHARE_READ | FILE_SHARE_WRITE, NULL, OPEN_EXISTING,
                                      FILE_FLAG_OVERLAPPED, NULL);
            error = *controller == INVALID_HANDLE_VALUE ? GetLastError() : ERROR_SUCCESS;
         }
      }
   }
   free(detail);
   SetupDiDestroyDeviceInfoList(devices);
   return error;
}

static int report_error(char *message, size_t size, const char *action, DWORD error) {
   char detail[256];
   DWORD length;

   if (!message || !size) {
      SetLastError(error);
      return -1;
   }
   if (error == ERROR_ACCESS_DENIED || error == ERROR_PRIVILEGE_NOT_HELD) {
      snprintf(message, size, "%s. Access denied (Windows error %lu). Try an elevated terminal.",
               action, (unsigned long)error);
   } else {
      length = FormatMessageA(FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS,
                              NULL, error, 0, detail, sizeof(detail), NULL);
      while (length && (detail[length - 1] == '\r' || detail[length - 1] == '\n' ||
                        detail[length - 1] == ' ')) {
         detail[--length] = '\0';
      }
      if (length) {
         snprintf(message, size, "%s (Windows error %lu). %s",
                  action, (unsigned long)error, detail);
      } else {
         snprintf(message, size, "%s (Windows error 0x%08lx)", action, (unsigned long)error);
      }
   }
   SetLastError(error);
   return -1;
}

static int serial_to_wide(const char *serial, wchar_t wide[USBIP_SERIAL_SIZE]) {
   size_t i;

   if (!serial || !*serial) return 0;
   for (i = 0; i < USBIP_SERIAL_SIZE - 1 && serial[i]; ++i) {
      unsigned char c = (unsigned char)serial[i];
      if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z'))) {
         return 0;
      }
      wide[i] = c;
   }
   wide[i] = L'\0';
   return serial[i] == '\0';
}

static DWORD claim_serial(const wchar_t *serial, HANDLE *lock) {
   static const wchar_t prefix[] = L"Local\\socat-vcom-1209-0001-";
   const size_t prefix_length = sizeof(prefix) / sizeof(*prefix) - 1;
   wchar_t name[sizeof(prefix) / sizeof(*prefix) + USBIP_SERIAL_SIZE - 1];
   size_t i;

   memcpy(name, prefix, sizeof(prefix));
   for (i = 0; serial[i]; ++i) {
      wchar_t ch = serial[i];

      if (ch >= L'a' && ch <= L'z') ch -= L'a' - L'A';
      name[prefix_length + i] = ch;
   }
   name[prefix_length + i] = L'\0';

   /* The named object's lifetime provides the claim. It has no thread owner. */
   SetLastError(ERROR_SUCCESS);
   *lock = CreateMutexW(NULL, FALSE, name);
   if (!*lock) return GetLastError();
   if (GetLastError() == ERROR_ALREADY_EXISTS) return ERROR_BUSY;
   return ERROR_SUCCESS;
}

static void release_attachment(struct vcom_win32 *ctx) {
   if (ctx->controller && ctx->controller != INVALID_HANDLE_VALUE) CloseHandle(ctx->controller);
   if (ctx->serial_lock) CloseHandle(ctx->serial_lock);
   free(ctx);
}

static int find_com(const wchar_t *serial, char *name, size_t name_size, int require_ready);

int vcom_win32_attach(const char *serial, unsigned short tcp_port,
                     struct vcom_win32 **ctx_out, char *message, size_t message_size) {
   wchar_t wide[USBIP_SERIAL_SIZE];
   struct vhci_attach request = {0};
   struct vhci_port reply;
   struct vcom_win32 *ctx;
   DWORD error, bytes;
   const char *action = "USB/IP device attachment failed";
   char com[16];
   char collision[96];
   int found;

   if (message && message_size) message[0] = '\0';
   if (ctx_out) *ctx_out = NULL;
   if (!ctx_out || !tcp_port || !serial_to_wide(serial, wide)) {
      return report_error(message, message_size, "Invalid VCOM attachment request",
                          ERROR_INVALID_PARAMETER);
   }
   ctx = calloc(1, sizeof(*ctx));
   if (!ctx) {
      return report_error(message, message_size, "Could not allocate VCOM attachment",
                          ERROR_NOT_ENOUGH_MEMORY);
   }
   error = claim_serial(wide, &ctx->serial_lock);
   if (error) {
      action = error == ERROR_BUSY ? "This VCOM serial is already in use in this Windows session" :
                                    "Could not reserve the VCOM serial";
      goto failed;
   }
   found = find_com(wide, com, sizeof(com), 0);
   if (found < 0) {
      error = GetLastError();
      action = "Could not check whether the VCOM serial is already assigned";
      goto failed;
   }
   if (found > 0) {
      snprintf(collision, sizeof(collision), "VCOM serial %s is already assigned to %s", serial, com);
      action = collision;
      error = ERROR_ALREADY_EXISTS;
      goto failed;
   }
   error = open_controller(&ctx->controller);
   if (error) {
      action = error == ERROR_NO_MORE_ITEMS ? "No active usbip-win2 controller was found" :
                                             "Could not open the usbip-win2 controller";
      goto failed;
   }
   snprintf(ctx->service, sizeof(ctx->service), "%u", (unsigned int)tcp_port);
   request.size = sizeof(request);
   memcpy(request.location.busid, busid, sizeof(busid));
   memcpy(request.location.host, loopback, sizeof(loopback));
   memcpy(request.location.service, ctx->service, sizeof(ctx->service));
   /* The emulated USB descriptor supplies the serial. wsk_events=0 selects zero-copy. */
   error = controller_ioctl(ctx->controller, VHCI_PLUGIN_HARDWARE_ONCE, &request,
                            sizeof(request), &reply, sizeof(reply), &bytes, 10000);
   if (error == ERROR_TIMEOUT) {
      action = "Timed out attaching the loopback USB/IP device";
   } else if (error == ERROR_SUCCESS &&
              (bytes != sizeof(reply) || reply.port < 1 || reply.port > USBIP_MAX_HUB_PORTS)) {
      action = "The usbip-win2 controller returned an invalid attachment reply";
      error = ERROR_INVALID_DATA;
   }
   if (error) goto failed;
   ctx->port = reply.port;
   *ctx_out = ctx;
   return 0;

failed:
   release_attachment(ctx);
   return report_error(message, message_size, action, error);
}

void vcom_win32_detach(struct vcom_win32 *ctx) {
   const DWORD offset = offsetof(struct vhci_imported_devices, devices);
   ULONG size = offset + sizeof(struct vhci_imported_device);
   struct vhci_imported_devices *list;
   DWORD error, bytes = 0;
   unsigned int count, i;

   if (!ctx) return;
   list = malloc(sizeof(*list));
   /* A port can be recycled after a disconnect. Match its current import
    * before issuing the port-only detach IOCTL while our connection is open. */
   error = list ? controller_ioctl(ctx->controller, VHCI_GET_IMPORTED_DEVICES, &size, sizeof(size),
                                   list, sizeof(*list), &bytes, 2000) : ERROR_NOT_ENOUGH_MEMORY;
   if (error == ERROR_SUCCESS && (bytes < offset || (bytes - offset) % sizeof(list->devices[0]))) {
      error = ERROR_INVALID_DATA;
   }
   if (ctx->port < 1) error = ERROR_INVALID_PARAMETER;
   if (error) {
      fprintf(stderr, "VCOM cleanup warning. Could not verify ownership of USB/IP hub port %d "
              "(Windows error 0x%08lx).\n", ctx->port, (unsigned long)error);
      goto done;
   }

   count = (bytes - offset) / sizeof(list->devices[0]);
   for (i = 0; i < count; ++i) {
      const struct vhci_imported_device *device = &list->devices[i];
      const struct vhci_location *loc = &device->location;
      struct vhci_port request = {sizeof(request), ctx->port};

      if (loc->port != ctx->port) continue;
      if (device->vendor != 0x1209 || device->product != 0x0001 ||
          memcmp(loc->busid, busid, sizeof(busid)) != 0 ||
          memcmp(loc->host, loopback, sizeof(loopback)) != 0 ||
          memcmp(loc->service, ctx->service, strlen(ctx->service) + 1) != 0) {
         fprintf(stderr, "VCOM cleanup warning. USB/IP hub port %d belongs to a different import.\n",
                 ctx->port);
         break;
      }
      error = controller_ioctl(ctx->controller, VHCI_PLUGOUT_HARDWARE, &request, sizeof(request),
                               NULL, 0, &bytes, 2000);
      if (error) {
         fprintf(stderr, "VCOM cleanup warning. Could not detach USB/IP hub port %d "
                 "(Windows error 0x%08lx).\n", ctx->port, (unsigned long)error);
      }
      break;
   }
done:
   free(list);
   release_attachment(ctx);
}

static int matches_serial(DEVINST node, const wchar_t *serial) {
   static const wchar_t prefix[] = L"USB\\VID_1209&PID_0001\\";
   const int prefix_length = sizeof(prefix) / sizeof(*prefix) - 1;
   wchar_t id[MAX_DEVICE_ID_LEN];
   DEVINST parent;

   for (;;) {
      if (CM_Get_Device_IDW(node, id, MAX_DEVICE_ID_LEN, 0) == CR_SUCCESS &&
          wcslen(id) > (size_t)prefix_length &&
          CompareStringOrdinal(id, prefix_length, prefix, prefix_length, TRUE) == CSTR_EQUAL &&
          CompareStringOrdinal(id + prefix_length, -1, serial, -1, TRUE) == CSTR_EQUAL) {
         return 1;
      }
      if (CM_Get_Parent(&parent, node, 0) != CR_SUCCESS) return 0;
      node = parent;
   }
}

static DWORD check_com_ready(DEVINST node, const wchar_t *port) {
   ULONG status, problem;
   wchar_t target[512];
   DWORD error;

   if (CM_Get_DevNode_Status(&status, &problem, node, 0) != CR_SUCCESS || !(status & DN_STARTED)) {
      return ERROR_NOT_READY;
   }
   if (QueryDosDeviceW(port, target, sizeof(target) / sizeof(*target))) return ERROR_SUCCESS;
   error = GetLastError();
   /* A short buffer still proves that the name has a mapping. */
   return error == ERROR_INSUFFICIENT_BUFFER ? ERROR_SUCCESS : error;
}

static DWORD read_port_name(HDEVINFO devices, SP_DEVINFO_DATA *device, char *name, size_t size,
                            int require_ready) {
   wchar_t port[16];
   DWORD bytes = sizeof(port);
   HKEY key;
   DWORD error;
   size_t i, length;

   key = SetupDiOpenDevRegKey(devices, device, DICS_FLAG_GLOBAL, 0, DIREG_DEV, KEY_QUERY_VALUE);
   if (key == INVALID_HANDLE_VALUE) return GetLastError();
   error = RegGetValueW(key, NULL, L"PortName", RRF_RT_REG_SZ, NULL, port, &bytes);
   RegCloseKey(key);
   if (error) return error;
   length = wcslen(port);
   if (length < 4 || CompareStringOrdinal(port, 3, L"COM", 3, TRUE) != CSTR_EQUAL) {
      return ERROR_INVALID_DATA;
   }
   for (i = 3; i < length; ++i) {
      if (port[i] < L'0' || port[i] > L'9') return ERROR_INVALID_DATA;
   }
   if (require_ready) {
      wmemcpy(port, L"COM", 3);
      error = check_com_ready(device->DevInst, port);
      if (error) return error;
   }
   if (size <= length) return ERROR_INSUFFICIENT_BUFFER;
   memcpy(name, "COM", 3);
   for (i = 3; i < length; ++i) name[i] = (char)port[i];
   name[length] = '\0';
   return ERROR_SUCCESS;
}

static int find_com(const wchar_t *serial, char *name, size_t name_size, int require_ready) {
   HDEVINFO devices;
   SP_DEVINFO_DATA device = {.cbSize = sizeof(device)};
   DWORD error;
   DWORD index;

   devices = SetupDiGetClassDevsW(&ports_class, NULL, NULL, DIGCF_PRESENT);
   if (devices == INVALID_HANDLE_VALUE) return -1;
   for (index = 0; ; ++index) {
      if (!SetupDiEnumDeviceInfo(devices, index, &device)) {
         error = GetLastError();
         break;
      }
      if (matches_serial(device.DevInst, serial)) {
         error = read_port_name(devices, &device, name, name_size, require_ready);
         /* A present devnode can precede PortName assignment and DOS name publication. */
         if (error != ERROR_NOT_READY && error != ERROR_FILE_NOT_FOUND &&
             error != ERROR_PATH_NOT_FOUND && error != ERROR_KEY_DOES_NOT_EXIST &&
             error != ERROR_NO_SUCH_DEVINST && error != ERROR_KEY_DELETED) break;
      }
   }
   SetupDiDestroyDeviceInfoList(devices);
   if (error == ERROR_SUCCESS) return 1;
   if (error == ERROR_NO_MORE_ITEMS) return 0;
   SetLastError(error);
   return -1;
}

int vcom_win32_find_com(const char *serial, char *name, size_t name_size) {
   wchar_t wide[USBIP_SERIAL_SIZE];

   if (name && name_size) name[0] = '\0';
   if (!name || !name_size || !serial_to_wide(serial, wide)) {
      SetLastError(ERROR_INVALID_PARAMETER);
      return -1;
   }
   return find_com(wide, name, name_size, 1);
}
