#!/usr/bin/env python3
"""Outline a validated pure generated-SPU loop into a build-cache source copy.

Only the generated one-line-per-instruction subset is supported. Entry may
be the loop head or a label within the loop; the last instruction is its sole backedge.
No source input is overwritten, and no guest instruction is synthesized.
"""
import argparse
import hashlib
import json
import os
from pathlib import Path
import re
import tempfile
import struct
import subprocess
import sys
from spu_kernel_replay import (extract, promote_registers, SNAPSHOT_BYTES,
                               interleave_registers, capture_interleave_matches)
from spu_geometry_opts import load_plan


def mask(text):
    return re.sub(r'/\*.*?\*/|//[^\n]*|"(?:\\.|[^"\\])*"|\'(?:\\.|[^\'\\])*\'',
                  lambda m: ''.join('\n' if c == '\n' else ' ' for c in m[0]),
                  text, flags=re.S)


def native_invocation(name):
    return ('    if (spu_private_job_ls(ctx) && !ctx->int_enable) {\n'
            '        '+name+'(ctx);\n'
            '    } else {\n'
            '        '+name+'_reference(ctx);\n'
            '    }\n')


def outline(data, function, start, entry, exit_pc, mode, *, pair_fma=False,
            interleave_shufb=None, geometry=None):
    mode = mode.upper()
    if mode not in ('OFF', 'CAPTURE', 'NATIVE'):
        raise ValueError('unsupported outline mode')
    if not 0 <= start <= entry < exit_pc <= 0x40000 or any(x & 3 for x in (start, entry, exit_pc)):
        raise ValueError('outline addresses must be ordered aligned local-store PCs')
    name = function + '_loop_%08X_%08X' % (start, exit_pc)
    info = dict(version=1, function=function, start=start, entry=entry, exit=exit_pc,
                mode=mode, helper=name, reference=name+'_reference',
                source_sha256=hashlib.sha256(data).hexdigest())
    if interleave_shufb is not None and (mode != 'NATIVE' or pair_fma):
        raise ValueError('interleave requires NATIVE mode without FMA pairing')
    if geometry is not None and mode != 'NATIVE':
        raise ValueError('geometry plan requires NATIVE mode')
    if mode == 'OFF':
        return data, info
    text = data.decode('utf-8', 'surrogateescape')
    newline = '\r\n' if '\r\n' in text else '\n'
    normalized = text.replace('\r\n', '\n')
    body, _, span = extract(normalized, function, with_span=True, validate=False)
    plain = mask(body)
    start_label = 'loc_%08X' % start
    entry_label = 'loc_%08X' % entry
    labels = list(re.finditer(r'^\s*(loc_[0-9A-Fa-f]+):\s*$', plain, re.M))
    matches = [m for m in labels if m[1] == start_label]
    if len(matches) != 1:
        raise ValueError('loop start label must occur exactly once')
    begin = plain.rfind('\n', 0, matches[0].start()) + 1
    # Require one canonical conditional backedge to the start. Its following
    # instruction remains in the caller and is the loop's sole exit.
    backedges = list(re.finditer(r'\bgoto\s+'+start_label+r'\s*;', plain))
    if len(backedges) != 1:
        raise ValueError('loop requires one backedge to its start label')
    last = plain.rfind('\n', 0, backedges[0].start()) + 1
    finish = plain.find('\n', backedges[0].end())
    if finish < 0:
        raise ValueError('loop backedge must occupy its own generated line')
    if not re.fullmatch(r'\s*if\s*\([^;{}]+\)\s*goto\s+'+start_label+r'\s*;\s*', plain[last:finish]):
        raise ValueError('loop backedge must be a conditional generated instruction')
    finish += 1
    if finish <= begin:
        raise ValueError('loop backedge precedes its start')
    region = body[begin:finish]
    region_plain = plain[begin:finish]
    region_labels = re.findall(r'^\s*(loc_[0-9A-Fa-f]+):\s*$', region_plain, re.M)
    if len(region_labels) != len(set(region_labels)) or entry_label not in region_labels:
        raise ValueError('loop labels must be unique and contain the entry')
    internal = set(region_labels)
    gotos = set(re.findall(r'\bgoto\s+(\w+)\s*;', region_plain))
    if gotos - internal:
        raise ValueError('loop has an outgoing branch: '+str(sorted(gotos-internal)))
    outside = plain[:begin] + plain[finish:]
    if re.search(r'\bgoto\s*\*|&&\s*loc_', plain):
        raise ValueError('computed branches and label addresses are unsupported')
    incoming = set(re.findall(r'\bgoto\s+(\w+)\s*;', outside)) & internal
    if incoming - {entry_label} or (entry != start and incoming != {entry_label}):
        raise ValueError('outside branches must enter only at '+entry_label)
    prefix_lines = [line.strip() for line in plain[:begin].splitlines() if line.strip()]
    if not prefix_lines or plain[:begin].count('{') - plain[:begin].count('}') != 1:
        raise ValueError('loop must begin at function scope')
    if entry != start:
        if (not re.fullmatch(r'goto\s+'+entry_label+r'\s*;', prefix_lines[-1]) or
                (len(prefix_lines) > 1 and not prefix_lines[-2].endswith(';') and
                 not (len(prefix_lines) == 2 and prefix_lines[-2].endswith('{')))):
            raise ValueError('prefix must end with a bare unconditional branch to the entry')
    # Head entry retains the existing head label in the caller, so both
    # natural fallthrough and incoming gotos invoke the same helper. Reject
    # structured prefix edges that might bind the new call as a body.
    elif not (prefix_lines[-1].endswith(';') or
              (len(prefix_lines)==1 and prefix_lines[-1].endswith('{'))):
        raise ValueError('head entry requires a complete preceding statement')
    instructions = []
    for line in region_plain.splitlines():
        line = line.strip()
        if not line or re.fullmatch(r'loc_[0-9A-Fa-f]+:', line):
            continue
        # A canonical lifter statement is one instruction per physical line.
        # Masked nop/hint comments retain their semicolon and still count.
        if not line.endswith(';') or line.count(';') != 1:
            raise ValueError('loop requires one generated instruction per line')
        instructions.append(line)
    if start + len(instructions)*4 != exit_pc:
        raise ValueError('instruction count does not match the requested exit PC')
    info['instructions'] = len(instructions)
    # In this subset the guard's assumptions remain invariant: only GPRs,
    # local-store helpers and internal branches may occur in the loop.
    if set(re.findall(r'ctx\s*->\s*(\w+)', region_plain)) - {'gpr'}:
        raise ValueError('loop may not observe or mutate other context fields')
    if re.search(r'\b(?:return|g_spu_trampoline_fn)\b', region_plain):
        raise ValueError('loop may not return or replace the continuation')
    synthetic = 'void '+name+'(spu_context* ctx) {\n    goto '+entry_label+';\n'+region+'    return;\n}'
    # extract validates calls/context escapes; promote_registers enforces the
    # canonical alias-free expression/mutation subset even in CAPTURE mode.
    extract(synthetic, name, allow_leaf=True)
    promoted = promote_registers(synthetic, name, pair_fma=pair_fma and mode == 'NATIVE',
                                 interleave_shufb=interleave_shufb, geometry=geometry)
    if geometry is not None:
        info['geometry_features'] = sorted(geometry[0])
        info['geometry_sites'] = {key: promoted.count(token) for key,token in (
            ('word_masks','SPU_GEOM_WORD('),('byte_masks','spu_geom_mask('),
            ('fusion','spu_geom_fuse('),('half_packs','spu_geom_pack('),
            ('loads','spu_ls_forward_allowed(ctx) ?'),('division','spu_geom_divide('),
            ('zero_fma','/* zero addend */'),('rotate_reuse','/* repeated rotate */'),
            ('fma_pairs','spu_fma_pair('))}
    if interleave_shufb is not None:
        info['interleave_shufb'] = list(interleave_registers(interleave_shufb))
        info['interleave_sites'] = dict(lo=promoted.count('spu_shufb_unpacklo32('),
                                       hi=promoted.count('spu_shufb_unpackhi32('))
    if pair_fma and mode == 'NATIVE':
        info['pair_fma'] = True
    if re.search(r'\b'+re.escape(name)+r'(?:_reference|_registers_safe)?\b', normalized):
        raise ValueError('outline helper name collides with the source')
    if mode == 'NATIVE':
        helper = promoted
        # An outlined loop may be reached from contexts other than the owned
        # SPURS job. Do not hide live GPRs from an interrupt or another owner.
        invocation = native_invocation(name)
    else:
        helper = synthetic.replace('void '+name+'(', 'void '+name+'_reference(', 1)
        invocation = '    spu_kernel_capture_invoke(ctx, 0x%Xu, %s_reference);\n' % (entry, name)
    updated_body = body[:begin]+entry_label+':\n'+invocation+body[finish:]
    output = normalized[:span[0]] + helper+'\n\n'+updated_body + normalized[span[1]:]
    if mode == 'CAPTURE':
        output = '#include "spu_kernel_capture_api.h"\n'+output
    if geometry is not None and '#include "spu_geometry_helpers.h"' not in output:
        output = '#include "spu_geometry_helpers.h"\n'+output
    return output.replace('\n', newline).encode('utf-8', 'surrogateescape'), info


def check_source_identity(data, expected, parent=None):
    """A later build step pins its exact input to the preceding outline output."""
    actual = hashlib.sha256(data).hexdigest()
    root = actual
    if parent is not None:
        if not expected:
            raise ValueError('parent outline requires the original source SHA256')
        meta = json.loads(parent.read_text())
        if (not isinstance(meta, dict) or meta.get('version') != 1
                or meta.get('output_sha256') != actual):
            raise ValueError('parent outline output SHA256 does not match selected source')
        root = meta.get('root_source_sha256', meta.get('source_sha256'))
    if expected and root != expected.lower():
        raise ValueError('generated source SHA256 does not match selected revision')
    return root


def instrument_native(data, info):
    """Diagnostic-only copy of the replayed native/reference helpers.

    Preserve the original generated helpers in normal builds. In profiling
    builds only, count entry-label visits and which helper actually ran. The
    pure block cannot escape, call channels or leave via an alternate return.
    """
    name = info['helper']
    text = data.decode('utf-8', 'surrogateescape')
    newline = '\r\n' if '\r\n' in text else '\n'
    text = text.replace('\r\n', '\n')
    entry = 'loc_%08X' % info['entry']
    # Locate the native helper after instrumenting the preceding reference.
    for helper, native in ((name+'_reference', False), (name, True)):
        body, _, span = extract(text, helper, with_span=True, validate=False)
        sig = 'void '+helper+'(spu_context* ctx)'
        if body.count(sig) != 1:
            raise ValueError('profile helper shape changed')
        body = body.replace(sig, 'void '+helper+'(spu_context* ctx, spu_outline_sample* sample)', 1)
        labels = [entry]
        if native and info.get('interleave_shufb') is not None:
            labels.append('shufb_'+entry)
        for label in labels:
            body, count = re.subn(r'(?m)^[ \t]*'+re.escape(label)+r':[ \t]*$',
                                  lambda m: m[0]+'\n    ++sample->iterations;', body)
            if count != 1:
                raise ValueError('profile helper entry label shape changed')
        if native:
            fallback = name+'_reference(ctx);'
            jump = 'goto '+entry+';'
            if body.count(fallback) != 1 or body.count(jump) < 1:
                raise ValueError('profile native guard/entry shape changed')
            body = body.replace(fallback, name+'_reference(ctx, sample);', 1)
            body = body.replace(jump, 'sample->native = 1; '+jump, 1)
            if 'division' in info.get('geometry_features', []):
                fast = 'if (geom_div_iterations) goto geom_div_done;'
                if body.count(fast) != 1:
                    raise ValueError('profile division entry shape changed')
                body = body.replace(fast, 'if (geom_div_iterations) { sample->native=1; '
                    'sample->specialized=1; sample->iterations+=geom_div_iterations; goto geom_div_done; }')
            if info.get('interleave_shufb') is not None:
                specialized_jump = 'goto shufb_'+entry+';'
                if specialized_jump not in body:
                    raise ValueError('profile interleave entry shape changed')
                body = body.replace(specialized_jump,
                                    'sample->native = 1; sample->specialized = 1; '+specialized_jump, 1)
        text = text[:span[0]] + body + text[span[1]:]
        if native:
            native_end = span[0] + len(body)
    call = native_invocation(name)
    if text.count(call) != 1:
        raise ValueError('profile caller shape changed')
    wrapper = '''
static void @NAME@_profile_invoke(spu_context* ctx) {
    static spu_outline_stats stats = { .lock = ATOMIC_FLAG_INIT };
    spu_outline_sample sample = {0};
    unsigned reason = SPU_OUTLINE_GUARD;
    const double begin = spu_job_profile_now();
    if (!spu_private_job_ls(ctx)) {
        reason = SPU_OUTLINE_OWNERSHIP;
        @NAME@_reference(ctx, &sample);
    } else if (ctx->int_enable) {
        reason = SPU_OUTLINE_INTERRUPT;
        @NAME@_reference(ctx, &sample);
    } else {
        if (g_spu_ls_rdiag < 0 || g_spu_ls_wdiag < 0 ||
            g_spu_ls_watch_n < 0 || g_spu_ls_probe < 0 ||
            g_spu_smc_watch < 0 || g_spu_wws_probe < 0)
            reason = SPU_OUTLINE_UNINITIALIZED;
        @NAME@(ctx, &sample);
    }
    spu_outline_record(&stats, ctx->image_id, @ENTRY@u, &sample,
                       reason, spu_job_profile_now() - begin);
}
'''.replace('@NAME@', name).replace('@ENTRY@', hex(info['entry']))
    text = text[:native_end] + '\n' + wrapper + text[native_end:]
    text = text.replace(call, '    '+name+'_profile_invoke(ctx);\n', 1)
    if '#include "spu_outline_profile.h"' not in text:
        text = '#include "spu_outline_profile.h"\n' + text
    return text.replace('\n', newline).encode('utf-8', 'surrogateescape')


def validate_capture(data, image, entry):
    if len(data) != 40 + 2 * SNAPSHOT_BYTES or data[:8] != b'SPUKRN01':
        raise ValueError('incomplete or unsupported kernel capture')
    header = struct.unpack_from('<8I', data, 8)
    if header[0] != 1 or header[1] != SNAPSHOT_BYTES or header[6] > 3:
        raise ValueError('unsupported capture header')
    if header[2] != image or header[3] != entry:
        raise ValueError('capture image/logical PC does not match selected release loop')


def verify_native(data, native, info, args, plan_bytes=None):
    if args.capture_image is None or not args.verify_capture:
        raise ValueError('verified native mode requires an image ID and real capture(s)')
    reference, _ = outline(data, args.function, args.start, args.entry, args.exit, 'CAPTURE')
    script = Path(__file__).resolve().with_name('spu_kernel_replay.py')
    verified = []
    specialized = []
    with tempfile.TemporaryDirectory(prefix='verified-spu-loop-') as folder:
        ref_path, native_path = Path(folder)/'reference.c', Path(folder)/'native.c'
        ref_path.write_bytes(reference)
        native_path.write_bytes(native)
        if plan_bytes is not None:
            plan_path = Path(folder)/'geometry.json'
            plan_path.write_bytes(plan_bytes)
        for i, capture in enumerate(args.verify_capture):
            captured = capture.read_bytes()
            validate_capture(captured, args.capture_image, args.entry)
            # Replay exactly the bytes hashed below, even if the caller's
            # capture file changes while verification is running.
            frozen = Path(folder)/('capture-%d.bin' % i)
            frozen.write_bytes(captured)
            common = [sys.executable, str(script), str(frozen), '--leaf-block']
            if args.replay_compiler:
                common += ['--compiler', args.replay_compiler]
            common += ['--cflag='+flag for flag in args.replay_cflag]
            subprocess.run(common + ['--source', str(ref_path), '--function',
                           info['reference']], check=True, timeout=180)
            extra = ['--pair-fma'] if args.pair_fma else []
            if args.interleave_shufb is not None:
                extra += ['--interleave-shufb', *map(str, args.interleave_shufb)]
            if plan_bytes is not None:
                extra += ['--geometry-plan', str(plan_path)]
            subprocess.run(common + ['--source', str(native_path), '--function',
                           info['helper'], '--transformed'] + extra,
                           check=True, timeout=180)
            digest = hashlib.sha256(captured).hexdigest()
            verified.append(digest)
            if args.interleave_shufb is not None and capture_interleave_matches(captured, args.interleave_shufb):
                specialized.append(digest)
    if args.interleave_shufb is not None:
        if not specialized:
            raise ValueError('no verified capture exercises the interleave specialization')
        info['interleave_matching_capture_sha256'] = specialized
    info['verified_capture_sha256'] = verified
    info['capture_image'] = args.capture_image
    info['replay_compiler'] = args.replay_compiler
    info['replay_cflags'] = args.replay_cflag


def main():
    parser = argparse.ArgumentParser(__doc__)
    parser.add_argument('--source', type=Path, required=True)
    parser.add_argument('--function', required=True)
    for address in ('start', 'entry', 'exit'):
        parser.add_argument('--'+address, type=lambda s: int(s, 0), required=True)
    parser.add_argument('--mode', choices=('OFF', 'CAPTURE', 'NATIVE'), required=True)
    parser.add_argument('--output', type=Path, required=True)
    parser.add_argument('--source-sha256', help='pin the original generated source')
    parser.add_argument('--parent-outline', type=Path,
                        help='verify exact input against previous outline sidecar in a build chain')
    parser.add_argument('--profile', action='store_true',
                        help='emit diagnostic-only per-loop activation, iteration and timing counters')
    parser.add_argument('--require-verified', action='store_true',
                        help='publish native output only after real captured reference/native replay')
    parser.add_argument('--pair-fma', action='store_true',
                        help='pair independent already-unrolled FMA operations; requires verified native replay')
    parser.add_argument('--interleave-shufb', nargs=2, type=int, metavar=('LO_GPR', 'HI_GPR'),
                        help='guard invariant word-interleave masks; requires verified native replay')
    parser.add_argument('--geometry-plan', type=Path, help='local plan; verified native only')
    parser.add_argument('--verify-capture', type=Path, action='append', default=[])
    parser.add_argument('--capture-image', type=lambda s: int(s, 0))
    parser.add_argument('--replay-compiler')
    parser.add_argument('--replay-cflag', action='append', default=[])
    args = parser.parse_args()
    if args.source.resolve() == args.output.resolve():
        parser.error('output must differ from source')
    try:
        data = args.source.read_bytes()
        root_sha = check_source_identity(data, args.source_sha256, args.parent_outline)
        if args.profile and args.mode != 'NATIVE':
            raise ValueError('profile requires NATIVE mode')
        if args.require_verified and (args.mode != 'NATIVE' or not args.source_sha256):
            raise ValueError('verified mode requires NATIVE and an exact source SHA256')
        if args.verify_capture and not args.require_verified:
            raise ValueError('capture verification requires --require-verified')
        if args.pair_fma and not args.require_verified:
            raise ValueError('--pair-fma requires --require-verified and real captures')
        if args.interleave_shufb is not None and not args.require_verified:
            raise ValueError('--interleave-shufb requires --require-verified and real captures')
        if args.geometry_plan and not args.require_verified:
            raise ValueError('--geometry-plan requires --require-verified')
        plan_bytes = args.geometry_plan.read_bytes() if args.geometry_plan else None
        geometry = None
        if plan_bytes is not None:
            with tempfile.TemporaryDirectory(prefix='spu-geometry-plan-') as folder:
                frozen = Path(folder)/'plan.json'
                frozen.write_bytes(plan_bytes)
                geometry = load_plan(frozen)
        output, info = outline(data, args.function, args.start, args.entry, args.exit, args.mode,
                               pair_fma=args.pair_fma, interleave_shufb=args.interleave_shufb,
                               geometry=geometry)
        if plan_bytes is not None:
            info['geometry_plan_sha256'] = hashlib.sha256(plan_bytes).hexdigest()
        info['root_source_sha256'] = root_sha
        if args.require_verified:
            verify_native(data, output, info, args, plan_bytes)
        if args.profile:
            # The exact ordinary helper has passed replay above. The additional
            # diagnostic-only instrumentation is independently fixture-tested.
            output = instrument_native(output, info)
            info['profile'] = True
    except (ValueError, OSError, subprocess.SubprocessError) as error:
        parser.error(str(error))
    args.output.parent.mkdir(parents=True, exist_ok=True)
    temporary = None
    try:
        with tempfile.NamedTemporaryFile(dir=args.output.parent, prefix=args.output.name+'.tmp-', delete=False) as f:
            temporary = Path(f.name)
            f.write(output)
        os.replace(temporary, args.output)
    finally:
        if temporary and temporary.exists():
            temporary.unlink()
    info['output_sha256'] = hashlib.sha256(output).hexdigest()
    args.output.with_suffix(args.output.suffix+'.outline.json').write_text(json.dumps(info, indent=2)+'\n')
    print('outlined SPU loop: '+str(args.output)+' ('+info['reference']+')')


if __name__ == '__main__':
    main()
