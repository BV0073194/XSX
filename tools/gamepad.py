"""Local XInput controls for the focused Linux research dashboard."""
import ctypes
import time


_UP, _DOWN, _LEFT, _RIGHT = 1, 2, 4, 8
_A, _B = 0x1000, 0x2000
_COMMANDS = ((_UP, "key up"), (_DOWN, "key down"), (_LEFT, "key left"),
             (_RIGHT, "key right"), (_A, "key ret"), (_B, "key back"))
_PRESS, _RELEASE = 16000, 8000


class _State(ctypes.Structure):
    # XINPUT_STATE with the embedded XINPUT_GAMEPAD laid out in place.
    _fields_ = [("packet", ctypes.c_uint32), ("buttons", ctypes.c_uint16),
                ("lt", ctypes.c_uint8), ("rt", ctypes.c_uint8),
                ("lx", ctypes.c_int16), ("ly", ctypes.c_int16),
                ("rx", ctypes.c_int16), ("ry", ctypes.c_int16)]


def _system_reader():
    try:
        # LOAD_LIBRARY_SEARCH_SYSTEM32 keeps the library lookup in Windows.
        get_state = ctypes.WinDLL("xinput1_4.dll", winmode=0x800).XInputGetState
    except (AttributeError, OSError):
        return None
    get_state.argtypes = (ctypes.c_uint32, ctypes.POINTER(_State))
    get_state.restype = ctypes.c_uint32
    state = _State()

    def read(slot):
        if get_state(slot, ctypes.byref(state)) == 0:
            return state.buttons, state.lx, state.ly
        return None

    return read


def _axis(value, previous, negative, positive):
    if value > _PRESS or (value > _RELEASE and previous & positive):
        return positive
    if value < -_PRESS or (value < -_RELEASE and previous & negative):
        return negative
    return 0


class Gamepad:
    """Poll one controller. A reader returns (buttons, left_x, left_y) or None."""

    def __init__(self, read=None, clock=time.monotonic):
        self._read = _system_reader() if read is None else read
        self._clock = clock
        self._retry = 0.0
        self.slot = None
        self._held = None
        self._stick = 0

    def _sample(self, slot):
        try:
            sample = self._read(slot)
        except OSError:
            return None
        if (isinstance(sample, tuple) and len(sample) == 3 and all(type(v) is int for v in sample)
                and 0 <= sample[0] <= 65535 and all(-32768 <= v <= 32767 for v in sample[1:])):
            return sample
        return None

    def poll(self, active: bool) -> tuple[str, ...]:
        if not active or self._read is None:
            self._held = None
            return ()

        now = self._clock()
        if self.slot is None and now < self._retry:
            return ()
        for slot in range(4) if self.slot is None else (self.slot,):
            sample = self._sample(slot)
            if sample is not None:
                self.slot = slot
                break
        else:
            self.slot = self._held = None
            self._retry = now + 1.5
            return ()

        buttons, x, y = sample
        buttons &= _UP | _DOWN | _LEFT | _RIGHT | _A | _B
        if self._held is None:
            # Ignore held inputs on connection, focus return and resume.
            if not buttons and max(abs(x), abs(y)) <= _RELEASE:
                self._held = self._stick = 0
            return ()

        self._stick = (_axis(x, self._stick, _LEFT, _RIGHT)
                       | _axis(y, self._stick, _DOWN, _UP))
        down = buttons | self._stick
        pressed = down & ~self._held
        # Remember both sides of a conflict. Releasing one must not press the other.
        self._held = down
        for pair in (_UP | _DOWN, _LEFT | _RIGHT, _A | _B):
            if down & pair == pair:
                pressed &= ~pair
        return tuple(command for bit, command in _COMMANDS if pressed & bit)
