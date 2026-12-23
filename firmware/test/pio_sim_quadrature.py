# Instruction-level simulation of drivers/quadrature.pio, on the words pioasm
# assembled, decoded with quadrature.c's own step table. Needs a firmware
# build first (it reads pioasm's generated header).
import glob, os, re
here = os.path.dirname(os.path.abspath(__file__))
matches = glob.glob(os.path.join(here, "..", "build", "**", "quadrature.pio.h"), recursive=True)
assert matches, "build the firmware first (pioasm generates quadrature.pio.h)"
hdr = open(matches[0]).read()
words = [int(x, 16) for x in re.findall(r"^\s+0x([0-9a-f]{4}),", hdr, re.M)]
wrap_target = int(re.search(r"_wrap_target (\d+)", hdr).group(1))
wrap = int(re.search(r"quadrature_wrap (\d+)", hdr).group(1))
src = open(os.path.join(here, "..", "src", "drivers", "quadrature.c")).read()
STEP = [int(v) for v in re.search(r"k_step\[16\] = \{([^}]*)\}", src).group(1).split(",")]


def run(pins):
    """The states pushed while the pins read `pins`, one value an instruction."""
    pc, x, y, isr, pushed = wrap_target, pins[0], 0, 0, []
    for p in pins:
        assert pc < len(words), "the program ran off its end"
        w = words[pc]
        nxt = wrap_target if pc == wrap else pc + 1
        if w == 0xA0C3:
            isr = 0  # mov isr, null
        elif w == 0x4002:
            isr = (isr << 2 | p) & 0xFFFFFFFF  # in pins, 2
        elif w == 0xA046:
            y = isr  # mov y, isr
        elif w & 0xFFE0 == 0x00A0:
            nxt = w & 0x1F if x != y else nxt  # jmp x!=y
        elif w == 0xA022:
            x = y  # mov x, y
        elif w == 0x8000:
            pushed.append(isr)  # push noblock
            isr = 0
        else:
            raise AssertionError(f"unknown instruction {w:04x}")
        pc = nxt
    return pushed


def quarters(pins):
    last, total = pins[0], 0
    for s in run(pins):
        total += STEP[last << 2 | s]
        last = s
    return total


CW = [0b11, 0b10, 0b00, 0b01]  # B, A: one way round
for turn, sign in ((CW, 1), (CW[::-1], -1)):
    pins = [s for i in range(41) for s in [turn[i % 4]] * 20]  # 40 quarter steps
    n = quarters(pins)
    assert abs(n) == 40, f"40 quarter steps counted as {n}"
    first = n if sign == 1 else first
    assert sign == 1 or n == -first, "the other way counts the other way"
# A contact that bounces settles on one step; pins at rest push nothing.
bounce = [0b11] * 20 + [0b10, 0b10, 0b10, 0b10, 0b10, 0b10, 0b11, 0b11, 0b11, 0b11, 0b11, 0b11] * 3 + [0b10] * 40
assert abs(quarters(bounce)) == 1, "a bouncing contact is one step"
assert run([0b11] * 200) == [], "at rest it says nothing"
print("quadrature PIO: 40 steps each way, a bounce is one step, quiet at rest")
