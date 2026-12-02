/**
 * usb_update.c - USB CDC firmware-update receive module (bootloader side)
 *
 * See usb_update.h for the protocol and how the flash module uses this.
 *
 * Design:
 *  - CDC_Receive_FS() (USB interrupt) hands every packet to usb_update_on_rx().
 *    While waiting for a header, bytes are parsed there. Once a header is
 *    accepted, image bytes are copied into a ring buffer.
 *  - The flash module drains the ring buffer from the main loop with
 *    usb_update_read().
 *  - Flow control: the USB OUT endpoint is only re-armed when the ring
 *    buffer has room for another full 64-byte packet. Until then the USB
 *    hardware NAKs the host, which just retries - no data is ever dropped,
 *    no matter how fast the PC sends.
 *
 * Concurrency: ring_head is written only by the USB ISR, ring_tail only by
 * the main loop, so the ring needs no locking. The one shared action
 * (re-arming reception) is done with the USB interrupt masked.
 */
#include "usb_update.h"
#include "main.h"
#include "usbd_cdc_if.h"

extern USBD_HandleTypeDef hUsbDeviceFS;

/* ---------------------------------------------------------------- tunables */
#define RING_SIZE          4096u            /* must be a power of two */
#define RING_MASK          (RING_SIZE - 1u)
#define RESUME_FREE        (RING_SIZE / 2u) /* resume RX once this much is free */
#define HEADER_TIMEOUT_MS  1000u            /* discard a half-received header */
#define DRAIN_QUIET_MS     1000u            /* after an aborted transfer, ignore
                                               input until the host is quiet */
#define USB_PKT            CDC_DATA_FS_MAX_PACKET_SIZE   /* 64 */

#define REPLY_READY  'R'
#define REPLY_DONE   'D'
#define REPLY_ERROR  'E'

#if UPD_USE_MAGIC
static const uint8_t k_magic[4] = { 'B', 'O', 'O', 'T' };
#define HDR_MAGIC_LEN  4u
#else
#define HDR_MAGIC_LEN  0u
#endif
#define HDR_LEN        (HDR_MAGIC_LEN + 4u)   /* magic (optional) + uint32 size */

/* ------------------------------------------------------- shared with ISR */
static volatile upd_state_t s_state = UPD_IDLE;
static volatile uint32_t    s_image_size;
static volatile uint32_t    s_bytes_received;
static volatile uint32_t    s_last_rx_tick;
static volatile bool        s_rx_paused;     /* ISR skipped re-arm: buffer full */
static volatile bool        s_bad_header;    /* ISR saw an invalid size */
static volatile bool        s_draining;      /* drop leftovers of an aborted image */

static uint8_t              s_ring[RING_SIZE];
static volatile uint32_t    s_ring_head;     /* free-running, ISR writes  */
static volatile uint32_t    s_ring_tail;     /* free-running, main writes */

/* ------------------------------------------------------------- ISR only */
static uint8_t  s_hdr[8];
static uint32_t s_hdr_len;
static uint32_t s_hdr_tick;

/* ------------------------------------------------------------ main only */
static int16_t  s_reply = -1;                /* pending reply byte, -1 = none */
static volatile bool s_tx_busy = false;
static uint8_t  s_tx_byte;                   /* must outlive the USB transfer */

/* ======================================================================= */

static inline uint32_t ring_used(void) { return s_ring_head - s_ring_tail; }
static inline uint32_t ring_free(void) { return RING_SIZE - ring_used(); }

/* Re-arm the OUT endpoint if there's room. Must run in the USB ISR or with
 * the USB interrupt masked. */
static void rearm_or_pause(void)
{
    if (ring_free() >= USB_PKT) {
        s_rx_paused = false;
        USBD_CDC_ReceivePacket(&hUsbDeviceFS);
    } else {
        s_rx_paused = true;
    }
}

/* Main-loop side: resume reception once the flash module has made room.
 * Hysteresis: wait until half the ring is free, so each resume lets the host
 * stream a burst of packets instead of one. (The host can take a while to
 * retry after being NAKed, so resuming per-packet is very slow.) */
static void try_resume_rx(void)
{
    if (!s_rx_paused || ring_free() < RESUME_FREE) return;
    HAL_NVIC_DisableIRQ(OTG_FS_IRQn);
    if (s_rx_paused) rearm_or_pause();
    HAL_NVIC_EnableIRQ(OTG_FS_IRQn);
}

static void send_pending_reply(void)
{
    if (s_reply < 0 || hUsbDeviceFS.dev_state != USBD_STATE_CONFIGURED)
    {
        return;
    }

    s_tx_byte = (uint8_t)s_reply;

    HAL_NVIC_DisableIRQ(OTG_FS_IRQn);

    uint8_t rc = CDC_Transmit_FS(&s_tx_byte, 1);

    if (rc == USBD_OK)
    {
        s_reply = -1;
        s_tx_busy = true;
    }

    HAL_NVIC_EnableIRQ(OTG_FS_IRQn);
}

static void queue_reply(uint8_t c)
{
    s_reply = c;
    send_pending_reply();
}

/* State goes first, then the flush: once the state leaves RECEIVING the ISR
 * stops writing to the ring, so the flush can't race with new data. */
static void end_transfer(upd_state_t new_state, uint8_t reply)
{
    /* Aborted part-way: the host may still be sending the rest of the image.
     * Those bytes must not be mistaken for a new size header (which would
     * start an erase), so drop input until the line goes quiet. */
    if (new_state == UPD_ERROR && s_bytes_received < s_image_size) s_draining = true;

    s_state = new_state;
    __DMB();
    s_ring_tail = s_ring_head;
    queue_reply(reply);
    try_resume_rx();
}

/* ------------------------------------------------------- ISR: header parse */
static void parse_header_byte(uint8_t b, uint32_t now)
{
    if (s_hdr_len > 0 && (now - s_hdr_tick) > HEADER_TIMEOUT_MS) s_hdr_len = 0;
    s_hdr_tick = now;

#if UPD_USE_MAGIC
    if (s_hdr_len < HDR_MAGIC_LEN) {           /* matching "BOOT" */
        if (b == k_magic[s_hdr_len]) s_hdr[s_hdr_len++] = b;
        else                         s_hdr_len = (b == k_magic[0]) ? 1u : 0u;
        return;
    }
#endif

    s_hdr[s_hdr_len++] = b;                    /* size bytes, little-endian */
    if (s_hdr_len < HDR_LEN) return;

    s_hdr_len = 0;
    const uint8_t *p = &s_hdr[HDR_MAGIC_LEN];
    uint32_t size =  (uint32_t)p[0]
                  | ((uint32_t)p[1] << 8)
                  | ((uint32_t)p[2] << 16)
                  | ((uint32_t)p[3] << 24);

    if (size == 0u || size > UPD_APP_MAX_SIZE) {
        s_bad_header = true;                   /* poll() replies 'E' */
        return;
    }
    s_image_size     = size;
    s_bytes_received = 0;
    s_state          = UPD_ERASE_REQUESTED;    /* flash module takes it from here */
}

/* ======================================================= public: USB ISR */
void usb_update_on_rx(const uint8_t *buf, uint32_t len)
{
    uint32_t now  = HAL_GetTick();
    uint32_t head = s_ring_head;

    if (s_draining) {
        if ((now - s_last_rx_tick) < DRAIN_QUIET_MS) {   /* still the old image */
            s_last_rx_tick = now;
            rearm_or_pause();
            return;
        }
        s_draining = false;                    /* host went quiet: new header */
        s_hdr_len  = 0;
    }

    for (uint32_t i = 0; i < len; i++) {
        upd_state_t st = s_state;
        if (st == UPD_ERASE_REQUESTED || st == UPD_RECEIVING) {
            if (s_bytes_received < s_image_size) {
                s_ring[head & RING_MASK] = buf[i];
                head++;
                s_bytes_received++;
            }
            /* bytes past the declared size are dropped */
        } else {
            parse_header_byte(buf[i], now);
        }
    }

    __DMB();                                   /* data visible before head moves */
    s_ring_head    = head;
    s_last_rx_tick = now;

    rearm_or_pause();
}

/* ===================================================== public: main loop */
void usb_update_poll(void)
{
    if (s_bad_header) {
        s_bad_header = false;
        queue_reply(REPLY_ERROR);
    }

    if (s_state == UPD_RECEIVING && s_bytes_received < s_image_size) {
        /* Read the last-RX time BEFORE the clock. The other order lets the
         * USB ISR store a newer tick in between, making now - last wrap to
         * ~4 billion and firing a false timeout. */
        uint32_t last = s_last_rx_tick;
        uint32_t now  = HAL_GetTick();
        if (s_rx_paused) {
            s_last_rx_tick = now;              /* we're the slow side, not the host */
        } else if ((int32_t)(now - last) > (int32_t)UPD_RX_TIMEOUT_MS) {
            end_transfer(UPD_ERROR, REPLY_ERROR);
        }
    }

    try_resume_rx();
    send_pending_reply();
}

upd_state_t usb_update_state(void)      { return s_state; }
uint32_t    usb_update_image_size(void) { return s_image_size; }

bool usb_update_reply_pending(void)
{
    return (s_reply >= 0) || s_tx_busy;
}

void usb_update_tx_complete(void)
{
    s_tx_busy = false;
}

void usb_update_erase_done(bool ok)
{
    if (s_state != UPD_ERASE_REQUESTED) return;
    if (!ok) { end_transfer(UPD_ERROR, REPLY_ERROR); return; }

    s_last_rx_tick = HAL_GetTick();            /* timeout starts now, not at header */
    s_state = UPD_RECEIVING;
    queue_reply(REPLY_READY);
}

uint32_t usb_update_read(uint8_t *dst, uint32_t max)
{
    if (s_state != UPD_RECEIVING) return 0;    /* never hand out data before erase */

    uint32_t tail = s_ring_tail;
    uint32_t avail = s_ring_head - tail;
    __DMB();                                   /* read head before the data */
    uint32_t n = (avail < max) ? avail : max;

    for (uint32_t i = 0; i < n; i++) dst[i] = s_ring[(tail + i) & RING_MASK];

    __DMB();
    s_ring_tail = tail + n;

    try_resume_rx();                           /* room may have opened up */
    return n;
}

bool usb_update_transfer_complete(void)
{
    return s_state == UPD_RECEIVING
        && s_bytes_received >= s_image_size
        && ring_used() == 0u;
}

void usb_update_write_done(bool ok)
{
    if (s_state != UPD_RECEIVING) return;
    end_transfer(ok ? UPD_DONE : UPD_ERROR, ok ? REPLY_DONE : REPLY_ERROR);
}
