#!/usr/bin/env python3

import http.client
import socket
import time
import unittest
import urllib.error
import urllib.request

from tools.ccm15_simulator.simulator import (
    CcmSimulator,
    Dialect,
    Fault,
    SimulatorState,
)


class SimulatorTest(unittest.TestCase):
    def test_scenario_bounds_and_dialects(self) -> None:
        for count in (0, 1, 6, 8, 9, 64):
            legacy = SimulatorState(Dialect.LEGACY_ELVCCI, count)
            legacy_body = legacy.render_status().decode("ascii")
            self.assertEqual(legacy_body.count("<p"), 64)
            self.assertLessEqual(len(legacy_body), 8192)

            midea = SimulatorState(Dialect.MIDEA_CCM15, count)
            midea_body = midea.render_status().decode("ascii")
            self.assertEqual(midea_body.count("<a"), 64)
            self.assertEqual(midea_body.count(">-</a"), 64 - count)
            self.assertLessEqual(len(midea_body), 8192)

    def test_sparse_high_slot_and_stable_identity(self) -> None:
        state = SimulatorState(Dialect.MIDEA_CCM15, 0, sparse=True)
        state.slots[63].occupied = True
        state.slots[63].record[:] = bytes((1, 2, 3, 24, 0, 0, 63, 63))
        first = state.render_status()
        second = state.render_status()
        self.assertEqual(first, second)
        self.assertIn(b"<a63>0102031800003F,</a63>", first)
        self.assertNotIn(b"<a0>", first)

    def test_http_control_and_faults(self) -> None:
        state = SimulatorState(Dialect.MIDEA_CCM15, 64)
        with CcmSimulator(state) as simulator:
            host, port = simulator.address
            base = f"http://{host}:{port}"

            partial = socket.create_connection((host, port), timeout=1)
            partial.sendall(b"GET /status.xml HTTP/1.1\r\n")
            time.sleep(2.1)
            partial.close()
            self.assertIn(b"<response>", self._get(base + "/status.xml"))

            trickle = socket.create_connection((host, port), timeout=1)
            for byte in b"GET /status.xml HTTP/1.1\r\n":
                try:
                    trickle.sendall(bytes((byte,)))
                except OSError:
                    break
                time.sleep(0.1)
            try:
                deadline_closed = trickle.recv(1) == b""
            except ConnectionResetError:
                deadline_closed = True
            finally:
                trickle.close()
            self.assertTrue(deadline_closed)
            self.assertIn(b"<response>", self._get(base + "/status.xml"))

            before = self._get(base + "/status.xml")
            self.assertIn(b"<a40>01010116000028,</a40>", before)
            reply = self._get(base +
                              "/ctrl.xml?ac0=0&ac1=256&mode=2&fan=3&temp=24")
            self.assertIn(b"<ret>0</ret>", reply)
            after = self._get(base + "/status.xml")
            self.assertIn(b"<a40>01020318000028,</a40>", after)

            self._arm(base, Fault.ACCEPTED_NO_STATE)
            self._get(base +
                      "/ctrl.xml?ac0=0&ac1=256&mode=4&fan=5&temp=26")
            self.assertIn(b"<a40>01020318000028,</a40>",
                          self._get(base + "/status.xml"))

            self._arm(base, Fault.DELAYED_READBACK, 1)
            self._get(base +
                      "/ctrl.xml?ac0=0&ac1=256&mode=4&fan=5&temp=26")
            self.assertIn(b"<a40>01020318000028,</a40>",
                          self._get(base + "/status.xml"))
            self.assertIn(b"<a40>0104051A000028,</a40>",
                          self._get(base + "/status.xml"))

            self._arm(base, Fault.DELAYED_READBACK, 1)
            self._get(base +
                      "/ctrl.xml?ac0=0&ac1=256&mode=2&fan=2&temp=22")
            self._get(base +
                      "/ctrl.xml?ac0=0&ac1=256&mode=3&fan=3&temp=23")
            self._get(base + "/status.xml")
            newest = self._get(base + "/status.xml")
            self.assertIn(b"<a40>01030317000028,</a40>", newest)
            self.assertNotIn(b"<a40>01020216000028,</a40>", newest)

            self._arm(base, Fault.DELAYED_READBACK, 1)
            self._get(base +
                      "/ctrl.xml?ac0=1&ac1=0&mode=2&fan=2&temp=22")
            self._get(base +
                      "/ctrl.xml?ac0=2&ac1=0&mode=3&fan=3&temp=23")
            self._get(base + "/status.xml")
            independent = self._get(base + "/status.xml")
            self.assertIn(b"<a0>01020216000000,</a0>", independent)
            self.assertIn(b"<a1>01030317000001,</a1>", independent)

            self._arm(base, Fault.WRONG_ZONE)
            self._get(base +
                      "/ctrl.xml?ac0=1&ac1=0&mode=6&fan=7&temp=28")
            status = self._get(base + "/status.xml")
            self.assertIn(b"<a0>01020216000000,</a0>", status)
            self.assertIn(b"<a1>0106071C000001,</a1>", status)

            self._arm(base, Fault.WRONG_PASSWORD)
            self.assertIn(b"<ret>250</ret>", self._get(
                base + "/ctrl.xml?ac0=1&ac1=0&mode=1&fan=1&temp=22"))
            with self.assertRaises(urllib.error.HTTPError) as invalid_query:
                self._get(base + "/ctrl.xml?" + "&".join(
                    f"x{i}=1" for i in range(17)))
            self.assertEqual(invalid_query.exception.code, 400)
            malformed_target = socket.create_connection((host, port), timeout=1)
            malformed_target.sendall(
                b"GET http://[ HTTP/1.1\r\nHost: localhost\r\n\r\n")
            self.assertIn(b" 400 ", malformed_target.recv(512))
            malformed_target.close()

            self._arm(base, Fault.MALFORMED)
            self.assertEqual(self._get(base + "/status.xml"),
                             b"<response><broken></response>")
            self._arm(base, Fault.TRUNCATED)
            self.assertNotIn(b"</response>", self._get(base + "/status.xml"))
            self._arm(base, Fault.OVERSIZED)
            self.assertGreater(len(self._get(base + "/status.xml")), 8192)

            self._arm(base, Fault.DISCONNECT)
            with self.assertRaises((http.client.RemoteDisconnected,
                                    urllib.error.URLError,
                                    ConnectionResetError)):
                self._get(base + "/status.xml")

            self._get(base + "/__sim__/restart")
            restarted = self._get(base + "/status.xml")
            self.assertIn(b"<a40>01010116000028,</a40>", restarted)

    def test_legacy_control_contract(self) -> None:
        state = SimulatorState(Dialect.LEGACY_ELVCCI, 6)
        with CcmSimulator(state) as simulator:
            host, port = simulator.address
            base = f"http://{host}:{port}"
            self._get(base + "/ctrl.xml?slot=5&mode=2&fan=3&temp=24")
            body = self._get(base + "/status.xml")
            self.assertIn(b"<p05>0102031800000505</p05>", body)

    @staticmethod
    def _get(url: str) -> bytes:
        with urllib.request.urlopen(url, timeout=2) as response:
            return response.read()

    def _arm(self, base: str, fault: Fault, value: int = 0) -> None:
        body = self._get(
            f"{base}/__sim__/fault?kind={fault.value}&value={value}")
        self.assertEqual(body, b"armed")


if __name__ == "__main__":
    unittest.main()
