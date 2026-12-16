#!/usr/bin/env python3
"""
gen_spirv.py - Regenerates native/bcn_vk_spirv.hpp from DOOM Eternal shaders:
  - native/shaders/vk/doom_eternal.vert
  - native/shaders/vk/doom_eternal.frag
  - native/shaders/vk/doom_eternal_cull.comp

Modes:
  python3 native/shaders/vk/gen_spirv.py             # Assemble spec-compliant SPIR-V 1.0 in pure Python
  python3 native/shaders/vk/gen_spirv.py --glslang   # Compile using system glslangValidator -V
"""

import os
import shutil
import struct
import subprocess
import sys
import tempfile

SCRIPT_DIR = os.path.dirname(os.path.abspath(__file__))
OUT_HEADER = os.path.normpath(os.path.join(SCRIPT_DIR, "..", "..", "bcn_vk_spirv.hpp"))

SPV_MAGIC = 0x07230203
SPV_VERSION_1_0 = 0x00010000
SPV_GEN_MAGIC = 0x00080001

# Opcodes
OpExtInstImport = 11
OpExtInst = 12
OpMemoryModel = 14
OpEntryPoint = 15
OpExecutionMode = 16
OpCapability = 17
OpTypeVoid = 19
OpTypeBool = 20
OpTypeInt = 21
OpTypeFloat = 22
OpTypeVector = 23
OpTypeMatrix = 24
OpTypeImage = 25
OpTypeSampledImage = 27
OpTypeArray = 28
OpTypeStruct = 30
OpTypePointer = 32
OpTypeFunction = 33
OpConstant = 43
OpConstantComposite = 44
OpFunction = 54
OpFunctionEnd = 56
OpVariable = 59
OpLoad = 61
OpStore = 62
OpAccessChain = 65
OpDecorate = 71
OpMemberDecorate = 72
OpVectorShuffle = 79
OpCompositeConstruct = 80
OpCompositeExtract = 81
OpImageSampleImplicitLod = 87
OpConvertFToU = 110
OpConvertUToF = 112
OpFNegate = 127
OpIAdd = 128
OpFAdd = 129
OpFSub = 131
OpIMul = 132
OpFMul = 133
OpFDiv = 136
OpVectorTimesScalar = 142
OpMatrixTimesVector = 145
OpDot = 148
OpLogicalAnd = 167
OpSelect = 169
OpFOrdLessThan = 184
OpFOrdGreaterThan = 186
OpFOrdGreaterThanEqual = 190
OpLabel = 248
OpReturn = 253

CapShader = 1
AddrLogical = 0
MemGLSL450 = 1

ExecVertex = 0
ExecFragment = 4
ExecGLCompute = 5

ModeOriginUpperLeft = 7
ModeLocalSize = 17

SCUniformConstant = 0
SCInput = 1
SCUniform = 2
SCOutput = 3
SCPushConstant = 9

DecBlock = 2
DecBufferBlock = 3
DecColMajor = 5
DecArrayStride = 6
DecMatrixStride = 7
DecBuiltIn = 11
DecLocation = 30
DecBinding = 33
DecDescriptorSet = 34
DecOffset = 35

BIPosition = 0
BIGlobalInvocationId = 28

Dim2D = 1

GLSL_Pow = 26
GLSL_Exp = 27
GLSL_Sqrt = 31
GLSL_FMax = 40
GLSL_FClamp = 43
GLSL_FMix = 46
GLSL_Length = 66
GLSL_Cross = 68
GLSL_Normalize = 69


def encode_str(s):
    b = s.encode("utf-8") + b"\x00"
    while len(b) % 4 != 0:
        b += b"\x00"
    return [struct.unpack("<I", b[i : i + 4])[0] for i in range(0, len(b), 4)]


def f2u(f):
    return struct.unpack("<I", struct.pack("<f", float(f)))[0]


class SpirvBuilder:
    def __init__(self, caps=None, exec_model=ExecVertex, exec_modes=None):
        self.next_id = 1
        self.caps = caps or [CapShader]
        self.exec_model = exec_model
        self.exec_modes = exec_modes or []
        self.ext_glsl = None
        self.decos = []
        self.types_consts = []
        self.globals = []
        self.iface_vars = []
        self.func_blocks = []
        self.type_cache = {}
        self.const_cache = {}
        self.t_void = self.type_void()
        self.t_fn_void = self.type_function(self.t_void)

    def new_id(self):
        i = self.next_id
        self.next_id += 1
        return i

    def emit(self, sec, opcode, *words):
        sec.append(((len(words) + 1) << 16) | opcode)
        sec.extend(words)

    def ensure_glsl(self):
        if self.ext_glsl is None:
            self.ext_glsl = self.new_id()
        return self.ext_glsl

    def type_void(self):
        k = ("void",)
        if k in self.type_cache:
            return self.type_cache[k]
        tid = self.new_id()
        self.emit(self.types_consts, OpTypeVoid, tid)
        self.type_cache[k] = tid
        return tid

    def type_bool(self):
        k = ("bool",)
        if k in self.type_cache:
            return self.type_cache[k]
        tid = self.new_id()
        self.emit(self.types_consts, OpTypeBool, tid)
        self.type_cache[k] = tid
        return tid

    def type_int(self, width=32, signed=1):
        k = ("int", width, signed)
        if k in self.type_cache:
            return self.type_cache[k]
        tid = self.new_id()
        self.emit(self.types_consts, OpTypeInt, tid, width, signed)
        self.type_cache[k] = tid
        return tid

    def type_float(self, width=32):
        k = ("float", width)
        if k in self.type_cache:
            return self.type_cache[k]
        tid = self.new_id()
        self.emit(self.types_consts, OpTypeFloat, tid, width)
        self.type_cache[k] = tid
        return tid

    def type_vec(self, elem_t, count):
        k = ("vec", elem_t, count)
        if k in self.type_cache:
            return self.type_cache[k]
        tid = self.new_id()
        self.emit(self.types_consts, OpTypeVector, tid, elem_t, count)
        self.type_cache[k] = tid
        return tid

    def type_mat(self, col_t, cols):
        k = ("mat", col_t, cols)
        if k in self.type_cache:
            return self.type_cache[k]
        tid = self.new_id()
        self.emit(self.types_consts, OpTypeMatrix, tid, col_t, cols)
        self.type_cache[k] = tid
        return tid

    def type_image(self, sampled_t, dim, arrayed=0):
        k = ("img", sampled_t, dim, arrayed)
        if k in self.type_cache:
            return self.type_cache[k]
        tid = self.new_id()
        self.emit(self.types_consts, OpTypeImage, tid, sampled_t, dim, 0, arrayed, 0, 1, 0)
        self.type_cache[k] = tid
        return tid

    def type_sampled_image(self, img_t):
        k = ("simg", img_t)
        if k in self.type_cache:
            return self.type_cache[k]
        tid = self.new_id()
        self.emit(self.types_consts, OpTypeSampledImage, tid, img_t)
        self.type_cache[k] = tid
        return tid

    def type_array(self, elem_t, len_int, array_stride=None):
        len_id = self.const_u32(len_int)
        k = ("arr", elem_t, len_int, array_stride)
        if k in self.type_cache:
            return self.type_cache[k]
        tid = self.new_id()
        self.emit(self.types_consts, OpTypeArray, tid, elem_t, len_id)
        if array_stride is not None:
            self.decorate(tid, DecArrayStride, array_stride)
        self.type_cache[k] = tid
        return tid

    def type_struct(self, members, block=False, buffer_block=False, offsets=None, mat_members=None):
        tid = self.new_id()
        self.emit(self.types_consts, OpTypeStruct, tid, *members)
        if block:
            self.decorate(tid, DecBlock)
        if buffer_block:
            self.decorate(tid, DecBufferBlock)
        if offsets:
            for idx, off in enumerate(offsets):
                self.member_decorate(tid, idx, DecOffset, off)
        if mat_members:
            for idx in mat_members:
                self.member_decorate(tid, idx, DecColMajor)
                self.member_decorate(tid, idx, DecMatrixStride, 16)
        return tid

    def type_ptr(self, sc, base_t):
        k = ("ptr", sc, base_t)
        if k in self.type_cache:
            return self.type_cache[k]
        tid = self.new_id()
        self.emit(self.types_consts, OpTypePointer, tid, sc, base_t)
        self.type_cache[k] = tid
        return tid

    def type_function(self, ret_t, *params):
        k = ("fn", ret_t, params)
        if k in self.type_cache:
            return self.type_cache[k]
        tid = self.new_id()
        self.emit(self.types_consts, OpTypeFunction, tid, ret_t, *params)
        self.type_cache[k] = tid
        return tid

    def const_i32(self, val):
        u = val & 0xFFFFFFFF
        k = ("i32", u)
        if k in self.const_cache:
            return self.const_cache[k]
        t = self.type_int(32, 1)
        cid = self.new_id()
        self.emit(self.types_consts, OpConstant, t, cid, u)
        self.const_cache[k] = cid
        return cid

    def const_u32(self, val):
        u = val & 0xFFFFFFFF
        k = ("u32", u)
        if k in self.const_cache:
            return self.const_cache[k]
        t = self.type_int(32, 0)
        cid = self.new_id()
        self.emit(self.types_consts, OpConstant, t, cid, u)
        self.const_cache[k] = cid
        return cid

    def const_f32(self, val):
        u = f2u(val)
        k = ("f32", u)
        if k in self.const_cache:
            return self.const_cache[k]
        t = self.type_float(32)
        cid = self.new_id()
        self.emit(self.types_consts, OpConstant, t, cid, u)
        self.const_cache[k] = cid
        return cid

    def const_vec(self, vec_t, vals):
        k = ("cvec", vec_t, tuple(vals))
        if k in self.const_cache:
            return self.const_cache[k]
        cid = self.new_id()
        self.emit(self.types_consts, OpConstantComposite, vec_t, cid, *vals)
        self.const_cache[k] = cid
        return cid

    def const_vec2f(self, x, y):
        tf = self.type_float(32)
        tv = self.type_vec(tf, 2)
        return self.const_vec(tv, [self.const_f32(x), self.const_f32(y)])

    def const_vec3f(self, x, y, z):
        tf = self.type_float(32)
        tv = self.type_vec(tf, 3)
        return self.const_vec(tv, [self.const_f32(x), self.const_f32(y), self.const_f32(z)])

    def const_vec4f(self, x, y, z, w):
        tf = self.type_float(32)
        tv = self.type_vec(tf, 4)
        return self.const_vec(tv, [self.const_f32(x), self.const_f32(y), self.const_f32(z), self.const_f32(w)])

    def decorate(self, target, dec, *lits):
        self.emit(self.decos, OpDecorate, target, dec, *lits)

    def member_decorate(self, st, mem, dec, *lits):
        self.emit(self.decos, OpMemberDecorate, st, mem, dec, *lits)

    def global_var(self, sc, base_t, in_iface=False):
        pt = self.type_ptr(sc, base_t)
        vid = self.new_id()
        self.emit(self.globals, OpVariable, pt, vid, sc)
        if in_iface:
            self.iface_vars.append(vid)
        return vid

    def per_vertex_struct(self):
        v4 = self.type_vec(self.type_float(32), 4)
        st = self.new_id()
        self.emit(self.types_consts, OpTypeStruct, st, v4)
        self.decorate(st, DecBlock)
        self.member_decorate(st, 0, DecBuiltIn, BIPosition)
        return st

    def op(self, opcode, *words):
        self.emit(self.func_blocks[-1], opcode, *words)

    def start_block(self, label_id=None):
        lid = label_id if label_id is not None else self.new_id()
        blk = []
        self.emit(blk, OpLabel, lid)
        self.func_blocks.append(blk)
        return lid

    def load(self, res_t, ptr):
        rid = self.new_id(); self.op(OpLoad, res_t, rid, ptr); return rid

    def store(self, ptr, val):
        self.op(OpStore, ptr, val)

    def access(self, res_ptr_t, base_ptr, *indices):
        rid = self.new_id(); self.op(OpAccessChain, res_ptr_t, rid, base_ptr, *indices); return rid

    def glsl(self, res_t, inst, *ops):
        ext = self.ensure_glsl()
        rid = self.new_id(); self.op(OpExtInst, res_t, rid, ext, inst, *ops); return rid

    def fadd(self, res_t, a, b):
        r = self.new_id(); self.op(OpFAdd, res_t, r, a, b); return r

    def fsub(self, res_t, a, b):
        r = self.new_id(); self.op(OpFSub, res_t, r, a, b); return r

    def fmul(self, res_t, a, b):
        r = self.new_id(); self.op(OpFMul, res_t, r, a, b); return r

    def fdiv(self, res_t, a, b):
        r = self.new_id(); self.op(OpFDiv, res_t, r, a, b); return r

    def fneg(self, res_t, a):
        r = self.new_id(); self.op(OpFNegate, res_t, r, a); return r

    def iadd(self, res_t, a, b):
        r = self.new_id(); self.op(OpIAdd, res_t, r, a, b); return r

    def imul(self, res_t, a, b):
        r = self.new_id(); self.op(OpIMul, res_t, r, a, b); return r

    def vscale(self, res_t, v, s):
        r = self.new_id(); self.op(OpVectorTimesScalar, res_t, r, v, s); return r

    def mv(self, res_t, m, v):
        r = self.new_id(); self.op(OpMatrixTimesVector, res_t, r, m, v); return r

    def dot(self, a, b):
        r = self.new_id(); self.op(OpDot, self.type_float(32), r, a, b); return r

    def compose(self, res_t, *parts):
        r = self.new_id(); self.op(OpCompositeConstruct, res_t, r, *parts); return r

    def extract(self, res_t, comp, idx):
        r = self.new_id(); self.op(OpCompositeExtract, res_t, r, comp, idx); return r

    def shuffle(self, res_t, v1, v2, *comps):
        r = self.new_id(); self.op(OpVectorShuffle, res_t, r, v1, v2, *comps); return r

    def sample(self, v4_t, simg, coord):
        r = self.new_id(); self.op(OpImageSampleImplicitLod, v4_t, r, simg, coord); return r

    def select(self, res_t, cond, tval, fval):
        r = self.new_id(); self.op(OpSelect, res_t, r, cond, tval, fval); return r

    def build(self):
        words = []
        for c in self.caps:
            self.emit(words, OpCapability, c)
        if self.ext_glsl is not None:
            self.emit(words, OpExtInstImport, self.ext_glsl, *encode_str("GLSL.std.450"))
        self.emit(words, OpMemoryModel, AddrLogical, MemGLSL450)
        main_id = self.new_id()
        self.emit(words, OpEntryPoint, self.exec_model, main_id, *encode_str("main"), *self.iface_vars)
        for m, extra in self.exec_modes:
            self.emit(words, OpExecutionMode, main_id, m, *extra)
        words.extend(self.decos)
        words.extend(self.types_consts)
        words.extend(self.globals)

        self.emit(words, OpFunction, self.t_void, main_id, 0, self.t_fn_void)
        for blk in self.func_blocks:
            words.extend(blk)
        self.emit(words, OpFunctionEnd)

        header = [SPV_MAGIC, SPV_VERSION_1_0, SPV_GEN_MAGIC, self.next_id, 0]
        mod = header + words
        validate_spirv(mod)
        return mod


def validate_spirv(words):
    assert len(words) >= 5
    assert words[0] == SPV_MAGIC, "bad magic"
    bound = words[3]
    idx = 5
    seen_entry = False
    while idx < len(words):
        opword = words[idx]
        wc = opword >> 16
        op = opword & 0xFFFF
        assert wc >= 1 and idx + wc <= len(words), f"bad word count at {idx}"
        if op == OpEntryPoint:
            seen_entry = True
        idx += wc
    assert idx == len(words)
    assert seen_entry and bound > 1


def make_scene_ubo_type(b):
    tf = b.type_float(32)
    tv4 = b.type_vec(tf, 4)
    tm4 = b.type_mat(tv4, 4)
    # mat4 viewProj (0), 9 x vec4 (64, 80, 96, 112, 128, 144, 160, 176, 192) -> total 208 bytes
    return b.type_struct(
        [tm4] + [tv4] * 9,
        block=True,
        offsets=[0] + [64 + i * 16 for i in range(9)],
        mat_members=[0],
    )


def make_batch_table_type(b):
    tu = b.type_int(32, 0)
    tf = b.type_float(32)
    tv4 = b.type_vec(tf, 4)
    tm4 = b.type_mat(tv4, 4)
    tu4 = b.type_vec(tu, 4)
    st_batch = b.type_struct(
        [tm4, tv4, tv4, tv4, tu4],
        offsets=[0, 64, 80, 96, 112],
        mat_members=[0],
    )
    arr_batches = b.type_array(st_batch, 64, array_stride=128)
    st_table = b.type_struct([arr_batches], buffer_block=True, offsets=[0])
    return st_batch, st_table


def build_doom_eternal_cull_cs():
    b = SpirvBuilder([CapShader], ExecGLCompute, [(ModeLocalSize, [1, 1, 1])])
    tu = b.type_int(32, 0)
    ti = b.type_int(32, 1)
    tb = b.type_bool()
    tf = b.type_float(32)
    tv3 = b.type_vec(tf, 3)
    tv4 = b.type_vec(tf, 4)
    tu3 = b.type_vec(tu, 3)
    tu4 = b.type_vec(tu, 4)

    st_scn = make_scene_ubo_type(b)
    ubo_scn = b.global_var(SCUniform, st_scn)
    b.decorate(ubo_scn, DecDescriptorSet, 0); b.decorate(ubo_scn, DecBinding, 0)

    _, st_tbl = make_batch_table_type(b)
    ssbo_batches = b.global_var(SCUniform, st_tbl)
    b.decorate(ssbo_batches, DecDescriptorSet, 0); b.decorate(ssbo_batches, DecBinding, 1)

    arr_ind = b.type_array(tu, 320, array_stride=4)
    ssbo_ind_st = b.type_struct([arr_ind], buffer_block=True, offsets=[0])
    ssbo_ind = b.global_var(SCUniform, ssbo_ind_st)
    b.decorate(ssbo_ind, DecDescriptorSet, 0); b.decorate(ssbo_ind, DecBinding, 2)

    in_gid = b.global_var(SCInput, tu3, in_iface=True)
    b.decorate(in_gid, DecBuiltIn, BIGlobalInvocationId)

    b.start_block()
    gid = b.load(tu3, in_gid)
    idx = b.extract(tu, gid, 0)

    b_bounds = b.load(tv4, b.access(b.type_ptr(SCUniform, tv4), ssbo_batches, b.const_i32(0), idx, b.const_i32(1)))
    b_meta = b.load(tu4, b.access(b.type_ptr(SCUniform, tu4), ssbo_batches, b.const_i32(0), idx, b.const_i32(4)))

    camPos4 = b.load(tv4, b.access(b.type_ptr(SCUniform, tv4), ubo_scn, b.const_i32(1)))
    cullPl4 = b.load(tv4, b.access(b.type_ptr(SCUniform, tv4), ubo_scn, b.const_i32(9)))

    toObj = b.fsub(tv3, b.shuffle(tv3, b_bounds, b_bounds, 0, 1, 2), b.shuffle(tv3, camPos4, camPos4, 0, 1, 2))
    fwd = b.dot(toObj, b.shuffle(tv3, cullPl4, cullPl4, 0, 1, 2))
    reach = b.fadd(tf, fwd, b.extract(tf, b_bounds, 3))
    vis_b = b.new_id(); b.op(OpFOrdGreaterThan, tb, vis_b, reach, b.const_f32(-2.0))
    vis_u = b.select(tu, vis_b, b.const_u32(1), b.const_u32(0))

    base = b.imul(tu, idx, b.const_u32(5))
    pu = b.type_ptr(SCUniform, tu)
    b.store(b.access(pu, ssbo_ind, b.const_i32(0), b.iadd(tu, base, b.const_u32(0))), b.extract(tu, b_meta, 0))
    b.store(b.access(pu, ssbo_ind, b.const_i32(0), b.iadd(tu, base, b.const_u32(1))), vis_u)
    b.store(b.access(pu, ssbo_ind, b.const_i32(0), b.iadd(tu, base, b.const_u32(2))), b.extract(tu, b_meta, 1))
    b.store(b.access(pu, ssbo_ind, b.const_i32(0), b.iadd(tu, base, b.const_u32(3))), b.const_u32(0))
    b.store(b.access(pu, ssbo_ind, b.const_i32(0), b.iadd(tu, base, b.const_u32(4))), b.const_u32(0))
    b.op(OpReturn)
    return b.build()


def build_doom_eternal_vs():
    b = SpirvBuilder([CapShader], ExecVertex)
    tu = b.type_int(32, 0)
    ti = b.type_int(32, 1)
    tf = b.type_float(32)
    tv2 = b.type_vec(tf, 2)
    tv3 = b.type_vec(tf, 3)
    tv4 = b.type_vec(tf, 4)
    tm4 = b.type_mat(tv4, 4)
    tu4 = b.type_vec(tu, 4)

    st_scn = make_scene_ubo_type(b)
    ubo_scn = b.global_var(SCUniform, st_scn)
    b.decorate(ubo_scn, DecDescriptorSet, 0); b.decorate(ubo_scn, DecBinding, 0)

    _, st_tbl = make_batch_table_type(b)
    ssbo_batches = b.global_var(SCUniform, st_tbl)
    b.decorate(ssbo_batches, DecDescriptorSet, 0); b.decorate(ssbo_batches, DecBinding, 1)

    st_push = b.type_struct([tu4], block=True, offsets=[0])
    push_var = b.global_var(SCPushConstant, st_push)

    in_pos = b.global_var(SCInput, tv3, in_iface=True); b.decorate(in_pos, DecLocation, 0)
    in_nrm = b.global_var(SCInput, tv3, in_iface=True); b.decorate(in_nrm, DecLocation, 1)
    in_tan = b.global_var(SCInput, tv3, in_iface=True); b.decorate(in_tan, DecLocation, 2)
    in_uv  = b.global_var(SCInput, tv2, in_iface=True); b.decorate(in_uv,  DecLocation, 3)
    in_col = b.global_var(SCInput, tv4, in_iface=True); b.decorate(in_col, DecLocation, 4)

    pv = b.per_vertex_struct()
    out_pv   = b.global_var(SCOutput, pv,  in_iface=True)
    out_wp   = b.global_var(SCOutput, tv3, in_iface=True); b.decorate(out_wp,   DecLocation, 0)
    out_wn   = b.global_var(SCOutput, tv3, in_iface=True); b.decorate(out_wn,   DecLocation, 1)
    out_wt   = b.global_var(SCOutput, tv3, in_iface=True); b.decorate(out_wt,   DecLocation, 2)
    out_uv   = b.global_var(SCOutput, tv2, in_iface=True); b.decorate(out_uv,   DecLocation, 3)
    out_col  = b.global_var(SCOutput, tv4, in_iface=True); b.decorate(out_col,  DecLocation, 4)
    out_tint = b.global_var(SCOutput, tv4, in_iface=True); b.decorate(out_tint, DecLocation, 5)
    out_parm = b.global_var(SCOutput, tv4, in_iface=True); b.decorate(out_parm, DecLocation, 6)

    b.start_block()
    pvec = b.load(tu4, b.access(b.type_ptr(SCPushConstant, tu4), push_var, b.const_i32(0)))
    bidx = b.extract(tu, pvec, 0)

    mod = b.load(tm4, b.access(b.type_ptr(SCUniform, tm4), ssbo_batches, b.const_i32(0), bidx, b.const_i32(0)))
    tint = b.load(tv4, b.access(b.type_ptr(SCUniform, tv4), ssbo_batches, b.const_i32(0), bidx, b.const_i32(2)))
    parm = b.load(tv4, b.access(b.type_ptr(SCUniform, tv4), ssbo_batches, b.const_i32(0), bidx, b.const_i32(3)))
    vp = b.load(tm4, b.access(b.type_ptr(SCUniform, tm4), ubo_scn, b.const_i32(0)))

    pos = b.load(tv3, in_pos)
    pos4 = b.compose(tv4, b.extract(tf, pos, 0), b.extract(tf, pos, 1), b.extract(tf, pos, 2), b.const_f32(1.0))
    wp4 = b.mv(tv4, mod, pos4)
    clip = b.mv(tv4, vp, wp4)
    b.store(b.access(b.type_ptr(SCOutput, tv4), out_pv, b.const_i32(0)), clip)
    b.store(out_wp, b.shuffle(tv3, wp4, wp4, 0, 1, 2))

    def mul3(v3):
        v4 = b.compose(tv4, b.extract(tf, v3, 0), b.extract(tf, v3, 1), b.extract(tf, v3, 2), b.const_f32(0.0))
        r4 = b.mv(tv4, mod, v4)
        return b.glsl(tv3, GLSL_Normalize, b.shuffle(tv3, r4, r4, 0, 1, 2))

    b.store(out_wn, mul3(b.load(tv3, in_nrm)))
    b.store(out_wt, mul3(b.load(tv3, in_tan)))
    b.store(out_uv, b.load(tv2, in_uv))
    b.store(out_col, b.load(tv4, in_col))
    b.store(out_tint, tint)
    b.store(out_parm, parm)
    b.op(OpReturn)
    return b.build()


def build_doom_eternal_fs():
    b = SpirvBuilder([CapShader], ExecFragment, [(ModeOriginUpperLeft, [])])
    ti = b.type_int(32, 1)
    tb = b.type_bool()
    tf = b.type_float(32)
    tv2 = b.type_vec(tf, 2)
    tv3 = b.type_vec(tf, 3)
    tv4 = b.type_vec(tf, 4)

    st_scn = make_scene_ubo_type(b)
    ubo_scn = b.global_var(SCUniform, st_scn)
    b.decorate(ubo_scn, DecDescriptorSet, 0); b.decorate(ubo_scn, DecBinding, 0)

    s2d = b.type_sampled_image(b.type_image(tf, Dim2D, 0))
    tex_vars = []
    for binding in [3, 4, 5, 6, 7]:
        v = b.global_var(SCUniformConstant, s2d)
        b.decorate(v, DecDescriptorSet, 0)
        b.decorate(v, DecBinding, binding)
        tex_vars.append(v)

    in_wp   = b.global_var(SCInput, tv3, in_iface=True); b.decorate(in_wp,   DecLocation, 0)
    in_wn   = b.global_var(SCInput, tv3, in_iface=True); b.decorate(in_wn,   DecLocation, 1)
    in_wt   = b.global_var(SCInput, tv3, in_iface=True); b.decorate(in_wt,   DecLocation, 2)
    in_uv   = b.global_var(SCInput, tv2, in_iface=True); b.decorate(in_uv,   DecLocation, 3)
    in_col  = b.global_var(SCInput, tv4, in_iface=True); b.decorate(in_col,  DecLocation, 4)
    in_tint = b.global_var(SCInput, tv4, in_iface=True); b.decorate(in_tint, DecLocation, 5)
    in_parm = b.global_var(SCInput, tv4, in_iface=True); b.decorate(in_parm, DecLocation, 6)
    out_col = b.global_var(SCOutput, tv4, in_iface=True); b.decorate(out_col, DecLocation, 0)

    b.start_block()
    def scn4(idx):
        return b.load(tv4, b.access(b.type_ptr(SCUniform, tv4), ubo_scn, b.const_i32(idx)))

    camPosFog = scn4(1)
    sunDir4   = scn4(2)
    sunCol4   = scn4(3)
    keyPos4   = scn4(4)
    keyCol4   = scn4(5)
    fogCol4   = scn4(8)

    uv = b.load(tv2, in_uv)
    sWall  = b.sample(tv4, b.load(s2d, tex_vars[0]), uv)
    sGrate = b.sample(tv4, b.load(s2d, tex_vars[1]), uv)
    sNorm  = b.sample(tv4, b.load(s2d, tex_vars[2]), uv)
    sHdr   = b.sample(tv4, b.load(s2d, tex_vars[3]), uv)
    sHero  = b.sample(tv4, b.load(s2d, tex_vars[4]), uv)

    parm = b.load(tv4, in_parm)
    tint = b.load(tv4, in_tint)
    _ = b.load(tv4, in_col)
    slot = b.extract(tf, parm, 3)

    # Branchless slot selection matching doom_eternal.frag
    def cmp_ge(a, c):
        r = b.new_id(); b.op(OpFOrdGreaterThanEqual, tb, r, a, b.const_f32(c)); return r
    def cmp_lt(a, c):
        r = b.new_id(); b.op(OpFOrdLessThan, tb, r, a, b.const_f32(c)); return r
    def land(a, c):
        r = b.new_id(); b.op(OpLogicalAnd, tb, r, a, c); return r

    is_slot1 = land(cmp_ge(slot, 0.5), cmp_lt(slot, 1.5))
    is_slot2 = land(cmp_ge(slot, 1.5), cmp_lt(slot, 2.5))
    is_slot3 = land(cmp_ge(slot, 2.5), cmp_lt(slot, 3.5))
    is_slot4 = cmp_ge(slot, 3.5)

    w_rgb = b.shuffle(tv3, sWall,  sWall,  0, 1, 2)
    g_rgb = b.shuffle(tv3, sGrate, sGrate, 0, 1, 2)
    g_a   = b.extract(tf, sGrate, 3)
    h_rgb = b.shuffle(tv3, sHdr,   sHdr,   0, 1, 2)
    r_rgb = b.shuffle(tv3, sHero,  sHero,  0, 1, 2)

    lava_bg = b.const_vec3f(1.15, 0.28, 0.05)
    g_a3 = b.compose(tv3, g_a, g_a, g_a)
    alb1 = b.glsl(tv3, GLSL_FMix, lava_bg, g_rgb, g_a3)
    alb2 = b.glsl(tv3, GLSL_FMix, w_rgb, b.const_vec3f(0.36, 0.38, 0.42), b.const_vec3f(0.55, 0.55, 0.55))
    alb3 = b.const_vec3f(0.18, 0.08, 0.06)

    albedo = b.select(tv3, is_slot1, alb1, w_rgb)
    albedo = b.select(tv3, is_slot2, alb2, albedo)
    albedo = b.select(tv3, is_slot3, alb3, albedo)
    albedo = b.select(tv3, is_slot4, r_rgb, albedo)
    albedo = b.fmul(tv3, albedo, b.shuffle(tv3, tint, tint, 0, 1, 2))

    emis_gain = b.extract(tf, parm, 2)
    emis1 = b.vscale(tv3, b.const_vec3f(0.85, 0.18, 0.02), b.fsub(tf, b.const_f32(1.0), g_a))
    emis3 = b.vscale(tv3, h_rgb, b.glsl(tf, GLSL_FMax, b.const_f32(0.35), emis_gain))
    emis4 = b.vscale(tv3, r_rgb, b.fmul(tf, emis_gain, b.const_f32(0.25)))
    emis = b.select(tv3, is_slot1, emis1, b.const_vec3f(0.0, 0.0, 0.0))
    emis = b.select(tv3, is_slot3, emis3, emis)
    emis = b.select(tv3, is_slot4, emis4, emis)

    nxy = b.fsub(tv2, b.vscale(tv2, b.shuffle(tv2, sNorm, sNorm, 0, 1), b.const_f32(2.0)), b.const_vec2f(1.0, 1.0))
    nz = b.glsl(tf, GLSL_Sqrt, b.glsl(tf, GLSL_FClamp, b.fsub(tf, b.const_f32(1.0), b.dot(nxy, nxy)), b.const_f32(0.0), b.const_f32(1.0)))
    wn = b.glsl(tv3, GLSL_Normalize, b.load(tv3, in_wn))
    wt = b.glsl(tv3, GLSL_Normalize, b.load(tv3, in_wt))
    wb = b.glsl(tv3, GLSL_Cross, wn, wt)
    Np = b.glsl(tv3, GLSL_Normalize, b.fadd(tv3, b.fadd(tv3, b.vscale(tv3, wt, b.extract(tf, nxy, 0)), b.vscale(tv3, wb, b.extract(tf, nxy, 1))), b.vscale(tv3, wn, nz)))
    nblend = b.select(tf, is_slot2, b.const_f32(1.0), b.const_f32(0.35))
    N = b.glsl(tv3, GLSL_Normalize, b.glsl(tv3, GLSL_FMix, wn, Np, b.compose(tv3, nblend, nblend, nblend)))

    wp = b.load(tv3, in_wp)
    camVec = b.fsub(tv3, b.shuffle(tv3, camPosFog, camPosFog, 0, 1, 2), wp)
    V = b.glsl(tv3, GLSL_Normalize, camVec)
    L = b.glsl(tv3, GLSL_Normalize, b.shuffle(tv3, sunDir4, sunDir4, 0, 1, 2))
    H = b.glsl(tv3, GLSL_Normalize, b.fadd(tv3, L, V))

    ndotl = b.glsl(tf, GLSL_FMax, b.dot(N, L), b.const_f32(0.0))
    rough = b.glsl(tf, GLSL_FClamp, b.extract(tf, parm, 0), b.const_f32(0.12), b.const_f32(0.95))
    specPow = b.glsl(tf, GLSL_FMix, b.const_f32(96.0), b.const_f32(10.0), rough)
    spec = b.fmul(tf, b.glsl(tf, GLSL_Pow, b.glsl(tf, GLSL_FMax, b.dot(N, H), b.const_f32(0.0)), specPow),
                  b.glsl(tf, GLSL_FMix, b.const_f32(0.9), b.const_f32(0.15), rough))

    keyD = b.fsub(tv3, b.shuffle(tv3, keyPos4, keyPos4, 0, 1, 2), wp)
    keyAtt = b.fdiv(tf, b.const_f32(1.0), b.fadd(tf, b.const_f32(1.0), b.fmul(tf, b.const_f32(0.14), b.dot(keyD, keyD))))
    Lk = b.glsl(tv3, GLSL_Normalize, keyD)
    keyNdl = b.glsl(tf, GLSL_FMax, b.dot(N, Lk), b.const_f32(0.0))

    lit = b.fmul(tv3, b.vscale(tv3, albedo, b.fadd(tf, b.const_f32(0.20), b.fmul(tf, b.const_f32(0.85), ndotl))),
                 b.shuffle(tv3, sunCol4, sunCol4, 0, 1, 2))
    lit = b.fadd(tv3, lit, b.vscale(tv3, b.const_vec3f(1.0, 0.65, 0.35), spec))
    lit = b.fadd(tv3, lit, b.vscale(tv3, b.fmul(tv3, albedo, b.shuffle(tv3, keyCol4, keyCol4, 0, 1, 2)), b.fmul(tf, keyNdl, keyAtt)))
    lit = b.fadd(tv3, lit, emis)

    dist = b.glsl(tf, GLSL_Length, camVec)
    fogDens = b.extract(tf, camPosFog, 3)
    fogT = b.glsl(tf, GLSL_FClamp,
                  b.fsub(tf, b.const_f32(1.0), b.glsl(tf, GLSL_Exp, b.fneg(tf, b.glsl(tf, GLSL_Pow, b.fmul(tf, dist, fogDens), b.const_f32(1.3))))),
                  b.const_f32(0.0), b.const_f32(1.0))
    lit = b.glsl(tv3, GLSL_FMix, lit, b.shuffle(tv3, fogCol4, fogCol4, 0, 1, 2), b.compose(tv3, fogT, fogT, fogT))

    # ACES filmic tonemap
    expo = b.glsl(tf, GLSL_FMax, b.const_f32(0.5), b.extract(tf, sunDir4, 3))
    x = b.vscale(tv3, lit, expo)
    num = b.fmul(tv3, x, b.fadd(tv3, b.vscale(tv3, x, b.const_f32(2.51)), b.const_vec3f(0.03, 0.03, 0.03)))
    den = b.fadd(tv3, b.fmul(tv3, x, b.fadd(tv3, b.vscale(tv3, x, b.const_f32(2.43)), b.const_vec3f(0.59, 0.59, 0.59))), b.const_vec3f(0.14, 0.14, 0.14))
    ldr = b.glsl(tv3, GLSL_FClamp, b.fdiv(tv3, num, den), b.const_vec3f(0.0, 0.0, 0.0), b.const_vec3f(1.0, 1.0, 1.0))
    b.store(out_col, b.compose(tv4, b.extract(tf, ldr, 0), b.extract(tf, ldr, 1), b.extract(tf, ldr, 2), b.const_f32(1.0)))
    b.op(OpReturn)
    return b.build()


SHADERS = [
    ("kSpvDoomEternalCullCS", "doom_eternal_cull.comp", build_doom_eternal_cull_cs),
    ("kSpvDoomEternalVS",     "doom_eternal.vert",      build_doom_eternal_vs),
    ("kSpvDoomEternalFS",     "doom_eternal.frag",      build_doom_eternal_fs),
]


def compile_with_glslang(src_name):
    glslang = shutil.which("glslangValidator")
    if not glslang:
        raise RuntimeError("glslangValidator not found in PATH")
    src_path = os.path.join(SCRIPT_DIR, src_name)
    with tempfile.NamedTemporaryFile(suffix=".spv", delete=False) as tf:
        spv_path = tf.name
    try:
        subprocess.check_call([glslang, "-V", src_path, "-o", spv_path])
        with open(spv_path, "rb") as f:
            data = f.read()
        assert len(data) % 4 == 0
        words = list(struct.unpack(f"<{len(data) // 4}I", data))
        validate_spirv(words)
        return words
    finally:
        if os.path.exists(spv_path):
            os.remove(spv_path)


def format_c_array(name, src_name, words, gen_mode):
    lines = [
        f"// Source: native/shaders/vk/{src_name} ({gen_mode}, {len(words)} words / {len(words)*4} bytes)",
        f"inline constexpr uint32_t {name}[] = {{",
    ]
    for i in range(0, len(words), 8):
        chunk = ", ".join(f"0x{w:08X}u" for w in words[i : i + 8])
        comma = "," if (i + 8 < len(words)) else ""
        lines.append(f"    {chunk}{comma}")
    lines.append("};")
    return "\n".join(lines)


def main():
    use_glslang = "--glslang" in sys.argv
    gen_mode = "glslangValidator -V" if use_glslang else "gen_spirv.py SPIR-V 1.0 assembler"

    parts = [
        "// bcn_vk_spirv.hpp — Precompiled SPIR-V 1.0 shader modules for Vulkan DOOM Eternal (id Tech 7)",
        f"// Generated by native/shaders/vk/gen_spirv.py ({gen_mode})",
        "// Regenerate with glslangValidator: python3 native/shaders/vk/gen_spirv.py --glslang",
        "#pragma once",
        "",
        "#include <cstddef>",
        "#include <cstdint>",
        "",
        "namespace bcn {",
        "namespace vk_spv {",
        "",
        "inline bool ValidateSpirvModule(const uint32_t* words, size_t wordCount) {",
        "    if (!words || wordCount < 5u) return false;",
        "    if (words[0] != 0x07230203u) return false; // SPIR-V Magic",
        "    if (words[1] < 0x00010000u) return false;  // Version >= 1.0",
        "    const uint32_t bound = words[3];",
        "    if (bound <= 1u) return false;",
        "    size_t idx = 5u;",
        "    bool hasEntryPoint = false;",
        "    while (idx < wordCount) {",
        "        const uint32_t opWord = words[idx];",
        "        const uint32_t wc = opWord >> 16;",
        "        const uint32_t op = opWord & 0xFFFFu;",
        "        if (wc == 0u || idx + wc > wordCount) return false;",
        "        if (op == 15u) hasEntryPoint = true; // OpEntryPoint",
        "        idx += wc;",
        "    }",
        "    return hasEntryPoint && idx == wordCount;",
        "}",
        "",
    ]

    for arr_name, src_name, builder_fn in SHADERS:
        words = compile_with_glslang(src_name) if use_glslang else builder_fn()
        parts.append(format_c_array(arr_name, src_name, words, gen_mode))
        parts.append("")

    parts.append("} // namespace vk_spv")
    parts.append("} // namespace bcn")
    parts.append("")

    with open(OUT_HEADER, "w", encoding="utf-8", newline="\n") as f:
        f.write("\n".join(parts))
    print(f"Generated {OUT_HEADER} ({len(SHADERS)} SPIR-V modules, mode={gen_mode})")


if __name__ == "__main__":
    main()
