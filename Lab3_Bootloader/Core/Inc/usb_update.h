/**
 * usb_update.h - USB CDC firmware-update receive module (bootloader side)
 *
 * ============================== PROTOCOL ==============================
 *  (Python sender and bootloader must both follow this exactly.)
 *
 *  1. PC -> board : 4-byte header = image size, uint32 little-endian
 *                   (Python: struct.pack("<I", size)), 1 .. 983040 (960 KB).
 *                   If UPD_USE_MAGIC is 1, the size is preceded by the
 *                   4 ASCII bytes 'B' 'O' 'O' 'T' (8-byte header).
 *       Bad size  -> board replies 'E' and keeps waiting for a new header.
 *       A header that stalls for more than 1 s part-way is discarded.
 *
 *  2. board -> PC : 'R'  after the application flash region is erased.
 *                        Erasing 480 pages takes roughly 10 s, so the PC
 *                        must wait (use a timeout of ~30 s).
 *
 *  3. PC -> board : exactly <image size> bytes of the .bin file, in any
 *                   chunk size. The board applies USB flow control (NAK),
 *                   so the PC can simply write() and it will block as needed.
 *                   Bytes beyond <image size> are ignored.
 *
 *  4. board -> PC : 'D'  all bytes received and written to flash, or
 *                   'E'  any failure (erase/program error, or no data for
 *                        UPD_RX_TIMEOUT_MS in the middle of a transfer).
 *
 *  After 'D' or 'E' the board accepts a new header to start over.
 *  With UPD_USE_MAGIC = 1, stray bytes before "BOOT" are discarded.
 * =====================================================================
 *
 * How the flash-writing module uses this (all from the main loop):
 *
 *   usb_update_poll();                         // every main-loop pass
 *   switch (usb_update_state()) {
 *   case UPD_ERASE_REQUESTED:
 *       ok = erase_app_region();               // flash module
 *       usb_update_erase_done(ok);             // sends 'R' (or 'E')
 *       break;
 *   case UPD_RECEIVING:
 *       n = usb_update_read(buf, sizeof buf);  // 0 if nothing new yet
 *       ... buffer into double words, program them ...
 *       if (usb_update_transfer_complete()) {  // last byte has been read
 *           ... pad + program the final partial double word ...
 *           usb_update_write_done(ok);         // sends 'D' (or 'E')
 *       }
 *       break;
 *   default: break;
 *   }
 */
#ifndef USB_UPDATE_H
#define USB_UPDATE_H

#include <stdint.h>
#include <stdbool.h>

#ifndef UPD_USE_MAGIC
#define UPD_USE_MAGIC       0               /* 1 = header starts with "BOOT" */
#endif
#define UPD_APP_MAX_SIZE    (960u * 1024u)  /* application flash region size */
#define UPD_RX_TIMEOUT_MS   3000u           /* abort if host goes quiet mid-transfer */

typedef enum {
    UPD_IDLE = 0,          /* waiting for a "BOOT" header                         */
    UPD_ERASE_REQUESTED,   /* header OK: erase, then call usb_update_erase_done() */
    UPD_RECEIVING,         /* 'R' sent: pull image bytes with usb_update_read()   */
    UPD_DONE,              /* write_done(true) called, 'D' sent                   */
    UPD_ERROR              /* failure, 'E' sent                                   */
} upd_state_t;

/* --- called from USB_DEVICE/App/usbd_cdc_if.c (USB interrupt context) --- */
void        usb_update_on_rx(const uint8_t *buf, uint32_t len);

/* --- called from the main loop --- */
void        usb_update_poll(void);                 /* timeouts, replies, resume RX */
upd_state_t usb_update_state(void);
uint32_t    usb_update_image_size(void);           /* valid from UPD_ERASE_REQUESTED on */

void        usb_update_erase_done(bool ok);        /* flash module: erase finished */
uint32_t    usb_update_read(uint8_t *dst, uint32_t max); /* returns bytes copied   */
bool        usb_update_transfer_complete(void);    /* every image byte has been read */
void        usb_update_write_done(bool ok);        /* flash module: all bytes programmed */

void        usb_update_tx_complete(void);

bool        usb_update_reply_pending(void);        /* true until 'R'/'D'/'E' is handed to USB;
                                                      wait for false before jumping to the app */

#endif /* USB_UPDATE_H */
