from __future__ import annotations

from dataclasses import dataclass, field

from . import msr as msr_mod
from .msr import Msr, MsrError
from .paths import Paths

PLANES = {
    "core": 0,
    "gpu": 1,
    "cache": 2,
    "uncore": 3,
    "analogio": 4,
}

MIN_OFFSET_MV = -250.0
MAX_OFFSET_MV = 0.0
MAX_FORCED_OFFSET_MV = 100.0


@dataclass
class UndervoltOffsets:
    offsets: dict[str, float] = field(default_factory=dict)

    def to_dict(self) -> dict[str, float]:
        return dict(self.offsets)

    @classmethod
    def from_dict(cls, data: dict) -> "UndervoltOffsets":
        out: dict[str, float] = {}
        for plane, value in (data or {}).items():
            if plane not in PLANES:
                raise ValueError(f"unknown voltage plane: {plane!r}")
            out[plane] = float(value)
        return cls(offsets=out)


class Undervolt:
    def __init__(self, paths: Paths, cpus: list[int] | None = None) -> None:
        self.paths = paths
        self.msrs = [Msr(paths, c) for c in (cpus if cpus else [0])]

    def _primary(self) -> Msr:
        return self.msrs[0]

    def available(self) -> bool:
        return all(m.writable() for m in self.msrs)

    def cfg_locked(self) -> bool:
        return msr_mod.cfg_locked(self._primary())

    def read_offsets(self) -> UndervoltOffsets:
        primary = self._primary()
        out: dict[str, float] = {}
        for plane, idx in PLANES.items():
            primary.write(msr_mod.MSR_UNDERVOLT, msr_mod.pack_uv_mailbox(idx))
            raw = primary.read(msr_mod.MSR_UNDERVOLT) & 0xFFFFFFFF
            out[plane] = msr_mod.raw_offset_to_mv(raw)
        return UndervoltOffsets(offsets=out)

    def apply(self, offsets: UndervoltOffsets, force: bool = False) -> None:
        for plane, mv in offsets.offsets.items():
            if plane not in PLANES:
                raise ValueError(f"unknown voltage plane: {plane!r}")
            hi = MAX_FORCED_OFFSET_MV if force else MAX_OFFSET_MV
            if not MIN_OFFSET_MV <= mv <= hi:
                raise ValueError(
                    f"offset for {plane} out of safe range "
                    f"[{MIN_OFFSET_MV}, {hi}] mV (use --force to allow positive offsets)"
                )
        if not self.available():
            raise MsrError(
                "MSR nodes not writable (modprobe msr, run as root)"
            )
        if self.cfg_locked():
            raise MsrError(
                "CFG Lock is set (IA32_FEATURE_CONTROL bit 0): undervolting is "
                "locked by firmware and MSR 0x150 writes are ignored"
            )
        for plane, mv in offsets.offsets.items():
            idx = PLANES[plane]
            raw = msr_mod.mv_to_raw_offset(mv)
            value = msr_mod.pack_uv_mailbox(idx, raw)
            for m in self.msrs:
                m.write(msr_mod.MSR_UNDERVOLT, value)
        check = self.read_offsets()
        for plane, mv in offsets.offsets.items():
            got = check.offsets.get(plane, 0.0)
            want = msr_mod.raw_offset_to_mv(msr_mod.mv_to_raw_offset(mv))
            if abs(got - want) > 0.01:
                raise MsrError(
                    f"undervolt write did not stick for {plane}: "
                    f"wanted {want} mV, read {got} mV (locked or unsupported CPU)"
                )

    def reset(self) -> None:
        self.apply(UndervoltOffsets(offsets={p: 0.0 for p in PLANES}))
