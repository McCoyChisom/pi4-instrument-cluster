#!/usr/bin/env python3
"""Checks tests/canoe/cluster_bench.dbc against the cluster's own C codec.

Builds core/src/can_codec.c as a shared library, encodes random messages with
it, and checks that cantools decodes the same raw signal values from those
bytes and encodes the same bytes back. Needs a C compiler and cantools
(pip install cantools). Exits 77 (skip) when cantools is missing.

Usage: python3 tests/canoe/check_dbc.py
"""
import ctypes
import os
import random
import subprocess
import sys
import tempfile

try:
    import cantools
except ImportError:
    print("SKIP: cantools is not installed (pip install cantools)")
    sys.exit(77)

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(os.path.dirname(HERE))
DBC = os.path.join(HERE, "cluster_bench.dbc")


class Frame(ctypes.Structure):
    _fields_ = [("id", ctypes.c_uint32), ("dlc", ctypes.c_uint8), ("data", ctypes.c_uint8 * 8)]


class Ecu(ctypes.Structure):
    _fields_ = [("engine_speed_qrpm", ctypes.c_uint16), ("vehicle_speed_ckph", ctypes.c_uint16),
                ("coolant_raw", ctypes.c_uint8), ("mil_request", ctypes.c_bool),
                ("engine_running", ctypes.c_bool), ("alive_counter", ctypes.c_uint8)]


class Gauges(ctypes.Structure):
    _fields_ = [("vehicle_speed_ckph", ctypes.c_uint16), ("engine_speed_rpm", ctypes.c_uint16),
                ("coolant_raw", ctypes.c_uint8), ("status", ctypes.c_uint8), ("alive_counter", ctypes.c_uint8)]


TT_BOOLS = ["turn_left_lamp", "turn_right_lamp", "high_beam", "low_beam", "hazard_active", "mil",
            "ecu_comm_fault", "input_fault"]


class Telltales(ctypes.Structure):
    _fields_ = [(n, ctypes.c_bool) for n in TT_BOOLS] + [
        ("turn_request", ctypes.c_uint8), ("flash_to_pass", ctypes.c_bool), ("ignition_on", ctypes.c_bool),
        ("core_mode", ctypes.c_uint8), ("alive_counter", ctypes.c_uint8)]


def build_codec(tmp):
    lib = os.path.join(tmp, "libcodec.so")
    cc = os.environ.get("CC", "cc")
    subprocess.check_call([cc, "-std=c99", "-O1", "-shared", "-fPIC", "-I", os.path.join(ROOT, "core", "include"),
                           "-o", lib, os.path.join(ROOT, "core", "src", "can_codec.c")])
    return ctypes.CDLL(lib)


def main():
    db = cantools.database.load_file(DBC)
    rnd = random.Random(20261207)
    fails = 0
    checks = 0

    def check(cond, text):
        nonlocal fails, checks
        checks += 1
        if not cond:
            fails += 1
            if fails <= 20:
                print("FAIL:", text)

    with tempfile.TemporaryDirectory() as tmp:
        codec = build_codec(tmp)

        def roundtrip(msg_id, encode, struct, expected):
            frame = Frame()
            encode(ctypes.byref(struct), ctypes.byref(frame))
            data = bytes(frame.data)
            raw = db.decode_message(msg_id, data, decode_choices=False, scaling=False)
            check(raw == expected, f"0x{msg_id:03X} {data.hex()}: DBC decodes {raw}, codec had {expected}")
            back = db.encode_message(msg_id, raw, scaling=False, strict=False)
            check(back == data, f"0x{msg_id:03X}: DBC encodes {back.hex()}, codec {data.hex()}")

        for _ in range(20000):
            m = Ecu(rnd.choice([0xFFFF, rnd.randint(0, 60000)]), rnd.choice([0xFFFF, rnd.randint(0, 40000)]),
                    rnd.choice([0xFF, rnd.randint(0, 215)]), rnd.random() < 0.5, rnd.random() < 0.5,
                    rnd.randint(0, 15))
            frame = Frame()
            codec.cl_encode_ecu_powertrain(ctypes.byref(m), ctypes.byref(frame))
            roundtrip(0x0C0, codec.cl_encode_ecu_powertrain, m, {
                "EngineSpeed": m.engine_speed_qrpm, "VehicleSpeed": m.vehicle_speed_ckph,
                "CoolantTemp": m.coolant_raw, "MilRequest": int(m.mil_request),
                "EngineRunning": int(m.engine_running), "AliveCounter": m.alive_counter,
                "Crc": frame.data[7]})

            g = Gauges(rnd.choice([0xFFFF, rnd.randint(0, 40000)]), rnd.choice([0xFFFF, rnd.randint(0, 15000)]),
                       rnd.choice([0xFF, rnd.randint(0, 215)]), rnd.randint(0, 3), rnd.randint(0, 15))
            codec.cl_encode_cluster_gauges(ctypes.byref(g), ctypes.byref(frame))
            roundtrip(0x310, codec.cl_encode_cluster_gauges, g, {
                "VehicleSpeed": g.vehicle_speed_ckph, "EngineSpeed": g.engine_speed_rpm,
                "CoolantTemp": g.coolant_raw, "EcuTimeout": g.status & 1, "EcuErrors": (g.status >> 1) & 1,
                "AliveCounter": g.alive_counter, "Crc": frame.data[7]})

            bools = [rnd.random() < 0.5 for _ in TT_BOOLS]
            t = Telltales(*bools, rnd.randint(0, 3), rnd.random() < 0.5, rnd.random() < 0.5,
                          rnd.randint(0, 3), rnd.randint(0, 15))
            codec.cl_encode_cluster_telltales(ctypes.byref(t), ctypes.byref(frame))
            names = ["TurnLeftLamp", "TurnRightLamp", "HighBeam", "LowBeam", "HazardActive", "Mil",
                     "EcuCommFault", "InputFault"]
            expected = {n: int(b) for n, b in zip(names, bools)}
            expected.update({"TurnRequest": t.turn_request, "FlashToPass": int(t.flash_to_pass),
                             "IgnitionOn": int(t.ignition_on), "CoreMode": t.core_mode,
                             "AliveCounter": t.alive_counter, "Crc": frame.data[7]})
            roundtrip(0x311, codec.cl_encode_cluster_telltales, t, expected)

    # Scaled values of the reference frame in docs/can-protocol.md.
    phys = db.decode_message(0x0C0, bytes.fromhex("1027922282020167"), decode_choices=False)
    check(phys["EngineSpeed"] == 2500 and abs(phys["VehicleSpeed"] - 88.5) < 1e-9 and phys["CoolantTemp"] == 90,
          f"reference frame decodes to {phys}")
    cycles = {m.frame_id: m.cycle_time for m in db.messages}
    check(cycles == {0x0C0: 20, 0x310: 20, 0x311: 100}, f"cycle times {cycles}")

    print(f"{checks} checks, {fails} failed")
    return 0 if fails == 0 else 1


if __name__ == "__main__":
    sys.exit(main())
