/* The bytes the fake 135 copies from the traces of a real Samyang AF 135 F1.8 FE (firmware 1.05,
 * 4_Firmware/traces/sy135-2026-09-20-*.txt), with their line: a closed table, read by lens135.c; each template is
 * re-read on its line by sources135_verify().
 *
 * Every byte the fake 135 emits has a source, and exactly one of three:
 *   1. a cited trace line of traces/sy135-2026-09-20-*.txt: the templates of this file;
 *   2. a value that 7_Docs/E-Mount/samyang.md or protocol.md publishes: in lens135.c, next to its use, with its
 *      section;
 *   3. a computed field that samyang.md or protocol.md describes: in lens135.c, the section cited.
 * No byte is copied from an image of the lens firmware. A value the lens takes from its firmware without the doc
 * publishing it is neutral (zero) and said so, at its use.
 * A template is a complete frame as written on its line (F0 … 55), fragments included for the reply to 0x08
 * (four lines). The fake 135 keeps only its sub-messages; the header (class, sequence) and the checksum are
 * recomputed (source 3, protocol.md § 3). */
#ifndef SOURCES135_H
#define SOURCES135_H

#include <stddef.h>
#include <stdint.h>

typedef enum {
    SRC_R01,      /* reply to 0x01 */
    SRC_R07,      /* reply to 0x07 */
    SRC_R08,      /* reply to 0x08, 202 bytes, four fragments */
    SRC_R09,      /* reply to 0x09 */
    SRC_R0B,      /* reply to 0x0B (offset 0 is the echo of the request, computed) */
    SRC_R0D,      /* reply to 0x0D */
    SRC_R10,      /* end of homing */
    SRC_R40_V,    /* 'V': version 1.05, traced; wins over the 01 06 of the static analysis of 1.06 (samyang.md § 1.1) */
    SRC_T05,      /* 0x05, layout of the board's mask, Custom switch on M1 */
    SRC_T06,      /* 0x06, layout of the board's mask */
    /* Controls only: the fake 135 builds these replies (sources 2 and 3) or echoes them, and the sources test
     * checks that the construction gives back these traced bytes. */
    SRC_R0A,      /* echo of 0x0A */
    SRC_R40_M,    /* 'M' 00 */
    SRC_R40_FA,   /* 'F' FA (position 14623) */
    SRC_R40_FB,   /* 'F' FB, end of move */
    SRC_N
} src_id_t;

typedef struct {
    const char *name;
    const char *file;       /* file name under traces/ */
    int         line[4];    /* line of each fragment */
    const char *hex[4];     /* the fragment, as written on its line */
} src_trace_t;

extern const src_trace_t g_src135[SRC_N];

/* Bytes of the template's frame (fragments end to end). Returns their count, 0 if unreadable. */
size_t sources135_frame(src_id_t id, uint8_t *out, size_t cap);

/* Sub-messages of the template (no header nor trailer). Returns their count, 0 if the frame is invalid. */
size_t sources135_msg(src_id_t id, uint8_t *out, size_t cap);

/* Re-reads each cited line in `dir` (traces/): the fragment must be there, aligned on whole bytes, and the
 * reassembled frame must be valid. Returns the number of gaps (printed). */
int sources135_verify(const char *dir);

#endif
