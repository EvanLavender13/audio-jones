"""DDP receiver: stand-in for LED hardware that draws received frames in a window.

Listens for DDP (Distributed Display Protocol) packets over UDP and shows each
pushed frame as a scaled grid of pixels, so the AudioJones LED output can be
verified without hardware.

LEDs emit light in proportion to the byte value and monitors do not, so by
default the window undoes the monitor's gamma to show how the LEDs will look.
Pass --raw to show the received bytes unmodified.

Run with Windows Python, not from WSL, so it shares localhost with AudioJones:
    python.exe scripts/ddp_receiver.py --width 16 --height 16
"""

import argparse
import socket
import struct
import tkinter as tk

HEADER_SIZE = 10
VERSION_MASK = 0xC0
VERSION_1 = 0x40
PUSH_FLAG = 0x01
POLL_MS = 5
STATS_MS = 1000
RECV_SIZE = 65536
DISPLAY_GAMMA = 2.2


def parse_args():
    parser = argparse.ArgumentParser(
        description="Receive DDP packets over UDP and draw the frame in a window. "
        "Run with Windows Python (python.exe scripts/ddp_receiver.py), "
        "not from WSL, so it shares localhost with AudioJones."
    )
    parser.add_argument("--port", type=int, default=4048, help="UDP port (default 4048)")
    parser.add_argument("--width", type=int, default=16, help="frame width in pixels (default 16)")
    parser.add_argument("--height", type=int, default=16, help="frame height in pixels (default 16)")
    parser.add_argument("--scale", type=int, default=24, help="window pixels per LED (default 24)")
    parser.add_argument(
        "--raw",
        action="store_true",
        help="show received bytes unmodified (default simulates the LED look)",
    )
    return parser.parse_args()


class Receiver:
    def __init__(self, root, args):
        self.root = root
        self.width = args.width
        self.height = args.height
        self.scale = args.scale
        self.frameSize = self.width * self.height * 3
        self.frame = bytearray(self.frameSize)
        if args.raw:
            self.lut = list(range(256))
        else:
            self.lut = [round(255 * (v / 255) ** (1 / DISPLAY_GAMMA)) for v in range(256)]

        self.sock = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
        self.sock.bind(("0.0.0.0", args.port))
        self.sock.setblocking(False)

        self.image = tk.PhotoImage(width=self.width, height=self.height)
        self.scaled = self.image.zoom(self.scale, self.scale)
        self.label = tk.Label(root, image=self.scaled, borderwidth=0)
        self.label.pack()

        self.frames = 0
        self.packets = 0
        self.rejected = 0

        root.after(POLL_MS, self.poll)
        root.after(STATS_MS, self.report)

    def poll(self):
        pushed = None
        while True:
            try:
                data = self.sock.recv(RECV_SIZE)
            except BlockingIOError:
                break
            except ConnectionResetError:
                # Windows reports ICMP port-unreachable on UDP sockets this way
                continue
            if self.handle(data):
                # Snapshot so trailing packets of the next frame do not tear this one
                pushed = bytes(self.frame)
        if pushed is not None:
            self.draw(pushed)
        self.root.after(POLL_MS, self.poll)

    def handle(self, data):
        if len(data) < HEADER_SIZE or (data[0] & VERSION_MASK) != VERSION_1:
            self.rejected += 1
            return False
        offset, length = struct.unpack_from(">IH", data, 4)
        if length > len(data) - HEADER_SIZE or offset + length > self.frameSize:
            self.rejected += 1
            return False
        self.frame[offset : offset + length] = data[HEADER_SIZE : HEADER_SIZE + length]
        self.packets += 1
        if data[0] & PUSH_FLAG:
            self.frames += 1
            return True
        return False

    def draw(self, f):
        rows = []
        f = bytes(self.lut[b] for b in f)
        for y in range(self.height):
            base = y * self.width * 3
            row = " ".join(
                "#%02x%02x%02x" % (f[i], f[i + 1], f[i + 2])
                for i in range(base, base + self.width * 3, 3)
            )
            rows.append("{" + row + "}")
        self.image.put(" ".join(rows), to=(0, 0))
        self.scaled = self.image.zoom(self.scale, self.scale)
        self.label.configure(image=self.scaled)

    def report(self):
        perFrame = self.packets / self.frames if self.frames else 0.0
        print(
            "fps %d  packets/frame %.1f  rejected %d" % (self.frames, perFrame, self.rejected),
            flush=True,
        )
        self.frames = 0
        self.packets = 0
        self.root.after(STATS_MS, self.report)


def main():
    args = parse_args()
    root = tk.Tk()
    root.title("DDP Receiver :%d (%dx%d)" % (args.port, args.width, args.height))
    root.resizable(False, False)
    Receiver(root, args)
    root.mainloop()


if __name__ == "__main__":
    main()
