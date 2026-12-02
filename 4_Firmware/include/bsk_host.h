/* HOST translates PROTOCOL.md into SESSION commands and status reads. Call line/later/observe on
 * the session task; host_usb exchanges framed input and replies through a mailbox. */
#ifndef BSK_HOST_H
#define BSK_HOST_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* Required caller buffer capacity. Changes to response fields must continue to fit this bound,
 * including DEBUG. */
#define BSK_HOST_REPLY_MAX 1536u

/* version is PROJECT_VER from the root CMakeLists.txt, returned unchanged by v. reset names the
 * last board reset cause for DEBUG and x. Both strings must live for the board lifetime.
 * clock_us returns uptime in microseconds; x reports it in milliseconds. */
void bsk_host_init(const char *version, const char *reset, uint64_t (*clock_us)(void));

/* Call after each bsk_session_step on the same task to consume acknowledgements and refresh
 * cached status, including last_op, move_rc and sensor validity. bsk_host_line also consumes
 * acknowledgements from commands it submits. */
void bsk_host_observe(void);

/* Process a transport-framed line without its newline or Moonlite # terminator. Write the
 * response to out and return the exact suffix: newline for Basilisk/Pinefeat, an empty string
 * for Moonlite replies, NULL for no output, BSK_HOST_LATER for pending Custom, stop or
 * mark-storage completion, or BSK_HOST_DUMP for CAPTURE DUMP (out is then the dump's head line).
 * The transport must not add a terminator of its own. cap must be at least BSK_HOST_REPLY_MAX. */
const char *bsk_host_line(const char *line, char *out, size_t cap);

/* BSK_HOST_LATER is compared by address. While the reply is pending, emit nothing and submit no
 * other line; call bsk_host_later after each bsk_host_observe. It returns BSK_HOST_LATER while the
 * operation runs, then writes the reply to out and returns its newline suffix. Completion
 * requires continued session service. */
extern const char BSK_HOST_LATER[];
const char *bsk_host_later(char *out, size_t cap);

/* The write callback of bsk_host_dump, and the dump itself.
 * CAPTURE DUMP, after bsk_host_line returned BSK_HOST_DUMP (compared by address): a newline first
 * if nl (the previous text line went out cut), then head and its newline, the recording and the
 * end line, all written in full through write. write takes what the reader accepts now of the n
 * bytes of b and returns that count, possibly 0; the rest is offered again until done, so nothing
 * is lost and a stalled reader stalls the dump. The transport calls it on its own task with
 * nothing else written in between; SESSION submits no line until it returns, and the stopped
 * recording does not change (bsk_journal.h). */
typedef size_t (*bsk_host_write_t)(const char *b, size_t n, void *ctx);
extern const char BSK_HOST_DUMP[];
void bsk_host_dump(bool nl, const char *head, bsk_host_write_t write, void *ctx);

/* Minimum free task stack since boot, in bytes on ESP-IDF, reported by DEBUG. bsk_host_line
 * reads these on the session task; host_usb.c supplies the board implementation. */
typedef struct {
    uint32_t session, phy, usb_rx, store, journal, sensor;
} bsk_host_stacks_t;
void bsk_host_stacks(bsk_host_stacks_t *s);

/* Free heap now and minimum free heap since boot, in bytes, reported by DEBUG. Called and
 * supplied like bsk_host_stacks. */
typedef struct {
    uint32_t free_now, free_min;
} bsk_host_heap_t;
void bsk_host_heap(bsk_host_heap_t *m);

/* Board entry points used by app_main: bsk_host_usb_init starts the USB and journal transport
 * tasks; bsk_host_usb_service serves pending input on each session-loop iteration. */
void bsk_host_usb_init(void);
void bsk_host_usb_service(void);

#endif
