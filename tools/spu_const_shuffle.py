"""Bounded straight-line proof for compile-time SPU shuffle controls.

All values use architectural byte order. Only explicitly pure helpers retain
unrelated facts; every context-aware instruction, gap or entry clears them.
The emitted C immediate/operand spelling is checked before deriving a value.
"""
import re

_ASSIGN = re.compile(r"ctx->gpr\[(\d+)\] = spu_([a-z0-9]+)\(([^()]*)\);")
_REG = re.compile(r"ctx->gpr\[(\d+)\]")
_IMM = re.compile(r"-?(?:0x[0-9a-fA-F]+|[0-9]+)")
_CONST_OPS = {"il", "ila", "ilh", "ilhu", "iohl", "fsmbi", "cbd", "chd", "cwd", "cdd",
              "or", "and", "xor", "ori", "andi", "xori"}

def _word(x):
    return (x & 0xffffffff).to_bytes(4, "big")

def _mask_words(host_bytes):
    return "spu_shufb_mask_words(" + ", ".join(
        "0x%08Xu" % int.from_bytes(host_bytes[i:i+4], "little")
        for i in range(0,16,4)) + ")"

def decode_control(mask):
    a, b, fill = [bytearray(16) for _ in range(3)]
    for i, s in enumerate(mask):
        h = i ^ 3
        a[h] = b[h] = 0x80
        if s & 0x80:
            fill[h] = 0x80 if s & 0xe0 == 0xe0 else 0xff if s & 0xc0 == 0xc0 else 0
        else:
            (b if s & 16 else a)[h] = (s & 15) ^ 3
    return a,b,fill

def word_permutation(mask):
    if any(s & 0x80 for s in mask):
        return None
    source = (mask[0] >> 4) & 1
    imm = 0
    for lane in range(4):
        group = [s & 31 for s in mask[lane*4:lane*4+4]]
        base = group[0]
        if base & 3 or (base >> 4) != source or group != list(range(base,base+4)):
            return None
        imm |= ((base & 15) >> 2) << (2*lane)
    return source, imm

class ShuffleFacts:
    def __init__(self):
        self.values = {}
        self.loaded = {}
    def clear(self):
        self.values.clear()
        self.loaded.clear()
    def remember_load(self, dest, mask):
        # Guesses never become unconditional constants, including through
        # arithmetic derived from their registers. Validate the actual
        # loaded control at the eventual shufb.
        self.clear()
        if len(mask) == 16:
            self.loaded[dest] = bytes(mask)
    def rewrite(self, mnemonic, statement, pure):
        m = _ASSIGN.fullmatch(statement or "")
        if not m or m[2] != mnemonic:
            self.clear()
            return statement
        dest, op, args = int(m[1]), m[2], [s.strip() for s in m[3].split(",")]
        regs = [_REG.fullmatch(x) for x in args]
        v = [self.values.get(int(r[1])) if r else None for r in regs]
        imm = [int(x,0) if _IMM.fullmatch(x) else None for x in args]
        out = None
        if op in ("il","ila","ilh","ilhu","fsmbi") and len(args)==1 and imm[0] is not None:
            n = imm[0]
            if op == "il": out = _word(n)*4
            elif op == "ila": out = _word(n & 0x3ffff)*4
            elif op == "ilh": out = (n & 0xffff).to_bytes(2,"big")*8
            elif op == "ilhu": out = _word((n & 0xffff)<<16)*4
            else: out = bytes(255 if n & (1<<(15-i)) else 0 for i in range(16))
        elif op == "iohl" and len(args)==2 and v[0] is not None and imm[1] is not None:
            out = b"".join(_word(int.from_bytes(v[0][i:i+4],"big") | (imm[1]&0xffff)) for i in range(0,16,4))
        elif op in ("cbd","chd","cwd","cdd") and len(args)==2 and v[0] is not None and imm[1] is not None:
            width = {"cbd":1,"chd":2,"cwd":4,"cdd":8}[op]
            pos = ((int.from_bytes(v[0][:4],"big")+imm[1]) & 15) & ~(width-1)
            buf = bytearray(range(16,32))
            first = max(0,4-width)
            buf[pos:pos+width] = bytes(range(first,first+width))
            out = bytes(buf)
        elif op in ("or","and","xor") and len(args)==2:
            if op == "xor" and args[0]==args[1] and regs[0]:
                out = bytes(16)
            elif all(x is not None for x in v):
                f = {"or":lambda a,b:a|b,"and":lambda a,b:a&b,"xor":lambda a,b:a^b}[op]
                out = bytes(f(a,b) for a,b in zip(*v))
        elif op in ("ori","andi","xori") and len(args)==2 and v[0] is not None and imm[1] is not None:
            f = {"ori":lambda a,b:a|b,"andi":lambda a,b:a&b,"xori":lambda a,b:a^b}[op]
            out = bytes(f(a,b) for a,b in zip(v[0],_word(imm[1])*4))
        elif op == "shufb" and len(args)==3 and all(regs):
            mask = v[2]
            guarded = mask is None and int(regs[2][1]) in self.loaded
            if guarded:
                mask = self.loaded[int(regs[2][1])]
            if mask is not None:
                decoded = ", ".join(_mask_words(x) for x in decode_control(mask))
                word = word_permutation(mask)
                prefix = f"ctx->gpr[{dest}] = "
                expected = _mask_words(bytes(mask[i^3] for i in range(16)))
                if guarded and word:
                    src, control = word
                    statement = prefix + f"SPU_SHUFB_GUARDED_WORD({', '.join(args)}, {args[src]}, {control}, {expected}, {decoded});"
                elif guarded:
                    statement = prefix + f"SPU_SHUFB_GUARDED_CONST({', '.join(args)}, {expected}, {decoded});"
                elif word:
                    src, control = word
                    statement = prefix + f"SPU_SHUFB_WORD({', '.join(args)}, {args[src]}, {control}, {decoded});"
                else:
                    statement = prefix + f"SPU_SHUFB_CONST({', '.join(args)}, {decoded});"
        if op not in _CONST_OPS and op != "shufb" and op not in pure:
            self.clear()
        else:
            self.values.pop(dest, None)
            self.loaded.pop(dest, None)
            if out is not None:
                self.values[dest] = out
        return statement
