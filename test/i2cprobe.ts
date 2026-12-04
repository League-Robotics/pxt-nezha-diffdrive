// Cutebot Pro V2.1 hardware probe: board version, the 0xA0 read slots,
// an I2C bus scan, and the same slots again around short in-place spins,
// so a gyro angle (ELECFREAKS: V2.1.0 "added gyroscope") shows up as the
// slot that changes with rotation. Uses no diffDrive motion code. Prints
// PROBE: lines on serial and repeats every 20 s.
const BOOT_VERSION = "00.00"
const BOOT_ROBOT = "unknown"
const CB = 0x10

function cmd(c: number, params: number[]) {
    const b = pins.createBuffer(params.length + 4)
    b[0] = 0xFF; b[1] = 0xF9; b[2] = c; b[3] = params.length
    for (let i = 0; i < params.length; i++) b[i + 4] = params[i]
    pins.i2cWriteBuffer(CB, b)
    basic.pause(2)
}

const HEXDIGITS = "0123456789abcdef"
function h2(v: number): string {
    return HEXDIGITS.charAt((v >> 4) & 15) + HEXDIGITS.charAt(v & 15)
}

function hexBytes(b: Buffer): string {
    let s = ""
    for (let i = 0; i < b.length; i++) s += h2(b[i]) + " "
    return s
}

function sweep(tag: string) {
    for (let k = 0; k < 16; k++) {
        cmd(0xA0, [k])
        const r = pins.i2cReadBuffer(CB, 4)
        serial.writeLine("PROBE:" + tag + " a0[" + k + "] " + hexBytes(r))
    }
}

function wheels(l: number, r: number) {
    // 0x10: wheel=2 (both), |L|, |R|, direction bits (bit0 left reverse, bit1 right reverse)
    let dir = 0
    if (l < 0) dir |= 1
    if (r < 0) dir |= 2
    cmd(0x10, [2, Math.abs(l), Math.abs(r), dir])
}

function scan() {
    let found = ""
    const one = pins.createBuffer(1)
    for (let a = 8; a < 0x78; a++) {
        if (a == CB) continue
        if (pins.i2cWriteBuffer(a, one) == 0) found += "0x" + h2(a) + " "
    }
    serial.writeLine("PROBE:scan " + (found == "" ? "none" : found) + "(0x10 is the board)")
}

basic.showString("P")
serial.writeLine("PROBE:boot v=" + BOOT_VERSION + " robot=" + BOOT_ROBOT)
while (true) {
    cmd(0xA0, [0])
    const v = pins.i2cReadBuffer(CB, 3)
    serial.writeLine("PROBE:version V " + v[0] + "." + v[1] + "." + v[2])
    scan()
    sweep("rest0")
    wheels(-25, 25); basic.pause(1500); wheels(0, 0); basic.pause(600)
    sweep("afterLeft")
    wheels(25, -25); basic.pause(1500); wheels(0, 0); basic.pause(600)
    sweep("afterRight")
    serial.writeLine("PROBE:done")
    basic.pause(20000)
}
