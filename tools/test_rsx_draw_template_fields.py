"""Check the D3D12 template's explicit input/output coverage against capture."""
from pathlib import Path
import re

src=(Path(__file__).resolve().parents[1]/"libs/video/rsx_d3d12_backend.c").read_text()
def body(name,end):
    start=src.index("static void "+name+"(")
    return src[start:src.index(end,start)]
pure=body("dr_capture_static_state","static void dr_capture_dynamic_state")
poly=body("dr_capture_poly_offset","static DXGI_FORMAT")
def fields(name):
    m=re.search(r"(?m)^#define "+name+r"\(X\) (?:\\\n[ \t]+X\(\w+\) ?)+",src)
    assert m,name
    return set(re.findall(r"X\((\w+)\)",m[0]))
all_code=pure+poly
assert fields("DR_TEMPLATE_INPUT")==set(re.findall(r"\bst->(\w+)",all_code))-{"textures"}
assert fields("DR_TEMPLATE_OUTPUT")==set(re.findall(r"\bdr->(\w+)",all_code))-{"tex"}
assert fields("DR_TEMPLATE_TEX_INPUT")==set(re.findall(r"\bt->(\w+)",pure))
assert fields("DR_TEMPLATE_TEX_OUTPUT")==set(re.findall(r"\bdr->tex\[u\]\.(\w+)",pure))-{"set","cube"}
assert "cellGcmResolveLocated" not in pure
assert "dr_capture_zeta" not in pure
assert "cellGcmResolveLocated" in body("dr_capture_dynamic_state","/* Exact-key derived draw template.")
assert "dr_capture_dynamic_state(dr,st);" in body("dr_capture_extended_rsx_state","/* NV4097_SET_DEPTH_FUNC")
print("D3D12 draw template fields and dynamic address isolation passed")
