"""Inverse trigonometry and powers that give the same bits on every PC.

Windows' C runtime (which Python's math and numpy call) returns different
last digits for atan2, acos, asin and pow on different Windows versions:
Windows 11 and Windows Server 2022 disagreed on 0.1-8% of inputs, pow even
for squares (Python's x ** 2 is the runtime's pow, not x * x), while sin,
cos, tan, exp, log, hypot and cbrt agreed, and so did numpy's float32
functions; Palutena's dress keys came out different in four clips
(2026-12-19). Version B must build the same ROM everywhere, so the P6
pipeline uses these instead, and squares a scalar as x * x (exact).

atan and atan2 are fdlibm's (e_atan2.c, s_atan.c), under its notice:

    Copyright (C) 1993 by Sun Microsystems, Inc. All rights reserved.

    Developed at SunPro, a Sun Microsystems, Inc. business.
    Permission to use, copy, modify, and distribute this
    software is freely granted, provided that this notice
    is preserved.

asin and acos are atan2 of an exact square root.
Only IEEE additions, multiplications, divisions and square roots, which
every CPU rounds alike, so a result never depends on the PC. The scalar
functions (Python floats) and the numpy ones (np_*, element by element) do
the same operations in the same order and agree bit for bit; both are within
about 1 ulp of the exact value.

pow is correctly rounded: computed to 60 digits by Python's decimal module
(libmpdec, software, the same everywhere), then rounded to a double.
"""
from __future__ import annotations

import decimal
import math
from functools import lru_cache

import numpy as np

ATANHI = (4.63647609000806093515e-01, 7.85398163397448278999e-01,
          9.82793723247329054082e-01, 1.57079632679489655800e+00)
ATANLO = (2.26987774529616870924e-17, 3.06161699786838301793e-17,
          1.39033110312309984516e-17, 6.12323399573676603587e-17)
AT = (3.33333333333329318027e-01, -1.99999999998764832476e-01, 1.42857142725034663711e-01,
      -1.11111104054623557880e-01, 9.09088713343650656196e-02, -7.69187620504482999495e-02,
      6.66107313738753120669e-02, -5.83357013379057348645e-02, 4.97687799461593236017e-02,
      -3.65315727442169155270e-02, 1.62858201153657823623e-02)
PI = 3.14159265358979311600e+00
PI_LO = 1.22464679914735317720e-16
PI_O_2 = 1.57079632679489655800e+00
PI_O_4 = 7.85398163397448278999e-01
HUGE_ATAN = ATANHI[3] + ATANLO[3]
TWO66 = 7.378697629483820646e19      # 2**66
TWOM28 = 3.7252902984619140625e-09   # 2**-28
INF = math.inf


def _poly(t: float) -> tuple[float, float]:
    z = t * t
    w = z * z
    s1 = z * (AT[0] + w * (AT[2] + w * (AT[4] + w * (AT[6] + w * (AT[8] + w * AT[10])))))
    s2 = w * (AT[1] + w * (AT[3] + w * (AT[5] + w * (AT[7] + w * AT[9]))))
    return s1, s2


def atan(x: float) -> float:
    x = float(x)
    if x != x:
        return x
    ax = -x if x < 0.0 else x
    if ax >= TWO66:
        return HUGE_ATAN if x > 0.0 else -HUGE_ATAN
    if ax < 0.4375:
        if ax < TWOM28:
            return x
        s1, s2 = _poly(x)
        return x - x * (s1 + s2)
    if ax < 1.1875:
        if ax < 0.6875:
            i, t = 0, (2.0 * ax - 1.0) / (2.0 + ax)
        else:
            i, t = 1, (ax - 1.0) / (ax + 1.0)
    elif ax < 2.4375:
        i, t = 2, (ax - 1.5) / (1.0 + 1.5 * ax)
    else:
        i, t = 3, -1.0 / ax
    s1, s2 = _poly(t)
    z = ATANHI[i] - ((t * (s1 + s2) - ATANLO[i]) - t)
    return z if x >= 0.0 else -z


def atan2(y: float, x: float) -> float:
    y, x = float(y), float(x)
    if x != x or y != y:
        return x + y
    if x == 1.0:
        return atan(y)
    m = (1 if math.copysign(1.0, y) < 0.0 else 0) | (2 if math.copysign(1.0, x) < 0.0 else 0)
    if y == 0.0:
        return y if m < 2 else (PI if m == 2 else -PI)
    if x == 0.0:
        return PI_O_2 if y > 0.0 else -PI_O_2
    if x in (INF, -INF):
        if y in (INF, -INF):
            return (PI_O_4, -PI_O_4, 3.0 * PI_O_4, -3.0 * PI_O_4)[m]
        return (0.0, -0.0, PI, -PI)[m]
    if y in (INF, -INF):
        return PI_O_2 if y > 0.0 else -PI_O_2
    k = math.frexp(y)[1] - math.frexp(x)[1]
    if k > 60:
        z = PI_O_2 + 0.5 * PI_LO
    elif x < 0.0 and k < -60:
        z = 0.0
    else:
        z = atan(abs(y / x))
    if m == 0:
        return z
    if m == 1:
        return -z
    if m == 2:
        return PI - (z - PI_LO)
    return (z - PI_LO) - PI


def asin(x: float) -> float:
    x = float(x)
    if not -1.0 <= x <= 1.0:
        raise ValueError("math domain error")
    return atan2(x, math.sqrt((1.0 - x) * (1.0 + x)))


def acos(x: float) -> float:
    x = float(x)
    if not -1.0 <= x <= 1.0:
        raise ValueError("math domain error")
    return atan2(math.sqrt((1.0 - x) * (1.0 + x)), x)


# ---------------------------------------------------------------- numpy

def _out(res: np.ndarray):
    return res[()] if res.ndim == 0 else res


# fdlibm's argument reduction as one formula, t = (A*|x| + B) / (C + D*|x|),
# and its table entry (HI, LO): the small range takes t = |x| and 0, 0, the
# same double as fdlibm's x - x*(s1+s2). Few numpy operations whatever the
# size (the skirt solver calls these on a few points, hundreds of thousands
# of times), the same bits as the scalar functions.
_BOUNDS = np.array([0.4375, 0.6875, 1.1875, 2.4375])
_RED = np.array([
    [1.0, 0.0, 1.0, 0.0, 0.0, 0.0],
    [2.0, -1.0, 2.0, 1.0, ATANHI[0], ATANLO[0]],
    [1.0, -1.0, 1.0, 1.0, ATANHI[1], ATANLO[1]],
    [1.0, -1.5, 1.0, 1.5, ATANHI[2], ATANLO[2]],
    [0.0, -1.0, 0.0, 1.0, ATANHI[3], ATANLO[3]],
])
_TOP = np.array([AT[10], AT[9]])[:, None]           # s1's and s2's Horner steps side by side
_STEPS = np.array([[AT[8], AT[7]], [AT[6], AT[5]], [AT[4], AT[3]], [AT[2], AT[1]]])[:, :, None]


def _atan_abs(ax: np.ndarray) -> np.ndarray:
    """atan of a 1-D array of |x| (or NaN), fdlibm's operations; from 2**66
    on (infinity too) its value is the same double as fdlibm's."""
    ax = np.minimum(ax, TWO66)
    r = _RED[np.searchsorted(_BOUNDS, ax, side="right")].T
    t = (r[0] * ax + r[1]) / (r[2] + r[3] * ax)
    z = t * t
    w = z * z
    acc = _TOP * w
    for c in _STEPS:
        acc = (c + acc) * w
    s1 = z * (AT[0] + acc[0])
    return r[4] - ((t * (s1 + acc[1]) - r[5]) - t)


def np_atan(x):
    x = np.asarray(x, dtype=np.float64)
    with np.errstate(all="ignore"):
        res = np.copysign(_atan_abs(np.abs(x).ravel()), x.ravel()).reshape(x.shape)
    return _out(res)


def np_atan2(y, x):
    y, x = np.broadcast_arrays(np.asarray(y, dtype=np.float64), np.asarray(x, dtype=np.float64))
    with np.errstate(all="ignore"):
        q = (y / x).ravel()
        if not (np.isfinite(q) & (q != 0.0)).all():
            return _np_atan2_special(y, x)      # zeros, infinities, NaN, a quotient out of range
        # fdlibm's shortcuts past 2**60 and below 2**-60 give these same doubles.
        z = _atan_abs(np.abs(q))
        res = np.copysign(np.where(x.ravel() > 0.0, z, PI - (z - PI_LO)), y.ravel()).reshape(y.shape)
    return _out(res)


def _np_atan2_special(y, x):
    """np_atan2 for any values: fdlibm's cases one by one (slower)."""
    y, x = np.broadcast_arrays(np.asarray(y, dtype=np.float64), np.asarray(x, dtype=np.float64))
    m = np.signbit(y).astype(np.int64) | (np.signbit(x).astype(np.int64) << 1)
    with np.errstate(all="ignore"):
        k = np.frexp(y)[1] - np.frexp(x)[1]
        z = np.asarray(np_atan(np.abs(y / x)), dtype=np.float64)
        z = np.where(k > 60, PI_O_2 + 0.5 * PI_LO, np.where((x < 0.0) & (k < -60), 0.0, z))
        res = np.where(m == 0, z, np.where(m == 1, -z, np.where(m == 2, PI - (z - PI_LO), (z - PI_LO) - PI)))
        yinf, xinf = np.isinf(y), np.isinf(x)
        res = np.where(yinf, np.where(y > 0.0, PI_O_2, -PI_O_2), res)
        res = np.where(xinf & yinf, np.choose(m, (PI_O_4, -PI_O_4, 3.0 * PI_O_4, -3.0 * PI_O_4)), res)
        res = np.where(xinf & ~yinf, np.choose(m, (0.0, -0.0, PI, -PI)), res)
        res = np.where(x == 0.0, np.where(y > 0.0, PI_O_2, -PI_O_2), res)
        res = np.where(y == 0.0, np.where(m < 2, y, np.where(m == 2, PI, -PI)), res)
        res = np.where(x == 1.0, np.asarray(np_atan(y), dtype=np.float64), res)
        res = np.where(np.isnan(x) | np.isnan(y), x + y, res)
    return _out(res)


def np_asin(x):
    x = np.asarray(x, dtype=np.float64)
    with np.errstate(invalid="ignore"):
        return np_atan2(x, np.sqrt((1.0 - x) * (1.0 + x)))


def np_acos(x):
    x = np.asarray(x, dtype=np.float64)
    with np.errstate(invalid="ignore"):
        return np_atan2(np.sqrt((1.0 - x) * (1.0 + x)), x)


# ---------------------------------------------------------------- powers

# 60 significant digits: libmpdec's power goes through its correctly
# rounded exp and ln; one more rounding makes the double.
_DEC = decimal.Context(prec=60, rounding=decimal.ROUND_HALF_EVEN, Emax=decimal.MAX_EMAX,
                       Emin=decimal.MIN_EMIN, traps=[])


def pow(x: float, y: float) -> float:
    """x ** y correctly rounded (math.pow's results, without its PC's last
    digits). A square is x * x, the same value, faster."""
    x, y = float(x), float(y)
    if x == 0.0 or y == 0.0 or x == 1.0 or not (math.isfinite(x) and math.isfinite(y)):
        return math.pow(x, y)       # the exact special cases (CPython's own)
    return _pow(x, y)


@lru_cache(maxsize=1 << 16)
def _pow(x: float, y: float) -> float:
    if x < 0.0:
        if y != math.floor(y):
            raise ValueError("math domain error")
        v = _pow(-x, y)
        return -v if math.fmod(y, 2.0) != 0.0 else v
    v = float(_DEC.power(decimal.Decimal(x), decimal.Decimal(y)))
    if math.isinf(v):
        raise OverflowError("math range error")
    return v


def np_pow(x, y: float):
    """pow element by element, for a scalar exponent: each distinct value
    once; NaN where the power is undefined and inf past the range, as numpy
    gives. A float32 array stays float32, its exponent float32 as numpy
    makes it (0.6 is 0.60000002), the double result rounded."""
    x = np.asarray(x)
    dt = np.float32 if x.dtype == np.float32 else np.float64
    x = np.ascontiguousarray(x, dtype=dt)
    if dt is np.float32:
        y = float(np.float32(y))
    keys, inv = np.unique(x.ravel().view(np.int32 if dt is np.float32 else np.int64), return_inverse=True)
    vals = []
    for v in keys.view(dt).tolist():
        try:
            vals.append(pow(v, y))
        except ValueError:
            vals.append(math.nan)
        except OverflowError:
            vals.append(math.inf)
    res = np.asarray(vals, dtype=np.float64).astype(dt)[inv.ravel()].reshape(x.shape)
    return _out(res)
