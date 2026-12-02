/* Bit-banged SHT40 protocol. Sources: Sensirion SHT4x datasheet v2, section 4
 * (0_Datasheets/Sensirion_SHT4x.pdf), and NXP UM10204. Change SDA only while SCL is low, except
 * START/STOP; sample SDA while SCL is high. */
#include "sht40.h"

#define ADDR        0x44u   /* SHT40-AD1F address (datasheet table 9). */
/* High-repeatability temperature/humidity measurement (datasheet table 7). */
#define CMD_MEASURE 0xFDu
#define CMD_RESET   0x94u   /* Soft reset (datasheet table 7 and section 4.7). */
/* Exceeds the 8.2 ms maximum conversion time; sht_wait_ms guarantees a minimum wait (datasheet
 * table 4). */
#define MEASURE_MS  9u
#define RESET_MS    1u      /* Maximum soft-reset time (datasheet table 4). */

static bool start(void)
{
    sht_sda(true);
    sht_scl(true);
    if (!sht_sda_in()) return false;
    sht_sda(false);
    sht_scl(false);
    return true;
}

static void stop(void)
{
    sht_sda(false);
    sht_scl(true);
    sht_sda(true);
}

/* Return true only when the slave pulls SDA low for the ninth-clock ACK. */
static bool put_byte(uint8_t b)
{
    bool ack;
    for (int i = 7; i >= 0; i--) {
        sht_sda(((b >> i) & 1u) != 0);
        sht_scl(true);
        sht_scl(false);
    }
    sht_sda(true);
    sht_scl(true);
    ack = !sht_sda_in();
    sht_scl(false);
    return ack;
}

/* ACK requests another byte; NACK terminates the slave transfer after the final byte (datasheet
 * section 4.1). */
static uint8_t get_byte(bool ack)
{
    uint8_t b = 0;
    sht_sda(true);
    for (int i = 0; i < 8; i++) {
        sht_scl(true);
        b = (uint8_t)(b << 1 | (sht_sda_in() ? 1u : 0u));
        sht_scl(false);
    }
    sht_sda(!ack);
    sht_scl(true);
    sht_scl(false);
    sht_sda(true);
    return b;
}

uint8_t sht_crc(uint8_t hi, uint8_t lo)
{
    uint8_t c = 0xFF;
    const uint8_t d[2] = {hi, lo};
    for (int k = 0; k < 2; k++) {
        c = (uint8_t)(c ^ d[k]);
        for (int i = 0; i < 8; i++) {
            bool top = (c & 0x80u) != 0;
            c = (uint8_t)(c << 1);
            if (top) c = (uint8_t)(c ^ 0x31u);
        }
    }
    return c;
}

void sht_recover(void)
{
    sht_sda(true);
    for (int i = 0; i < 9; i++) {
        sht_scl(false);
        sht_scl(true);
    }
    sht_scl(false);
    stop();
    if (start()) {
        (void)(put_byte(ADDR << 1) && put_byte(CMD_RESET));
        stop();
    }
    sht_wait_ms(RESET_MS);
}

/* Datasheet section 4.5: T = -45 + 175*S/65535, RH = -6 + 125*S/65535. Round to hundredths with
 * integer arithmetic; the largest product fits in 32 bits. Clamp humidity to 0..100% as
 * specified. */
static int32_t centi(uint32_t span, uint16_t s) { return (int32_t)((span * s + 32767u) / 65535u); }

bsk_sensor_st_t sht_measure(int32_t *t_c, int32_t *rh_c)
{
    uint8_t d[6];
    bool ack;
    int32_t rh;
    if (!start()) return BSK_SENSOR_BUS;
    ack = put_byte(ADDR << 1) && put_byte(CMD_MEASURE);
    stop();
    if (!ack) return BSK_SENSOR_NACK;
    sht_wait_ms(MEASURE_MS);
    if (!start()) return BSK_SENSOR_BUS;
    if (!put_byte(ADDR << 1 | 1u)) {
        stop();
        return BSK_SENSOR_NACK;
    }
    for (int i = 0; i < 6; i++) d[i] = get_byte(i < 5);
    stop();
    if (sht_crc(d[0], d[1]) != d[2] || sht_crc(d[3], d[4]) != d[5]) return BSK_SENSOR_CRC;
    rh = centi(12500u, (uint16_t)(d[3] << 8 | d[4])) - 600;
    *t_c = centi(17500u, (uint16_t)(d[0] << 8 | d[1])) - 4500;
    *rh_c = rh < 0 ? 0 : rh > 10000 ? 10000 : rh;
    return BSK_SENSOR_OK;
}

void sht_cycle(sht_state_t *s, uint64_t now_us)
{
    int32_t t = 0, rh = 0;
    bsk_sensor_st_t r = sht_measure(&t, &rh);
    if (r != BSK_SENSOR_OK) {
        sht_recover();
        r = sht_measure(&t, &rh);
        if (r != BSK_SENSOR_OK) sht_recover();
    }
    s->st = r;
    if (r != BSK_SENSOR_OK) return;
    s->t_c = t;
    s->rh_c = rh;
    s->at_us = now_us;
}

void sht_judge(const sht_state_t *s, uint64_t now_us, bsk_sensor_t *v)
{
    v->st = s->st;
    v->t_c = v->rh_c = 0;
    if (s->st != BSK_SENSOR_OK) return;
    if (now_us - s->at_us > BSK_SENSOR_STALE_US) {
        v->st = BSK_SENSOR_STALE;
        return;
    }
    v->t_c = s->t_c;
    v->rh_c = s->rh_c;
}
