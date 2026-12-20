/*
 * can_codec.h - Encode/decode of the bench instrument-cluster CAN messages.
 *
 * The authoritative definition of every identifier, signal, unit, byte order
 * and timing value is docs/can-protocol.md. Keep the two in sync.
 *
 * This module is pure C99 with no OS dependencies so it can be shared by the
 * core, the bench tools and the Qt display (which links it as a C library).
 */
#ifndef CLUSTER_CAN_CODEC_H
#define CLUSTER_CAN_CODEC_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* ---- Identifiers (11-bit standard frames) -------------------------------- */
#define CL_CAN_ID_ECU_POWERTRAIN    0x0C0u /* ECU -> core, 20 ms           */
#define CL_CAN_ID_CLUSTER_GAUGES    0x310u /* core -> display, 20 ms       */
#define CL_CAN_ID_CLUSTER_TELLTALES 0x311u /* core -> display, 100 ms + on change */

#define CL_CAN_DLC 8u

/* ---- Timing (milliseconds) ---------------------------------------------- */
#define CL_ECU_POWERTRAIN_CYCLE_MS    20u
#define CL_ECU_POWERTRAIN_TIMEOUT_MS  100u /* 5 missed cycles             */
#define CL_GAUGES_CYCLE_MS            20u
#define CL_GAUGES_TIMEOUT_MS          100u
#define CL_TELLTALES_CYCLE_MS         100u
#define CL_TELLTALES_MIN_GAP_MS       10u  /* min spacing for on-change TX */
#define CL_TELLTALES_TIMEOUT_MS       300u
#define CL_STARTUP_GRACE_MS           500u

/* ---- Sentinels ----------------------------------------------------------- */
#define CL_U16_INVALID 0xFFFFu
#define CL_U8_INVALID  0xFFu

/* Physical limits (raw units) */
#define CL_VEHICLE_SPEED_MAX_CKPH  40000u /* 400.00 km/h                 */
#define CL_ENGINE_SPEED_MAX_QRPM   60000u /* 15000.00 rpm in 0.25 rpm   */
#define CL_ENGINE_SPEED_MAX_RPM    15000u
#define CL_COOLANT_MAX_RAW         215u   /* 175 degC (offset -40)      */
#define CL_COOLANT_OFFSET_C        40

/* ---- Generic frame -------------------------------------------------------- */
typedef struct {
    uint32_t id;     /* 11-bit identifier                                   */
    uint8_t dlc;     /* 0..8                                               */
    uint8_t data[8];
} cl_can_frame_t;

typedef enum {
    CL_DEC_OK = 0,
    CL_DEC_WRONG_ID,
    CL_DEC_BAD_DLC,
    CL_DEC_BAD_CRC,
    CL_DEC_BAD_VALUE /* reserved bits set or signal out of range */
} cl_decode_result_t;

const char *cl_decode_result_str(cl_decode_result_t r);

/* ---- ECU_POWERTRAIN (0x0C0) --------------------------------------------- */
typedef struct {
    uint16_t engine_speed_qrpm;  /* 0.25 rpm/bit, CL_U16_INVALID = invalid  */
    uint16_t vehicle_speed_ckph; /* 0.01 km/h/bit, CL_U16_INVALID = invalid */
    uint8_t coolant_raw;         /* degC + 40, CL_U8_INVALID = invalid     */
    bool mil_request;            /* malfunction indicator lamp request     */
    bool engine_running;
    uint8_t alive_counter;       /* 0..15                                  */
} cl_ecu_powertrain_t;

/* ---- CLUSTER_GAUGES (0x310) --------------------------------------------- */
#define CL_GAUGES_STATUS_ECU_TIMEOUT 0x01u /* no valid ECU data           */
#define CL_GAUGES_STATUS_ECU_ERRORS  0x02u /* recent CRC/counter errors   */
#define CL_GAUGES_STATUS_RESERVED    0xFCu

typedef struct {
    uint16_t vehicle_speed_ckph; /* 0.01 km/h/bit, CL_U16_INVALID = invalid */
    uint16_t engine_speed_rpm;   /* 1 rpm/bit, CL_U16_INVALID = invalid     */
    uint8_t coolant_raw;         /* degC + 40, CL_U8_INVALID = invalid     */
    uint8_t status;              /* CL_GAUGES_STATUS_* bits                */
    uint8_t alive_counter;       /* 0..15                                  */
} cl_cluster_gauges_t;

/* ---- CLUSTER_TELLTALES (0x311) ------------------------------------------ */
typedef enum {
    CL_TURN_REQ_OFF = 0,
    CL_TURN_REQ_LEFT = 1,
    CL_TURN_REQ_RIGHT = 2,
    CL_TURN_REQ_HAZARD = 3
} cl_turn_request_t;

typedef enum {
    CL_MODE_INIT = 0,
    CL_MODE_RUN = 1,
    CL_MODE_DEGRADED = 2,
    CL_MODE_FAULT = 3
} cl_core_mode_t;

typedef struct {
    bool turn_left_lamp;   /* current blink phase, lamp lit              */
    bool turn_right_lamp;
    bool high_beam;
    bool low_beam;
    bool hazard_active;
    bool mil;
    bool ecu_comm_fault;
    bool input_fault;
    uint8_t turn_request;  /* cl_turn_request_t                          */
    bool flash_to_pass;
    bool ignition_on;
    uint8_t core_mode;     /* cl_core_mode_t                             */
    uint8_t alive_counter; /* 0..15                                      */
} cl_cluster_telltales_t;

/* ---- API ------------------------------------------------------------------ */

/* CRC-8 SAE J1850: poly 0x1D, init 0xFF, final XOR 0xFF, not reflected.
 * Check value for ASCII "123456789" is 0x4B. */
uint8_t cl_crc8_j1850(const uint8_t *data, size_t len);

/* Message CRC: J1850 CRC over [low byte of CAN ID, data[0..6]]. */
uint8_t cl_msg_crc(uint32_t id, const uint8_t data[7]);

void cl_encode_ecu_powertrain(const cl_ecu_powertrain_t *m, cl_can_frame_t *f);
cl_decode_result_t cl_decode_ecu_powertrain(const cl_can_frame_t *f, cl_ecu_powertrain_t *m);

void cl_encode_cluster_gauges(const cl_cluster_gauges_t *m, cl_can_frame_t *f);
cl_decode_result_t cl_decode_cluster_gauges(const cl_can_frame_t *f, cl_cluster_gauges_t *m);

void cl_encode_cluster_telltales(const cl_cluster_telltales_t *m, cl_can_frame_t *f);
cl_decode_result_t cl_decode_cluster_telltales(const cl_can_frame_t *f, cl_cluster_telltales_t *m);

/* Returns true if two telltale messages differ in any signal other than the
 * alive counter (used for on-change transmission). */
bool cl_telltales_differ(const cl_cluster_telltales_t *a, const cl_cluster_telltales_t *b);

/* Alive-counter delta (0..15) from prev to next, modulo 16. */
static inline uint8_t cl_counter_delta(uint8_t prev, uint8_t next)
{
    return (uint8_t)((uint8_t)(next - prev) & 0x0Fu);
}

#ifdef __cplusplus
}
#endif

#endif /* CLUSTER_CAN_CODEC_H */
