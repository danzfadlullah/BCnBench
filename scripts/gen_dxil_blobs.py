#!/usr/bin/env python3
"""
Deterministic generator for precompiled DXIL SM 6.5 bytecode containers
embedded in native/bcn_dx12_dxil.hpp (zero external dxcompiler dependency).

Generates:
  1. kDxilBindlessCs65 (cs_6_5): Phase 1 non-uniform bindless SRV/UAV probe
  2. kDxilMeshMs65     (ms_6_5): Phase 8 minimal mesh shader probe
  3. kDxilMeshPs65     (ps_6_5): Phase 8 minimal mesh pixel shader probe
  4. kDxilWaveOpsCs65  (cs_6_5): Phase 9 SM 6.5 WaveOps compute probe
  5. kDxilInt64Cs65    (cs_6_5): Phase 9 SM 6.5 Int64 compute probe
"""

import math
import os
import struct
from typing import List, Tuple

# ---------------------------------------------------------------------------
# 1. Exact Microsoft DXBC Modified MD5 Checksum (compatible with DXBCChecksum)
# ---------------------------------------------------------------------------

_MD5_S = [
    7, 12, 17, 22, 7, 12, 17, 22, 7, 12, 17, 22, 7, 12, 17, 22,
    5,  9, 14, 20, 5,  9, 14, 20, 5,  9, 14, 20, 5,  9, 14, 20,
    4, 11, 16, 23, 4, 11, 16, 23, 4, 11, 16, 23, 4, 11, 16, 23,
    6, 10, 15, 21, 6, 10, 15, 21, 6, 10, 15, 21, 6, 10, 15, 21,
]
_MD5_K = [int(abs(math.sin(i + 1)) * (1 << 32)) & 0xFFFFFFFF for i in range(64)]


def _md5_transform(state: List[int], block64: bytes) -> None:
    a, b, c, d = state
    m = struct.unpack("<16I", block64)
    for i in range(64):
        if i < 16:
            f = (b & c) | ((~b) & d)
            g = i
        elif i < 32:
            f = (d & b) | ((~d) & c)
            g = (5 * i + 1) % 16
        elif i < 48:
            f = b ^ c ^ d
            g = (3 * i + 5) % 16
        else:
            f = c ^ (b | (~d))
            g = (7 * i) % 16
        temp = d
        d = c
        c = b
        x = (a + f + _MD5_K[i] + m[g]) & 0xFFFFFFFF
        s = _MD5_S[i]
        rot = ((x << s) | (x >> (32 - s))) & 0xFFFFFFFF
        b = (b + rot) & 0xFFFFFFFF
        a = temp
    state[0] = (state[0] + a) & 0xFFFFFFFF
    state[1] = (state[1] + b) & 0xFFFFFFFF
    state[2] = (state[2] + c) & 0xFFFFFFFF
    state[3] = (state[3] + d) & 0xFFFFFFFF


def compute_dxbc_digest(container: bytes) -> bytes:
    """Computes Microsoft DXBC modified MD5 digest over container[20:]."""
    payload = container[20:]
    n = len(payload)
    state = [0x67452301, 0xEFCDAB89, 0x98BADCFE, 0x10325476]
    full_len = n & ~63
    for off in range(0, full_len, 64):
        _md5_transform(state, payload[off : off + 64])
    rem = n - full_len
    tail = payload[full_len:]
    bits = (n * 8) & 0xFFFFFFFF
    last_word = ((bits >> 2) | 1) & 0xFFFFFFFF
    if rem >= 56:
        blk1 = bytearray(64)
        blk1[:rem] = tail
        blk1[rem] = 0x80
        _md5_transform(state, bytes(blk1))
        blk2 = bytearray(64)
        struct.pack_into("<I", blk2, 0, bits)
        struct.pack_into("<I", blk2, 60, last_word)
        _md5_transform(state, bytes(blk2))
    else:
        blk = bytearray(64)
        struct.pack_into("<I", blk, 0, bits)
        blk[4 : 4 + rem] = tail
        blk[4 + rem] = 0x80
        struct.pack_into("<I", blk, 60, last_word)
        _md5_transform(state, bytes(blk))
    return struct.pack("<4I", *state)


# ---------------------------------------------------------------------------
# 2. LLVM 3.7 Bitcode Bitstream Writer (LSB-first 32-bit words, UNABBREV)
# ---------------------------------------------------------------------------

class BitstreamWriter:
    def __init__(self) -> None:
        self.words: List[int] = []
        self._cur = 0
        self._bits = 0
        self._abbrev_stack: List[int] = [2]  # Initial top-level abbrevid width = 2
        self._block_stack: List[Tuple[int, int]] = []  # (prev_abbrev_width, len_word_idx)

    def write(self, val: int, width: int) -> None:
        val &= (1 << width) - 1
        self._cur |= val << self._bits
        self._bits += width
        while self._bits >= 32:
            self.words.append(self._cur & 0xFFFFFFFF)
            self._cur >>= 32
            self._bits -= 32

    def write_vbr(self, val: int, width: int) -> None:
        thresh = 1 << (width - 1)
        while True:
            chunk = val & (thresh - 1)
            val >>= (width - 1)
            if val == 0:
                self.write(chunk, width)
                break
            self.write(chunk | thresh, width)

    def flush_to_word(self) -> None:
        if self._bits > 0:
            self.words.append(self._cur & 0xFFFFFFFF)
            self._cur = 0
            self._bits = 0

    def enter_subblock(self, block_id: int, new_abbrev_width: int = 4) -> None:
        self.write(1, self._abbrev_stack[-1])  # ENTER_SUBBLOCK = 1
        self.write_vbr(block_id, 8)
        self.write_vbr(new_abbrev_width, 4)
        self.flush_to_word()
        len_idx = len(self.words)
        self.words.append(0)  # patched on exit
        self._block_stack.append((self._abbrev_stack[-1], len_idx))
        self._abbrev_stack.append(new_abbrev_width)

    def exit_block(self) -> None:
        cur_w = self._abbrev_stack.pop()
        self.write(0, cur_w)  # END_BLOCK = 0
        self.flush_to_word()
        _, len_idx = self._block_stack.pop()
        self.words[len_idx] = len(self.words) - (len_idx + 1)

    def emit_record(self, code: int, ops: List[int]) -> None:
        self.write(3, self._abbrev_stack[-1])  # UNABBREV_RECORD = 3
        self.write_vbr(code, 6)
        self.write_vbr(len(ops), 6)
        for op in ops:
            self.write_vbr(op, 6)

    def to_bytes(self) -> bytes:
        assert not self._block_stack, "Unclosed bitcode blocks"
        self.flush_to_word()
        # LLVM Bitcode magic BC\xc0\xde + 32-bit LE words
        return b"BC\xc0\xde" + struct.pack(f"<{len(self.words)}I", *self.words)


# LLVM 3.7 Bitcode IDs
BLK_MODULE = 8
BLK_PARAMATTR = 9
BLK_PARAMATTR_GROUP = 10
BLK_CONSTANTS = 11
BLK_FUNCTION = 12
BLK_VALUE_SYMTAB = 14
BLK_METADATA = 15
BLK_TYPE_NEW = 17

MOD_VERSION = 1
MOD_TRIPLE = 2
MOD_DATALAYOUT = 3
MOD_FUNCTION = 8

TY_NUMENTRY = 1
TY_VOID = 2
TY_FLOAT = 3
TY_INTEGER = 7
TY_POINTER = 8
TY_STRUCT_NAME = 19
TY_STRUCT_NAMED = 20
TY_FUNCTION = 21

CST_SETTYPE = 1
CST_NULL = 2
CST_UNDEF = 3
CST_INTEGER = 4
CST_FLOAT = 6

FN_DECLAREBLOCKS = 1
FN_BINOP = 2
FN_CAST = 3
FN_RET = 10
FN_EXTRACTVAL = 26
FN_CALL = 34

BINOP_ADD = 0
BINOP_LSHR = 8
BINOP_XOR = 12
CAST_TRUNC = 0

MD_STRING = 1
MD_VALUE = 2
MD_NODE = 3
MD_NAME = 4
MD_NAMED_NODE = 10

VST_ENTRY = 1


class DxilModuleBuilder:
    def __init__(self) -> None:
        self.types: List[Tuple[str, tuple]] = []
        self._type_cache = {}
        self.paramattr_groups: List[Tuple[int, List[int]]] = []  # (group_id, enum_attrs)
        self.paramattr_entries: List[List[int]] = []
        self.functions: List[dict] = []  # {name, fn_ty, is_proto, paramattr_idx}
        self.constants: List[Tuple[int, str, int]] = []  # (ty_id, kind, payload)
        self._const_cache = {}
        self.mds: List[Tuple[str, object]] = []
        self.named_mds: List[Tuple[str, List[int]]] = []

    def _add_type(self, key, kind: str, payload: tuple) -> int:
        if key in self._type_cache:
            return self._type_cache[key]
        idx = len(self.types)
        self.types.append((kind, payload))
        self._type_cache[key] = idx
        return idx

    def t_void(self) -> int:
        return self._add_type(("void",), "void", ())

    def t_float(self) -> int:
        return self._add_type(("float",), "float", ())

    def t_int(self, w: int) -> int:
        return self._add_type(("int", w), "int", (w,))

    def t_ptr(self, pointee: int, addrspace: int = 0) -> int:
        return self._add_type(("ptr", pointee, addrspace), "ptr", (pointee, addrspace))

    def t_struct_named(self, name: str, fields: List[int]) -> int:
        return self._add_type(("struct", name), "struct_named", (name, tuple(fields)))

    def t_fn(self, ret: int, params: List[int]) -> int:
        return self._add_type(("fn", ret, tuple(params)), "fn", (ret, tuple(params)))

    def add_attr_group(self, group_id: int, enum_attrs: List[int]) -> int:
        # enum_attrs: e.g. 18=nounwind, 22=readnone, 23=readonly
        self.paramattr_groups.append((group_id, enum_attrs))
        idx = len(self.paramattr_entries) + 1  # 1-based in PARAMATTR_BLOCK
        self.paramattr_entries.append([group_id])
        return idx

    def add_fn(self, name: str, fn_ty: int, is_proto: bool, paramattr_idx: int) -> int:
        idx = len(self.functions)
        self.functions.append({
            "name": name,
            "fn_ty": fn_ty,
            "is_proto": 1 if is_proto else 0,
            "paramattr": paramattr_idx,
            "body": None,
        })
        return idx

    def _val_base_const(self) -> int:
        return len(self.functions)

    def c_int(self, ty: int, val: int, signed_neg: bool = False) -> int:
        if signed_neg or val < 0:
            # 32-bit two's complement to signed magnitude for LLVM sign-rotated VBR
            if val >= 0x80000000:
                val = val - 0x100000000
            enc = ((-val) << 1) | 1 if val < 0 else (val << 1)
        else:
            enc = val << 1
        key = ("int", ty, enc)
        if key not in self._const_cache:
            cid = len(self.constants)
            self.constants.append((ty, "int", enc))
            self._const_cache[key] = cid
        return self._const_cache[key]

    def c_float(self, ty: int, fval: float) -> int:
        bits = struct.unpack("<I", struct.pack("<f", fval))[0]
        key = ("float", ty, bits)
        if key not in self._const_cache:
            cid = len(self.constants)
            self.constants.append((ty, "float", bits))
            self._const_cache[key] = cid
        return self._const_cache[key]

    def c_undef(self, ty: int) -> int:
        key = ("undef", ty)
        if key not in self._const_cache:
            cid = len(self.constants)
            self.constants.append((ty, "undef", 0))
            self._const_cache[key] = cid
        return self._const_cache[key]

    def c_null(self, ty: int) -> int:
        key = ("null", ty)
        if key not in self._const_cache:
            cid = len(self.constants)
            self.constants.append((ty, "null", 0))
            self._const_cache[key] = cid
        return self._const_cache[key]

    def const_val_id(self, cid: int) -> int:
        return self._val_base_const() + cid

    def md_str(self, s: str) -> int:
        idx = len(self.mds)
        self.mds.append(("str", s))
        return idx

    def md_val_const(self, ty: int, cid: int) -> int:
        idx = len(self.mds)
        self.mds.append(("val", (ty, self.const_val_id(cid))))
        return idx

    def md_val_fn(self, fn_ptr_ty: int, fn_idx: int) -> int:
        idx = len(self.mds)
        self.mds.append(("val", (fn_ptr_ty, fn_idx)))
        return idx

    def md_node(self, items: List[int]) -> int:
        """items contains md indices (or -1 for null)"""
        idx = len(self.mds)
        self.mds.append(("node", items))
        return idx

    def add_named_md(self, name: str, md_indices: List[int]) -> None:
        self.named_mds.append((name, md_indices))

    def build_bitcode(self) -> bytes:
        w = BitstreamWriter()
        w.enter_subblock(BLK_MODULE, 4)
        w.emit_record(MOD_VERSION, [1])
        w.emit_record(MOD_TRIPLE, list(b"dxil-ms-dx"))
        w.emit_record(
            MOD_DATALAYOUT,
            list(b"e-m:e-p:32:32-i1:32-i8:32-i16:32-i32:32-i64:64-f16:32-f32:32-f64:64-n8:16:32:64"),
        )

        # Pre-allocate pointer types for every function signature (LLVM 3.7 expects PointerType)
        fn_ptr_tys = [self.t_ptr(fn["fn_ty"]) for fn in self.functions]

        # TYPE_BLOCK_ID_NEW
        w.enter_subblock(BLK_TYPE_NEW, 4)
        w.emit_record(TY_NUMENTRY, [len(self.types)])
        for kind, payload in self.types:
            if kind == "void":
                w.emit_record(TY_VOID, [])
            elif kind == "float":
                w.emit_record(TY_FLOAT, [])
            elif kind == "int":
                w.emit_record(TY_INTEGER, [payload[0]])
            elif kind == "ptr":
                w.emit_record(TY_POINTER, [payload[0], payload[1]])
            elif kind == "struct_named":
                name, fields = payload
                w.emit_record(TY_STRUCT_NAME, [ord(c) for c in name])
                w.emit_record(TY_STRUCT_NAMED, [0] + list(fields))
            elif kind == "fn":
                ret, params = payload
                w.emit_record(TY_FUNCTION, [0, ret] + list(params))
        w.exit_block()

        # PARAMATTR_GROUP_BLOCK
        if self.paramattr_groups:
            w.enter_subblock(BLK_PARAMATTR_GROUP, 3)
            for gid, attrs in self.paramattr_groups:
                # [grpid, attridx (0xffffffff=fn), kind(0=enum), key...]
                rec = [gid, 0xFFFFFFFF]
                for a in attrs:
                    rec.extend([0, a])
                w.emit_record(3, rec)  # PARAMATTR_GRP_CODE_ENTRY = 3
            w.exit_block()

        # PARAMATTR_BLOCK
        if self.paramattr_entries:
            w.enter_subblock(BLK_PARAMATTR, 3)
            for ent in self.paramattr_entries:
                w.emit_record(2, ent)  # PARAMATTR_CODE_ENTRY = 2 (group list)
            w.exit_block()

        # MODULE_CODE_FUNCTION declarations/definitions
        for idx, fn in enumerate(self.functions):
            # [type(ptr_to_fn), callingconv, isproto, linkage, paramattr, alignment, section, visibility, gc, unnamed_addr]
            w.emit_record(
                MOD_FUNCTION,
                [fn_ptr_tys[idx], 0, fn["is_proto"], 0, fn["paramattr"], 0, 0, 0, 0, 0],
            )

        # CONSTANTS_BLOCK
        if self.constants:
            w.enter_subblock(BLK_CONSTANTS, 4)
            cur_ty = -1
            for ty, kind, val in self.constants:
                if ty != cur_ty:
                    w.emit_record(CST_SETTYPE, [ty])
                    cur_ty = ty
                if kind == "null":
                    w.emit_record(CST_NULL, [])
                elif kind == "undef":
                    w.emit_record(CST_UNDEF, [])
                elif kind == "int":
                    w.emit_record(CST_INTEGER, [val])
                elif kind == "float":
                    w.emit_record(CST_FLOAT, [val])
            w.exit_block()

        # METADATA_BLOCK
        if self.mds or self.named_mds:
            w.enter_subblock(BLK_METADATA, 4)
            for kind, payload in self.mds:
                if kind == "str":
                    w.emit_record(MD_STRING, [ord(c) for c in payload])
                elif kind == "val":
                    ty, vid = payload
                    w.emit_record(MD_VALUE, [ty, vid])
                elif kind == "node":
                    w.emit_record(MD_NODE, [(x + 1 if x >= 0 else 0) for x in payload])
            for name, ids in self.named_mds:
                w.emit_record(MD_NAME, [ord(c) for c in name])
                w.emit_record(MD_NAMED_NODE, ids)
            w.exit_block()

        # FUNCTION_BLOCK for each defined function
        base_fn_vid = len(self.functions) + len(self.constants)
        for fn in self.functions:
            if fn["is_proto"] or fn["body"] is None:
                continue
            w.enter_subblock(BLK_FUNCTION, 4)
            w.emit_record(FN_DECLAREBLOCKS, [1])
            cur_vid = base_fn_vid
            inst_vids = {}
            for key, kind, ops in fn["body"]:
                if kind == "call":
                    paramattr, callee_fn_idx, arg_vids, produces_val = ops
                    rec = [paramattr, 0, cur_vid - callee_fn_idx]
                    for av in arg_vids:
                        actual = inst_vids[av] if isinstance(av, str) else av
                        rec.append(cur_vid - actual)
                    w.emit_record(FN_CALL, rec)
                    if produces_val:
                        inst_vids[key] = cur_vid
                        cur_vid += 1
                elif kind == "extractval":
                    agg_key, field_idx = ops
                    w.emit_record(FN_EXTRACTVAL, [cur_vid - inst_vids[agg_key], field_idx])
                    inst_vids[key] = cur_vid
                    cur_vid += 1
                elif kind == "binop":
                    lhs_key, rhs_key, binop_code = ops
                    lv = inst_vids[lhs_key] if isinstance(lhs_key, str) else lhs_key
                    rv = inst_vids[rhs_key] if isinstance(rhs_key, str) else rhs_key
                    w.emit_record(FN_BINOP, [cur_vid - lv, cur_vid - rv, binop_code])
                    inst_vids[key] = cur_vid
                    cur_vid += 1
                elif kind == "cast":
                    val_key, dest_ty, cast_op = ops
                    vv = inst_vids[val_key] if isinstance(val_key, str) else val_key
                    w.emit_record(FN_CAST, [cur_vid - vv, dest_ty, cast_op])
                    inst_vids[key] = cur_vid
                    cur_vid += 1
                elif kind == "ret":
                    w.emit_record(FN_RET, [])
            w.exit_block()

        # VALUE_SYMTAB_BLOCK
        w.enter_subblock(BLK_VALUE_SYMTAB, 4)
        for idx, fn in enumerate(self.functions):
            w.emit_record(VST_ENTRY, [idx] + [ord(c) for c in fn["name"]])
        w.exit_block()

        w.exit_block()
        return w.to_bytes()


# ---------------------------------------------------------------------------
# 3. DXIL Container Chunk Helpers (SFI0, ISG1, OSG1, PSV0, DXIL)
# ---------------------------------------------------------------------------

def make_sig_chunk(elems: List[Tuple[str, int, int, int, int, int]]) -> bytes:
    """elems: list of (semantic_name, semantic_idx, sys_val, comp_type, reg, mask)"""
    if not elems:
        return struct.pack("<2I", 0, 8)
    # DxilProgramSignature (8 bytes) + N * DxilProgramSignatureElement (32 bytes) + strings
    hdr_size = 8 + len(elems) * 32
    str_blob = bytearray()
    records = bytearray()
    for name, sidx, sv, ctype, reg, mask in elems:
        name_off = hdr_size + len(str_blob)
        str_blob.extend(name.encode("ascii") + b"\x00")
        # Stream, SemanticName, SemanticIndex, SystemValue, CompType, Register, Mask, RWMask, MinPrec
        records.extend(struct.pack("<6IBBBB", 0, name_off, sidx, sv, ctype, reg, mask, mask, 0, 0))
    return struct.pack("<2I", len(elems), 8) + bytes(records) + bytes(str_blob)


def make_psv0_chunk(
    shader_stage: int,
    resources: List[Tuple[int, int, int, int, int, int]],
    in_elems: int = 0,
    out_elems: int = 0,
    in_vecs: int = 0,
    out_vecs: int = 0,
    mesh_info: Tuple[int, int, int, int, int] = None,
) -> bytes:
    """
    PSV0 layout:
      uint32 PSVRuntimeInfoSize (36 = sizeof PSVRuntimeInfo1)
      PSVRuntimeInfo1 (36 bytes)
      uint32 ResourceCount
      if ResourceCount > 0:
        uint32 ResourceBindInfoSize (24 = sizeof PSVResourceBindInfo1)
        ResourceCount * PSVResourceBindInfo1 (24 bytes each)
      uint32 StringTableSize (4, null byte padded)
      uint32 SemanticIndexTableSize (0)
      ... (SigInputElements / SigOutputElements tables = 0 if counts == 0; minimal tables if > 0)
    """
    out = bytearray()
    out.extend(struct.pack("<I", 36))  # PSVRuntimeInfo1 size
    stage_union = bytearray(16)
    if mesh_info is not None:
        # MSInfo in PSVRuntimeInfo0: uint32 SigPatchConstOrPrimVectors? No, NumThreadsX/Y/Z (Wait: 16 bytes)
        # Keep stage_union minimal (zeroes or packed vertex/prim counts)
        _, _, _, max_v, max_p = mesh_info
        struct.pack_into("<II", stage_union, 8, max_v, max_p)
    # 24 bytes PSVRuntimeInfo0: stage_union(16) + MinWaveLane(4) + MaxWaveLane(4)
    out.extend(stage_union)
    out.extend(struct.pack("<II", 0, 0))
    # 12 bytes extension -> total 36 bytes PSVRuntimeInfo1
    out.extend(
        struct.pack(
            "<BBHBBBB4B",
            shader_stage,
            0,  # UsesViewID
            0,  # StageInfo1
            in_elems,
            out_elems,
            0,  # SigPatchConstOrPrimElements
            in_vecs,
            out_vecs, 0, 0, 0,
        )
    )
    out.extend(struct.pack("<I", len(resources)))
    if resources:
        out.extend(struct.pack("<I", 24))
        for rtype, space, lo, hi, rkind, rflags in resources:
            out.extend(struct.pack("<6I", rtype, space, lo, hi, rkind, rflags))
    # StringTable + SemanticIndexTable
    str_tbl = bytearray(b"\x00")
    sig_elem_bytes = bytearray()
    if in_elems > 0 or out_elems > 0:
        sig_elem_bytes.extend(struct.pack("<I", 16))  # sizeof(PSVSignatureElement0)
        # Emit minimal 16-byte PSVSignatureElement0 rows matching input/output vector counts
        for idx in range(in_elems):
            name_off = len(str_tbl)
            str_tbl.extend(b"SV_Position\x00")
            # SemanticName, SemanticIndices, Rows=1, StartRow=idx, ColsAndStart=0x04(4 cols,start0),
            # SemanticKind=1(Position), CompType=3(F32), Interp=0, DynMask=0, Reserved=0
            sig_elem_bytes.extend(struct.pack("<IIBBBBBBBB", name_off, 0, 1, idx, 0x04, 1, 3, 0, 0, 0))
        for idx in range(out_elems):
            name_off = len(str_tbl)
            sem_kind = 16 if shader_stage == 0 else 1  # 16=Target (PS), 1=Position (MS)
            sem_name = b"SV_Target\x00" if shader_stage == 0 else b"SV_Position\x00"
            str_tbl.extend(sem_name)
            sig_elem_bytes.extend(struct.pack("<IIBBBBBBBB", name_off, 0, 1, idx, 0x04, sem_kind, 3, 0, 0, 0))
    while len(str_tbl) % 4 != 0:
        str_tbl.append(0)
    out.extend(struct.pack("<II", len(str_tbl), 4))  # StringTableSize, SemanticIndexTableSize(1 uint32=0)
    out.extend(str_tbl)
    out.extend(struct.pack("<I", 0))  # SemanticIndexTable[0] = 0
    out.extend(sig_elem_bytes)
    return bytes(out)


def make_dxil_part(shader_kind: int, major: int, minor: int, dxil_ver_minor: int, bitcode: bytes) -> bytes:
    # DxilProgramHeader: 24 bytes
    prog_ver = (shader_kind << 16) | (major << 4) | minor
    bitcode_padded = bitcode + (b"\x00" * ((4 - (len(bitcode) % 4)) % 4))
    total_size = 24 + len(bitcode_padded)
    size_u32 = total_size // 4
    dxil_magic = 0x4C495844  # 'DXIL'
    dxil_ver = (1 << 8) | dxil_ver_minor
    bitcode_offset = 16  # from DxilMagic (offset 8) to payload (offset 24)
    hdr = struct.pack("<6I", prog_ver, size_u32, dxil_magic, dxil_ver, bitcode_offset, len(bitcode))
    return hdr + bitcode_padded


def build_dxbc_container(parts: List[Tuple[str, bytes]]) -> bytes:
    header_size = 32 + 4 * len(parts)
    offsets = []
    body = bytearray()
    for fourcc, payload in parts:
        assert len(fourcc) == 4
        offsets.append(header_size + len(body))
        body.extend(fourcc.encode("ascii"))
        body.extend(struct.pack("<I", len(payload)))
        body.extend(payload)
        pad = (4 - (len(payload) % 4)) % 4
        if pad:
            body.extend(b"\x00" * pad)
    total_size = header_size + len(body)
    hdr = bytearray()
    hdr.extend(b"DXBC")
    hdr.extend(b"\x00" * 16)  # placeholder digest
    hdr.extend(struct.pack("<HHII", 1, 0, total_size, len(parts)))
    for off in offsets:
        hdr.extend(struct.pack("<I", off))
    raw = bytes(hdr) + bytes(body)
    digest = compute_dxbc_digest(raw)
    return raw[:4] + digest + raw[20:]


# ---------------------------------------------------------------------------
# 4. Build the 3 Shaders (cs_6_5, ms_6_5, ps_6_5)
# ---------------------------------------------------------------------------

def build_bindless_cs_6_5() -> bytes:
    m = DxilModuleBuilder()
    t_void = m.t_void()
    t_i1 = m.t_int(1)
    t_i8 = m.t_int(8)
    t_i32 = m.t_int(32)
    t_handle = m.t_struct_named("dx.types.Handle", [m.t_ptr(t_i8)])
    t_resret_i32 = m.t_struct_named("dx.types.ResRet.i32", [t_i32, t_i32, t_i32, t_i32, t_i32])
    t_cbufret_i32 = m.t_struct_named("dx.types.CBufRet.i32", [t_i32, t_i32, t_i32, t_i32])
    t_tex2d_u4 = m.t_struct_named("class.Texture2D<vector<unsigned int, 4> >", [t_i32])
    t_sbuf_u = m.t_struct_named("struct.StructuredBuffer<unsigned int>", [t_i32])
    t_rwsbuf_u = m.t_struct_named("struct.RWStructuredBuffer<unsigned int>", [t_i32])
    t_cb = m.t_struct_named("BindlessDispatchCB", [t_i32, t_i32, t_i32, t_i32])

    t_main = m.t_fn(t_void, [])
    t_create_handle = m.t_fn(t_handle, [t_i32, t_i8, t_i32, t_i32, t_i1])
    t_cb_load = m.t_fn(t_cbufret_i32, [t_i32, t_handle, t_i32])
    t_tex_load = m.t_fn(t_resret_i32, [t_i32, t_handle, t_i32, t_i32, t_i32, t_i32, t_i32, t_i32, t_i32])
    t_raw_load = m.t_fn(t_resret_i32, [t_i32, t_handle, t_i32, t_i32, t_i8, t_i32])
    t_raw_store = m.t_fn(t_void, [t_i32, t_handle, t_i32, t_i32, t_i32, t_i32, t_i32, t_i32, t_i8, t_i32])

    attr_main = m.add_attr_group(0, [18])       # nounwind
    attr_ro = m.add_attr_group(1, [18, 23])     # nounwind readonly
    attr_rn = m.add_attr_group(2, [18, 22])     # nounwind readnone

    fn_main = m.add_fn("CSMain", t_main, False, attr_main)
    fn_create = m.add_fn("dx.op.createHandle", t_create_handle, True, attr_ro)
    fn_cb = m.add_fn("dx.op.cbufferLoadLegacy.i32", t_cb_load, True, attr_ro)
    fn_tex = m.add_fn("dx.op.textureLoad.i32", t_tex_load, True, attr_ro)
    fn_rload = m.add_fn("dx.op.rawBufferLoad.i32", t_raw_load, True, attr_ro)
    fn_rstore = m.add_fn("dx.op.rawBufferStore.i32", t_raw_store, True, attr_main)
    _ = attr_rn

    # Constants
    c_op_ch = m.const_val_id(m.c_int(t_i32, 57))
    c_op_cb = m.const_val_id(m.c_int(t_i32, 59))
    c_op_tl = m.const_val_id(m.c_int(t_i32, 66))
    c_op_rl = m.const_val_id(m.c_int(t_i32, 139))
    c_op_rs = m.const_val_id(m.c_int(t_i32, 140))
    c_cls_srv = m.const_val_id(m.c_int(t_i8, 0))
    c_cls_uav = m.const_val_id(m.c_int(t_i8, 1))
    c_cls_cbv = m.const_val_id(m.c_int(t_i8, 2))
    c_i32_0 = m.const_val_id(m.c_int(t_i32, 0))
    c_i32_1 = m.const_val_id(m.c_int(t_i32, 1))
    c_i32_4 = m.const_val_id(m.c_int(t_i32, 4))
    c_i32_undef = m.const_val_id(m.c_undef(t_i32))
    c_i8_1 = m.const_val_id(m.c_int(t_i8, 1))
    c_i1_0 = m.const_val_id(m.c_int(t_i1, 0))
    c_i1_1 = m.const_val_id(m.c_int(t_i1, 1))

    # Extra constants solely for metadata
    cid_i32_1 = m.c_int(t_i32, 1)
    cid_i32_0 = m.c_int(t_i32, 0)
    cid_i32_6 = m.c_int(t_i32, 6)
    cid_i32_5 = m.c_int(t_i32, 5)
    cid_i32_4 = m.c_int(t_i32, 4)
    cid_i32_2 = m.c_int(t_i32, 2)
    cid_i32_12 = m.c_int(t_i32, 12)
    cid_i32_16 = m.c_int(t_i32, 16)
    cid_i32_neg1 = m.c_int(t_i32, -1, signed_neg=True)
    cid_i64_16 = m.c_int(m.t_int(64), 16)
    cid_tex_undef = m.c_undef(m.t_ptr(t_tex2d_u4))
    cid_sbuf_undef = m.c_undef(m.t_ptr(t_sbuf_u))
    cid_rwsbuf_undef = m.c_undef(m.t_ptr(t_rwsbuf_u))
    cid_cb_undef = m.c_undef(m.t_ptr(t_cb))

    m.functions[fn_main]["body"] = [
        ("cb_h", "call", (attr_ro, fn_create, [c_op_ch, c_cls_cbv, c_i32_0, c_i32_0, c_i1_0], True)),
        ("cb_row", "call", (attr_ro, fn_cb, [c_op_cb, "cb_h", c_i32_0], True)),
        ("tex_idx", "extractval", ("cb_row", 0)),
        ("buf_idx", "extractval", ("cb_row", 1)),
        ("elem_idx", "extractval", ("cb_row", 2)),
        ("out_slot", "extractval", ("cb_row", 3)),
        ("tex_h", "call", (attr_ro, fn_create, [c_op_ch, c_cls_srv, c_i32_0, "tex_idx", c_i1_1], True)),
        ("tex_res", "call", (attr_ro, fn_tex, [c_op_tl, "tex_h", c_i32_0, c_i32_0, c_i32_0, c_i32_undef, c_i32_0, c_i32_0, c_i32_0], True)),
        ("tex_x", "extractval", ("tex_res", 0)),
        ("buf_h", "call", (attr_ro, fn_create, [c_op_ch, c_cls_srv, c_i32_1, "buf_idx", c_i1_1], True)),
        ("buf_res", "call", (attr_ro, fn_rload, [c_op_rl, "buf_h", "elem_idx", c_i32_0, c_i8_1, c_i32_4], True)),
        ("buf_x", "extractval", ("buf_res", 0)),
        ("xored", "binop", ("tex_x", "buf_x", BINOP_XOR)),
        ("uav_h", "call", (attr_ro, fn_create, [c_op_ch, c_cls_uav, c_i32_0, c_i32_0, c_i1_0], True)),
        ("store", "call", (attr_main, fn_rstore, [c_op_rs, "uav_h", "out_slot", c_i32_0, "xored", c_i32_undef, c_i32_undef, c_i32_undef, c_i8_1, c_i32_4], False)),
        ("ret", "ret", ()),
    ]

    # Metadata
    md_ver = m.md_node([m.md_val_const(t_i32, cid_i32_1), m.md_val_const(t_i32, cid_i32_5)])
    m.add_named_md("dx.version", [md_ver])

    md_sm = m.md_node([m.md_str("cs"), m.md_val_const(t_i32, cid_i32_6), m.md_val_const(t_i32, cid_i32_5)])
    m.add_named_md("dx.shaderModel", [md_sm])

    # Resource metadata
    # Texture2D<uint4> tag (0=elementType -> 5=u32)
    md_tex_tag = m.md_node([m.md_val_const(t_i32, cid_i32_0), m.md_val_const(t_i32, cid_i32_5)])
    md_srv0 = m.md_node([
        m.md_val_const(t_i32, cid_i32_0),
        m.md_val_const(m.t_ptr(t_tex2d_u4), cid_tex_undef),
        m.md_str("gTextures"),
        m.md_val_const(t_i32, cid_i32_0),
        m.md_val_const(t_i32, cid_i32_0),
        m.md_val_const(t_i32, cid_i32_neg1),  # unbounded
        m.md_val_const(t_i32, cid_i32_2),     # shape Texture2D
        m.md_val_const(t_i32, cid_i32_0),     # sampleCount
        md_tex_tag,
    ])
    md_sbuf_tag = m.md_node([m.md_val_const(t_i32, cid_i32_1), m.md_val_const(t_i32, cid_i32_4)])
    md_srv1 = m.md_node([
        m.md_val_const(t_i32, cid_i32_1),
        m.md_val_const(m.t_ptr(t_sbuf_u), cid_sbuf_undef),
        m.md_str("gBuffers"),
        m.md_val_const(t_i32, cid_i32_1),
        m.md_val_const(t_i32, cid_i32_0),
        m.md_val_const(t_i32, cid_i32_neg1),  # unbounded
        m.md_val_const(t_i32, cid_i32_12),    # shape StructuredBuffer
        m.md_val_const(t_i32, cid_i32_0),
        md_sbuf_tag,
    ])
    md_srvs = m.md_node([md_srv0, md_srv1])

    md_uav0 = m.md_node([
        m.md_val_const(t_i32, cid_i32_0),
        m.md_val_const(m.t_ptr(t_rwsbuf_u), cid_rwsbuf_undef),
        m.md_str("gOutput"),
        m.md_val_const(t_i32, cid_i32_0),
        m.md_val_const(t_i32, cid_i32_0),
        m.md_val_const(t_i32, cid_i32_1),
        m.md_val_const(t_i32, cid_i32_12),  # StructuredBuffer
        m.md_val_const(t_i1, m.c_int(t_i1, 0)),
        m.md_val_const(t_i1, m.c_int(t_i1, 0)),
        m.md_val_const(t_i1, m.c_int(t_i1, 0)),
        md_sbuf_tag,
    ])
    md_uavs = m.md_node([md_uav0])

    md_cbv0 = m.md_node([
        m.md_val_const(t_i32, cid_i32_0),
        m.md_val_const(m.t_ptr(t_cb), cid_cb_undef),
        m.md_str("BindlessDispatchCB"),
        m.md_val_const(t_i32, cid_i32_0),
        m.md_val_const(t_i32, cid_i32_0),
        m.md_val_const(t_i32, cid_i32_1),
        m.md_val_const(t_i32, cid_i32_16),
        -1,
    ])
    md_cbvs = m.md_node([md_cbv0])

    md_res = m.md_node([md_srvs, md_uavs, md_cbvs, -1])
    m.add_named_md("dx.resources", [md_res])

    # Entry point: numthreads(1,1,1) + flags(16 = RawAndStructuredBuffers)
    md_nt = m.md_node([
        m.md_val_const(t_i32, cid_i32_1),
        m.md_val_const(t_i32, cid_i32_1),
        m.md_val_const(t_i32, cid_i32_1),
    ])
    md_props = m.md_node([
        m.md_val_const(t_i32, cid_i32_0),
        m.md_val_const(m.t_int(64), cid_i64_16),
        m.md_val_const(t_i32, cid_i32_4),
        md_nt,
    ])
    md_ep = m.md_node([
        m.md_val_fn(m.t_ptr(t_main), fn_main),
        m.md_str("CSMain"),
        -1,
        md_res,
        md_props,
    ])
    m.add_named_md("dx.entryPoints", [md_ep])

    bitcode = m.build_bitcode()
    sfi0 = struct.pack("<Q", 0x10)  # RawAndStructuredBuffers
    isg1 = make_sig_chunk([])
    osg1 = make_sig_chunk([])
    # PSVResourceType: 1=CBV, 2=SRVTyped, 3=SRVRaw, 5=UAVRaw
    psv0 = make_psv0_chunk(
        shader_stage=5,
        resources=[
            (1, 0, 0, 0, 13, 0),
            (2, 0, 0, 0xFFFFFFFF, 2, 0),
            (3, 1, 0, 0xFFFFFFFF, 12, 0),
            (5, 0, 0, 0, 12, 0),
        ],
    )
    dxil = make_dxil_part(shader_kind=5, major=6, minor=5, dxil_ver_minor=5, bitcode=bitcode)
    return build_dxbc_container([("SFI0", sfi0), ("ISG1", isg1), ("OSG1", osg1), ("PSV0", psv0), ("DXIL", dxil)])


def build_mesh_ms_6_5() -> bytes:
    m = DxilModuleBuilder()
    t_void = m.t_void()
    t_i8 = m.t_int(8)
    t_i32 = m.t_int(32)
    t_f32 = m.t_float()

    t_main = m.t_fn(t_void, [])
    t_set_cnt = m.t_fn(t_void, [t_i32, t_i32, t_i32])
    t_emit_idx = m.t_fn(t_void, [t_i32, t_i32, t_i32, t_i32, t_i32])
    t_store_v = m.t_fn(t_void, [t_i32, t_i32, t_i32, t_i8, t_f32, t_i32])

    attr_main = m.add_attr_group(0, [18])
    fn_main = m.add_fn("MSMain", t_main, False, attr_main)
    fn_set = m.add_fn("dx.op.setMeshOutputCounts", t_set_cnt, True, attr_main)
    fn_emit = m.add_fn("dx.op.emitIndices", t_emit_idx, True, attr_main)
    fn_stv = m.add_fn("dx.op.storeVertexOutput.f32", t_store_v, True, attr_main)

    c_op_set = m.const_val_id(m.c_int(t_i32, 168))
    c_op_emit = m.const_val_id(m.c_int(t_i32, 169))
    c_op_stv = m.const_val_id(m.c_int(t_i32, 171))
    c_0 = m.const_val_id(m.c_int(t_i32, 0))
    c_1 = m.const_val_id(m.c_int(t_i32, 1))
    c_2 = m.const_val_id(m.c_int(t_i32, 2))
    c_3 = m.const_val_id(m.c_int(t_i32, 3))
    cols = [m.const_val_id(m.c_int(t_i8, k)) for k in range(4)]
    f_n1 = m.const_val_id(m.c_float(t_f32, -1.0))
    f_0 = m.const_val_id(m.c_float(t_f32, 0.0))
    f_1 = m.const_val_id(m.c_float(t_f32, 1.0))
    f_3 = m.const_val_id(m.c_float(t_f32, 3.0))

    cid_1 = m.c_int(t_i32, 1)
    cid_0 = m.c_int(t_i32, 0)
    cid_3 = m.c_int(t_i32, 3)
    cid_5 = m.c_int(t_i32, 5)
    cid_6 = m.c_int(t_i32, 6)
    cid_4 = m.c_int(t_i32, 4)
    cid_8 = m.c_int(t_i32, 8)
    cid_15 = m.c_int(t_i8, 15)

    body = [
        ("cnt", "call", (attr_main, fn_set, [c_op_set, c_3, c_1], False)),
        ("idx", "call", (attr_main, fn_emit, [c_op_emit, c_0, c_0, c_1, c_2], False)),
    ]
    verts = [
        (c_0, [f_n1, f_n1, f_0, f_1]),
        (c_1, [f_3,  f_n1, f_0, f_1]),
        (c_2, [f_n1, f_3,  f_0, f_1]),
    ]
    for vi, (v_const, pos) in enumerate(verts):
        for ci in range(4):
            body.append((f"v{vi}_{ci}", "call", (attr_main, fn_stv, [c_op_stv, c_0, c_0, cols[ci], pos[ci], v_const], False)))
    body.append(("ret", "ret", ()))
    m.functions[fn_main]["body"] = body

    m.add_named_md("dx.version", [m.md_node([m.md_val_const(t_i32, cid_1), m.md_val_const(t_i32, cid_5)])])
    m.add_named_md("dx.shaderModel", [m.md_node([m.md_str("ms"), m.md_val_const(t_i32, cid_6), m.md_val_const(t_i32, cid_5)])])

    md_sig_out = m.md_node([
        m.md_val_const(t_i32, cid_0),
        m.md_str("SV_Position"),
        m.md_val_const(t_i8, cid_15),
        m.md_val_const(t_i32, m.c_int(t_i32, 3)),  # CompType Float32
        m.md_node([m.md_val_const(t_i32, cid_0)]),
        m.md_val_const(t_i8, m.c_int(t_i8, 0)),
        m.md_val_const(t_i32, cid_1),
        m.md_val_const(t_i8, m.c_int(t_i8, 4)),
        m.md_val_const(t_i32, cid_0),
        m.md_val_const(t_i8, m.c_int(t_i8, 0)),
        -1,
    ])
    md_sigs = m.md_node([-1, m.md_node([md_sig_out]), -1])
    md_nt = m.md_node([m.md_val_const(t_i32, cid_1), m.md_val_const(t_i32, cid_1), m.md_val_const(t_i32, cid_1)])
    # Mesh tag 9=MS props: (nt, maxVerts=3, maxPrims=1, topology=2 triangle, payloadBytes=0)
    md_ms_props = m.md_node([
        m.md_val_const(t_i32, m.c_int(t_i32, 9)),
        m.md_node([
            md_nt,
            m.md_val_const(t_i32, cid_3),
            m.md_val_const(t_i32, cid_1),
            m.md_val_const(t_i32, m.c_int(t_i32, 2)),
            m.md_val_const(t_i32, cid_0),
        ]),
    ])
    _ = (cid_4, cid_8)
    md_ep = m.md_node([m.md_val_fn(m.t_ptr(t_main), fn_main), m.md_str("MSMain"), md_sigs, -1, md_ms_props])
    m.add_named_md("dx.entryPoints", [md_ep])

    bitcode = m.build_bitcode()
    sfi0 = struct.pack("<Q", 0)
    isg1 = make_sig_chunk([])
    osg1 = make_sig_chunk([("SV_Position", 0, 1, 3, 0, 0xF)])
    psv0 = make_psv0_chunk(
        shader_stage=13,  # Mesh
        resources=[],
        in_elems=0,
        out_elems=1,
        in_vecs=0,
        out_vecs=1,
        mesh_info=(1, 1, 1, 3, 1),
    )
    dxil = make_dxil_part(shader_kind=13, major=6, minor=5, dxil_ver_minor=5, bitcode=bitcode)
    return build_dxbc_container([("SFI0", sfi0), ("ISG1", isg1), ("OSG1", osg1), ("PSV0", psv0), ("DXIL", dxil)])


def build_mesh_ps_6_5() -> bytes:
    m = DxilModuleBuilder()
    t_void = m.t_void()
    t_i8 = m.t_int(8)
    t_i32 = m.t_int(32)
    t_f32 = m.t_float()

    t_main = m.t_fn(t_void, [])
    t_store_out = m.t_fn(t_void, [t_i32, t_i32, t_i32, t_i8, t_f32])

    attr_main = m.add_attr_group(0, [18])
    fn_main = m.add_fn("PSMain", t_main, False, attr_main)
    fn_st = m.add_fn("dx.op.storeOutput.f32", t_store_out, True, attr_main)

    c_op_st = m.const_val_id(m.c_int(t_i32, 5))
    c_0 = m.const_val_id(m.c_int(t_i32, 0))
    cols = [m.const_val_id(m.c_int(t_i8, k)) for k in range(4)]
    rgba = [
        m.const_val_id(m.c_float(t_f32, 0.25)),
        m.const_val_id(m.c_float(t_f32, 0.75)),
        m.const_val_id(m.c_float(t_f32, 0.50)),
        m.const_val_id(m.c_float(t_f32, 1.00)),
    ]

    cid_0 = m.c_int(t_i32, 0)
    cid_1 = m.c_int(t_i32, 1)
    cid_5 = m.c_int(t_i32, 5)
    cid_6 = m.c_int(t_i32, 6)
    cid_15 = m.c_int(t_i8, 15)

    body = []
    for ci in range(4):
        body.append((f"st_{ci}", "call", (attr_main, fn_st, [c_op_st, c_0, c_0, cols[ci], rgba[ci]], False)))
    body.append(("ret", "ret", ()))
    m.functions[fn_main]["body"] = body

    m.add_named_md("dx.version", [m.md_node([m.md_val_const(t_i32, cid_1), m.md_val_const(t_i32, cid_5)])])
    m.add_named_md("dx.shaderModel", [m.md_node([m.md_str("ps"), m.md_val_const(t_i32, cid_6), m.md_val_const(t_i32, cid_5)])])

    md_sig_out = m.md_node([
        m.md_val_const(t_i32, cid_0),
        m.md_str("SV_Target"),
        m.md_val_const(t_i8, cid_15),
        m.md_val_const(t_i32, m.c_int(t_i32, 3)),
        m.md_node([m.md_val_const(t_i32, cid_0)]),
        m.md_val_const(t_i8, m.c_int(t_i8, 16)),  # Target
        m.md_val_const(t_i32, cid_1),
        m.md_val_const(t_i8, m.c_int(t_i8, 4)),
        m.md_val_const(t_i32, cid_0),
        m.md_val_const(t_i8, m.c_int(t_i8, 0)),
        -1,
    ])
    md_sigs = m.md_node([-1, m.md_node([md_sig_out]), -1])
    md_ep = m.md_node([m.md_val_fn(m.t_ptr(t_main), fn_main), m.md_str("PSMain"), md_sigs, -1, -1])
    m.add_named_md("dx.entryPoints", [md_ep])

    bitcode = m.build_bitcode()
    sfi0 = struct.pack("<Q", 0)
    isg1 = make_sig_chunk([("SV_Position", 0, 1, 3, 0, 0xF)])
    osg1 = make_sig_chunk([("SV_Target", 0, 64, 3, 0, 0xF)])
    psv0 = make_psv0_chunk(
        shader_stage=0,  # Pixel
        resources=[],
        in_elems=1,
        out_elems=1,
        in_vecs=1,
        out_vecs=1,
    )
    dxil = make_dxil_part(shader_kind=0, major=6, minor=5, dxil_ver_minor=5, bitcode=bitcode)
    return build_dxbc_container([("SFI0", sfi0), ("ISG1", isg1), ("OSG1", osg1), ("PSV0", psv0), ("DXIL", dxil)])


def build_wave_ops_cs_6_5() -> bytes:
    m = DxilModuleBuilder()
    t_void = m.t_void()
    t_i1 = m.t_int(1)
    t_i8 = m.t_int(8)
    t_i32 = m.t_int(32)
    t_i64 = m.t_int(64)
    t_handle = m.t_struct_named("dx.types.Handle", [m.t_ptr(t_i8)])
    t_rwsbuf_u = m.t_struct_named("struct.RWStructuredBuffer<unsigned int>", [t_i32])

    t_main = m.t_fn(t_void, [])
    t_create_handle = m.t_fn(t_handle, [t_i32, t_i8, t_i32, t_i32, t_i1])
    t_wave_cnt = m.t_fn(t_i32, [t_i32])
    t_wave_act = m.t_fn(t_i32, [t_i32, t_i32, t_i8, t_i8])
    t_raw_store = m.t_fn(t_void, [t_i32, t_handle, t_i32, t_i32, t_i32, t_i32, t_i32, t_i32, t_i8, t_i32])

    attr_main = m.add_attr_group(0, [18])       # nounwind
    attr_ro = m.add_attr_group(1, [18, 23])     # nounwind readonly
    attr_rn = m.add_attr_group(2, [18, 22])     # nounwind readnone

    fn_main = m.add_fn("CSWave", t_main, False, attr_main)
    fn_create = m.add_fn("dx.op.createHandle", t_create_handle, True, attr_ro)
    fn_wcnt = m.add_fn("dx.op.waveGetLaneCount", t_wave_cnt, True, attr_rn)
    fn_wact = m.add_fn("dx.op.waveActiveOp.i32", t_wave_act, True, attr_rn)
    fn_rstore = m.add_fn("dx.op.rawBufferStore.i32", t_raw_store, True, attr_main)

    c_op_ch = m.const_val_id(m.c_int(t_i32, 57))
    c_op_wcnt = m.const_val_id(m.c_int(t_i32, 112))
    c_op_wact = m.const_val_id(m.c_int(t_i32, 119))
    c_op_rs = m.const_val_id(m.c_int(t_i32, 140))
    c_cls_uav = m.const_val_id(m.c_int(t_i8, 1))
    c_i32_0 = m.const_val_id(m.c_int(t_i32, 0))
    c_i32_1 = m.const_val_id(m.c_int(t_i32, 1))
    c_i32_4 = m.const_val_id(m.c_int(t_i32, 4))
    c_i32_undef = m.const_val_id(m.c_undef(t_i32))
    c_i8_0 = m.const_val_id(m.c_int(t_i8, 0))
    c_i8_1 = m.const_val_id(m.c_int(t_i8, 1))
    c_i1_0 = m.const_val_id(m.c_int(t_i1, 0))

    cid_0 = m.c_int(t_i32, 0)
    cid_1 = m.c_int(t_i32, 1)
    cid_4 = m.c_int(t_i32, 4)
    cid_5 = m.c_int(t_i32, 5)
    cid_6 = m.c_int(t_i32, 6)
    cid_12 = m.c_int(t_i32, 12)
    cid_flags = m.c_int(t_i64, 0x80010)  # RawAndStructuredBuffers | WaveOps
    cid_rwsbuf_undef = m.c_undef(m.t_ptr(t_rwsbuf_u))

    m.functions[fn_main]["body"] = [
        ("uav_h", "call", (attr_ro, fn_create, [c_op_ch, c_cls_uav, c_i32_0, c_i32_0, c_i1_0], True)),
        ("wsum", "call", (attr_rn, fn_wact, [c_op_wact, c_i32_1, c_i8_0, c_i8_1], True)),
        ("wcnt", "call", (attr_rn, fn_wcnt, [c_op_wcnt], True)),
        ("st0", "call", (attr_main, fn_rstore, [c_op_rs, "uav_h", c_i32_0, c_i32_0, "wsum", c_i32_undef, c_i32_undef, c_i32_undef, c_i8_1, c_i32_4], False)),
        ("st1", "call", (attr_main, fn_rstore, [c_op_rs, "uav_h", c_i32_1, c_i32_0, "wcnt", c_i32_undef, c_i32_undef, c_i32_undef, c_i8_1, c_i32_4], False)),
        ("ret", "ret", ()),
    ]

    m.add_named_md("dx.version", [m.md_node([m.md_val_const(t_i32, cid_1), m.md_val_const(t_i32, cid_5)])])
    m.add_named_md("dx.shaderModel", [m.md_node([m.md_str("cs"), m.md_val_const(t_i32, cid_6), m.md_val_const(t_i32, cid_5)])])

    md_sbuf_tag = m.md_node([m.md_val_const(t_i32, cid_1), m.md_val_const(t_i32, cid_4)])
    md_uav0 = m.md_node([
        m.md_val_const(t_i32, cid_0),
        m.md_val_const(m.t_ptr(t_rwsbuf_u), cid_rwsbuf_undef),
        m.md_str("gOutput"),
        m.md_val_const(t_i32, cid_0),
        m.md_val_const(t_i32, cid_0),
        m.md_val_const(t_i32, cid_1),
        m.md_val_const(t_i32, cid_12),
        m.md_val_const(t_i1, m.c_int(t_i1, 0)),
        m.md_val_const(t_i1, m.c_int(t_i1, 0)),
        m.md_val_const(t_i1, m.c_int(t_i1, 0)),
        md_sbuf_tag,
    ])
    md_res = m.md_node([-1, m.md_node([md_uav0]), -1, -1])
    m.add_named_md("dx.resources", [md_res])

    md_nt = m.md_node([m.md_val_const(t_i32, cid_1), m.md_val_const(t_i32, cid_1), m.md_val_const(t_i32, cid_1)])
    md_props = m.md_node([
        m.md_val_const(t_i32, cid_0),
        m.md_val_const(t_i64, cid_flags),
        m.md_val_const(t_i32, cid_4),
        md_nt,
    ])
    md_ep = m.md_node([m.md_val_fn(m.t_ptr(t_main), fn_main), m.md_str("CSWave"), -1, md_res, md_props])
    m.add_named_md("dx.entryPoints", [md_ep])

    bitcode = m.build_bitcode()
    sfi0 = struct.pack("<Q", 0x80010)
    isg1 = make_sig_chunk([])
    osg1 = make_sig_chunk([])
    psv0 = make_psv0_chunk(shader_stage=5, resources=[(5, 0, 0, 0, 12, 0)])
    dxil = make_dxil_part(shader_kind=5, major=6, minor=5, dxil_ver_minor=5, bitcode=bitcode)
    return build_dxbc_container([("SFI0", sfi0), ("ISG1", isg1), ("OSG1", osg1), ("PSV0", psv0), ("DXIL", dxil)])


def build_int64_cs_6_5() -> bytes:
    m = DxilModuleBuilder()
    t_void = m.t_void()
    t_i1 = m.t_int(1)
    t_i8 = m.t_int(8)
    t_i32 = m.t_int(32)
    t_i64 = m.t_int(64)
    t_handle = m.t_struct_named("dx.types.Handle", [m.t_ptr(t_i8)])
    t_rwsbuf_u = m.t_struct_named("struct.RWStructuredBuffer<unsigned int>", [t_i32])

    t_main = m.t_fn(t_void, [])
    t_create_handle = m.t_fn(t_handle, [t_i32, t_i8, t_i32, t_i32, t_i1])
    t_raw_store = m.t_fn(t_void, [t_i32, t_handle, t_i32, t_i32, t_i32, t_i32, t_i32, t_i32, t_i8, t_i32])

    attr_main = m.add_attr_group(0, [18])       # nounwind
    attr_ro = m.add_attr_group(1, [18, 23])     # nounwind readonly

    fn_main = m.add_fn("CSInt64", t_main, False, attr_main)
    fn_create = m.add_fn("dx.op.createHandle", t_create_handle, True, attr_ro)
    fn_rstore = m.add_fn("dx.op.rawBufferStore.i32", t_raw_store, True, attr_main)

    c_op_ch = m.const_val_id(m.c_int(t_i32, 57))
    c_op_rs = m.const_val_id(m.c_int(t_i32, 140))
    c_cls_uav = m.const_val_id(m.c_int(t_i8, 1))
    c_i32_0 = m.const_val_id(m.c_int(t_i32, 0))
    c_i32_1 = m.const_val_id(m.c_int(t_i32, 1))
    c_i32_4 = m.const_val_id(m.c_int(t_i32, 4))
    c_i32_undef = m.const_val_id(m.c_undef(t_i32))
    c_i8_1 = m.const_val_id(m.c_int(t_i8, 1))
    c_i1_0 = m.const_val_id(m.c_int(t_i1, 0))
    c_i64_a = m.const_val_id(m.c_int(t_i64, 0x123456789ABCDEF0))
    c_i64_b = m.const_val_id(m.c_int(t_i64, 0x0FEDCBA987654321))
    c_i64_x = m.const_val_id(m.c_int(t_i64, 0x0000000100000002))
    c_i64_32 = m.const_val_id(m.c_int(t_i64, 32))

    cid_0 = m.c_int(t_i32, 0)
    cid_1 = m.c_int(t_i32, 1)
    cid_4 = m.c_int(t_i32, 4)
    cid_5 = m.c_int(t_i32, 5)
    cid_6 = m.c_int(t_i32, 6)
    cid_12 = m.c_int(t_i32, 12)
    cid_flags = m.c_int(t_i64, 0x20010)  # RawAndStructuredBuffers | Int64Ops
    cid_rwsbuf_undef = m.c_undef(m.t_ptr(t_rwsbuf_u))

    # sum64 = 0x123456789ABCDEF0 + 0x0FEDCBA987654321 = 0x2222222222222211
    # xor64 = sum64 ^ 0x0000000100000002 = 0x2222222322222213
    # lo32 = 0x22222213, hi32 = 0x22222223
    m.functions[fn_main]["body"] = [
        ("uav_h", "call", (attr_ro, fn_create, [c_op_ch, c_cls_uav, c_i32_0, c_i32_0, c_i1_0], True)),
        ("sum64", "binop", (c_i64_a, c_i64_b, BINOP_ADD)),
        ("xor64", "binop", ("sum64", c_i64_x, BINOP_XOR)),
        ("lo32", "cast", ("xor64", t_i32, CAST_TRUNC)),
        ("hi64", "binop", ("xor64", c_i64_32, BINOP_LSHR)),
        ("hi32", "cast", ("hi64", t_i32, CAST_TRUNC)),
        ("st0", "call", (attr_main, fn_rstore, [c_op_rs, "uav_h", c_i32_0, c_i32_0, "lo32", c_i32_undef, c_i32_undef, c_i32_undef, c_i8_1, c_i32_4], False)),
        ("st1", "call", (attr_main, fn_rstore, [c_op_rs, "uav_h", c_i32_1, c_i32_0, "hi32", c_i32_undef, c_i32_undef, c_i32_undef, c_i8_1, c_i32_4], False)),
        ("ret", "ret", ()),
    ]

    m.add_named_md("dx.version", [m.md_node([m.md_val_const(t_i32, cid_1), m.md_val_const(t_i32, cid_5)])])
    m.add_named_md("dx.shaderModel", [m.md_node([m.md_str("cs"), m.md_val_const(t_i32, cid_6), m.md_val_const(t_i32, cid_5)])])

    md_sbuf_tag = m.md_node([m.md_val_const(t_i32, cid_1), m.md_val_const(t_i32, cid_4)])
    md_uav0 = m.md_node([
        m.md_val_const(t_i32, cid_0),
        m.md_val_const(m.t_ptr(t_rwsbuf_u), cid_rwsbuf_undef),
        m.md_str("gOutput"),
        m.md_val_const(t_i32, cid_0),
        m.md_val_const(t_i32, cid_0),
        m.md_val_const(t_i32, cid_1),
        m.md_val_const(t_i32, cid_12),
        m.md_val_const(t_i1, m.c_int(t_i1, 0)),
        m.md_val_const(t_i1, m.c_int(t_i1, 0)),
        m.md_val_const(t_i1, m.c_int(t_i1, 0)),
        md_sbuf_tag,
    ])
    md_res = m.md_node([-1, m.md_node([md_uav0]), -1, -1])
    m.add_named_md("dx.resources", [md_res])

    md_nt = m.md_node([m.md_val_const(t_i32, cid_1), m.md_val_const(t_i32, cid_1), m.md_val_const(t_i32, cid_1)])
    md_props = m.md_node([
        m.md_val_const(t_i32, cid_0),
        m.md_val_const(t_i64, cid_flags),
        m.md_val_const(t_i32, cid_4),
        md_nt,
    ])
    md_ep = m.md_node([m.md_val_fn(m.t_ptr(t_main), fn_main), m.md_str("CSInt64"), -1, md_res, md_props])
    m.add_named_md("dx.entryPoints", [md_ep])

    bitcode = m.build_bitcode()
    sfi0 = struct.pack("<Q", 0x20010)
    isg1 = make_sig_chunk([])
    osg1 = make_sig_chunk([])
    psv0 = make_psv0_chunk(shader_stage=5, resources=[(5, 0, 0, 0, 12, 0)])
    dxil = make_dxil_part(shader_kind=5, major=6, minor=5, dxil_ver_minor=5, bitcode=bitcode)
    return build_dxbc_container([("SFI0", sfi0), ("ISG1", isg1), ("OSG1", osg1), ("PSV0", psv0), ("DXIL", dxil)])


def format_cpp_array(name: str, data: bytes) -> str:
    lines = [f"static constexpr uint8_t {name}[] = {{"]
    for i in range(0, len(data), 16):
        chunk = data[i : i + 16]
        hexes = ", ".join(f"0x{b:02X}" for b in chunk)
        lines.append(f"    {hexes},")
    lines.append("};")
    return "\n".join(lines)


def main() -> None:
    cs = build_bindless_cs_6_5()
    ms = build_mesh_ms_6_5()
    ps = build_mesh_ps_6_5()
    cs_wave = build_wave_ops_cs_6_5()
    cs_int64 = build_int64_cs_6_5()

    out_path = os.path.join(os.path.dirname(__file__), "..", "native", "bcn_dx12_dxil.hpp")
    content = """// bcn_dx12_dxil.hpp — Precompiled SM 6.5 DXIL bytecode containers
// Auto-generated by scripts/gen_dxil_blobs.py (zero runtime dxcompiler.dll dependency).
#pragma once

#include <cstddef>
#include <cstdint>
#include <cstring>

namespace bcn {

"""
    content += format_cpp_array("kDxilBindlessCs65", cs) + "\n\n"
    content += format_cpp_array("kDxilMeshMs65", ms) + "\n\n"
    content += format_cpp_array("kDxilMeshPs65", ps) + "\n\n"
    content += format_cpp_array("kDxilWaveOpsCs65", cs_wave) + "\n\n"
    content += format_cpp_array("kDxilInt64Cs65", cs_int64) + "\n\n"
    content += """inline uint32_t ReadLe32(const uint8_t* p) {
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

inline bool ValidateDxilContainer(const uint8_t* data, size_t size, uint32_t expectedProgramVer) {
    if (!data || size < 32) return false;
    if (std::memcmp(data, "DXBC", 4) != 0) return false;
    uint32_t totalSize = ReadLe32(data + 24);
    uint32_t partCount = ReadLe32(data + 28);
    if (totalSize != size || partCount == 0 || 32u + (size_t)partCount * 4u > size) return false;

    bool foundDxil = false;
    bool foundPsv0 = false;
    bool foundSfi0 = false;
    for (uint32_t i = 0; i < partCount; i++) {
        uint32_t off = ReadLe32(data + 32 + i * 4);
        if ((size_t)off + 8u > size) return false;
        uint32_t partSize = ReadLe32(data + off + 4);
        if ((size_t)off + 8u + (size_t)partSize > size) return false;
        const uint8_t* fcc = data + off;
        const uint8_t* payload = data + off + 8;
        if (std::memcmp(fcc, "PSV0", 4) == 0 && partSize >= 40) foundPsv0 = true;
        if (std::memcmp(fcc, "SFI0", 4) == 0 && partSize >= 8) foundSfi0 = true;
        if (std::memcmp(fcc, "DXIL", 4) == 0 && partSize >= 28) {
            uint32_t progVer = ReadLe32(payload + 0);
            uint32_t dxilMagic = ReadLe32(payload + 8);
            uint32_t bcOff = ReadLe32(payload + 16);
            uint32_t bcSize = ReadLe32(payload + 20);
            if (progVer != expectedProgramVer) return false;
            if (dxilMagic != 0x4C495844u) return false; // "DXIL"
            if (8u + (size_t)bcOff + (size_t)bcSize > partSize || bcSize < 4) return false;
            const uint8_t* bc = payload + 8 + bcOff;
            if (bc[0] != 0x42 || bc[1] != 0x43 || bc[2] != 0xC0 || bc[3] != 0xDE) return false;
            foundDxil = true;
        }
    }
    return foundDxil && foundPsv0 && foundSfi0;
}

} // namespace bcn
"""
    with open(out_path, "w", encoding="utf-8", newline="\n") as f:
        f.write(content)
    print(f"Generated {out_path}: cs_6_5={len(cs)}B, ms_6_5={len(ms)}B, ps_6_5={len(ps)}B")


if __name__ == "__main__":
    main()
