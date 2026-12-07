/* Non-mutating checks for the Windows USB/IP endpoint. */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <stdio.h>
#include <stdlib.h>

#include "vcom-win32.h"

#ifdef VCOM_PROBE_BLOCK_DRIVER
/* The MSYS build can wrap the import to make a regression safe to test. */
static BOOL WINAPI reject_ioctl(HANDLE device, DWORD code, void *input, DWORD input_size,
                                void *output, DWORD output_size, DWORD *bytes, OVERLAPPED *io) {
   (void)device;
   (void)code;
   (void)input;
   (void)input_size;
   (void)output;
   (void)output_size;
   (void)bytes;
   (void)io;
   fputs("The identity contention test reached the USB/IP controller\n", stderr);
   exit(1);
}

BOOL (WINAPI *__wrap___imp_DeviceIoControl)(HANDLE, DWORD, void *, DWORD, void *, DWORD,
                                           DWORD *, OVERLAPPED *) = reject_ioctl;
#endif

static int rejects_claimed_serial(void) {
   HANDLE claim = CreateMutexW(NULL, FALSE, L"Local\\socat-vcom-1209-0001-SOCAT9F471208BD");
   struct vcom_win32 *ctx = NULL;
   char message[256] = "";
   int result;
   DWORD error;

   if (!claim) {
      fputs("Could not set up the serial identity test\n", stderr);
      return 0;
   }
   result = vcom_win32_attach("socat9f471208bd", 1, &ctx, message, sizeof(message));
   error = GetLastError();
   CloseHandle(claim);
   if (result != -1 || ctx != NULL || error != ERROR_BUSY || message[0] == '\0') {
      fputs("Attach did not reject a claimed serial identity in different case\n", stderr);
      return 0;
   }
   return 1;
}

int main(void) {
   static const char absent_serial[] = "SOCAT9F471208BD";
   struct vcom_win32 *ctx = (struct vcom_win32 *)1;
   char name[32] = "sentinel";
   char message[256] = "";

   if (vcom_win32_attach(absent_serial, 0, &ctx, message, sizeof(message)) != -1 ||
       ctx != NULL || message[0] == '\0') {
      fputs("Invalid attach did not clear the context and report an error\n", stderr);
      return 1;
   }
   if (vcom_win32_find_com(absent_serial, name, sizeof(name)) != 0 || name[0] != '\0') {
      fputs("A missing USB serial produced a COM match or enumeration error\n", stderr);
      return 1;
   }
   if (vcom_win32_find_com("", name, sizeof(name)) != -1) {
      fputs("COM discovery accepted an empty USB serial\n", stderr);
      return 1;
   }
   if (!rejects_claimed_serial()) return 1;
   vcom_win32_detach(NULL);
   puts("Windows VCOM probe passed");
   return 0;
}
