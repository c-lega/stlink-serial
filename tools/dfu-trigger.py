#!/usr/bin/env python3
"""
dfu-trigger.py - put the ST-Link serial bridge into DFU mode over USB.

No jumper, no SWD wiring: this asks the running firmware to reboot into its
bootloader so the next image can be flashed over the same USB cable.

Default mechanism: an in-band escape sequence written at the port's current
rate. This is used first because Windows' usbser.sys (and some other CDC
drivers/hosts) can coalesce or filter a SetLineCoding(1200) request, so the
classic Arduino-style baud touch is not reliable on every host.

    --touch  falls back to the 1200-baud touch instead.

Usage:
    python dfu-trigger.py                  # auto-detect the port, escape seq
    python dfu-trigger.py /dev/ttyACM0
    python dfu-trigger.py COM7
    python dfu-trigger.py --touch COM7     # 1200-baud touch instead

Requires pyserial:  pip install pyserial
"""

import argparse
import sys
import time

try:
    import serial
    import serial.tools.list_ports
except ImportError:
    sys.exit("pyserial is required:  pip install pyserial")


# Must match DFU_MAGIC_BAUD and k_escape in Core/Src/dfu_trigger.c
MAGIC_BAUD = 1200
ESCAPE_SEQ = bytes([0x00, 0x1B, ord("D"), ord("F"), ord("U"), ord("!"), 0x1B, 0x00])

# The CDC identity the application advertises, and the DFU identity the
# bootloader advertises once it has rebooted.
APP_VID_PID = (0x0483, 0x5740)
DFU_VID_PID = (0x0483, 0xDF11)


def find_port() -> str:
    """Locate the bridge by its USB VID:PID, falling back to its name."""
    candidates = []
    for p in serial.tools.list_ports.comports():
        if (p.vid, p.pid) == APP_VID_PID:
            candidates.append(p.device)
        elif p.description and "Serial Bridge" in p.description:
            candidates.append(p.device)

    if not candidates:
        listing = "\n".join(
            "  %-10s %s%s" % (
                p.device,
                p.description or "?",
                "" if p.vid is None else f"  [{p.vid:04X}:{p.pid:04X}]",
            )
            for p in serial.tools.list_ports.comports()
        ) or "  (none)"
        sys.exit(
            "No ST-Link Serial Bridge found.\n"
            "Ports currently present:\n" + listing + "\n\n"
            "If the dongle is plugged in but not listed, it is not enumerating\n"
            "as CDC - use the jumper instead: connector pin 6 (SWDIO) to GND,\n"
            "held while plugging it in.\n"
            "Otherwise pass the port explicitly, e.g.  dfu-trigger.py COM7"
        )
    if len(candidates) > 1:
        sys.exit(
            "Several bridges found: %s\nPass the one you want explicitly."
            % ", ".join(candidates)
        )
    return candidates[0]


def touch_1200(port: str) -> None:
    """Open at 1200 baud and close, which the firmware reads as a request.

    The port is opened at a normal rate first and only then switched to
    1200 baud. Opening directly at 1200 lets a driver fold the rate into
    the initial configuration, so the device may see a single SetLineCoding
    for a port that was never anything else; changing the rate on an open
    port forces a distinct request that the firmware can recognise.

    DTR is dropped before closing, following the Arduino convention. Some
    drivers suppress the control transfer entirely if the port is closed
    with DTR still asserted.
    """
    s = serial.Serial()
    s.port = port
    s.baudrate = 115200
    s.open()
    try:
        s.dtr = True
        time.sleep(0.05)

        s.baudrate = MAGIC_BAUD
        time.sleep(0.15)

        s.dtr = False
        time.sleep(0.05)
    finally:
        try:
            s.close()
        except serial.SerialException:
            # The device may already have reset out from under us.
            pass


def send_escape(port: str) -> None:
    """Send the in-band escape sequence at the normal rate.

    Written twice with a gap: the detector's match state is a simple running
    index, so a resend after a pause just restarts (and completes) the match
    even if the first copy landed while something else was mid-transfer.
    """
    with serial.Serial(port, 115200, timeout=1) as s:
        s.write(ESCAPE_SEQ)
        s.flush()
        time.sleep(0.05)
        s.write(ESCAPE_SEQ)
        s.flush()
        time.sleep(0.1)


def dfu_present() -> "bool | None":
    """Is a 0483:DF11 device on the bus?

    Returns True/False when it could be determined, or None when there is no
    way to look. A DFU device is not a serial port, so comports() cannot see
    it and is not consulted here.

    pyusb is used when available. Otherwise, on Windows, PnP enumeration via
    WMI is used, which needs no extra package.
    """
    try:
        import usb.core

        vid, pid = DFU_VID_PID
        return usb.core.find(idVendor=vid, idProduct=pid) is not None
    except ImportError:
        pass
    except Exception:
        # A backend that is present but unusable (no libusb DLL, no
        # permissions) is not evidence either way.
        return None

    if sys.platform == "win32":
        import subprocess

        vid, pid = DFU_VID_PID
        hwid = f"USB\\VID_{vid:04X}&PID_{pid:04X}"
        try:
            out = subprocess.run(
                ["powershell", "-NoProfile", "-Command",
                 "Get-PnpDevice -PresentOnly | Select-Object -ExpandProperty InstanceId"],
                capture_output=True, text=True, timeout=15,
            )
            if out.returncode == 0:
                return hwid.upper() in out.stdout.upper()
        except (OSError, subprocess.SubprocessError):
            pass

    return None


def wait_for_dfu(timeout: float = 5.0) -> "bool | None":
    """Poll for the bootloader's DFU identity appearing on the bus."""
    deadline = time.time() + timeout
    result = None
    while time.time() < deadline:
        result = dfu_present()
        if result:
            return True
        if result is None:
            # No way to check on this system; do not spin pointlessly.
            return None
        time.sleep(0.25)
    return result


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__,
                                 formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("port", nargs="?", help="serial port (auto-detected if omitted)")
    ap.add_argument("--touch", action="store_true",
                    help="use the 1200-baud touch instead of the in-band escape sequence")
    args = ap.parse_args()

    port = args.port or find_port()
    print(f"Triggering DFU on {port} ...")

    try:
        if args.touch:
            touch_1200(port)
        else:
            send_escape(port)
    except serial.SerialException as e:
        # The port disappearing mid-operation is the expected outcome: the
        # device reset before it could acknowledge. Not an error.
        print(f"  port closed during trigger ({e}) - this is normal")

    # The CDC port going away is independent evidence that the application
    # reset, and it works even where the DFU device itself cannot be seen.
    port_gone = port not in [p.device for p in serial.tools.list_ports.comports()]

    seen = wait_for_dfu()

    if seen:
        print("Device is now in DFU mode (0483:DF11).")
        print("Flash with:")
        print("  dfu-util -a 0 -s 0x08004000:leave -D build/app.bin")
        return 0

    if seen is None:
        print("Could not check the bus for a DFU device.")
        print("(install pyusb for a definitive check:  pip install pyusb)")
        if port_gone:
            print(f"{port} did disappear, which means the device reset.")
        print("Verify with 'dfu-util -l', or Device Manager on Windows.")
        return 0

    print("Did not see a DFU device on the bus.")
    if port_gone:
        print(f"{port} disappeared, so the device did reset - but it came")
        print("back without DFU, or DFU has no driver bound yet.")
        print("On Windows the DFU interface needs WinUSB; install it with Zadig.")
    else:
        print(f"{port} is still present, so the trigger did not take effect.")
        if args.touch:
            print("Try the in-band escape sequence instead (now the default):")
            print("  dfu-trigger.py")
        else:
            print("Try the 1200-baud touch instead:  dfu-trigger.py --touch")
            print("Or use the hardware jumper: connector pin 6 (SWDIO) to GND,")
            print("held while plugging the dongle in.")
    return 1


if __name__ == "__main__":
    sys.exit(main())
