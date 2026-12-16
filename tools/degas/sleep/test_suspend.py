# SPDX-License-Identifier: GPL-2.0-only
"""Test the systemd suspend helper against temporary sysfs and configfs files."""
from pathlib import Path
import runpy
import tempfile
import unittest
from unittest.mock import patch


class SuspendTest(unittest.TestCase):
    def setUp(self):
        work = tempfile.TemporaryDirectory()
        self.addCleanup(work.cleanup)
        root = Path(work.name)
        helper = runpy.run_path(str(Path(__file__).with_name("degas-suspend")))
        self.prepare = helper["prepare"]
        self.restore = helper["restore"]
        paths = {name: root / name for name in ("STATE", "IDLE", "POWERKEY", "GADGET")}
        for path in paths.values():
            path.mkdir()
        self.idle = paths["IDLE"]
        self.udc = paths["GADGET"] / "UDC"
        self.udc.write_text("11201000.usb0")
        iface = paths["GADGET"] / "functions/ecm.usb0/ifname"
        iface.parent.mkdir(parents=True)
        iface.write_text("degas-usb0")
        self.key = paths["POWERKEY"] / "degas-key/power/wakeup"
        self.key.parent.mkdir(parents=True)
        self.key.write_text("enabled")
        paths.update(PROFILE=root / "module", UDC=self.udc)
        paths["PROFILE"].touch()
        self.prepare.__globals__.update(paths)
        for i in range(9):
            directory = self.idle / f"state{i}"
            directory.mkdir()
            (directory / "disable").write_text("0" if i < 4 else "1")
        (self.idle / "state0/name").write_text("WFI")
        self.command = self.enterContext(patch("subprocess.run"))
        self.enterContext(patch("time.sleep"))

    def switches(self):
        return "".join(p.read_text() for p in sorted(self.idle.glob("*/disable")))

    def test_round_trip(self):
        self.prepare()
        self.assertEqual(self.switches(), "011111111")
        self.assertFalse(self.udc.read_text().strip())
        self.restore()
        self.assertEqual(self.switches(), "000011111")
        self.assertEqual(self.udc.read_text().strip(), "11201000.usb0")
        self.assertEqual(self.command.call_count, 2)

    def test_wfi_only_unbound(self):
        self.udc.write_text("")
        for i in range(1, 4):
            (self.idle / f"state{i}/disable").write_text("1")
        self.prepare()
        self.restore()
        self.assertEqual(self.switches(), "011111111")
        self.assertFalse(self.udc.read_text())
        self.command.assert_not_called()

    def test_unavailable_button(self):
        self.key.write_text("disabled")
        with self.assertRaises(RuntimeError):
            self.prepare()
        self.restore()
        self.assertEqual(self.switches(), "000011111")
        self.command.assert_not_called()

    def test_unexpected_binding(self):
        self.udc.write_text("other")
        with self.assertRaises(RuntimeError):
            self.prepare()
        self.restore()
        self.assertEqual(self.switches(), "000011111")
        self.assertEqual(self.udc.read_text(), "other")
        self.command.assert_not_called()

    def test_restore_even_if_network_fails(self):
        self.prepare()
        self.command.side_effect = OSError
        with self.assertRaises(OSError):
            self.restore()
        self.assertEqual(self.switches(), "000011111")


if __name__ == "__main__":
    unittest.main()
