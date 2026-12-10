"""Shared generation-time XRD register-region defaults.

Explicit legacy values (including empty) win. No diagnostics, native loop
experiments, worker policy, or other source transforms are enabled here.
"""
import os

XRD_REGION_FLAGS = frozenset((
    "PS3RECOMP_PROMOTE_SPU_GPRS",
    "PS3RECOMP_SPU_EXTRA_REGIONS",
    "PS3RECOMP_SPU_CFG_REGIONS",
    "PS3RECOMP_SPU_CFG_ENTRY_LIVENESS",
    "PS3RECOMP_SPU_LS_GPR_REGIONS",
))


def xrd_region_enabled(name, env=None):
    if name not in XRD_REGION_FLAGS:
        raise ValueError(f"Not an XRD register-region flag: {name}")
    env = os.environ if env is None else env
    return env.get(name, env.get("PS3RECOMP_XRD_OPTIMIZE")) == "1"
