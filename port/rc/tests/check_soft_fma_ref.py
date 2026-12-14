#!/usr/bin/env python3
"""Cross-check of the C reference in test_ppu_soft_fma.c (R&C patch 7143) with Python's exact rational arithmetic.

Reads `test_ppu_soft_fma dump N SEED` output ("d A C B R" / "f X Z Y R", hex bit patterns) and recomputes R from
Fraction(a) * Fraction(c) + Fraction(b), rounded once to the format by an independent routine (and, for doubles,
also by CPython's correctly rounded int/int true division). Special operands follow the same rule as the C side:
first NaN of (a, b, c) quieted, invalid -> positive default QNaN, -0 only for (-0) + (-0) with a zero product.
Exit 0 = every line agrees ("ok N checks"), 1 = a mismatch (printed)."""
import struct
import sys
from fractions import Fraction

FMT = {  # precision, emin, emax, exponent bits, total bits
    "d": (53, -1022, 1023, 11, 64),
    "f": (24, -126, 127, 8, 32),
}


def decode(bits, kind):
    p, emin, emax, eb, n = FMT[kind]
    sign = bits >> (n - 1)
    e = (bits >> (p - 1)) & ((1 << eb) - 1)
    frac = bits & ((1 << (p - 1)) - 1)
    if e == (1 << eb) - 1:
        return ("nan" if frac else "inf"), sign
    if e == 0:
        return Fraction(frac) * Fraction(2) ** (emin - (p - 1)), sign
    return Fraction(frac | (1 << (p - 1))) * Fraction(2) ** (e - (1 << (eb - 1)) + 1 - (p - 1)), sign


def encode(v, kind, neg_zero=False):
    """round v (a Fraction, nonzero, or exact 0) once to the format, nearest-even"""
    p, emin, emax, eb, n = FMT[kind]
    if v == 0:
        return (1 << (n - 1)) if neg_zero else 0
    sign = 1 if v < 0 else 0
    m = abs(v)
    # E = floor(log2 m)
    E = m.numerator.bit_length() - m.denominator.bit_length()
    if Fraction(2) ** E > m:
        E -= 1
    while Fraction(2) ** (E + 1) <= m:
        E += 1
    q = max(E, emin) - (p - 1)
    scaled = m / Fraction(2) ** q
    k = scaled.numerator // scaled.denominator
    rem = scaled - k
    if rem > Fraction(1, 2) or (rem == Fraction(1, 2) and k % 2 == 1):
        k += 1
    inf = (((1 << eb) - 1) << (p - 1)) | (sign << (n - 1))
    if E >= emin:
        if k == 1 << p:
            k >>= 1
            E += 1
        if E > emax:
            return inf
        return (sign << (n - 1)) | ((E + (1 << (eb - 1)) - 1) << (p - 1)) | (k & ((1 << (p - 1)) - 1))
    return (sign << (n - 1)) | k  # subnormal, a carry gives the smallest normal


def expect(kind, ua, uc, ub):
    p, emin, emax, eb, n = FMT[kind]
    qbit = 1 << (p - 2)
    dnan = (((1 << eb) - 1) << (p - 1)) | qbit
    (va, sa), (vc, sc), (vb, sb) = decode(ua, kind), decode(uc, kind), decode(ub, kind)
    for v, u in ((va, ua), (vb, ub), (vc, uc)):
        if v == "nan":
            return u | qbit
    sp = sa ^ sc
    if va == "inf" or vc == "inf":
        if va == 0 or vc == 0:
            return dnan
        if vb == "inf" and sb != sp:
            return dnan
        return (sp << (n - 1)) | (((1 << eb) - 1) << (p - 1))
    if vb == "inf":
        return ub
    prod = va * vc * (-1 if sp else 1)
    b = vb * (-1 if sb else 1)
    exact = prod + b
    if exact == 0:
        return encode(exact, kind, neg_zero=(va * vc == 0 and vb == 0 and sp == 1 and sb == 1))
    return encode(exact, kind)


def main():
    checks = bad = cross = 0
    for line in sys.stdin:
        f = line.split()
        if len(f) != 5 or f[0] not in FMT:
            continue
        kind = f[0]
        ua, uc, ub, ur = (int(x, 16) for x in f[1:])
        want = expect(kind, ua, uc, ub)
        checks += 1
        if want != ur:
            bad += 1
            if bad <= 10:
                print(f"MISMATCH {kind} {f[1]} {f[2]} {f[3]}: C reference {ur:x}, Fraction {want:x}")
        if kind == "d":
            va, sa = decode(ua, kind)
            vc, sc = decode(uc, kind)
            vb, sb = decode(ub, kind)
            if all(isinstance(v, Fraction) for v in (va, vc, vb)):
                exact = va * vc * (-1 if sa ^ sc else 1) + vb * (-1 if sb else 1)
                if exact != 0:
                    try:
                        cr = struct.unpack("<Q", struct.pack("<d", exact.numerator / exact.denominator))[0]
                    except OverflowError:
                        cr = (0xFFF << 52) if exact < 0 else (0x7FF << 52)
                    cross += 1
                    if cr != want:
                        bad += 1
                        if bad <= 10:
                            print(f"MISMATCH (CPython true division) {f[1]} {f[2]} {f[3]}: {cr:x} vs {want:x}")
    if checks == 0:
        print("FAIL: no input lines")
        return 1
    if bad:
        print(f"FAIL: {bad} mismatches in {checks} lines")
        return 1
    print(f"ok {checks} checks (C reference == Fraction rounding; {cross} doubles also == CPython int/int division)")
    return 0


if __name__ == "__main__":
    sys.exit(main())
