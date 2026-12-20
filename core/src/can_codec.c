/* can_codec.c - see can_codec.h and docs/can-protocol.md */
#include "cluster/can_codec.h"

#include <string.h>

static void put_u16le(uint8_t *p, uint16_t v)
{
    p[0] = (uint8_t)(v & 0xFFu);
    p[1] = (uint8_t)(v >> 8);
}

static uint16_t get_u16le(const uint8_t *p)
{
    return (uint16_t)((uint16_t)p[0] | (uint16_t)((uint16_t)p[1] << 8));
}

const char *cl_decode_result_str(cl_decode_result_t r)
{
    switch (r) {
    case CL_DEC_OK: return "ok";
    case CL_DEC_WRONG_ID: return "wrong_id";
    case CL_DEC_BAD_DLC: return "bad_dlc";
    case CL_DEC_BAD_CRC: return "bad_crc";
    case CL_DEC_BAD_VALUE: return "bad_value";
    }
    return "unknown";
}

uint8_t cl_crc8_j1850(const uint8_t *data, size_t len)
{
    uint8_t crc = 0xFFu;
    for (size_t i = 0; i < len; i++) {
        crc ^= data[i];
        for (int b = 0; b < 8; b++) {
            if (crc & 0x80u) {
                crc = (uint8_t)((uint8_t)(crc << 1) ^ 0x1Du);
            } else {
                crc = (uint8_t)(crc << 1);
            }
        }
    }
    return (uint8_t)(crc ^ 0xFFu);
}

uint8_t cl_msg_crc(uint32_t id, const uint8_t data[7])
{
    uint8_t buf[8];
    buf[0] = (uint8_t)(id & 0xFFu);
    memcpy(&buf[1], data, 7);
    return cl_crc8_j1850(buf, sizeof buf);
}

static void finalize(cl_can_frame_t *f, uint32_t id, uint8_t counter)
{
    f->id = id;
    f->dlc = CL_CAN_DLC;
    f->data[6] = (uint8_t)(counter & 0x0Fu);
    f->data[7] = cl_msg_crc(id, f->data);
}

static cl_decode_result_t check_frame(const cl_can_frame_t *f, uint32_t id)
{
    if (f->id != id) {
        return CL_DEC_WRONG_ID;
    }
    if (f->dlc != CL_CAN_DLC) {
        return CL_DEC_BAD_DLC;
    }
    if (cl_msg_crc(id, f->data) != f->data[7]) {
        return CL_DEC_BAD_CRC;
    }
    if (f->data[6] & 0xF0u) { /* reserved upper nibble of counter byte */
        return CL_DEC_BAD_VALUE;
    }
    return CL_DEC_OK;
}

/* ---- ECU_POWERTRAIN ---------------------------------------------------------- */
#define ECU_FLAG_MIL     0x01u
#define ECU_FLAG_RUNNING 0x02u
#define ECU_FLAG_RESERVED 0xFCu

void cl_encode_ecu_powertrain(const cl_ecu_powertrain_t *m, cl_can_frame_t *f)
{
    memset(f, 0, sizeof *f);
    put_u16le(&f->data[0], m->engine_speed_qrpm);
    put_u16le(&f->data[2], m->vehicle_speed_ckph);
    f->data[4] = m->coolant_raw;
    f->data[5] = (uint8_t)((m->mil_request ? ECU_FLAG_MIL : 0u) |
                           (m->engine_running ? ECU_FLAG_RUNNING : 0u));
    finalize(f, CL_CAN_ID_ECU_POWERTRAIN, m->alive_counter);
}

cl_decode_result_t cl_decode_ecu_powertrain(const cl_can_frame_t *f, cl_ecu_powertrain_t *m)
{
    cl_decode_result_t r = check_frame(f, CL_CAN_ID_ECU_POWERTRAIN);
    if (r != CL_DEC_OK) {
        return r;
    }
    const uint16_t rpm = get_u16le(&f->data[0]);
    const uint16_t spd = get_u16le(&f->data[2]);
    const uint8_t cool = f->data[4];
    if ((f->data[5] & ECU_FLAG_RESERVED) != 0u ||
        (rpm != CL_U16_INVALID && rpm > CL_ENGINE_SPEED_MAX_QRPM) ||
        (spd != CL_U16_INVALID && spd > CL_VEHICLE_SPEED_MAX_CKPH) ||
        (cool != CL_U8_INVALID && cool > CL_COOLANT_MAX_RAW)) {
        return CL_DEC_BAD_VALUE;
    }
    m->engine_speed_qrpm = rpm;
    m->vehicle_speed_ckph = spd;
    m->coolant_raw = cool;
    m->mil_request = (f->data[5] & ECU_FLAG_MIL) != 0u;
    m->engine_running = (f->data[5] & ECU_FLAG_RUNNING) != 0u;
    m->alive_counter = (uint8_t)(f->data[6] & 0x0Fu);
    return CL_DEC_OK;
}

/* ---- CLUSTER_GAUGES ---------------------------------------------------------- */
void cl_encode_cluster_gauges(const cl_cluster_gauges_t *m, cl_can_frame_t *f)
{
    memset(f, 0, sizeof *f);
    put_u16le(&f->data[0], m->vehicle_speed_ckph);
    put_u16le(&f->data[2], m->engine_speed_rpm);
    f->data[4] = m->coolant_raw;
    f->data[5] = (uint8_t)(m->status & (uint8_t)~CL_GAUGES_STATUS_RESERVED);
    finalize(f, CL_CAN_ID_CLUSTER_GAUGES, m->alive_counter);
}

cl_decode_result_t cl_decode_cluster_gauges(const cl_can_frame_t *f, cl_cluster_gauges_t *m)
{
    cl_decode_result_t r = check_frame(f, CL_CAN_ID_CLUSTER_GAUGES);
    if (r != CL_DEC_OK) {
        return r;
    }
    const uint16_t spd = get_u16le(&f->data[0]);
    const uint16_t rpm = get_u16le(&f->data[2]);
    const uint8_t cool = f->data[4];
    if ((f->data[5] & CL_GAUGES_STATUS_RESERVED) != 0u ||
        (spd != CL_U16_INVALID && spd > CL_VEHICLE_SPEED_MAX_CKPH) ||
        (rpm != CL_U16_INVALID && rpm > CL_ENGINE_SPEED_MAX_RPM) ||
        (cool != CL_U8_INVALID && cool > CL_COOLANT_MAX_RAW)) {
        return CL_DEC_BAD_VALUE;
    }
    m->vehicle_speed_ckph = spd;
    m->engine_speed_rpm = rpm;
    m->coolant_raw = cool;
    m->status = f->data[5];
    m->alive_counter = (uint8_t)(f->data[6] & 0x0Fu);
    return CL_DEC_OK;
}

/* ---- CLUSTER_TELLTALES --------------------------------------------------------- */
#define TT0_TURN_LEFT  0x01u
#define TT0_TURN_RIGHT 0x02u
#define TT0_HIGH_BEAM  0x04u
#define TT0_LOW_BEAM   0x08u
#define TT0_HAZARD     0x10u
#define TT0_MIL        0x20u
#define TT0_ECU_FAULT  0x40u
#define TT0_INPUT_FAULT 0x80u

#define TT1_TURN_REQ_MASK 0x03u
#define TT1_FLASH_PASS    0x04u
#define TT1_IGNITION      0x08u
#define TT1_RESERVED      0xF0u

void cl_encode_cluster_telltales(const cl_cluster_telltales_t *m, cl_can_frame_t *f)
{
    memset(f, 0, sizeof *f);
    f->data[0] = (uint8_t)((m->turn_left_lamp ? TT0_TURN_LEFT : 0u) |
                           (m->turn_right_lamp ? TT0_TURN_RIGHT : 0u) |
                           (m->high_beam ? TT0_HIGH_BEAM : 0u) |
                           (m->low_beam ? TT0_LOW_BEAM : 0u) |
                           (m->hazard_active ? TT0_HAZARD : 0u) |
                           (m->mil ? TT0_MIL : 0u) |
                           (m->ecu_comm_fault ? TT0_ECU_FAULT : 0u) |
                           (m->input_fault ? TT0_INPUT_FAULT : 0u));
    f->data[1] = (uint8_t)((m->turn_request & TT1_TURN_REQ_MASK) |
                           (m->flash_to_pass ? TT1_FLASH_PASS : 0u) |
                           (m->ignition_on ? TT1_IGNITION : 0u));
    f->data[2] = (uint8_t)(m->core_mode & 0x03u);
    finalize(f, CL_CAN_ID_CLUSTER_TELLTALES, m->alive_counter);
}

cl_decode_result_t cl_decode_cluster_telltales(const cl_can_frame_t *f, cl_cluster_telltales_t *m)
{
    cl_decode_result_t r = check_frame(f, CL_CAN_ID_CLUSTER_TELLTALES);
    if (r != CL_DEC_OK) {
        return r;
    }
    if ((f->data[1] & TT1_RESERVED) != 0u || f->data[2] > (uint8_t)CL_MODE_FAULT ||
        f->data[3] != 0u || f->data[4] != 0u || f->data[5] != 0u) {
        return CL_DEC_BAD_VALUE;
    }
    const uint8_t b0 = f->data[0];
    m->turn_left_lamp = (b0 & TT0_TURN_LEFT) != 0u;
    m->turn_right_lamp = (b0 & TT0_TURN_RIGHT) != 0u;
    m->high_beam = (b0 & TT0_HIGH_BEAM) != 0u;
    m->low_beam = (b0 & TT0_LOW_BEAM) != 0u;
    m->hazard_active = (b0 & TT0_HAZARD) != 0u;
    m->mil = (b0 & TT0_MIL) != 0u;
    m->ecu_comm_fault = (b0 & TT0_ECU_FAULT) != 0u;
    m->input_fault = (b0 & TT0_INPUT_FAULT) != 0u;
    m->turn_request = (uint8_t)(f->data[1] & TT1_TURN_REQ_MASK);
    m->flash_to_pass = (f->data[1] & TT1_FLASH_PASS) != 0u;
    m->ignition_on = (f->data[1] & TT1_IGNITION) != 0u;
    m->core_mode = f->data[2];
    m->alive_counter = (uint8_t)(f->data[6] & 0x0Fu);
    return CL_DEC_OK;
}

bool cl_telltales_differ(const cl_cluster_telltales_t *a, const cl_cluster_telltales_t *b)
{
    return a->turn_left_lamp != b->turn_left_lamp || a->turn_right_lamp != b->turn_right_lamp ||
           a->high_beam != b->high_beam || a->low_beam != b->low_beam ||
           a->hazard_active != b->hazard_active || a->mil != b->mil ||
           a->ecu_comm_fault != b->ecu_comm_fault || a->input_fault != b->input_fault ||
           a->turn_request != b->turn_request || a->flash_to_pass != b->flash_to_pass ||
           a->ignition_on != b->ignition_on || a->core_mode != b->core_mode;
}
