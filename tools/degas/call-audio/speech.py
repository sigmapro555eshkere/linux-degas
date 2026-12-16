# SPDX-License-Identifier: GPL-2.0-only
"""MT6897 MD1 call control. PCM samples stay on the AFE interconnect."""
import contextlib
import logging
import os
import select
import struct
import time

# eccci/inc/ccci_core.h, port_cfg.c (ccci_aud uses PORT_F_USER_HEADER).
TX, RX = 5, 4
MAGIC = 0xffffffff
UL_MUTE, DL_MUTE = 0x2f02, 0x2f03
ON, OFF = 0x2f20, 0x2f21


def mailbox(command, value=0):
    return struct.pack('<IHHII', MAGIC, value, command, TX, 0)


def speech_on(muted=False):
    # SpeechDriverNormal::configSpeechInfo, normal call, no DSP or EMI.
    info = bytearray(128)
    info[2] = 3  # PCM 48 kHz
    info[0x11] = int(muted)
    info[0x12] = 2  # speechEnhancementMaskWrapper(0)
    info[0x54] = 2  # dual smart PA
    body = struct.pack('<HHH', 0xa2a2, 0x19, len(info)) + info
    # port_dev_write replaces data[1] with the length including ccci_header.
    return struct.pack('<IIIHH', 0, len(body), TX, len(body), ON) + body


def exchange(fd, packet):
    cmd = struct.unpack_from('<H', packet, 6 if len(packet) == 16 else 14)[0]
    start = time.monotonic()
    if os.write(fd, packet) != len(packet):
        raise OSError('short CCCI write')
    while True:
        left = start + 1 - time.monotonic()
        if left <= 0 or not select.select([fd], [], [], left)[0]:
            raise TimeoutError(f'no ACK for {cmd:#06x}')
        try:
            frame = os.read(fd, 4096)
        except BlockingIOError:
            continue
        if not frame:
            raise OSError('closed CCCI port')
        if len(frame) != 16:
            logging.warning('unexpected CCCI frame size %d', len(frame))
            continue
        magic, value, reply, channel, _seq, arg = struct.unpack('<IHHHHI', frame)
        # AF75 (speech mode) and AF90 (network codec) are unsolicited.
        if magic == MAGIC and channel == RX and reply in (0xaf75, 0xaf90):
            logging.debug('speech indication %04x', reply)
            continue
        if magic != MAGIC or channel != RX or reply != (cmd | 0x8000):
            logging.warning('unrelated frame %04x channel %d', reply, channel)
            continue
        logging.info('ACK %04x value=%d arg=%d in %.1f ms', reply, value, arg,
                     (time.monotonic() - start) * 1000)
        return


def startup(fd):
    # port_char_recv_skb queues MD_ALIVE even before the first open.
    while select.select([fd], [], [], 0)[0]:
        frame = os.read(fd, 4096)
        if not frame:
            raise OSError('closed CCCI port')
        if len(frame) == 58 and struct.unpack_from('<H', frame, 8)[0] == RX and (
            struct.unpack_from('<5H', frame, 12) == (42, 0xafa0, 0x1234, 0x1a, 32)
        ):
            if os.write(fd, mailbox(0x2fa0)) != 16:
                raise OSError('short MD_ALIVE reply')
            logging.info('answered MD_ALIVE')
        else:
            logging.warning('skipped queued frame size %d', len(frame))


@contextlib.contextmanager
def conversation(fd, muted):
    """Stop speech even when MD1 received SpeechOn but its ACK was lost."""
    from route import route
    with route() as gate:
        def update(disabled):
            # Disconnect both channels before muting and only reconnect
            # after an explicit unmute acknowledgement.
            if disabled:
                gate(True)
            exchange(fd, mailbox(UL_MUTE, int(disabled)))
            if not disabled:
                gate(False)
            logging.info('uplink %s', 'muted' if disabled else 'enabled')

        gate(True)
        try:
            exchange(fd, speech_on(True))
            exchange(fd, mailbox(DL_MUTE, 0))
            update(muted)
            yield update
        finally:
            exchange(fd, mailbox(OFF))
