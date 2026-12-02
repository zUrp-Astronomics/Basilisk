/* The fake SHT40 (contract, sources and what the model fixes: sht40_sim.h; "DS" is the Sensirion SHT4x datasheet v2,
 * 0_Datasheets/Sensirion_SHT4x.pdf). Compiled by 4_Firmware/run.sh into test_sht40 (sim/test/programs.sh).
 *
 * The lines of components/sensor/sht40.h over a sensor seen bit by bit. The bus: SDA is low as soon as one of the
 * three pulls it (the master, the sensor, a short); SCL is the master's (no stretching). The sensor changes SDA only
 * while SCL is low; it reacts only to the master's changes. */
#include "sht40_sim.h"

#include <string.h>

#include "sht40.h"

#define ADDR      0x44u
#define MEAS_US   8200u     /* DS table 4, the maximum at high repeatability */
#define RESET_US  1000u     /* DS table 4 */

typedef enum { M_IDLE, M_RX, M_TX } smode_t;   /* M_IDLE: waits for START (or STOP) */

static struct {
    uint64_t now;
    bool     m_scl, m_sda;     /* what the master holds: true released */
    bool     s_sda;            /* what the sensor holds */
    bool     shorted;
    bool     present;
    smode_t  mode;
    int      bit;              /* M_RX: the byte's bits received (0 to 8), 9 in the acknowledge */
    uint8_t  shift;
    unsigned rx;               /* M_RX: the bytes received since START */
    bool     write;            /* the header received is a write */
    bool     to_tx;            /* read header acknowledged: sending starts at the end of the acknowledge */
    bool     ack;              /* M_RX: what the sensor returns on the ninth clock */
    int      tx_bit;           /* M_TX: the bit sent (7 to 0), -1 the master's acknowledge */
    bool     m_ack;            /* M_TX: the master acknowledged */
    uint8_t  tx[7];            /* a measurement's six bytes, then zeros (sht40_sim.h) */
    unsigned tx_i;
    bool     meas;             /* a measurement started, not yet read */
    uint64_t meas_end, reset_end;
    uint16_t st, srh;
    unsigned bad, bad_word;
    uint8_t  cmds[64];
    size_t   n_cmds;
    unsigned starts;
} g;

/* The DS CRC (§ 4.3), written differently from sht_crc: the remainder of the word, its initial 0xFF added to its first
 * byte, divided by x^8 + x^5 + x^4 + 1 (0x131). */
static uint8_t crc(uint16_t w)
{
    uint32_t r = (uint32_t)(w ^ 0xFF00u) << 8;
    for (int i = 23; i >= 8; i--)
        if (r & (1u << i)) r ^= 0x131u << (i - 8);
    return (uint8_t)r;
}

static bool bus_sda(void) { return g.m_sda && g.s_sda && !g.shorted; }

static void drive_bit(void) { g.s_sda = ((g.tx[g.tx_i] >> g.tx_bit) & 1u) != 0; }

/* The byte received, on the falling edge after its eighth bit: what the sensor does with it, and whether it
 * acknowledges. */
static bool take(uint8_t b)
{
    if (g.rx++ == 0) {                                  /* the header */
        if ((b >> 1) != ADDR || g.now < g.reset_end) return false;
        g.write = (b & 1u) == 0;
        if (g.write) return true;
        if (!g.meas || g.now < g.meas_end) return false; /* busy, or nothing to read */
        g.tx[0] = (uint8_t)(g.st >> 8);
        g.tx[1] = (uint8_t)g.st;
        g.tx[2] = crc(g.st);
        g.tx[3] = (uint8_t)(g.srh >> 8);
        g.tx[4] = (uint8_t)g.srh;
        g.tx[5] = crc(g.srh);
        g.tx[6] = 0;
        if (g.bad) {
            g.tx[g.bad_word ? 5 : 2] = (uint8_t)~g.tx[g.bad_word ? 5 : 2];
            g.bad--;
        }
        g.meas = false;                                 /* read once (DS § 4.1) */
        g.to_tx = true;
        return true;
    }
    if (!g.write || g.rx != 2) return false;            /* one command, one byte */
    if (g.n_cmds < sizeof g.cmds) g.cmds[g.n_cmds] = b;
    g.n_cmds++;
    if (b == 0xFD) {
        g.meas = true;
        g.meas_end = g.now + MEAS_US;
    } else if (b == 0x94) {
        g.meas = false;
        g.reset_end = g.now + RESET_US;
    }
    return true;
}

static void on_start(void)
{
    g.starts++;
    if (!g.present) return;
    g.mode = M_RX;
    g.bit = 0;
    g.shift = 0;
    g.rx = 0;
    g.to_tx = false;
    g.s_sda = true;
}

static void on_stop(void)
{
    g.mode = M_IDLE;
    g.s_sda = true;
}

static void on_rise(bool sda)
{
    if (g.mode == M_RX && g.bit < 8) {
        g.shift = (uint8_t)(g.shift << 1 | (sda ? 1u : 0u));
        g.bit++;
    } else if (g.mode == M_TX && g.tx_bit < 0) {
        g.m_ack = !sda;
    }
}

static void on_fall(void)
{
    if (g.mode == M_RX && g.bit == 8) {                 /* the whole byte: the acknowledge */
        g.ack = take(g.shift);
        g.s_sda = !g.ack;
        g.bit = 9;
    } else if (g.mode == M_RX && g.bit == 9) {          /* the end of the acknowledge */
        g.s_sda = true;
        if (!g.ack) {
            g.mode = M_IDLE;
        } else if (g.to_tx) {
            g.mode = M_TX;
            g.tx_i = 0;
            g.tx_bit = 7;
            drive_bit();
        } else {
            g.bit = 0;
            g.shift = 0;
        }
    } else if (g.mode == M_TX && g.tx_bit > 0) {
        g.tx_bit--;
        drive_bit();
    } else if (g.mode == M_TX && g.tx_bit == 0) {       /* the master's acknowledge */
        g.tx_bit = -1;
        g.s_sda = true;
    } else if (g.mode == M_TX) {                        /* after it: the next byte, or the end */
        if (g.m_ack) {
            if (g.tx_i + 1 < sizeof g.tx) g.tx_i++;
            g.tx_bit = 7;
            drive_bit();
        } else {
            g.mode = M_IDLE;
            g.s_sda = true;
        }
    }
}

/* The master changes a line: START and STOP first (SDA changes, SCL high), then the SCL edges. */
static void master(bool scl, bool sda)
{
    bool o_scl = g.m_scl, o_sda = bus_sda(), n_sda;
    g.m_scl = scl;
    g.m_sda = sda;
    n_sda = bus_sda();
    if (o_scl && scl && o_sda != n_sda) {
        if (n_sda) on_stop();
        else on_start();
        return;
    }
    if (!g.present) return;
    if (!o_scl && scl) on_rise(n_sda);
    else if (o_scl && !scl) on_fall();
}

/* ─────────────────────────── the lines of sht40.h ─────────────────────────── */

void sht_scl(bool high) { master(high, g.m_sda); }
void sht_sda(bool high) { master(g.m_scl, high); }
bool sht_sda_in(void) { return bus_sda(); }
void sht_wait_ms(uint32_t ms) { g.now += (uint64_t)ms * 1000u; }

/* ─────────────────────────── the bench ─────────────────────────── */

void sht40_sim_reset(void)
{
    memset(&g, 0, sizeof g);
    g.m_scl = g.m_sda = g.s_sda = true;
    g.present = true;
}

uint64_t sht40_sim_now_us(void) { return g.now; }

void sht40_sim_present(bool on)
{
    g.present = on;
    g.mode = M_IDLE;
    g.s_sda = true;
}

void sht40_sim_signals(uint16_t st, uint16_t srh)
{
    g.st = st;
    g.srh = srh;
}

void sht40_sim_bad_crc(unsigned n, unsigned word)
{
    g.bad = n;
    g.bad_word = word;
}

void sht40_sim_stuck(void)
{
    g.mode = M_TX;
    g.tx[0] = 0x00;
    g.tx_i = 0;
    g.tx_bit = 7;
    drive_bit();
}

void sht40_sim_short(bool on) { g.shorted = on; }

size_t sht40_sim_cmds(uint8_t *out, size_t n)
{
    size_t k = g.n_cmds < sizeof g.cmds ? g.n_cmds : sizeof g.cmds;
    memcpy(out, g.cmds, k < n ? k : n);
    return g.n_cmds;
}

unsigned sht40_sim_starts(void) { return g.starts; }

bool sht40_sim_sda(void) { return bus_sda(); }
bool sht40_sim_scl(void) { return g.m_scl; }
