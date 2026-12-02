/* Shared command, acknowledgement and status vocabulary between HOST and SESSION. Commands are
 * submitted synchronously on the session task; accepted operations may finish asynchronously.
 * Wire decoding remains below this interface. */
#ifndef BSK_CONTRACT_H
#define BSK_CONTRACT_H

#include <stdbool.h>
#include <stdint.h>

#include "bsk_err.h"

/* SESSION lifecycle states, published in bsk_status_t.session_state. */
typedef enum {
    SESSION_OFF,
    SESSION_POWERING,
    SESSION_IDENTIFYING,
    SESSION_HOMING,
    SESSION_RESTORING,
    SESSION_READY,
    SESSION_RECOVERING,
    SESSION_FAULT,
} bsk_session_state_t;

/* MOTION states, published in bsk_status_t.motion_state. */
typedef enum {
    MOTION_IDLE,
    MOTION_PLANNING,
    MOTION_COMMANDED,
    MOTION_MOVING,
    MOTION_SETTLING,
    MOTION_ARRIVED,
    MOTION_STALLED,
    MOTION_ABORTED,
} bsk_motion_state_t;

/* Capability bit assignments are stable; bits 1, 2 and 4 are intentionally unused. */
/* A valid aperture range has been decoded from 0x08; the current value may still be unknown. */
#define CAP_APERTURE          (1u << 0)
/* A sufficiently long 0x06 has been decoded and has not gone stale; tightened limits may still
 * be invalid. */
#define CAP_LIMITS_REPORTED   (1u << 3)

/* Append new commands to preserve existing enum values. */
typedef enum {
    /* Manual p1: power, identify, home and restore. Normal startup is automatic. */
    CMD_ATTACH,
    /* Manual p0: abandon the session and power down; does not wait for a confirmed stop. */
    CMD_DETACH,
    /* Reserved enum value; homing is part of startup, not a submitted command. */
    CMD_HOME,
    CMD_FOCUS_GOTO,      /* Absolute position in lens steps. */
    CMD_FOCUS_MOVE,      /* Relative displacement in lens steps. */
    /* May interrupt an operation or automatic mark restore, but not startup or driver homing;
     * those return E_BUSY. */
    CMD_FOCUS_STOP,
    CMD_APERTURE_SET,    /* Sony aperture code; see BSK_AP_CODE_MIN/MAX and CAP_APERTURE. */
    CMD_CLEAR_FAULT,
    CMD_CLEAR_MARK,      /* Available in READY. */
    /* Store the current position or arg in lens steps. Requires READY and valid 0x06 bounds.
     * HOST only submits the current-position form. */
    CMD_SET_MARK,
    CMD_RING_SET,        /* Reserved enum value; the lens switch determines the ring role. */
    /* Samyang AF 135 Custom-switch flash configuration, a lens write admitted for this model only
     * (bench_core.c). Negative arg reads; otherwise pack M1 in the upper nibble and M2 in the
     * lower, each 0 (aperture), 1 (AF) or 2 (MF). Requires READY and the recognized 135;
     * bsk_session_custom_data exposes the completed reply. */
    CMD_LENS_CUSTOM,
} bsk_cmd_op_t;

/* CMD_SET_MARK sentinel for the current position. INT32_MIN leaves the entire unsigned 16-bit
 * wire position domain available for explicit targets. */
#define BSK_MARK_HERE INT32_MIN

/* Supported Sony aperture codes, 256 * (Av + 16), spanning f/0.5 through f/256 inclusive. Reject
 * 0x08 ranges outside this domain or with reversed endpoints. An out-of-domain readback is
 * unknown (zero). SESSION publishes validated codes or zero so consumers need not repeat
 * validation. */
#define BSK_AP_CODE_MIN 0x0E00u
#define BSK_AP_CODE_MAX 0x2000u

/* Focus bounds are reported limits tightened inward by five steps. limits_valid requires a
 * nonempty interval within 0..65535; invalid bounds publish zero. Position decoding is
 * independent. Motion/mark targets require membership in valid bounds (E_LIMIT). Aperture limits
 * have no added margin. */

/* Reserved sequence for barrel-button goto commands; HOST observes their completion like its
 * own. HOST sequences run from 1 through UINT32_MAX and wrap to 1, skipping zero. */
#define BSK_SEQ_BOARD 0u

/* A command submitted to bsk_session_command; arg depends on op (above). */
typedef struct {
    uint32_t     seq;    /* Command correlation; BSK_SEQ_BOARD identifies barrel-button gotos. */
    bsk_cmd_op_t op;
    int32_t      arg;
} bsk_cmd_t;

/* A rejected command receives one final ACK_REJECTED. An accepted command receives ACK_ACCEPTED,
 * then ACK_COMPLETED or ACK_FAILED. */
typedef enum { ACK_ACCEPTED, ACK_REJECTED, ACK_COMPLETED, ACK_FAILED } bsk_ack_result_t;

/* One acknowledgement, read with bsk_session_ack; reason is E_OK unless the result is a
 * rejection or a failure. */
typedef struct {
    uint32_t         seq;     /* Echo of the command sequence. */
    bsk_ack_result_t result;
    bsk_err_t        reason;
} bsk_ack_t;

/* Ring role stays unknown until switch data is available. */
typedef enum { RING_UNKNOWN, RING_FOCUS, RING_APERTURE } bsk_ring_t;

/* A switch or setting the lens may not have reported yet. */
typedef enum { BSK_UNKNOWN, BSK_NO, BSK_YES } bsk_tristate_t;

/* Lens-name capacity including NUL: the board reads at most 64 name bytes from the lens (0x3F;
 * lens_rx.c derives NAME_MAX from it). Every copy of the name (lens_rx.h, HOST) sizes itself here. */
#define BSK_LENS_NAME_SIZE 65

/* Status snapshot copied by bsk_session_status. */
typedef struct {
    uint8_t  session_state;  /* bsk_session_state_t. */
    uint8_t  motion_state;   /* bsk_motion_state_t. */
    /* Shared motion predicate for HOST e; may include an accepted goto still waiting for stop. */
    bool     moving;
    /* Manual OFF hold suppresses automatic D2 startup until CMD_ATTACH. Meaningful only in OFF. */
    bool     held;

    bool     position_valid; /* READY with a current decoded 0x06 position. */
    int32_t  focus_position; /* Position reported by the lens, in lens steps. */
    bool     limits_valid;   /* Valid tightened 0x06 bounds; not restricted to READY. */
    /* Tightened 0x06 bounds, or zero when limits_valid is false. */
    int32_t  focus_min, focus_max;

    /* Sony aperture code within BSK_AP_CODE_MIN/MAX, or zero if unknown. */
    uint16_t aperture_current;
    uint16_t aperture_min, aperture_max;   /* Validated range with CAP_APERTURE, otherwise zero. */

    uint32_t lens_id_product;
    char     lens_name[BSK_LENS_NAME_SIZE];   /* Name supplied by the lens; empty when not supplied. */
    uint32_t capabilities;           /* CAP_* bitfield. */

    /* A committed mark for the current lens and focal length; never a pending write. */
    bool     mark_valid;
    int32_t  mark_position;          /* Lens steps; meaningful only when mark_valid is true. */

    bsk_err_t last_error;

    uint8_t  ring;                   /* bsk_ring_t, determined by the switch. */
    /* bsk_tristate_t: MF/AF switch state, unknown without a recognized current value. */
    uint8_t  mf;
    /* bsk_tristate_t: stabilization enabled, unknown without current data. */
    uint8_t  oss;

    /* Committed user mark actions, modulo 2^16 across sessions. Reloads/key changes do not
     * count. LED needs these counters to distinguish repeated actions from passive mark
     * publication. */
    uint16_t mark_sets;
    uint16_t mark_clears;

    /* Unconfirmed tracked HOST/button stops, modulo 2^16 across sessions; HOST observes changes
     * for g/unconfirmed. Restoration stops are excluded. */
    uint16_t stop_unconfirmed;
} bsk_status_t;

#endif
