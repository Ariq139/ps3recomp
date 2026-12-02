"""Shared CLI policy for independent, guarded SPU lifting transformations."""
import argparse


_TRANSFORMS = (
    ("promote_float_regions", "Experimental exact SPU float and integer GPR regions; never cross a context/memory/branch barrier"),
    ("fuse_mfc_setup", "Fuse proven contiguous MFC latches before the original command"),
    ("forward_private_ls", "Forward proven same-address private LS values across bounded pure regions"),
    ("pair_fma", "Pair independent adjacent FMA instructions with guarded AVX-512 dispatch"),
)


def add_spu_optimization_arguments(parser):
    parser.add_argument("--optimize", action="store_true",
                        help="Enable guarded GPR promotion, MFC setup fusion, private LS forwarding and FMA pairing")
    for name, help_text in _TRANSFORMS:
        parser.add_argument("--" + name.replace("_", "-"),
                            action=argparse.BooleanOptionalAction, default=None,
                            help=help_text + " (override --optimize)")
    parser.add_argument("--gpr-region-length", type=int, choices=range(2, 33), default=8,
                        help="Bound promoted straight-line region length (2..32)")


def apply_spu_optimization_arguments(lifter, args):
    for name, _ in _TRANSFORMS:
        selected = getattr(args, name)
        enabled = args.optimize if selected is None else selected
        setattr(lifter, "float_regions" if name == "promote_float_regions" else name, enabled)
    lifter.gpr_region_length = args.gpr_region_length
