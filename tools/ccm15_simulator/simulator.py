#!/usr/bin/env python3
"""Loopback-first deterministic CCM-15 HTTP simulator.

The simulator is test infrastructure, not evidence that a physical controller
implements either dialect. It deliberately uses only Python's standard library.
"""

from __future__ import annotations

import argparse
import enum
import http.server
import ipaddress
import socket
import sys
import threading
import time
import urllib.parse
from dataclasses import dataclass, field
from typing import Iterable

SLOT_COUNT = 64
MAX_DELAY_MS = 30_000
MAX_DELAYED_READS = 100
REQUEST_TIMEOUT_SECONDS = 2.0


class Dialect(str, enum.Enum):
    LEGACY_ELVCCI = "legacy-elvcci"
    MIDEA_CCM15 = "midea-ccm15"


class Fault(str, enum.Enum):
    NONE = "none"
    DELAY = "delay"
    DISCONNECT = "disconnect"
    MALFORMED = "malformed"
    TRUNCATED = "truncated"
    OVERSIZED = "oversized"
    ACCEPTED_NO_STATE = "accepted-no-state"
    DELAYED_READBACK = "delayed-readback"
    WRONG_PASSWORD = "wrong-password"
    WRONG_ZONE = "wrong-zone"


@dataclass
class Slot:
    occupied: bool = False
    record: bytearray = field(default_factory=lambda: bytearray(8))


@dataclass
class PendingWrite:
    targets: tuple[int, ...]
    mode: int
    fan: int
    temperature: int
    reads_remaining: int


class SimulatorState:
    """Thread-safe controller state with one-shot deterministic faults."""

    def __init__(self, dialect: Dialect, units: int = 6,
                 password: str | None = None, sparse: bool = False) -> None:
        if not 0 <= units <= SLOT_COUNT:
            raise ValueError("units must be in range 0..64")
        self.dialect = dialect
        self.password = password
        self.sparse = sparse
        self.lock = threading.RLock()
        self.initial_units = units
        self.slots = [Slot() for _ in range(SLOT_COUNT)]
        self.next_fault = Fault.NONE
        self.fault_value = 0
        self.pending: list[PendingWrite] = []
        self.status_reads = 0
        self.control_writes = 0
        self._reset_slots(units)

    def _reset_slots(self, units: int | None = None) -> None:
        count = self.initial_units if units is None else units
        self.slots = [Slot() for _ in range(SLOT_COUNT)]
        for index in range(count):
            slot = self.slots[index]
            slot.occupied = True
            # Stable, deterministic identity/state bytes. Byte zero is power.
            slot.record[:] = bytes((1, 1, 1, 22, 0, 0, index, index))
        self.pending = []

    def arm_fault(self, fault: Fault, value: int = 0) -> None:
        if fault == Fault.DELAY and not 0 <= value <= MAX_DELAY_MS:
            raise ValueError("delay must be in range 0..30000 ms")
        if fault == Fault.DELAYED_READBACK and not 0 <= value <= MAX_DELAYED_READS:
            raise ValueError("delayed reads must be in range 0..100")
        with self.lock:
            self.next_fault = fault
            self.fault_value = value

    def consume_fault(self, allowed: Iterable[Fault]) -> tuple[Fault, int]:
        with self.lock:
            if self.next_fault not in allowed:
                return Fault.NONE, 0
            fault, value = self.next_fault, self.fault_value
            self.next_fault, self.fault_value = Fault.NONE, 0
            return fault, value

    def restart(self) -> None:
        with self.lock:
            self._reset_slots()
            self.next_fault = Fault.NONE
            self.fault_value = 0
            self.status_reads = 0
            self.control_writes = 0

    def _apply_write(self, targets: Iterable[int], mode: int, fan: int,
                     temperature: int) -> None:
        for index in targets:
            slot = self.slots[index]
            if not slot.occupied:
                continue
            slot.record[0] = 0 if mode == 0 else 1
            slot.record[1] = mode & 0xFF
            slot.record[2] = fan & 0xFF
            slot.record[3] = temperature & 0xFF

    def render_status(self) -> bytes:
        with self.lock:
            self.status_reads += 1
            remaining: list[PendingWrite] = []
            for pending in self.pending:
                if pending.reads_remaining == 0:
                    self._apply_write(pending.targets, pending.mode,
                                      pending.fan, pending.temperature)
                else:
                    pending.reads_remaining -= 1
                    remaining.append(pending)
            self.pending = remaining

            if self.dialect == Dialect.LEGACY_ELVCCI:
                fields = []
                for index, slot in enumerate(self.slots):
                    record = slot.record if slot.occupied else bytes(8)
                    fields.append(f"<p{index:02d}>{bytes(record).hex().upper()}</p{index:02d}>")
                return ("<status>" + "".join(fields) + "</status>").encode("ascii")

            indices = range(SLOT_COUNT)
            if self.sparse:
                occupied = [i for i, slot in enumerate(self.slots)
                            if slot.occupied]
                indices = occupied if occupied else [0]
            fields = []
            for index in indices:
                slot = self.slots[index]
                value = (bytes(slot.record[:7]).hex().upper() + ",") \
                    if slot.occupied else "-"
                fields.append(f"<a{index}>{value}</a{index}>")
            return ("<?xml version=\"1.0\"?>\n<response>" +
                    "".join(fields) + "</response>\n").encode("ascii")

    def control(self, query: dict[str, list[str]], fault: Fault,
                fault_value: int) -> tuple[int, bytes]:
        with self.lock:
            self.control_writes += 1
            if fault == Fault.WRONG_PASSWORD:
                return 200, b"<response><ret>250</ret></response>"
            if self.password is not None and query.get("pwd", [None])[0] != self.password:
                return 200, b"<response><ret>250</ret></response>"

            try:
                targets = self._targets(query)
                mode = self._bounded_int(query, "mode", 0, 255)
                fan = self._bounded_int(query, "fan", 0, 255)
                temperature = self._bounded_int(query, "temp", 0, 255)
            except (KeyError, ValueError):
                return 400, b"<response><ret>400</ret></response>"
            if not targets:
                return 400, b"<response><ret>400</ret></response>"

            # A newer accepted control supersedes delayed state for overlapping
            # targets without discarding independent zones.
            target_set = set(targets)
            retained: list[PendingWrite] = []
            for pending in self.pending:
                remaining_targets = tuple(index for index in pending.targets
                                          if index not in target_set)
                if remaining_targets:
                    pending.targets = remaining_targets
                    retained.append(pending)
            self.pending = retained
            if fault == Fault.ACCEPTED_NO_STATE:
                return 200, b"<response><ret>0</ret></response>"
            if fault == Fault.WRONG_ZONE:
                targets = tuple((index + 1) % SLOT_COUNT for index in targets)
            if fault == Fault.DELAYED_READBACK:
                self.pending.append(PendingWrite(
                    targets, mode, fan, temperature, fault_value))
            else:
                self._apply_write(targets, mode, fan, temperature)
            return 200, b"<response><ret>0</ret></response>"

    def _targets(self, query: dict[str, list[str]]) -> tuple[int, ...]:
        if self.dialect == Dialect.LEGACY_ELVCCI:
            return (self._bounded_int(query, "slot", 0, SLOT_COUNT - 1),)
        ac0 = self._bounded_int(query, "ac0", 0, 0xFFFFFFFF)
        ac1 = self._bounded_int(query, "ac1", 0, 0xFFFFFFFF)
        mask = ac0 | (ac1 << 32)
        return tuple(index for index in range(SLOT_COUNT)
                     if mask & (1 << index))

    @staticmethod
    def _bounded_int(query: dict[str, list[str]], name: str,
                     minimum: int, maximum: int) -> int:
        values = query[name]
        if len(values) != 1:
            raise ValueError(name)
        text = values[0]
        if not text or len(text) > 10 or not text.isascii():
            raise ValueError(name)
        value = int(text, 10)
        if not minimum <= value <= maximum:
            raise ValueError(name)
        return value


class _Server(http.server.HTTPServer):
    allow_reuse_address = True

    def __init__(self, address: tuple[str, int], state: SimulatorState):
        self.state = state
        self._deadline_lock = threading.Lock()
        self._header_deadlines: dict[int, threading.Timer] = {}
        super().__init__(address, _Handler)

    def get_request(self) -> tuple[socket.socket, tuple[str, int]]:
        connection, address = super().get_request()
        connection.settimeout(REQUEST_TIMEOUT_SECONDS)
        timer = threading.Timer(REQUEST_TIMEOUT_SECONDS,
                                self._expire_headers, args=(connection,))
        timer.daemon = True
        with self._deadline_lock:
            self._header_deadlines[id(connection)] = timer
        timer.start()
        return connection, address

    def finish_request(self, request: socket.socket,
                       client_address: tuple[str, int]) -> None:
        try:
            super().finish_request(request, client_address)
        finally:
            self.headers_complete(request)

    def headers_complete(self, connection: socket.socket) -> None:
        with self._deadline_lock:
            timer = self._header_deadlines.pop(id(connection), None)
        if timer is not None:
            timer.cancel()

    def _expire_headers(self, connection: socket.socket) -> None:
        with self._deadline_lock:
            timer = self._header_deadlines.pop(id(connection), None)
        if timer is None:
            return
        try:
            connection.shutdown(socket.SHUT_RDWR)
        except OSError:
            pass
        connection.close()

    def handle_error(self, request: socket.socket,
                     client_address: tuple[str, int]) -> None:
        error = sys.exc_info()[1]
        if isinstance(error, (BrokenPipeError, ConnectionResetError)):
            return
        super().handle_error(request, client_address)


class _Handler(http.server.BaseHTTPRequestHandler):
    server: _Server

    def log_message(self, format: str, *args: object) -> None:
        return

    def parse_request(self) -> bool:
        parsed = super().parse_request()
        self.server.headers_complete(self.connection)
        return parsed

    def do_GET(self) -> None:
        try:
            parsed = urllib.parse.urlsplit(self.path)
            query = urllib.parse.parse_qs(parsed.query, keep_blank_values=True,
                                         max_num_fields=16)
        except ValueError:
            self._send(400, b"invalid query", "text/plain")
            return
        if parsed.path == "/__sim__/fault":
            self._configure_fault(query)
            return
        if parsed.path == "/__sim__/restart":
            if not self._admin_allowed():
                self._send(403, b"restart requires loopback bind", "text/plain")
                return
            self.server.state.restart()
            self._send(200, b"restarted", "text/plain")
            return

        if parsed.path == "/status.xml":
            allowed = {Fault.DELAY, Fault.DISCONNECT, Fault.MALFORMED,
                       Fault.TRUNCATED, Fault.OVERSIZED}
        elif parsed.path == "/ctrl.xml":
            allowed = {Fault.DELAY, Fault.DISCONNECT,
                       Fault.ACCEPTED_NO_STATE, Fault.DELAYED_READBACK,
                       Fault.WRONG_PASSWORD, Fault.WRONG_ZONE}
        else:
            self._send(404, b"not found", "text/plain")
            return
        fault, value = self.server.state.consume_fault(allowed)
        if fault == Fault.DELAY:
            time.sleep(value / 1000.0)
        if fault == Fault.DISCONNECT:
            self.connection.shutdown(socket.SHUT_RDWR)
            self.connection.close()
            return
        if parsed.path == "/status.xml":
            body = self.server.state.render_status()
            if fault == Fault.MALFORMED:
                body = b"<response><broken></response>"
            elif fault == Fault.TRUNCATED:
                body = body[: max(1, len(body) // 2)]
            elif fault == Fault.OVERSIZED:
                body = b"<response>" + b"X" * 8192 + b"</response>"
            self._send(200, body, "application/xml")
            return
        if parsed.path == "/ctrl.xml":
            status, body = self.server.state.control(query, fault, value)
            self._send(status, body, "application/xml")
            return

    def _configure_fault(self, query: dict[str, list[str]]) -> None:
        # Fault controls are never exposed by a LAN-bound simulator.
        if not self._admin_allowed():
            self._send(403, b"fault control requires loopback bind", "text/plain")
            return
        try:
            kinds = query["kind"]
            values = query.get("value", ["0"])
            if len(kinds) != 1 or len(values) != 1:
                raise ValueError("duplicate fault parameter")
            fault = Fault(kinds[0])
            value_text = values[0]
            if len(value_text) > 5 or not value_text.isascii():
                raise ValueError("value")
            value = int(value_text, 10)
            self.server.state.arm_fault(fault, value)
        except (KeyError, ValueError, IndexError):
            self._send(400, b"invalid fault", "text/plain")
            return
        self._send(200, b"armed", "text/plain")

    def _admin_allowed(self) -> bool:
        return ipaddress.ip_address(self.server.server_address[0]).is_loopback

    def _send(self, status: int, body: bytes, content_type: str) -> None:
        self.send_response(status)
        self.send_header("Content-Type", content_type)
        self.send_header("Content-Length", str(len(body)))
        self.send_header("Cache-Control", "no-store")
        self.end_headers()
        self.wfile.write(body)


class CcmSimulator:
    def __init__(self, state: SimulatorState, host: str = "127.0.0.1",
                 port: int = 0) -> None:
        self.server = _Server((host, port), state)
        self.thread: threading.Thread | None = None

    @property
    def address(self) -> tuple[str, int]:
        host, port = self.server.server_address[:2]
        return str(host), int(port)

    def start(self) -> None:
        if self.thread is not None:
            raise RuntimeError("simulator already started")
        self.thread = threading.Thread(target=self.server.serve_forever,
                                       name="ccm15-simulator", daemon=True)
        self.thread.start()

    def close(self) -> None:
        if self.thread is None:
            self.server.server_close()
            return
        self.server.shutdown()
        self.server.server_close()
        self.thread.join(timeout=5)
        self.thread = None

    def __enter__(self) -> "CcmSimulator":
        self.start()
        return self

    def __exit__(self, *args: object) -> None:
        self.close()


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--dialect", type=Dialect,
                        choices=list(Dialect), default=Dialect.MIDEA_CCM15)
    parser.add_argument("--units", type=int, default=6,
                        choices=range(SLOT_COUNT + 1), metavar="0..64")
    parser.add_argument("--host", default="127.0.0.1")
    parser.add_argument("--port", type=int, default=8000)
    parser.add_argument("--password",
                        help="expected on-wire pwd query value")
    parser.add_argument("--sparse", action="store_true")
    args = parser.parse_args()
    state = SimulatorState(args.dialect, args.units, args.password, args.sparse)
    simulator = CcmSimulator(state, args.host, args.port)
    host, port = simulator.address
    print(f"CCM15 simulator {args.dialect.value} listening on http://{host}:{port}",
          flush=True)
    try:
        simulator.server.serve_forever()
    except KeyboardInterrupt:
        pass
    finally:
        simulator.server.server_close()


if __name__ == "__main__":
    main()
