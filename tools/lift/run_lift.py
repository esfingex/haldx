#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Generic lifted-code driver (pcrecomp lift32, global-register model).

  run_lift.py catalog  <analysis.exe> <seeds.json> <catalog.json> [--jobs N]
      Recursive descent (pcrecomp disasm32) to a catalog that keeps every
      function's BASIC BLOCK ranges, so lifting can re-decode without paying
      for the whole discovery again. --jobs N parallelizes disassembly and the
      post-passes (default 1; haldx_lift.py defaults to min(cpu, 8)).

  run_lift.py lift  <analysis.exe> <catalog.json> <outdir> [--split N] [--split-lines L] [--names names.json] [--prefix P]
      Lift every catalogued function with lift32.Lifter and write:
        recomp_NNNN.c          the functions, N per file or about L C lines
        recomp_funcs.h         declarations
        recomp_dispatch.c      sorted VA -> function table (binary search)
        recomp_imports.c       IAT slot VA -> "dll!name" (for crash trails)
        lift_stats.json        counts for docs/LIFT_REPORT.md
      --prefix P names a second module's output (P + every file and table
      above, e.g. server_recomp_dispatch_table for server.dll) so it links
      next to the main module's.

Everything written here is derived from the game binary and is gitignored.
"""
import bisect, json, os, sys, time, collections
from array import array

HERE = os.path.dirname(os.path.abspath(__file__))
PCRECOMP = os.environ.get("PCRECOMP", os.path.normpath(os.path.join(HERE, "..", "..", "pcrecomp")))
for sub in ("pe", "disasm", "lift"):
    sys.path.insert(0, os.path.join(PCRECOMP, "tools", sub))

from capstone import Cs, CS_ARCH_X86, CS_MODE_32  # noqa: E402
from capstone.x86 import X86_OP_IMM                 # noqa: E402
from pe_analyze import analyze_pe, build_iat_map   # noqa: E402
import disasm32                                     # noqa: E402
from disasm32 import (Disassembler, Function, BasicBlock, Instruction,  # noqa: E402
                      prologue_starts, clamp_extents, eh_entries)


_WORKER_STATE = None
_WORKER_DIS = None
_WORKER_IAT = None
_WORKER_MD = None
_WORKER_CODE_START = 0
_WORKER_CODE_END = 0

_POST_STATE = None
_POST_DIS = None
_POST_INTERIOR = None
_POST_MD = None
_POST_CODE_START = 0
_POST_CODE_END = 0

_CLOSE_BRANCH = ("jmp", "call", "je", "jne", "jz", "jnz", "ja", "jae", "jb", "jbe",
                 "jg", "jge", "jl", "jle", "js", "jns", "jo", "jno", "jp", "jnp",
                 "jcxz", "jecxz", "loop", "loope", "loopz", "loopne", "loopnz")
_FILL = [b""] + [b"\x01" * i for i in range(1, 32)]


# The parallel catalog follows disasm32.Disassembler.find_functions and
# disasm32.drop_mid_instruction_entries / close_dispatch_targets step by step
# so the JSON catalog is byte-identical to the single-process path (`--jobs 1`).
def _worker_init():
    global _WORKER_DIS, _WORKER_IAT, _WORKER_MD, _WORKER_CODE_START, _WORKER_CODE_END
    pe_data, image_base, sections, iat_map, code_start, code_end = _WORKER_STATE
    _WORKER_DIS = Disassembler(pe_data, image_base, sections)
    _WORKER_IAT = iat_map
    _WORKER_MD = Cs(CS_ARCH_X86, CS_MODE_32)
    _WORKER_CODE_START = code_start
    _WORKER_CODE_END = code_end


def _post_worker_init():
    global _POST_DIS, _POST_INTERIOR, _POST_MD, _POST_CODE_START, _POST_CODE_END
    pe_data, image_base, sections, interior, code_start, code_end = _POST_STATE
    _POST_DIS = Disassembler(pe_data, image_base, sections)
    _POST_INTERIOR = interior
    _POST_MD = Cs(CS_ARCH_X86, CS_MODE_32)
    _POST_MD.detail = True
    _POST_CODE_START = code_start
    _POST_CODE_END = code_end


def _body_spans(md, read_va, code_start, code_end, addr):
    pending = [addr]
    seen = set()
    spans = []
    n = 0
    while pending and n < 8192:
        va = pending.pop()
        while va is not None and n < 8192:
            if va in seen:
                break
            seen.add(va)
            try:
                code = read_va(va, min(0x2000, code_end - va))
            except Exception:
                break
            if not code:
                break
            advanced = False
            for ins in disasm32.decode(md, code, va):
                advanced = True
                n += 1
                va = ins.address + ins.size
                spans.append((ins.address, ins.size))
                m = ins.mnemonic.split()[-1]
                if m in ("ret", "retn", "retf", "iret", "iretd"):
                    va = None
                    break
                if m != "call" and m.startswith("j"):
                    op = ins.op_str.strip()
                    t = int(op, 16) if op.startswith("0x") else None
                    sw = disasm32._TABLE_JMP.search(op) if m == "jmp" and t is None else None
                    if sw:
                        for arm in disasm32.table_entries(
                                read_va, int(sw.group(1), 16),
                                lambda v: code_start <= v < code_end):
                            if addr <= arm < code_end and arm - addr < 0x10000 and arm not in seen:
                                pending.append(arm)
                    if (t is not None and addr <= t < code_end and
                            t - addr < 0x10000 and t not in seen):
                        pending.append(t)
                    if m == "jmp":
                        va = None
                        break
                if va in seen:
                    break
            if not advanced:
                break
    return spans


def _worker_body_spans_chunk(chunk):
    out = []
    for addr in chunk:
        spans = _body_spans(_WORKER_MD, _WORKER_DIS.read_bytes,
                            _WORKER_CODE_START, _WORKER_CODE_END, addr)
        flat = array("I")
        append = flat.append
        for start, size in spans:
            append(start)
            append(size)
        out.append((addr, flat))
    return out


def _worker_close_dispatch_chunk(chunk):
    dis = _POST_DIS
    interior = _POST_INTERIOR
    code_start = _POST_CODE_START
    code_end = _POST_CODE_END
    md = _POST_MD
    wanted = set()
    for addr, size in chunk:
        if size <= 0:
            continue
        try:
            code = dis.read_bytes(addr, size)
        except Exception:
            continue
        if not code:
            continue
        end = addr + size
        for ins in md.disasm(code, addr):
            if ins.mnemonic.split()[-1] not in _CLOSE_BRANCH:
                continue
            sw = disasm32._TABLE_JMP.search(ins.op_str) if ins.mnemonic == "jmp" else None
            if sw:
                for target in disasm32.table_entries(
                        dis.read_bytes, int(sw.group(1), 16),
                        lambda value: code_start <= value < code_end):
                    if (not (addr <= target < end) and code_start <= target < code_end and
                            not interior[target - code_start]):
                        wanted.add(target)
            for op in ins.operands:
                if op.type != X86_OP_IMM:
                    continue
                target = op.imm & 0xFFFFFFFF
                if addr <= target < end:
                    continue
                if (code_start <= target < code_end and
                        not interior[target - code_start]):
                    wanted.add(target)
    return wanted


def _worker_catalog_chunk(chunk):
    dis = _WORKER_DIS
    iat = _WORKER_IAT
    results = []
    for addr in chunk:
        real = dis.past_padding(addr)
        if real != addr:
            results.append((addr, real, None))
            continue
        func = dis.disassemble_function(addr, iat)
        if not (func and func.blocks):
            results.append((addr, None, None))
            continue
        blocks, spans, harvest, callbacks, meta = [], [], [], [], []
        for block in func.blocks.values():
            blocks.append((block.start, block.end, tuple(block.successors),
                           bool(block.is_exit)))
            for ins in block.instructions:
                spans.append((ins.address, ins.size))
                meta.append((ins.address, ins.size, ins.mnemonic, ins.op_str,
                             ins.is_call, ins.is_cond_jump, ins.is_terminator))
                if ins.is_uncond_jump or ins.is_call:
                    target = ins.get_branch_target()
                    if target is not None:
                        harvest.append(target)
                if not (ins.is_call or ins.is_jump) and ins.operands:
                    for op in ins.operands:
                        if op.type == X86_OP_IMM:
                            callbacks.append(op.imm & 0xFFFFFFFF)
        meta.sort(key=lambda item: item[0])
        fallthroughs = []
        for prev, nxt in zip(meta, meta[1:]):
            if (nxt[0] == prev[0] + prev[1] and
                    not (prev[6] or prev[4] or prev[2] == "int3")):
                fallthroughs.append(nxt[0])
        cond_targets = [int(item[3], 16) for item in meta
                        if item[5] and item[3].startswith("0x")]
        is_thunk = False
        if len(func.blocks) == 1:
            block = next(iter(func.blocks.values()))
            if len(block.instructions) == 1 and block.instructions[0].is_uncond_jump:
                is_thunk = True
        payload = (func.end, func.size, tuple(func.jump_targets),
                   tuple(func.calls_to), is_thunk, tuple(blocks), tuple(spans),
                   tuple(harvest), tuple(callbacks), tuple(fallthroughs),
                   tuple(cond_targets))
        results.append((addr, None, payload))
    return results


def _reconstruct_function(addr, payload):
    (end, size, jump_targets, calls_to, is_thunk, blocks, spans, harvest,
     callbacks, fallthroughs, cond_targets) = payload
    func = Function(address=addr, end=end, size=size,
                    name=f"sub_{addr:08X}", is_thunk=is_thunk)
    func.jump_targets = set(jump_targets)
    func.calls_to = set(calls_to)
    for start, block_end, successors, is_exit in blocks:
        func.blocks[start] = BasicBlock(start=start, end=block_end,
                                        successors=list(successors),
                                        is_exit=bool(is_exit))
    return (func, spans, harvest, callbacks, fallthroughs, cond_targets)


def _interior_starts_metadata(functions, protected, weak, fallthroughs_by,
                              cond_targets_by):
    arms = {a for a, f in functions.items()
            if f.entry_kind == "start" and a not in protected}
    cands = arms - set(weak)
    inner = set()
    for addr, func in functions.items():
        inner |= {t for t in func.jump_targets if t != addr and t in arms}
        for target in fallthroughs_by.get(addr, ()):
            if target != addr and target in cands:
                inner.add(target)
        for target in cond_targets_by.get(addr, ()):
            if target != addr and target in cands:
                inner.add(target)
    return inner


def _run_catalog_batch(pool, addresses, jobs):
    if not addresses:
        return []
    size = max(16, (len(addresses) + jobs * 8 - 1) // (jobs * 8))
    chunks = [addresses[i:i + size] for i in range(0, len(addresses), size)]
    results = []
    for part in pool.map(_worker_catalog_chunk, chunks):
        results.extend(part)
    return results


def _map_chunks(pool, worker, items, jobs, tasks_per_worker=8):
    if not items:
        return []
    size = max(16, (len(items) + jobs * tasks_per_worker - 1) //
               (jobs * tasks_per_worker))
    chunks = [items[i:i + size] for i in range(0, len(items), size)]
    results = []
    for part in pool.map(worker, chunks):
        results.extend(part)
    return results


def _drop_mid_parallel(pool, dis, functions, code_start, code_end, callers, weak,
                       jobs, max_rounds=4):
    addrs = [a for a, size in functions.items() if size > 0]
    cache = {}
    for addr, flat in _map_chunks(pool, _worker_body_spans_chunk, addrs, jobs,
                                  tasks_per_worker=16):
        cache[addr] = flat
    fill = _FILL
    code_len = max(0, code_end - code_start)

    def spans_of(addr):
        flat = cache.get(addr)
        if not flat:
            return ()
        return flat

    def interior_of(skip):
        marks = bytearray(code_len)
        for addr, size in functions.items():
            if size <= 0 or addr in skip:
                continue
            flat = spans_of(addr)
            for i in range(0, len(flat), 2):
                start = flat[i]
                span = flat[i + 1]
                if span <= 1:
                    continue
                lo = start + 1
                hi = start + span
                if lo < code_start:
                    lo = code_start
                if hi > code_end:
                    hi = code_end
                if hi > lo:
                    marks[lo - code_start:hi - code_start] = fill[hi - lo]
        return marks

    def inside(marks):
        return {a for a in functions
                if code_start <= a < code_end and marks[a - code_start] and a not in keep}

    static_keep = frozenset()
    dropped = 0
    gone = set()
    for _ in range(max_rounds):
        keep = static_keep | {t for t, cs in (callers or {}).items()
                              if any(c in functions for c in cs)}
        keep_marks = bytearray(code_len)
        for k in keep:
            if k in functions and code_start <= k < code_end:
                keep_marks[k - code_start] = 1
        evict = set()
        for a in set(weak) & set(functions):
            if a in keep or functions[a] <= 0:
                continue
            flat = spans_of(a)
            hit = False
            for i in range(0, len(flat), 2):
                start = flat[i]
                span = flat[i + 1]
                if span <= 1:
                    continue
                lo = start + 1
                hi = start + span
                if lo < code_start:
                    lo = code_start
                if hi > code_end:
                    hi = code_end
                if hi > lo and keep_marks.find(b"\x01", lo - code_start, hi - code_start) != -1:
                    hit = True
                    break
            if hit:
                evict.add(a)
        first = inside(interior_of(evict))
        bogus = sorted(evict | (first & inside(interior_of(evict | first))))
        if not bogus:
            break
        for a in bogus:
            del functions[a]
        gone.update(bogus)
        dropped += len(bogus)
        print("[*] Dropped %d entries that are not instruction boundaries"
              % len(bogus))
    if gone:
        starts = sorted(functions)
        for addr in list(functions):
            if addr + functions[addr] in gone:
                i = bisect.bisect_right(starts, addr)
                functions[addr] = (starts[i] if i < len(starts) else code_end) - addr
    return dropped, len(cache)


def _close_dispatch_targets_parallel(pool, sizes, code_start, code_end, aliases,
                                     jobs, verbose=True, max_rounds=3):
    added_total = 0
    for _ in range(max_rounds):
        items = [(addr, size) for addr, size in list(sizes.items()) if size > 0]
        wanted = set(_map_chunks(pool, _worker_close_dispatch_chunk, items, jobs,
                                 tasks_per_worker=16))
        wanted = {t for t in wanted if t not in sizes}
        if not wanted:
            break
        starts = sorted(sizes)
        for target in sorted(wanted):
            i = bisect.bisect_right(starts, target)
            nxt = starts[i] if i < len(starts) else code_end
            sizes[target] = nxt - target
            if aliases is not None:
                aliases.add(target)
        added_total += len(wanted)
        if verbose:
            print("[*] Added %d branch targets that had no dispatchable body"
                  % len(wanted))
    return added_total


def _find_functions_parallel(dis, code_start, code_end, iat_map, seeds, pool, jobs):
    print(f"[*] Scanning for call targets in 0x{code_start:08X}-0x{code_end:08X}...")
    call_targets = dis.find_branch_targets(code_start, code_end)
    print(f"[*] Found {len(call_targets)} potential call targets")
    data = dis.read_bytes(code_start, code_end - code_start)
    prologue_targets = prologue_starts(data, code_start) if data else set()
    print(f"[*] Found {len(prologue_targets)} prologue patterns")
    all_targets = call_targets | prologue_targets | set(seeds)
    all_targets = {t for t in all_targets if code_start <= t < code_end}
    print(f"[*] Total unique function candidates: {len(all_targets)}")

    functions = {}
    covered = set()
    interior = bytearray(max(0, code_end - code_start))
    owner = {}
    alias_entries = set()
    weak = set()
    queue = list(all_targets)
    queued = set(all_targets)
    fallthroughs_by = {}
    cond_targets_by = {}

    t_start = time.time()
    round_no = 0
    data_scanned = False
    while True:
        while queue:
            round_no += 1
            sorted_targets = sorted(queue)
            queue = []
            total = len(sorted_targets)
            if round_no == 1:
                print(f"[*] Disassembling {total} initial candidates with {jobs} worker(s)...",
                      flush=True)
            else:
                print(f"[*] Discovery round {round_no}: {total} new jmp/call targets...",
                      flush=True)
            pending = [a for a in sorted_targets if a not in functions]
            results = _run_catalog_batch(pool, pending, jobs)
            new_entries = []
            for addr, padded, payload in results:
                if padded is not None:
                    if padded not in queued:
                        queued.add(padded)
                        queue.append(padded)
                    continue
                if payload is None or addr in functions:
                    continue
                (func, spans, harvest, callbacks, fallthroughs,
                 cond_targets) = _reconstruct_function(addr, payload)
                func.entry_kind = "alias" if addr in alias_entries else "start"
                functions[addr] = func
                fallthroughs_by[addr] = fallthroughs
                cond_targets_by[addr] = cond_targets
                new_entries.append((func, harvest, callbacks))
                for instruction, size in spans:
                    covered.add(instruction)
                    owner.setdefault(instruction, addr)
                    for k in range(instruction + 1, instruction + size):
                        if code_start <= k < code_end:
                            interior[k - code_start] = 1

            for func, harvest, _callbacks in new_entries:
                for target in harvest:
                    if target in queued:
                        continue
                    if not dis.is_code_address(target):
                        continue
                    if target in covered:
                        if target in functions or owner.get(target) == func.address:
                            continue
                        alias_entries.add(target)
                    queued.add(target)
                    queue.append(target)

            for func, _harvest, callbacks in new_entries:
                for target in callbacks:
                    if target in queued or target in functions:
                        continue
                    if not dis.is_code_address(target):
                        continue
                    if target in covered:
                        alias_entries.add(target)
                    queued.add(target)
                    weak.add(target)
                    queue.append(target)

        if data_scanned:
            break
        data_scanned = True
        ptrs = dis.find_data_code_pointers(code_start, code_end, covered, queued,
                                           interior)
        if not ptrs:
            break
        print(f"[*] Data scan: {len(ptrs)} functions reachable only via data pointers...",
              flush=True)
        queued |= ptrs
        weak |= ptrs
        queue = sorted(ptrs)

    print(f"[*] Successfully disassembled {len(functions)} functions"
          f" ({round_no} discovery rounds)")
    t_discovery = time.time()
    sizes = {a: f.size for a, f in functions.items()}
    callers = {}
    for a, func in functions.items():
        for target in func.calls_to:
            callers.setdefault(target, set()).add(a)
    t_drop = time.time()
    gone, _cached = _drop_mid_parallel(
        pool, dis, sizes, code_start, code_end, callers, weak & set(sizes), jobs)
    t_drop_done = time.time()
    for a in list(functions):
        if a not in sizes:
            del functions[a]

    pad = [a for a, f in functions.items()
           if a not in callers and a not in seeds and
           dis.read_bytes(a, 1) == bytes([0xCC])]
    for a in pad:
        del functions[a]
    if pad:
        print(f"[*] Dropped {len(pad)} entries that start in int3 padding")

    inner = _interior_starts_metadata(
        functions, protected=set(callers) | set(seeds), weak=weak,
        fallthroughs_by=fallthroughs_by, cond_targets_by=cond_targets_by)
    eh = {a for a in eh_entries(dis.read_bytes, code_start, code_end)
          if a in functions and a not in seeds and functions[a].entry_kind == "start"}
    for a in inner | eh:
        functions[a].entry_kind = "alias"
    if inner:
        print(f"[*] {len(inner)} scan candidates are labels inside another body: aliases")
    if eh - inner:
        print(f"[*] {len(eh - inner)} C++ EH stubs and funclets: aliases of the function that installs them")

    moved = clamp_extents(functions, code_end)
    if moved:
        print(f"[*] Clamped {moved} function extents to the next function start")

    sizes = {a: f.size for a, f in functions.items()}
    added = set()
    t_close = time.time()
    import multiprocessing
    pctx = multiprocessing.get_context("fork")
    global _POST_STATE
    _POST_STATE = (dis.pe_data, dis.image_base, dis.sections, interior,
                   code_start, code_end)
    post_pool = pctx.Pool(processes=jobs, initializer=_post_worker_init)
    try:
        _close_dispatch_targets_parallel(post_pool, sizes, code_start, code_end,
                                         added, jobs)
    finally:
        post_pool.close()
        post_pool.join()
        _POST_STATE = None
    t_close_done = time.time()
    if added:
        t_added = time.time()
        added_results = _run_catalog_batch(pool, sorted(added), jobs)
        for addr, padded, payload in added_results:
            if padded is not None or payload is None:
                continue
            func, _spans, _harvest, _callbacks, _ft, _ct = _reconstruct_function(
                addr, payload)
            func.entry_kind = "alias"
            functions[addr] = func
            func.end = addr + sizes[addr]
            func.size = sizes[addr]
        print(f"[*] catalog timing: discovery={t_discovery - t_start:.1f}s "
              f"drop={t_drop_done - t_drop:.1f}s close={t_close_done - t_close:.1f}s "
              f"added={time.time() - t_added:.1f}s")
    else:
        print(f"[*] catalog timing: discovery={t_discovery - t_start:.1f}s "
              f"drop={t_drop_done - t_drop:.1f}s close={t_close_done - t_close:.1f}s")
    return functions


def cmd_catalog(exe, seeds_path, out, jobs=1):
    info = analyze_pe(exe)
    iat = build_iat_map(info)
    data = open(exe, "rb").read()
    seeds = {info.image_base + info.entry_point_rva}
    for e in json.load(open(seeds_path)):
        a = e.get("address") if isinstance(e, dict) else e
        seeds.add(int(a, 0) if isinstance(a, str) else a)
    dis = Disassembler(data, info.image_base, info.sections)
    t = time.time()
    if jobs > 1:
        import multiprocessing
        try:
            ctx = multiprocessing.get_context("fork")
        except (AttributeError, ValueError):
            ctx = None
        if ctx is not None:
            global _WORKER_STATE
            _WORKER_STATE = (dis.pe_data, dis.image_base, dis.sections, iat,
                             info.code_start, info.code_end)
            pool = ctx.Pool(processes=jobs, initializer=_worker_init)
            try:
                funcs = _find_functions_parallel(dis, info.code_start, info.code_end,
                                                 iat, seeds, pool, jobs)
            finally:
                pool.close()
                pool.join()
                _WORKER_STATE = None
        else:
            funcs = dis.find_functions(info.code_start, info.code_end, iat,
                                       seeds=seeds, release_operands=True)
    else:
        funcs = dis.find_functions(info.code_start, info.code_end, iat,
                                   seeds=seeds, release_operands=True)
    print(f"[*] {len(funcs)} functions in {time.time() - t:.0f}s")
    doc = {"exe": os.path.basename(exe), "image_base": info.image_base,
           "code_start": info.code_start, "code_end": info.code_end,
           "functions": []}
    for f in sorted(funcs.values(), key=lambda f: f.address):
        doc["functions"].append({
            "address": f.address, "end": f.end, "size": f.size,
            "entry_kind": f.entry_kind, "is_thunk": f.is_thunk,
            "jump_targets": sorted(f.jump_targets),
            "calls_to": sorted(f.calls_to),
            "blocks": [[b.start, b.end, sorted(set(b.successors)), int(b.is_exit)]
                       for b in sorted(f.blocks.values(), key=lambda b: b.start)],
        })
    json.dump(doc, open(out, "w"))
    print(f"[*] wrote {out}")


def rebuild(md, img, base, fd):
    """A disasm32.Function with full capstone operands, from a catalog entry."""
    f = Function(address=fd["address"], end=fd["end"], size=fd["size"],
                 name=f"sub_{fd['address']:08X}", is_thunk=fd["is_thunk"],
                 entry_kind=fd["entry_kind"])
    f.jump_targets = set(fd["jump_targets"])
    f.calls_to = set(fd["calls_to"])
    for s, e, succ, ex in fd["blocks"]:
        b = BasicBlock(start=s, end=e, successors=list(succ), is_exit=bool(ex))
        for ins in md.disasm(img[s - base:e - base], s):
            b.instructions.append(Instruction(ins.address, ins.size, ins.mnemonic,
                                              ins.op_str, bytes(ins.bytes),
                                              list(ins.operands)))
        f.blocks[s] = b
    return f


def read_va_list(path):
    out = {}
    if path and os.path.exists(path):
        for line in open(path):
            line = line.split("#", 1)[0].strip()
            if line:
                parts = line.split(None, 1)
                out[int(parts[0], 16)] = parts[1] if len(parts) > 1 else ""
    return out


def cmd_lift(exe, catalog, outdir, split=400, split_lines=120000, names_path=None, prefix="", config_dir=None):
    import pefile
    from lift32 import Lifter
    info = analyze_pe(exe)
    iat = build_iat_map(info)
    module = os.path.basename(exe)
    pe = pefile.PE(exe, fast_load=True)
    base = pe.OPTIONAL_HEADER.ImageBase
    img = pe.get_memory_mapped_image()
    cat = json.load(open(catalog))
    fds = cat["functions"]
    lifted = {fd["address"] for fd in fds}
    names = {}
    if names_path and os.path.exists(names_path):
        names = {int(k, 16): v for k, v in json.load(open(names_path)).items()}
    cfg = config_dir or os.environ.get("HALDX_LIFT_CONFIG") or os.path.join(HERE, "..", "config")
    overrides = read_va_list(os.path.join(cfg, "overrides.txt"))
    excluded = read_va_list(os.path.join(cfg, "exclude.txt"))
    # A project may keep per-build hook tables (hooks-<build>.txt); the
    # selected build comes from HALDX_LIFT_BUILD, otherwise hooks.txt.
    build = os.environ.get("HALDX_LIFT_BUILD", "")
    hooks = read_va_list(os.path.join(cfg, f"hooks-{build}.txt" if build else "hooks.txt"))
    md = Cs(CS_ARCH_X86, CS_MODE_32)
    md.detail = True
    lifter = Lifter(iat_map=iat, func_names={}, lifted=lifted, precise_carry=True,
                    hook_sites=set(hooks))
    os.makedirs(outdir, exist_ok=True)
    for fn in os.listdir(outdir):
        if fn.startswith(prefix + "recomp_") and fn.endswith((".c", ".h")):
            os.remove(os.path.join(outdir, fn))

    stats = collections.Counter()
    unimpl = collections.Counter()
    unimpl_sites = collections.defaultdict(list)
    failed = []
    entries = []
    t0 = time.time()
    chunk, idx, lines_total, chunk_lines = [], 0, 0, 0
    if split_lines <= 0:
        split_lines = 10**9

    def flush():
        nonlocal chunk, idx, lines_total, chunk_lines
        if not chunk:
            return
        p = os.path.join(outdir, f"{prefix}recomp_{idx:04d}.c")
        with open(p, "w", newline="\n") as fh:
            fh.write(f"/* AUTO-GENERATED from {module} by run_lift.py (pcrecomp lift32). DO NOT EDIT, DO NOT COMMIT. */\n")
            fh.write(f'#define RECOMP_GENERATED_CODE\n#include "recomp_types.h"\n#include "{prefix}recomp_funcs.h"\n#include <math.h>\n#include <string.h>\n\n')
            body = "\n\n".join(chunk)
            fh.write(body)
            lines_total += body.count("\n")
        idx += 1
        chunk = []
        chunk_lines = 0

    for n, fd in enumerate(fds):
        a = fd["address"]
        try:
            if a in overrides:
                code = (f"/* OVERRIDE: {overrides[a]} */\n"
                        f"void sub_{a:08X}(void) {{ recomp_func_t _f = recomp_lookup_manual(0x{a:08X}u);"
                        f" if (_f) {{ _f(); return; }} RECOMP_UNIMPL(0x{a:08X}u, \"override missing\"); }}")
                stats["overridden"] += 1
            elif a in excluded:
                code = (f"/* EXCLUDED: {excluded[a]} */\n"
                        f"void sub_{a:08X}(void) {{ RECOMP_UNIMPL(0x{a:08X}u, \"excluded: not code\"); }}")
                stats["excluded"] += 1
            else:
                f = rebuild(md, img, base, fd)
                code = lifter.lift_function(f)
        except Exception as ex:  # noqa: BLE001
            failed.append((a, repr(ex)))
            code = (f"/* LIFT FAILED: {ex!r} */\n"
                    f"void sub_{a:08X}(void) {{ RECOMP_UNIMPL(0x{a:08X}u, \"lift failed\"); }}")
        for line in code.splitlines():
            if "RECOMP_UNIMPL(" in line:
                key = line.split('RECOMP_UNIMPL(', 1)[1].split('"')[1].split()[0] if '"' in line else "?"
                unimpl[key] += 1
                if len(unimpl_sites[key]) < 10:
                    unimpl_sites[key].append(f"{a:08X}")
            if "RECOMP_ICALL(" in line: stats["icall_sites"] += 1
            if "RECOMP_ITAIL(" in line: stats["itail_sites"] += 1
        if names.get(a):
            code = f"/* {names[a]} */\n" + code
        chunk.append(code)
        chunk_lines += code.count("\n") + 1
        entries.append(a)
        if len(chunk) >= split or chunk_lines >= split_lines:
            flush()
            el = time.time() - t0
            print(f"[*] {n + 1}/{len(fds)} lifted ({el:.0f}s)", flush=True)
    flush()

    with open(os.path.join(outdir, f"{prefix}recomp_funcs.h"), "w", newline="\n") as fh:
        fh.write("/* AUTO-GENERATED. DO NOT EDIT. */\n#pragma once\n#include <stdint.h>\n")
        for a in entries:
            fh.write(f"void sub_{a:08X}(void);\n")
    with open(os.path.join(outdir, f"{prefix}recomp_dispatch.c"), "w", newline="\n") as fh:
        fh.write(f'/* AUTO-GENERATED. DO NOT EDIT. */\n#include "recomp_types.h"\n#include "{prefix}recomp_funcs.h"\n\n')
        fh.write(f"const recomp_dispatch_entry_t {prefix}recomp_dispatch_table[] = {{\n")
        for a in sorted(entries):
            fh.write(f"    {{ 0x{a:08X}u, sub_{a:08X} }},\n")
        fh.write("};\n")
        fh.write(f"const uint32_t {prefix}recomp_dispatch_count = {len(entries)};\n")
    with open(os.path.join(outdir, f"{prefix}recomp_imports.c"), "w", newline="\n") as fh:
        fh.write("/* AUTO-GENERATED: IAT slot -> import name, for diagnostics. */\n#include <stdint.h>\n")
        fh.write("typedef struct { uint32_t slot; const char* name; } nfs_import_name_t;\n")
        fh.write(f"const nfs_import_name_t {prefix}nfs_import_names[] = {{\n")
        for slot, (dll, nm) in sorted(iat.items()):
            fh.write(f'    {{ 0x{slot:08X}u, "{dll}!{nm}" }},\n')
        fh.write("    { 0, 0 } };\n")

    out = {"functions": len(entries), "files": idx, "c_lines": lines_total,
           "lift_failures": len(failed), "failures": failed[:200],
           "unimplemented_total": sum(unimpl.values()),
           "unimplemented": dict(unimpl.most_common()),
           "unimplemented_sites": dict(unimpl_sites),
           "overridden": stats["overridden"], "excluded": stats["excluded"],
           "icall_sites": stats["icall_sites"], "itail_sites": stats["itail_sites"],
           "seconds": round(time.time() - t0)}
    json.dump(out, open(os.path.join(outdir, f"{prefix}lift_stats.json"), "w"), indent=1)
    print(json.dumps({k: v for k, v in out.items() if k not in ("failures", "unimplemented_sites")}, indent=1))


if __name__ == "__main__":
    a = sys.argv[1:]
    if a and a[0] == "catalog":
        rest = a[1:]
        jobs = 1
        if "--jobs" in rest:
            i = rest.index("--jobs")
            jobs = int(rest[i + 1])
            del rest[i:i + 2]
        if len(rest) != 3 or jobs < 1:
            sys.exit("usage: run_lift.py catalog <analysis.exe> <seeds.json> <catalog.json> [--jobs N]")
        cmd_catalog(rest[0], rest[1], rest[2], jobs=jobs)
    elif a and a[0] == "lift":
        split = int(a[a.index("--split") + 1]) if "--split" in a else 400
        split_lines = int(a[a.index("--split-lines") + 1]) if "--split-lines" in a else 120000
        names = a[a.index("--names") + 1] if "--names" in a else None
        prefix = a[a.index("--prefix") + 1] if "--prefix" in a else ""
        config_dir = a[a.index("--config-dir") + 1] if "--config-dir" in a else None
        cmd_lift(a[1], a[2], a[3], split, split_lines, names, prefix, config_dir)
    else:
        sys.exit(__doc__)
