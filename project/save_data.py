"""Live UART plots and CSV logging for the flower-pedal Pico.

Install: python -m pip install pyserial matplotlib
Run:     python save_data.py COM7
The Pico sends measurements one-way; this script never sends UART commands.
"""

import argparse
import csv
from collections import deque
from datetime import datetime
from pathlib import Path
import sys
import time

import matplotlib
matplotlib.use("TkAgg")
import matplotlib.pyplot as plt
from matplotlib.animation import FuncAnimation
import serial
import serial.tools.list_ports

BAUD = 115200
WINDOW_SECONDS = 20.0
DEVICE_FIELDS = [
    "device_time_ms", "adc_raw", "R_ohm", "R_filtered_ohm", "R_mean_ohm",
    "R_relative_pct", "R_avg_deviation_pct", "sine_amplitude_deg",
    "frequency_hz", "angle_cmd_deg", "servo_pulse_us", "sensor_connected",
]
CSV_FIELDS = ["host_time_iso", *DEVICE_FIELDS]


def find_port(requested):
    if requested and requested.lower() != "auto":
        return requested
    ports = list(serial.tools.list_ports.comports())
    hints = ("pico", "usb serial", "usb-serial", "cdc", "uart", "cp210", "ch340",
             "ftdi", "silicon labs", "usb to uart")
    for port in ports:
        description = f"{port.description} {port.manufacturer or ''}".lower()
        if any(hint in description for hint in hints):
            return port.device
    return ports[0].device if len(ports) == 1 else None


def main():
    parser = argparse.ArgumentParser(description="Plot and record Pico flower sensor data")
    parser.add_argument("port", nargs="?", default="auto", help="UART COM port, e.g. COM7")
    parser.add_argument("--out", help="CSV output path")
    args = parser.parse_args()

    port = find_port(args.port)
    if not port:
        ports = list(serial.tools.list_ports.comports())
        available = "; ".join(f"{p.device}: {p.description}" for p in ports) or "нет доступных портов"
        print(f"Не удалось выбрать COM-порт UART. Доступно: {available}")
        print("Запустите явно, например: python save_data.py COM7")
        return 2

    filename = Path(args.out) if args.out else Path(
        f"flower_data_{datetime.now().strftime('%Y%m%d_%H%M%S')}.csv")
    try:
        ser = serial.Serial(port, BAUD, timeout=0)
    except serial.SerialException as exc:
        print(f"Не удалось открыть {port}: {exc}")
        return 2

    time.sleep(0.2)
    ser.reset_input_buffer()
    output = filename.open("w", newline="", encoding="utf-8")
    writer = csv.DictWriter(output, fieldnames=CSV_FIELDS)
    writer.writeheader()

    xs = deque()
    traces = {key: deque() for key in (
        "raw_r", "filtered_r", "mean_r", "relative", "avg_deviation",
        "amplitude", "frequency", "angle", "connected")}
    line_buffer = bytearray()
    start = time.monotonic()
    count = 0
    last_status = start
    no_data_reported = False

    fig, (ax_r, ax_relative, ax_servo) = plt.subplots(3, 1, figsize=(11, 9), sharex=True)
    raw_line, = ax_r.plot([], [], color="#82a9d1", lw=1, label="R измеренное")
    filtered_line, = ax_r.plot([], [], color="#d44", lw=1.6, label="R сглаженное")
    mean_line, = ax_r.plot([], [], "--", color="#999", lw=1, label="Среднее R")
    relative_line, = ax_relative.plot([], [], color="#8054a6", lw=1.5,
                                      label="Относительное изменение R")
    deviation_line, = ax_relative.plot([], [], color="#df8b28", lw=1.4,
                                       label="Среднее отклонение |ΔR|")
    angle_line, = ax_servo.plot([], [], color="#18823b", lw=1.6, label="Угол сервы")
    amplitude_line, = ax_servo.plot([], [], "--", color="#4077bd", lw=1.2,
                                    label="Амплитуда синуса")
    ax_frequency = ax_servo.twinx()
    frequency_line, = ax_frequency.plot([], [], color="#d44", lw=1.2,
                                        label="Частота")
    ax_r.set_ylabel("R, МОм")
    ax_r.set_title("Сопротивление растения и отклик FS90")
    ax_r.legend(loc="upper left")
    ax_relative.set_ylabel("Отклонение, %")
    ax_relative.legend(loc="upper left")
    ax_servo.set_ylabel("Угол, градусы")
    ax_servo.set_xlabel("Время, с")
    ax_servo.set_ylim(0, 180)
    ax_frequency.set_ylabel("Частота, Гц", color="#d44")
    ax_frequency.set_ylim(0, 3.3)
    ax_servo.legend([angle_line, amplitude_line, frequency_line],
                    ["Угол сервы", "Амплитуда синуса", "Частота"], loc="upper left")
    for axis in (ax_r, ax_relative, ax_servo):
        axis.grid(True, alpha=0.3)

    def update(_frame):
        nonlocal count, last_status, no_data_reported
        if ser.in_waiting:
            line_buffer.extend(ser.read(ser.in_waiting))

        while b"\n" in line_buffer:
            raw, _, rest = line_buffer.partition(b"\n")
            line_buffer[:] = rest
            try:
                fields = raw.decode("ascii", errors="ignore").strip().split(",")
                if len(fields) != len(DEVICE_FIELDS) or fields[0] == "time_ms":
                    continue
                values = dict(zip(DEVICE_FIELDS, fields))
                values["device_time_ms"] = int(values["device_time_ms"])
                values["adc_raw"] = int(values["adc_raw"])
                for key in ("R_ohm", "R_filtered_ohm", "R_mean_ohm", "R_relative_pct",
                            "R_avg_deviation_pct", "sine_amplitude_deg", "frequency_hz",
                            "angle_cmd_deg"):
                    values[key] = float(values[key])
                values["servo_pulse_us"] = int(values["servo_pulse_us"])
                values["sensor_connected"] = int(values["sensor_connected"])
            except (ValueError, UnicodeError):
                continue

            elapsed = time.monotonic() - start
            xs.append(elapsed)
            traces["raw_r"].append(values["R_ohm"])
            traces["filtered_r"].append(values["R_filtered_ohm"])
            traces["mean_r"].append(values["R_mean_ohm"])
            traces["relative"].append(values["R_relative_pct"])
            traces["avg_deviation"].append(values["R_avg_deviation_pct"])
            traces["amplitude"].append(values["sine_amplitude_deg"])
            traces["frequency"].append(values["frequency_hz"])
            traces["angle"].append(values["angle_cmd_deg"])
            traces["connected"].append(values["sensor_connected"])
            writer.writerow({"host_time_iso": datetime.now().isoformat(timespec="milliseconds"),
                             **values})
            count += 1

        now = time.monotonic()
        if not xs and not no_data_reported and now - start > 3.0:
            print(f"Порт {port} открыт, но данные не поступают. Проверьте TX Pico → RX адаптера, GND и 115200 бод.")
            no_data_reported = True
        if now - last_status >= 1.0:
            output.flush()
            if xs:
                state = "подключен" if traces["connected"][-1] else "обрыв/нет растения"
                print(f"{count} строк/с | {state} | R={traces['filtered_r'][-1]/1e6:.3f} МОм | "
                      f"ΔR={traces['relative'][-1]:+.3f}% | угол={traces['angle'][-1]:.1f}° | "
                      f"f={traces['frequency'][-1]:.2f} Гц")
            count = 0
            last_status = now

        if xs:
            cutoff = max(0.0, xs[-1] - WINDOW_SECONDS)
            while xs and xs[0] < cutoff:
                xs.popleft()
                for values in traces.values():
                    values.popleft()
            x = list(xs)
            raw_line.set_data(x, [v / 1e6 for v in traces["raw_r"]])
            filtered_line.set_data(x, [v / 1e6 for v in traces["filtered_r"]])
            mean_line.set_data(x, [v / 1e6 for v in traces["mean_r"]])
            relative_line.set_data(x, traces["relative"])
            deviation_line.set_data(x, traces["avg_deviation"])
            angle_line.set_data(x, traces["angle"])
            amplitude_line.set_data(x, traces["amplitude"])
            frequency_line.set_data(x, traces["frequency"])
            right = max(WINDOW_SECONDS, x[-1])
            left = max(0.0, right - WINDOW_SECONDS)
            for axis in (ax_r, ax_relative, ax_servo):
                axis.set_xlim(left, right)
            r_values = [v / 1e6 for key in ("raw_r", "filtered_r", "mean_r") for v in traces[key]]
            if r_values:
                low, high = min(r_values), max(r_values)
                pad = max((high - low) * 0.1, 0.025)
                ax_r.set_ylim(max(0.0, low - pad), high + pad)
            rel_values = list(traces["relative"]) + list(traces["avg_deviation"])
            if rel_values:
                low, high = min(rel_values), max(rel_values)
                pad = max((high - low) * 0.1, 0.1)
                ax_relative.set_ylim(low - pad, high + pad)
        return (raw_line, filtered_line, mean_line, relative_line, deviation_line,
                angle_line, amplitude_line, frequency_line)

    animation = FuncAnimation(fig, update, interval=30, blit=False, cache_frame_data=False)
    print(f"UART {port} @ {BAUD}; только чтение. CSV: {filename}")
    try:
        plt.tight_layout()
        plt.show()
    finally:
        animation.event_source.stop()
        output.flush()
        output.close()
        ser.close()
        print(f"Данные сохранены: {filename.resolve()}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
