# SPDX-License-Identifier: GPL-2.0-only
import contextlib
import select
import socket
import unittest
from unittest.mock import Mock, patch

import dbus

import calls
import speech


class SpeechTest(unittest.TestCase):
    def test_wire(self):
        on = speech.speech_on(True)
        self.assertEqual(len(on), 150)
        self.assertEqual(on[:22], bytes.fromhex(
            '00000000 86000000 05000000 8600202f a2a219008000'))
        self.assertEqual([(i, n) for i, n in enumerate(on[22:]) if n],
                         [(2, 3), (17, 1), (18, 2), (84, 2)])
        self.assertEqual(speech.mailbox(speech.OFF), bytes.fromhex(
            'ffffffff 0000212f 05000000 00000000'))

    def test_reply(self):
        ap, md = socket.socketpair(type=socket.SOCK_DGRAM)
        with ap, md:
            md.send(bytes.fromhex('00460104 3a000000 04000080 2a00a0af 34121a002000') + bytes(36))
            speech.startup(ap.fileno())
            self.assertEqual(md.recv(64), speech.mailbox(0x2fa0))
            md.send(bytes.fromhex('ffffffff 000021af 04000180 00000000'))
            md.send(bytes.fromhex('ffffffff 000020af 04000280 00000000'))
            with self.assertLogs(level='WARNING'):
                speech.exchange(ap.fileno(), speech.speech_on())
            self.assertEqual(md.recv(256), speech.speech_on())
            self.assertFalse(select.select([ap], [], [], 0)[0])

    def test_rollback(self):
        gate = Mock()
        with patch('route.route', return_value=contextlib.nullcontext(gate)), \
                patch('speech.exchange', side_effect=[TimeoutError(), None]) as tx:
            with self.assertRaises(TimeoutError), speech.conversation(3, False):
                self.fail('microphone opened without ACK')
        gate.assert_called_once_with(True)
        tx.assert_called_with(3, speech.mailbox(speech.OFF))

    def test_transitions(self):
        events = []

        @contextlib.contextmanager
        def conversation(fd, muted):
            events.append(('on', muted))
            yield lambda value: events.append(('mic mute', value))
            events.append(('off',))

        with patch('calls.conversation', conversation):
            audio = calls.Audio(3)
            for s in (1, 3, 2, 4, 4, 5, 4, 7, None):
                audio.sync(s, False)
            audio.close()
        self.assertEqual(events, [('on', True), ('mic mute', False), ('off',),
                                  ('on', False), ('off',)])

    def test_deleted_call(self):
        bus = Mock()
        manager, removed = Mock(), Mock()
        manager.GetManagedObjects.return_value = {
            'md1': {calls.MODEM: {'PrimaryPort': 'ttyCCCI0'}, calls.VOICE: {'Calls': ['0']}},
        }
        removed.Get.side_effect = dbus.DBusException(name='org.freedesktop.DBus.Error.UnknownMethod')
        bus.get_object.side_effect = [manager, removed]
        self.assertIsNone(calls.call_state(bus))

    def test_only_md1(self):
        bus = Mock()
        manager, active, ringing = Mock(), Mock(), Mock()
        active.Get.return_value = calls.ACTIVE
        ringing.Get.return_value = calls.RINGING_OUT
        bus.get_object.side_effect = [manager, ringing, active]
        manager.GetManagedObjects.return_value = {
            'other': {calls.MODEM: {'PrimaryPort': 'other'}, calls.VOICE: {'Calls': ['0']}},
            'md1': {calls.MODEM: {'PrimaryPort': 'ttyCCCI0'}, calls.VOICE: {'Calls': ['1', '2']}},
        }
        self.assertEqual(calls.call_state(bus), calls.ACTIVE)
        self.assertEqual([x.args[1] for x in bus.get_object.call_args_list],
                         [calls.ROOT, '1', '2'])


if __name__ == '__main__':
    unittest.main()
