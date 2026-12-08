#pragma once
#include <glib.h>

/* USB file transfer (MTP). kyf31-appbridge owns it: it reads "mtp 1" / "mtp 0" from the
 * FIFO $XDG_RUNTIME_DIR/usb-request (override BANANUI_USB_REQUEST) and kyf31-mtp writes
 * the state, "on", "off" or "error", to $XDG_RUNTIME_DIR/usb-mtp (BANANUI_USB_STATE). */
typedef enum { USB_MTP_UNAVAILABLE, USB_MTP_OFF, USB_MTP_ON, USB_MTP_ERROR } UsbMtpState;

UsbMtpState usb_mtp_read(void);
/* Ask for MTP on or off; FALSE when nobody reads the requests (no bridge). */
gboolean usb_mtp_request(gboolean on);
