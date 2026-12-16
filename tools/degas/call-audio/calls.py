#!/usr/bin/python3
# SPDX-License-Identifier: GPL-2.0-only
"""Route MD1 speech for active ModemManager calls on Xiaomi 14T."""
import logging
import os
import signal
from contextlib import ExitStack

import dbus

from speech import conversation, startup

MM = 'org.freedesktop.ModemManager1'
ROOT = '/org/freedesktop/ModemManager1'
MODEM = MM + '.Modem'
VOICE = MODEM + '.Voice'
CALL = MM + '.Call'
DIALER = 'org.kde.telephony.DialerUtils'
UTILS = '/org/kde/telephony/DialerUtils/tel/mm'
PROPS = 'org.freedesktop.DBus.Properties'
# ModemManager-enums.h. Outgoing ringback needs only the downlink.
RINGING_OUT, ACTIVE = 2, 4


def call_state(bus):
    """Only keep the states of calls from this board's internal modem."""
    manager = bus.get_object(MM, ROOT, introspect=False)
    objects = manager.GetManagedObjects(
        dbus_interface='org.freedesktop.DBus.ObjectManager', timeout=2)
    states = set()
    for interfaces in objects.values():
        if interfaces.get(MODEM, {}).get('PrimaryPort') != 'ttyCCCI0':
            continue
        for path in interfaces.get(VOICE, {}).get('Calls', []):
            call = bus.get_object(MM, path, introspect=False)
            try:
                states.add(int(call.Get(CALL, 'State', dbus_interface=PROPS, timeout=1)))
            except dbus.DBusException as error:
                # The object can disappear before Voice.Calls is updated.
                if error.get_dbus_name() not in ('org.freedesktop.DBus.Error.UnknownMethod',
                                                 'org.freedesktop.DBus.Error.UnknownObject'):
                    raise
    if ACTIVE in states:
        return ACTIVE
    if RINGING_OUT in states:
        return RINGING_OUT
    return None


class Audio:
    def __init__(self, fd):
        self.fd = fd
        self.stack = ExitStack()
        self.mute = None
        self.muted = None

    def close(self):
        if self.mute is not None:
            self.mute = None
            self.stack.close()
            logging.info('speech closed')

    def sync(self, state, muted):
        if state not in (RINGING_OUT, ACTIVE):
            self.close()
            return
        muted = state != ACTIVE or muted
        if self.mute is None:
            self.mute = self.stack.enter_context(conversation(self.fd, muted))
            logging.info('speech connected')
        elif self.muted != muted:
            self.mute(muted)
        self.muted = muted


def main():
    from dbus.mainloop.glib import DBusGMainLoop
    from gi.repository import GLib, GLibUnix

    logging.basicConfig(level=logging.INFO, format='%(message)s')
    if (os.getenv('LISTEN_FDS'), os.getenv('LISTEN_FDNAMES'),
            os.getenv('LISTEN_PID')) != ('1', 'speech', str(os.getpid())):
        raise RuntimeError('expected ccci_aud via systemd OpenFile')
    fd = 3
    os.set_inheritable(fd, False)
    os.set_blocking(fd, False)
    startup(fd)
    audio = Audio(fd)
    DBusGMainLoop(set_as_default=True)
    bus = dbus.SystemBus()
    loop = GLib.MainLoop()
    session = None
    timer = None

    def dialer_muted():
        nonlocal session
        if session is None or not session.get_is_connected():
            session = dbus.SessionBus()
            session.set_exit_on_disconnect(False)
            session.add_signal_receiver(refresh, 'muteChanged', DIALER, DIALER, UTILS)
        dialer = session.get_object(DIALER, UTILS, introspect=False)
        return bool(dialer.mute(dbus_interface=DIALER, timeout=1))

    def refresh(*args):
        nonlocal timer
        try:
            state = call_state(bus) if bus.name_has_owner(MM) else None
            muted = True
            if state == ACTIVE:
                try:
                    muted = dialer_muted()
                except dbus.DBusException:
                    logging.warning('DialerUtils unavailable, keeping microphone muted')
            audio.sync(state, muted)
            if audio.mute is not None and timer is None:
                timer = GLib.timeout_add_seconds(2, check_active)
        except Exception:
            logging.exception('cannot update call audio')
            audio.close()

    def check_active():
        nonlocal timer
        if audio.mute is None:
            timer = None
            return False
        refresh()
        return True

    bus.set_exit_on_disconnect(False)
    bus.add_signal_receiver(refresh, 'StateChanged', CALL, MM)
    for event in ('CallAdded', 'CallDeleted'):
        bus.add_signal_receiver(refresh, event, VOICE, MM)
    bus.add_signal_receiver(refresh, 'NameOwnerChanged', 'org.freedesktop.DBus',
                            'org.freedesktop.DBus', arg0=MM)
    bus.call_on_disconnection(lambda _: loop.quit())
    GLibUnix.signal_add(GLib.PRIORITY_DEFAULT, signal.SIGTERM, loop.quit)
    try:
        logging.info('watching MD1 calls')
        refresh()
        loop.run()
    finally:
        audio.close()


if __name__ == '__main__':
    main()
