#!/usr/bin/env python3
"""
gen_spirv.py - Regenerates native/bcn_vk_spirv.hpp from native/shaders/vk/*.{vert,frag,geom,tesc,tese}.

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

# --- SPIR-V 1.0 Constants (Khronos SPIR-V Unified Spec) ---
SPV_MAGIC = 0x07230203
SPV_VERSION_1_0 = 0x00010000
SPV_GEN_MAGIC = 0x00080001

# Opcodes
OpNop = 0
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
OpConstantTrue = 41
OpConstantFalse = 42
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
OpImageSampleExplicitLod = 88
OpConvertSToF = 111
OpConvertUToF = 112
OpFNegate = 127
OpFAdd = 129
OpFSub = 131
OpFMul = 133
OpFDiv = 136
OpVectorTimesScalar = 142
OpMatrixTimesVector = 145
OpDot = 148
OpLogicalOr = 166
OpLogicalAnd = 167
OpSelect = 169
OpIEqual = 170
OpFOrdEqual = 180
OpFOrdLessThan = 184
OpFOrdGreaterThan = 186
OpFOrdLessThanEqual = 188
OpFOrdGreaterThanEqual = 190
OpShiftLeftLogical = 196
OpBitwiseAnd = 199
OpEmitVertex = 218
OpEndPrimitive = 219
OpSelectionMerge = 247
OpLabel = 248
OpBranch = 249
OpBranchConditional = 250
OpReturn = 253

# Capabilities
CapShader = 1
CapGeometry = 2
CapTessellation = 3

# Addressing / Memory Model
AddrLogical = 0
MemGLSL450 = 1

# Execution Models
ExecVertex = 0
ExecTessControl = 1
ExecTessEval = 2
ExecGeometry = 3
ExecFragment = 4

# Execution Modes
ModeOriginUpperLeft = 7
ModeQuads = 13
ModeSpacingFractionalEven = 15
ModeVertexOrderCw = 17
ModeInputPoints = 19
ModeOutputVertices = 26
ModeInvocations = 27
ModeOutputTriangleStrip = 28

# Storage Classes
SCUniformConstant = 0
SCInput = 1
SCUniform = 2
SCOutput = 3
SCFunction = 7

# Decorations
DecBlock = 2
DecPatch = 3
DecColMajor = 5
DecArrayStride = 6
DecMatrixStride = 7
DecBuiltIn = 11
DecFlat = 14
DecLocation = 30
DecBinding = 33
DecDescriptorSet = 34
DecOffset = 35

# BuiltIns
BIPosition = 0
BIInvocationId = 8
BILayer = 9
BITessLevelOuter = 11
BITessLevelInner = 12
BITessCoord = 13
BIFragCoord = 15
BIVertexIndex = 42
BIInstanceIndex = 43

# Dim
Dim2D = 1
Dim3D = 2

# GLSL.std.450 Extension Instructions
GLSL_Floor = 8
GLSL_Pow = 26
GLSL_Exp = 27
GLSL_Sqrt = 31
GLSL_FMin = 37
GLSL_FMax = 40
GLSL_FClamp = 43
GLSL_FMix = 46
GLSL_Step = 48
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
        self.exec_modes = exec_modes or []  # list of (mode, extra_words)
        self.ext_glsl = None
        self.decos = []
        self.types_consts = []
        self.globals = []
        self.iface_vars = []
        self.func_blocks = []  # current block instructions
        self.func_all_blocks = []
        self.func_locals = []
        self.type_cache = {}
        self.const_cache = {}

        # Standard pre-created helpers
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

    # Types
    def type_void(self):
        if ("void",) in self.type_cache:
            return self.type_cache[("void",)]
        tid = self.new_id()
        self.emit(self.types_consts, OpTypeVoid, tid)
        self.type_cache[("void",)] = tid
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

    def type_array(self, elem_t, len_int):
        len_id = self.const_u32(len_int)
        k = ("arr", elem_t, len_int)
        if k in self.type_cache:
            return self.type_cache[k]
        tid = self.new_id()
        self.emit(self.types_consts, OpTypeArray, tid, elem_t, len_id)
        self.type_cache[k] = tid
        return tid

    def type_struct(self, members, block=False, offsets=None, mat_members=None):
        tid = self.new_id()
        self.emit(self.types_consts, OpTypeStruct, tid, *members)
        if block:
            self.decorate(tid, DecBlock)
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

    # Constants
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

    def const_vec4f(self, x, y, z, w):
        tf = self.type_float(32)
        tv = self.type_vec(tf, 4)
        return self.const_vec(tv, [self.const_f32(x), self.const_f32(y), self.const_f32(z), self.const_f32(w)])

    def const_vec3f(self, x, y, z):
        tf = self.type_float(32)
        tv = self.type_vec(tf, 3)
        return self.const_vec(tv, [self.const_f32(x), self.const_f32(y), self.const_f32(z)])

    def const_vec2f(self, x, y):
        tf = self.type_float(32)
        tv = self.type_vec(tf, 2)
        return self.const_vec(tv, [self.const_f32(x), self.const_f32(y)])

    # Decorations
    def decorate(self, target, dec, *lits):
        self.emit(self.decos, OpDecorate, target, dec, *lits)

    def member_decorate(self, st, mem, dec, *lits):
        self.emit(self.decos, OpMemberDecorate, st, mem, dec, *lits)

    # Variables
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

    # Instructions inside current block
    def op(self, opcode, *words):
        self.emit(self.func_blocks[-1], opcode, *words)

    def start_block(self, label_id=None):
        lid = label_id if label_id is not None else self.new_id()
        blk = []
        self.emit(blk, OpLabel, lid)
        self.func_blocks.append(blk)
        return lid

    def load(self, res_t, ptr):
        rid = self.new_id()
        self.op(OpLoad, res_t, rid, ptr)
        return rid

    def store(self, ptr, val):
        self.op(OpStore, ptr, val)

    def access(self, res_ptr_t, base_ptr, *indices):
        rid = self.new_id()
        self.op(OpAccessChain, res_ptr_t, rid, base_ptr, *indices)
        return rid

    def glsl(self, res_t, inst, *ops):
        ext = self.ensure_glsl()
        rid = self.new_id()
        self.op(OpExtInst, res_t, rid, ext, inst, *ops)
        return rid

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

    def sample_lod(self, v4_t, simg, coord, lod):
        r = self.new_id(); self.op(OpImageSampleExplicitLod, v4_t, r, simg, coord, 2, lod); return r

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

        # Main function
        self.emit(words, OpFunction, self.t_void, main_id, 0, self.t_fn_void)
        for idx, blk in enumerate(self.func_blocks):
            if idx == 0 and self.func_locals:
                words.extend(blk[:2])  # OpLabel
                words.extend(self.func_locals)
                words.extend(blk[2:])
            else:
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


# =========================================================================
# Shader Module Generators (Matching GLSL Sources 1:1)
# =========================================================================

def build_verify_vs():
    b = SpirvBuilder([CapShader], ExecVertex)
    ti = b.type_int(32, 1)
    tf = b.type_float(32)
    tv2 = b.type_vec(tf, 2)
    tv4 = b.type_vec(tf, 4)

    pv = b.per_vertex_struct()
    out_pv = b.global_var(SCOutput, pv, in_iface=True)
    in_vid = b.global_var(SCInput, ti, in_iface=True)
    b.decorate(in_vid, DecBuiltIn, BIVertexIndex)
    out_uv = b.global_var(SCOutput, tv2, in_iface=True)
    b.decorate(out_uv, DecLocation, 0)

    b.start_block()
    vid = b.load(ti, in_vid)
    shl = b.new_id(); b.op(OpShiftLeftLogical, ti, shl, vid, b.const_i32(1))
    ux_i = b.new_id(); b.op(OpBitwiseAnd, ti, ux_i, shl, b.const_i32(2))
    uy_i = b.new_id(); b.op(OpBitwiseAnd, ti, uy_i, vid, b.const_i32(2))
    ux = b.new_id(); b.op(OpConvertSToF, tf, ux, ux_i)
    uy = b.new_id(); b.op(OpConvertSToF, tf, uy, uy_i)
    uv = b.compose(tv2, ux, uy)
    p2 = b.fsub(tv2, b.vscale(tv2, uv, b.const_f32(2.0)), b.const_vec2f(1.0, 1.0))
    px = b.extract(tf, p2, 0)
    py = b.extract(tf, p2, 1)
    pos = b.compose(tv4, px, py, b.const_f32(0.5), b.const_f32(1.0))
    b.store(b.access(b.type_ptr(SCOutput, tv4), out_pv, b.const_i32(0)), pos)
    b.store(out_uv, uv)
    b.op(OpReturn)
    return b.build()


def build_verify_fs():
    b = SpirvBuilder([CapShader], ExecFragment, [(ModeOriginUpperLeft, [])])
    tu = b.type_int(32, 0)
    ti = b.type_int(32, 1)
    tf = b.type_float(32)
    tb = b.type_bool()
    tv2 = b.type_vec(tf, 2)
    tv3 = b.type_vec(tf, 3)
    tv4 = b.type_vec(tf, 4)
    tu2 = b.type_vec(tu, 2)

    st_cb = b.type_struct([tu2, tu, tu, tf, tf, tf, tf], block=True, offsets=[0, 8, 12, 16, 20, 24, 28])
    ubo = b.global_var(SCUniform, st_cb)
    b.decorate(ubo, DecDescriptorSet, 0)
    b.decorate(ubo, DecBinding, 0)

    s2d = b.type_sampled_image(b.type_image(tf, Dim2D, 0))
    sarr = b.type_sampled_image(b.type_image(tf, Dim2D, 1))
    s3d = b.type_sampled_image(b.type_image(tf, Dim3D, 0))
    u_tex2d = b.global_var(SCUniformConstant, s2d); b.decorate(u_tex2d, DecDescriptorSet, 0); b.decorate(u_tex2d, DecBinding, 1)
    u_texarr = b.global_var(SCUniformConstant, sarr); b.decorate(u_texarr, DecDescriptorSet, 0); b.decorate(u_texarr, DecBinding, 2)
    u_tex3d = b.global_var(SCUniformConstant, s3d); b.decorate(u_tex3d, DecDescriptorSet, 0); b.decorate(u_tex3d, DecBinding, 3)

    in_unused = b.global_var(SCInput, tv2, in_iface=True); b.decorate(in_unused, DecLocation, 0)
    in_fc = b.global_var(SCInput, tv4, in_iface=True); b.decorate(in_fc, DecBuiltIn, BIFragCoord)
    out_col = b.global_var(SCOutput, tv4, in_iface=True); b.decorate(out_col, DecLocation, 0)

    b.start_block()
    fc = b.load(tv4, in_fc)
    fc_xy = b.shuffle(tv2, fc, fc, 0, 1)
    flr = b.glsl(tv2, GLSL_Floor, fc_xy)
    px_center = b.fadd(tv2, flr, b.const_vec2f(0.5, 0.5))
    tsz_u = b.load(tu2, b.access(b.type_ptr(SCUniform, tu2), ubo, b.const_i32(0)))
    tsz_f = b.new_id(); b.op(OpConvertUToF, tv2, tsz_f, tsz_u)
    uv = b.fdiv(tv2, px_center, tsz_f)
    uvx = b.extract(tf, uv, 0)
    uvy = b.extract(tf, uv, 1)

    mode = b.load(tu, b.access(b.type_ptr(SCUniform, tu), ubo, b.const_i32(1)))
    is_arr = b.new_id(); b.op(OpIEqual, tb, is_arr, mode, b.const_u32(1))

    l_arr = b.new_id()
    l_not_arr = b.new_id()
    l_end1 = b.new_id()
    b.op(OpSelectionMerge, l_end1, 0)
    b.op(OpBranchConditional, is_arr, l_arr, l_not_arr)

    b.start_block(l_arr)
    slc_u = b.load(tu, b.access(b.type_ptr(SCUniform, tu), ubo, b.const_i32(2)))
    slc_f = b.new_id(); b.op(OpConvertUToF, tf, slc_f, slc_u)
    c_arr = b.compose(tv3, uvx, uvy, slc_f)
    s_arr = b.sample_lod(tv4, b.load(sarr, u_texarr), c_arr, b.const_f32(0.0))
    b.store(out_col, s_arr)
    b.op(OpBranch, l_end1)

    b.start_block(l_not_arr)
    is_3d = b.new_id(); b.op(OpIEqual, tb, is_3d, mode, b.const_u32(2))
    l_3d = b.new_id()
    l_2d = b.new_id()
    l_end2 = b.new_id()
    b.op(OpSelectionMerge, l_end2, 0)
    b.op(OpBranchConditional, is_3d, l_3d, l_2d)

    b.start_block(l_3d)
    slcw = b.load(tf, b.access(b.type_ptr(SCUniform, tf), ubo, b.const_i32(3)))
    c_3d = b.compose(tv3, uvx, uvy, slcw)
    s_3d = b.sample_lod(tv4, b.load(s3d, u_tex3d), c_3d, b.const_f32(0.0))
    b.store(out_col, s_3d)
    b.op(OpBranch, l_end2)

    b.start_block(l_2d)
    s_2d = b.sample_lod(tv4, b.load(s2d, u_tex2d), uv, b.const_f32(0.0))
    b.store(out_col, s_2d)
    b.op(OpBranch, l_end2)

    b.start_block(l_end2)
    b.op(OpBranch, l_end1)

    b.start_block(l_end1)
    b.op(OpReturn)
    return b.build()


def build_pp_draw_params_vs():
    b = SpirvBuilder([CapShader], ExecVertex)
    ti = b.type_int(32, 1)
    tf = b.type_float(32)
    tv2 = b.type_vec(tf, 2)
    tv4 = b.type_vec(tf, 4)

    st_cb = b.type_struct([tv4], block=True, offsets=[0])
    ubo = b.global_var(SCUniform, st_cb); b.decorate(ubo, DecDescriptorSet, 0); b.decorate(ubo, DecBinding, 0)

    in_pos = b.global_var(SCInput, tv2, in_iface=True); b.decorate(in_pos, DecLocation, 0)
    in_col = b.global_var(SCInput, tv4, in_iface=True); b.decorate(in_col, DecLocation, 1)
    in_icol = b.global_var(SCInput, tv4, in_iface=True); b.decorate(in_icol, DecLocation, 2)
    pv = b.per_vertex_struct()
    out_pv = b.global_var(SCOutput, pv, in_iface=True)
    out_col = b.global_var(SCOutput, tv4, in_iface=True); b.decorate(out_col, DecLocation, 0)

    b.start_block()
    p = b.load(tv2, in_pos)
    px = b.extract(tf, p, 0)
    py = b.fneg(tf, b.extract(tf, p, 1))
    b.store(b.access(b.type_ptr(SCOutput, tv4), out_pv, b.const_i32(0)),
            b.compose(tv4, px, py, b.const_f32(0.5), b.const_f32(1.0)))

    flag = b.load(tv4, b.access(b.type_ptr(SCUniform, tv4), ubo, b.const_i32(0)))
    fx = b.glsl(tf, GLSL_FClamp, b.extract(tf, flag, 0), b.const_f32(0.0), b.const_f32(1.0))
    f4 = b.compose(tv4, fx, fx, fx, fx)
    col = b.glsl(tv4, GLSL_FMix, b.load(tv4, in_col), b.load(tv4, in_icol), f4)
    b.store(out_col, col)
    b.op(OpReturn)
    return b.build()


def build_pp_color_vs():
    b = SpirvBuilder([CapShader], ExecVertex)
    ti = b.type_int(32, 1)
    tf = b.type_float(32)
    tv2 = b.type_vec(tf, 2)
    tv4 = b.type_vec(tf, 4)

    in_pos = b.global_var(SCInput, tv2, in_iface=True); b.decorate(in_pos, DecLocation, 0)
    in_col = b.global_var(SCInput, tv4, in_iface=True); b.decorate(in_col, DecLocation, 1)
    pv = b.per_vertex_struct()
    out_pv = b.global_var(SCOutput, pv, in_iface=True)
    out_col = b.global_var(SCOutput, tv4, in_iface=True); b.decorate(out_col, DecLocation, 0)

    b.start_block()
    p = b.load(tv2, in_pos)
    b.store(b.access(b.type_ptr(SCOutput, tv4), out_pv, b.const_i32(0)),
            b.compose(tv4, b.extract(tf, p, 0), b.fneg(tf, b.extract(tf, p, 1)), b.const_f32(0.5), b.const_f32(1.0)))
    b.store(out_col, b.load(tv4, in_col))
    b.op(OpReturn)
    return b.build()


def build_pp_color_fs():
    b = SpirvBuilder([CapShader], ExecFragment, [(ModeOriginUpperLeft, [])])
    tv4 = b.type_vec(b.type_float(32), 4)
    in_col = b.global_var(SCInput, tv4, in_iface=True); b.decorate(in_col, DecLocation, 0)
    out_col = b.global_var(SCOutput, tv4, in_iface=True); b.decorate(out_col, DecLocation, 0)
    b.start_block()
    b.store(out_col, b.load(tv4, in_col))
    b.op(OpReturn)
    return b.build()


def build_pp_pos_ubo_vs():
    b = SpirvBuilder([CapShader], ExecVertex)
    ti = b.type_int(32, 1)
    tf = b.type_float(32)
    tv2 = b.type_vec(tf, 2)
    tv4 = b.type_vec(tf, 4)
    st_cb = b.type_struct([tv4], block=True, offsets=[0])
    ubo = b.global_var(SCUniform, st_cb); b.decorate(ubo, DecDescriptorSet, 0); b.decorate(ubo, DecBinding, 0)
    in_pos = b.global_var(SCInput, tv2, in_iface=True); b.decorate(in_pos, DecLocation, 0)
    pv = b.per_vertex_struct()
    out_pv = b.global_var(SCOutput, pv, in_iface=True)
    out_col = b.global_var(SCOutput, tv4, in_iface=True); b.decorate(out_col, DecLocation, 0)

    b.start_block()
    p = b.load(tv2, in_pos)
    b.store(b.access(b.type_ptr(SCOutput, tv4), out_pv, b.const_i32(0)),
            b.compose(tv4, b.extract(tf, p, 0), b.fneg(tf, b.extract(tf, p, 1)), b.const_f32(0.5), b.const_f32(1.0)))
    b.store(out_col, b.load(tv4, b.access(b.type_ptr(SCUniform, tv4), ubo, b.const_i32(0))))
    b.op(OpReturn)
    return b.build()


def build_pp_border_vs():
    b = SpirvBuilder([CapShader], ExecVertex)
    ti = b.type_int(32, 1)
    tf = b.type_float(32)
    tv2 = b.type_vec(tf, 2)
    tv4 = b.type_vec(tf, 4)
    pv = b.per_vertex_struct()
    out_pv = b.global_var(SCOutput, pv, in_iface=True)
    in_vid = b.global_var(SCInput, ti, in_iface=True); b.decorate(in_vid, DecBuiltIn, BIVertexIndex)
    out_uv = b.global_var(SCOutput, tv2, in_iface=True); b.decorate(out_uv, DecLocation, 0)

    b.start_block()
    vid = b.load(ti, in_vid)
    shl = b.new_id(); b.op(OpShiftLeftLogical, ti, shl, vid, b.const_i32(1))
    ux_i = b.new_id(); b.op(OpBitwiseAnd, ti, ux_i, shl, b.const_i32(2))
    uy_i = b.new_id(); b.op(OpBitwiseAnd, ti, uy_i, vid, b.const_i32(2))
    ux = b.new_id(); b.op(OpConvertSToF, tf, ux, ux_i)
    uy = b.new_id(); b.op(OpConvertSToF, tf, uy, uy_i)
    uv = b.compose(tv2, ux, uy)
    p2 = b.fsub(tv2, b.vscale(tv2, uv, b.const_f32(2.0)), b.const_vec2f(1.0, 1.0))
    b.store(b.access(b.type_ptr(SCOutput, tv4), out_pv, b.const_i32(0)),
            b.compose(tv4, b.extract(tf, p2, 0), b.extract(tf, p2, 1), b.const_f32(0.5), b.const_f32(1.0)))
    b.store(out_uv, b.fsub(tv2, b.vscale(tv2, uv, b.const_f32(2.0)), b.const_vec2f(0.5, 0.5)))
    b.op(OpReturn)
    return b.build()


def build_pp_border_fs():
    b = SpirvBuilder([CapShader], ExecFragment, [(ModeOriginUpperLeft, [])])
    tf = b.type_float(32)
    tv2 = b.type_vec(tf, 2)
    tv4 = b.type_vec(tf, 4)
    s2d = b.type_sampled_image(b.type_image(tf, Dim2D, 0))
    u_tex = b.global_var(SCUniformConstant, s2d); b.decorate(u_tex, DecDescriptorSet, 0); b.decorate(u_tex, DecBinding, 0)
    in_uv = b.global_var(SCInput, tv2, in_iface=True); b.decorate(in_uv, DecLocation, 0)
    out_col = b.global_var(SCOutput, tv4, in_iface=True); b.decorate(out_col, DecLocation, 0)

    b.start_block()
    b.store(out_col, b.sample_lod(tv4, b.load(s2d, u_tex), b.load(tv2, in_uv), b.const_f32(0.0)))
    b.op(OpReturn)
    return b.build()


def build_pp_gs_layers_vs():
    b = SpirvBuilder([CapShader], ExecVertex)
    ti = b.type_int(32, 1)
    tf = b.type_float(32)
    tv4 = b.type_vec(tf, 4)
    pv = b.per_vertex_struct()
    out_pv = b.global_var(SCOutput, pv, in_iface=True)
    in_vid = b.global_var(SCInput, ti, in_iface=True); b.decorate(in_vid, DecBuiltIn, BIVertexIndex)
    out_layer = b.global_var(SCOutput, ti, in_iface=True)
    b.decorate(out_layer, DecLocation, 0)
    b.decorate(out_layer, DecFlat)

    b.start_block()
    b.store(out_layer, b.load(ti, in_vid))
    b.store(b.access(b.type_ptr(SCOutput, tv4), out_pv, b.const_i32(0)), b.const_vec4f(0.0, 0.0, 0.5, 1.0))
    b.op(OpReturn)
    return b.build()


def build_pp_gs_layers_gs():
    b = SpirvBuilder([CapShader, CapGeometry], ExecGeometry, [
        (ModeInputPoints, []),
        (ModeInvocations, [1]),
        (ModeOutputTriangleStrip, []),
        (ModeOutputVertices, [3]),
    ])
    ti = b.type_int(32, 1)
    tb = b.type_bool()
    tf = b.type_float(32)
    tv4 = b.type_vec(tf, 4)
    arr1_i = b.type_array(ti, 1)

    in_layer = b.global_var(SCInput, arr1_i, in_iface=True)
    b.decorate(in_layer, DecLocation, 0)
    b.decorate(in_layer, DecFlat)

    pv = b.per_vertex_struct()
    out_pv = b.global_var(SCOutput, pv, in_iface=True)
    out_layer = b.global_var(SCOutput, ti, in_iface=True); b.decorate(out_layer, DecBuiltIn, BILayer)
    out_col = b.global_var(SCOutput, tv4, in_iface=True); b.decorate(out_col, DecLocation, 0)

    b.start_block()
    v0 = b.load(ti, b.access(b.type_ptr(SCInput, ti), in_layer, b.const_i32(0)))
    l = b.new_id(); b.op(OpBitwiseAnd, ti, l, v0, b.const_i32(3))

    c0 = b.const_vec4f(0.90, 0.15, 0.15, 1.0)
    c1 = b.const_vec4f(0.15, 0.85, 0.20, 1.0)
    c2 = b.const_vec4f(0.15, 0.35, 0.92, 1.0)
    c3 = b.const_vec4f(0.92, 0.78, 0.15, 1.0)

    eq0 = b.new_id(); b.op(OpIEqual, tb, eq0, l, b.const_i32(0))
    eq1 = b.new_id(); b.op(OpIEqual, tb, eq1, l, b.const_i32(1))
    eq2 = b.new_id(); b.op(OpIEqual, tb, eq2, l, b.const_i32(2))
    col = b.select(tv4, eq2, c2, c3)
    col = b.select(tv4, eq1, c1, col)
    col = b.select(tv4, eq0, c0, col)

    pts = [
        b.const_vec4f(-1.0, -1.0, 0.5, 1.0),
        b.const_vec4f(-1.0,  3.0, 0.5, 1.0),
        b.const_vec4f( 3.0, -1.0, 0.5, 1.0),
    ]
    pv_pos = b.access(b.type_ptr(SCOutput, tv4), out_pv, b.const_i32(0))
    for p in pts:
        b.store(pv_pos, p)
        b.store(out_layer, l)
        b.store(out_col, col)
        b.op(OpEmitVertex)
    b.op(OpEndPrimitive)
    b.op(OpReturn)
    return b.build()


build_pp_gs_layers_fs = build_pp_color_fs


def build_pp_tess_vs():
    b = SpirvBuilder([CapShader], ExecVertex)
    ti = b.type_int(32, 1)
    tb = b.type_bool()
    tf = b.type_float(32)
    tv2 = b.type_vec(tf, 2)
    tv4 = b.type_vec(tf, 4)

    pv = b.per_vertex_struct()
    out_pv = b.global_var(SCOutput, pv, in_iface=True)
    in_vid = b.global_var(SCInput, ti, in_iface=True); b.decorate(in_vid, DecBuiltIn, BIVertexIndex)
    out_unused = b.global_var(SCOutput, tv2, in_iface=True); b.decorate(out_unused, DecLocation, 0)

    b.start_block()
    vid = b.new_id(); b.op(OpBitwiseAnd, ti, vid, b.load(ti, in_vid), b.const_i32(3))
    eq0 = b.new_id(); b.op(OpIEqual, tb, eq0, vid, b.const_i32(0))
    eq1 = b.new_id(); b.op(OpIEqual, tb, eq1, vid, b.const_i32(1))
    eq2 = b.new_id(); b.op(OpIEqual, tb, eq2, vid, b.const_i32(2))
    p = b.select(tv2, eq2, b.const_vec2f(-1.0, 1.0), b.const_vec2f(1.0, 1.0))
    p = b.select(tv2, eq1, b.const_vec2f(1.0, -1.0), p)
    p = b.select(tv2, eq0, b.const_vec2f(-1.0, -1.0), p)
    b.store(b.access(b.type_ptr(SCOutput, tv4), out_pv, b.const_i32(0)),
            b.compose(tv4, b.extract(tf, p, 0), b.extract(tf, p, 1), b.const_f32(0.5), b.const_f32(1.0)))
    b.store(out_unused, p)
    b.op(OpReturn)
    return b.build()


def build_pp_tess_tcs():
    b = SpirvBuilder([CapShader, CapTessellation], ExecTessControl, [
        (ModeOutputVertices, [4]),
    ])
    ti = b.type_int(32, 1)
    tb = b.type_bool()
    tf = b.type_float(32)
    tv4 = b.type_vec(tf, 4)

    st_cb = b.type_struct([tv4], block=True, offsets=[0])
    ubo = b.global_var(SCUniform, st_cb); b.decorate(ubo, DecDescriptorSet, 0); b.decorate(ubo, DecBinding, 0)

    pv = b.per_vertex_struct()
    arr32_pv = b.type_array(pv, 32)
    arr4_pv = b.type_array(pv, 4)
    in_pv = b.global_var(SCInput, arr32_pv, in_iface=True)
    out_pv = b.global_var(SCOutput, arr4_pv, in_iface=True)
    in_inv = b.global_var(SCInput, ti, in_iface=True); b.decorate(in_inv, DecBuiltIn, BIInvocationId)

    arr4_f = b.type_array(tf, 4)
    arr2_f = b.type_array(tf, 2)
    out_outer = b.global_var(SCOutput, arr4_f, in_iface=True)
    b.decorate(out_outer, DecBuiltIn, BITessLevelOuter)
    b.decorate(out_outer, DecPatch)
    out_inner = b.global_var(SCOutput, arr2_f, in_iface=True)
    b.decorate(out_inner, DecBuiltIn, BITessLevelInner)
    b.decorate(out_inner, DecPatch)

    b.start_block()
    inv = b.load(ti, in_inv)
    src_p = b.load(tv4, b.access(b.type_ptr(SCInput, tv4), in_pv, inv, b.const_i32(0)))
    b.store(b.access(b.type_ptr(SCOutput, tv4), out_pv, inv, b.const_i32(0)), src_p)

    is0 = b.new_id(); b.op(OpIEqual, tb, is0, inv, b.const_i32(0))
    l_then = b.new_id(); l_merge = b.new_id()
    b.op(OpSelectionMerge, l_merge, 0)
    b.op(OpBranchConditional, is0, l_then, l_merge)
    b.start_block(l_then)
    f4 = b.load(tv4, b.access(b.type_ptr(SCUniform, tv4), ubo, b.const_i32(0)))
    fac = b.extract(tf, f4, 0)
    for k in range(4):
        b.store(b.access(b.type_ptr(SCOutput, tf), out_outer, b.const_i32(k)), fac)
    for k in range(2):
        b.store(b.access(b.type_ptr(SCOutput, tf), out_inner, b.const_i32(k)), fac)
    b.op(OpBranch, l_merge)
    b.start_block(l_merge)
    b.op(OpReturn)
    return b.build()


def build_pp_tess_tes():
    b = SpirvBuilder([CapShader, CapTessellation], ExecTessEval, [
        (ModeQuads, []),
        (ModeSpacingFractionalEven, []),
        (ModeVertexOrderCw, []),
    ])
    ti = b.type_int(32, 1)
    tf = b.type_float(32)
    tv3 = b.type_vec(tf, 3)
    tv4 = b.type_vec(tf, 4)

    pv = b.per_vertex_struct()
    arr32_pv = b.type_array(pv, 32)
    in_pv = b.global_var(SCInput, arr32_pv, in_iface=True)
    out_pv = b.global_var(SCOutput, pv, in_iface=True)
    in_tc = b.global_var(SCInput, tv3, in_iface=True); b.decorate(in_tc, DecBuiltIn, BITessCoord)

    b.start_block()
    tc = b.load(tv3, in_tc)
    tx = b.extract(tf, tc, 0)
    ty = b.extract(tf, tc, 1)
    vx = b.compose(tv4, tx, tx, tx, tx)
    vy = b.compose(tv4, ty, ty, ty, ty)
    p = [b.load(tv4, b.access(b.type_ptr(SCInput, tv4), in_pv, b.const_i32(i), b.const_i32(0))) for i in range(4)]
    top = b.glsl(tv4, GLSL_FMix, p[0], p[1], vx)
    bot = b.glsl(tv4, GLSL_FMix, p[2], p[3], vx)
    pos = b.glsl(tv4, GLSL_FMix, top, bot, vy)
    b.store(b.access(b.type_ptr(SCOutput, tv4), out_pv, b.const_i32(0)), pos)
    b.op(OpReturn)
    return b.build()


def build_pp_tess_fs():
    b = SpirvBuilder([CapShader], ExecFragment, [(ModeOriginUpperLeft, [])])
    tv4 = b.type_vec(b.type_float(32), 4)
    out_col = b.global_var(SCOutput, tv4, in_iface=True); b.decorate(out_col, DecLocation, 0)
    b.start_block()
    b.store(out_col, b.const_vec4f(0.30, 0.62, 0.92, 1.0))
    b.op(OpReturn)
    return b.build()


def build_cube_vs():
    b = SpirvBuilder([CapShader], ExecVertex)
    ti = b.type_int(32, 1)
    tf = b.type_float(32)
    tv2 = b.type_vec(tf, 2)
    tv3 = b.type_vec(tf, 3)
    tv4 = b.type_vec(tf, 4)
    tm4 = b.type_mat(tv4, 4)

    st_cb = b.type_struct([tm4, tm4, tv4], block=True, offsets=[0, 64, 128], mat_members=[0, 1])
    ubo = b.global_var(SCUniform, st_cb); b.decorate(ubo, DecDescriptorSet, 0); b.decorate(ubo, DecBinding, 0)

    in_pos = b.global_var(SCInput, tv3, in_iface=True); b.decorate(in_pos, DecLocation, 0)
    in_nrm = b.global_var(SCInput, tv3, in_iface=True); b.decorate(in_nrm, DecLocation, 1)
    in_tan = b.global_var(SCInput, tv3, in_iface=True); b.decorate(in_tan, DecLocation, 2)
    in_uv  = b.global_var(SCInput, tv2, in_iface=True); b.decorate(in_uv, DecLocation, 3)

    pv = b.per_vertex_struct()
    out_pv = b.global_var(SCOutput, pv, in_iface=True)
    out_wn = b.global_var(SCOutput, tv3, in_iface=True); b.decorate(out_wn, DecLocation, 0)
    out_wt = b.global_var(SCOutput, tv3, in_iface=True); b.decorate(out_wt, DecLocation, 1)
    out_wb = b.global_var(SCOutput, tv3, in_iface=True); b.decorate(out_wb, DecLocation, 2)
    out_uv = b.global_var(SCOutput, tv2, in_iface=True); b.decorate(out_uv, DecLocation, 3)

    b.start_block()
    pos = b.load(tv3, in_pos)
    pos4 = b.compose(tv4, b.extract(tf, pos, 0), b.extract(tf, pos, 1), b.extract(tf, pos, 2), b.const_f32(1.0))
    mvp = b.load(tm4, b.access(b.type_ptr(SCUniform, tm4), ubo, b.const_i32(0)))
    mod = b.load(tm4, b.access(b.type_ptr(SCUniform, tm4), ubo, b.const_i32(1)))
    b.store(b.access(b.type_ptr(SCOutput, tv4), out_pv, b.const_i32(0)), b.mv(tv4, mvp, pos4))

    def mul3x3(v3):
        v4 = b.compose(tv4, b.extract(tf, v3, 0), b.extract(tf, v3, 1), b.extract(tf, v3, 2), b.const_f32(0.0))
        r4 = b.mv(tv4, mod, v4)
        return b.glsl(tv3, GLSL_Normalize, b.shuffle(tv3, r4, r4, 0, 1, 2))

    wn = mul3x3(b.load(tv3, in_nrm))
    wt = mul3x3(b.load(tv3, in_tan))
    wb = b.glsl(tv3, GLSL_Cross, wn, wt)
    b.store(out_wn, wn)
    b.store(out_wt, wt)
    b.store(out_wb, wb)
    b.store(out_uv, b.load(tv2, in_uv))
    b.op(OpReturn)
    return b.build()


def build_cube_fs():
    b = SpirvBuilder([CapShader], ExecFragment, [(ModeOriginUpperLeft, [])])
    ti = b.type_int(32, 1)
    tf = b.type_float(32)
    tv2 = b.type_vec(tf, 2)
    tv3 = b.type_vec(tf, 3)
    tv4 = b.type_vec(tf, 4)
    tm4 = b.type_mat(tv4, 4)

    st_cb = b.type_struct([tm4, tm4, tv4], block=True, offsets=[0, 64, 128], mat_members=[0, 1])
    ubo = b.global_var(SCUniform, st_cb); b.decorate(ubo, DecDescriptorSet, 0); b.decorate(ubo, DecBinding, 0)

    s2d = b.type_sampled_image(b.type_image(tf, Dim2D, 0))
    u_diff = b.global_var(SCUniformConstant, s2d); b.decorate(u_diff, DecDescriptorSet, 0); b.decorate(u_diff, DecBinding, 1)
    u_norm = b.global_var(SCUniformConstant, s2d); b.decorate(u_norm, DecDescriptorSet, 0); b.decorate(u_norm, DecBinding, 2)

    in_wn = b.global_var(SCInput, tv3, in_iface=True); b.decorate(in_wn, DecLocation, 0)
    in_wt = b.global_var(SCInput, tv3, in_iface=True); b.decorate(in_wt, DecLocation, 1)
    in_wb = b.global_var(SCInput, tv3, in_iface=True); b.decorate(in_wb, DecLocation, 2)
    in_uv = b.global_var(SCInput, tv2, in_iface=True); b.decorate(in_uv, DecLocation, 3)
    out_col = b.global_var(SCOutput, tv4, in_iface=True); b.decorate(out_col, DecLocation, 0)

    b.start_block()
    uv = b.load(tv2, in_uv)
    alb4 = b.sample(tv4, b.load(s2d, u_diff), uv)
    alb = b.shuffle(tv3, alb4, alb4, 0, 1, 2)
    n4 = b.sample(tv4, b.load(s2d, u_norm), uv)
    nxy = b.fsub(tv2, b.vscale(tv2, b.shuffle(tv2, n4, n4, 0, 1), b.const_f32(2.0)), b.const_vec2f(1.0, 1.0))
    nz = b.glsl(tf, GLSL_Sqrt, b.glsl(tf, GLSL_FClamp, b.fsub(tf, b.const_f32(1.0), b.dot(nxy, nxy)), b.const_f32(0.0), b.const_f32(1.0)))
    nx = b.extract(tf, nxy, 0); ny = b.extract(tf, nxy, 1)

    wn = b.load(tv3, in_wn); wt = b.load(tv3, in_wt); wb = b.load(tv3, in_wb)
    N = b.glsl(tv3, GLSL_Normalize, b.fadd(tv3, b.fadd(tv3, b.vscale(tv3, wt, nx), b.vscale(tv3, wb, ny)), b.vscale(tv3, wn, nz)))

    ldm = b.load(tv4, b.access(b.type_ptr(SCUniform, tv4), ubo, b.const_i32(2)))
    L = b.glsl(tv3, GLSL_Normalize, b.shuffle(tv3, ldm, ldm, 0, 1, 2))
    ndotl = b.glsl(tf, GLSL_FClamp, b.dot(N, L), b.const_f32(0.0), b.const_f32(1.0))
    V = b.glsl(tv3, GLSL_Normalize, b.const_vec3f(0.0, 0.35, 1.0))
    H = b.glsl(tv3, GLSL_Normalize, b.fadd(tv3, L, V))
    spec = b.fmul(tf, b.glsl(tf, GLSL_Pow, b.glsl(tf, GLSL_FClamp, b.dot(N, H), b.const_f32(0.0), b.const_f32(1.0)), b.const_f32(28.0)), b.const_f32(0.35))

    nvis = b.fadd(tv3, b.vscale(tv3, b.compose(tv3, nx, ny, nz), b.const_f32(0.5)), b.const_vec3f(0.5, 0.5, 0.5))
    sel = b.glsl(tf, GLSL_Step, b.const_f32(0.5), b.extract(tf, ldm, 3))
    base = b.glsl(tv3, GLSL_FMix, alb, nvis, b.compose(tv3, sel, sel, sel))
    lit = b.fadd(tv3,
                 b.vscale(tv3, base, b.fadd(tf, b.const_f32(0.28), b.fmul(tf, b.const_f32(0.82), ndotl))),
                 b.vscale(tv3, b.const_vec3f(1.0, 0.92, 0.78), spec))
    cl = b.glsl(tv3, GLSL_FClamp, lit, b.const_vec3f(0.0, 0.0, 0.0), b.const_vec3f(1.0, 1.0, 1.0))
    b.store(out_col, b.compose(tv4, b.extract(tf, cl, 0), b.extract(tf, cl, 1), b.extract(tf, cl, 2), b.const_f32(1.0)))
    b.op(OpReturn)
    return b.build()


def build_courtyard_shadow_vs():
    b = SpirvBuilder([CapShader], ExecVertex)
    ti = b.type_int(32, 1)
    tf = b.type_float(32)
    tv2 = b.type_vec(tf, 2)
    tv3 = b.type_vec(tf, 3)
    tv4 = b.type_vec(tf, 4)
    tm4 = b.type_mat(tv4, 4)

    st_obj = b.type_struct([tm4, tm4, tm4, tv4, tv4], block=True, offsets=[0, 64, 128, 192, 208], mat_members=[0, 1, 2])
    ubo_obj = b.global_var(SCUniform, st_obj); b.decorate(ubo_obj, DecDescriptorSet, 0); b.decorate(ubo_obj, DecBinding, 1)

    in_pos = b.global_var(SCInput, tv3, in_iface=True); b.decorate(in_pos, DecLocation, 0)
    in_nrm = b.global_var(SCInput, tv3, in_iface=True); b.decorate(in_nrm, DecLocation, 1)
    in_tan = b.global_var(SCInput, tv3, in_iface=True); b.decorate(in_tan, DecLocation, 2)
    in_uv  = b.global_var(SCInput, tv2, in_iface=True); b.decorate(in_uv, DecLocation, 3)

    pv = b.per_vertex_struct()
    out_pv = b.global_var(SCOutput, pv, in_iface=True)

    b.start_block()
    p = b.load(tv3, in_pos)
    p4 = b.compose(tv4, b.extract(tf, p, 0), b.extract(tf, p, 1), b.extract(tf, p, 2), b.const_f32(1.0))
    lmvp = b.load(tm4, b.access(b.type_ptr(SCUniform, tm4), ubo_obj, b.const_i32(2)))
    b.store(b.access(b.type_ptr(SCOutput, tv4), out_pv, b.const_i32(0)), b.mv(tv4, lmvp, p4))
    b.op(OpReturn)
    return b.build()


def build_courtyard_shadow_fs():
    b = SpirvBuilder([CapShader], ExecFragment, [(ModeOriginUpperLeft, [])])
    tv4 = b.type_vec(b.type_float(32), 4)
    out_col = b.global_var(SCOutput, tv4, in_iface=True); b.decorate(out_col, DecLocation, 0)
    b.start_block()
    b.store(out_col, b.const_vec4f(1.0, 1.0, 1.0, 1.0))
    b.op(OpReturn)
    return b.build()


def build_courtyard_vs():
    b = SpirvBuilder([CapShader], ExecVertex)
    ti = b.type_int(32, 1)
    tf = b.type_float(32)
    tv2 = b.type_vec(tf, 2)
    tv3 = b.type_vec(tf, 3)
    tv4 = b.type_vec(tf, 4)
    tm4 = b.type_mat(tv4, 4)

    st_obj = b.type_struct([tm4, tm4, tm4, tv4, tv4], block=True, offsets=[0, 64, 128, 192, 208], mat_members=[0, 1, 2])
    ubo_obj = b.global_var(SCUniform, st_obj); b.decorate(ubo_obj, DecDescriptorSet, 0); b.decorate(ubo_obj, DecBinding, 1)

    in_pos = b.global_var(SCInput, tv3, in_iface=True); b.decorate(in_pos, DecLocation, 0)
    in_nrm = b.global_var(SCInput, tv3, in_iface=True); b.decorate(in_nrm, DecLocation, 1)
    in_tan = b.global_var(SCInput, tv3, in_iface=True); b.decorate(in_tan, DecLocation, 2)
    in_uv  = b.global_var(SCInput, tv2, in_iface=True); b.decorate(in_uv, DecLocation, 3)

    pv = b.per_vertex_struct()
    out_pv = b.global_var(SCOutput, pv, in_iface=True)
    out_wp = b.global_var(SCOutput, tv3, in_iface=True); b.decorate(out_wp, DecLocation, 0)
    out_wn = b.global_var(SCOutput, tv3, in_iface=True); b.decorate(out_wn, DecLocation, 1)
    out_wt = b.global_var(SCOutput, tv3, in_iface=True); b.decorate(out_wt, DecLocation, 2)
    out_wb = b.global_var(SCOutput, tv3, in_iface=True); b.decorate(out_wb, DecLocation, 3)
    out_lp = b.global_var(SCOutput, tv4, in_iface=True); b.decorate(out_lp, DecLocation, 4)
    out_uv = b.global_var(SCOutput, tv2, in_iface=True); b.decorate(out_uv, DecLocation, 5)

    b.start_block()
    p = b.load(tv3, in_pos)
    p4 = b.compose(tv4, b.extract(tf, p, 0), b.extract(tf, p, 1), b.extract(tf, p, 2), b.const_f32(1.0))
    mvp  = b.load(tm4, b.access(b.type_ptr(SCUniform, tm4), ubo_obj, b.const_i32(0)))
    mod  = b.load(tm4, b.access(b.type_ptr(SCUniform, tm4), ubo_obj, b.const_i32(1)))
    lmvp = b.load(tm4, b.access(b.type_ptr(SCUniform, tm4), ubo_obj, b.const_i32(2)))

    b.store(b.access(b.type_ptr(SCOutput, tv4), out_pv, b.const_i32(0)), b.mv(tv4, mvp, p4))
    wp4 = b.mv(tv4, mod, p4)
    b.store(out_wp, b.shuffle(tv3, wp4, wp4, 0, 1, 2))

    def mul3x3(v3):
        v4 = b.compose(tv4, b.extract(tf, v3, 0), b.extract(tf, v3, 1), b.extract(tf, v3, 2), b.const_f32(0.0))
        r4 = b.mv(tv4, mod, v4)
        return b.glsl(tv3, GLSL_Normalize, b.shuffle(tv3, r4, r4, 0, 1, 2))

    wn = mul3x3(b.load(tv3, in_nrm))
    wt = mul3x3(b.load(tv3, in_tan))
    wb = b.glsl(tv3, GLSL_Cross, wn, wt)
    b.store(out_wn, wn)
    b.store(out_wt, wt)
    b.store(out_wb, wb)
    b.store(out_lp, b.mv(tv4, lmvp, p4))
    b.store(out_uv, b.load(tv2, in_uv))
    b.op(OpReturn)
    return b.build()


def build_courtyard_fs():
    b = SpirvBuilder([CapShader], ExecFragment, [(ModeOriginUpperLeft, [])])
    ti = b.type_int(32, 1)
    tb = b.type_bool()
    tf = b.type_float(32)
    tv2 = b.type_vec(tf, 2)
    tv3 = b.type_vec(tf, 3)
    tv4 = b.type_vec(tf, 4)
    tm4 = b.type_mat(tv4, 4)

    st_scn = b.type_struct([tv4] * 8, block=True, offsets=[i * 16 for i in range(8)])
    ubo_scn = b.global_var(SCUniform, st_scn); b.decorate(ubo_scn, DecDescriptorSet, 0); b.decorate(ubo_scn, DecBinding, 0)

    st_obj = b.type_struct([tm4, tm4, tm4, tv4, tv4], block=True, offsets=[0, 64, 128, 192, 208], mat_members=[0, 1, 2])
    ubo_obj = b.global_var(SCUniform, st_obj); b.decorate(ubo_obj, DecDescriptorSet, 0); b.decorate(ubo_obj, DecBinding, 1)

    s2d = b.type_sampled_image(b.type_image(tf, Dim2D, 0))
    u_diff = b.global_var(SCUniformConstant, s2d); b.decorate(u_diff, DecDescriptorSet, 0); b.decorate(u_diff, DecBinding, 2)
    u_norm = b.global_var(SCUniformConstant, s2d); b.decorate(u_norm, DecDescriptorSet, 0); b.decorate(u_norm, DecBinding, 3)
    u_shad = b.global_var(SCUniformConstant, s2d); b.decorate(u_shad, DecDescriptorSet, 0); b.decorate(u_shad, DecBinding, 4)

    in_wp = b.global_var(SCInput, tv3, in_iface=True); b.decorate(in_wp, DecLocation, 0)
    in_wn = b.global_var(SCInput, tv3, in_iface=True); b.decorate(in_wn, DecLocation, 1)
    in_wt = b.global_var(SCInput, tv3, in_iface=True); b.decorate(in_wt, DecLocation, 2)
    in_wb = b.global_var(SCInput, tv3, in_iface=True); b.decorate(in_wb, DecLocation, 3)
    in_lp = b.global_var(SCInput, tv4, in_iface=True); b.decorate(in_lp, DecLocation, 4)
    in_uv = b.global_var(SCInput, tv2, in_iface=True); b.decorate(in_uv, DecLocation, 5)
    out_col = b.global_var(SCOutput, tv4, in_iface=True); b.decorate(out_col, DecLocation, 0)

    b.start_block()
    def scn4(idx):
        return b.load(tv4, b.access(b.type_ptr(SCUniform, tv4), ubo_scn, b.const_i32(idx)))
    def obj4(idx):
        return b.load(tv4, b.access(b.type_ptr(SCUniform, tv4), ubo_obj, b.const_i32(idx)))

    camPosFog = scn4(0); sunDir4 = scn4(1); sunCol4 = scn4(2)
    pt0Pos4 = scn4(3); pt0Col4 = scn4(4); pt1Pos4 = scn4(5); pt1Col4 = scn4(6); fogCol4 = scn4(7)
    matParam = obj4(3); tintEmis = obj4(4)

    uv = b.load(tv2, in_uv)
    albTex4 = b.sample(tv4, b.load(s2d, u_diff), uv)
    alb = b.fmul(tv3, b.shuffle(tv3, albTex4, albTex4, 0, 1, 2), b.shuffle(tv3, tintEmis, tintEmis, 0, 1, 2))
    n4 = b.sample(tv4, b.load(s2d, u_norm), uv)
    nxy = b.fsub(tv2, b.vscale(tv2, b.shuffle(tv2, n4, n4, 0, 1), b.const_f32(2.0)), b.const_vec2f(1.0, 1.0))
    nz = b.glsl(tf, GLSL_Sqrt, b.glsl(tf, GLSL_FClamp, b.fsub(tf, b.const_f32(1.0), b.dot(nxy, nxy)), b.const_f32(0.0), b.const_f32(1.0)))
    wn = b.load(tv3, in_wn); wt = b.load(tv3, in_wt); wb = b.load(tv3, in_wb)
    N = b.glsl(tv3, GLSL_Normalize, b.fadd(tv3, b.fadd(tv3, b.vscale(tv3, wt, b.extract(tf, nxy, 0)), b.vscale(tv3, wb, b.extract(tf, nxy, 1))), b.vscale(tv3, wn, nz)))
    wp = b.load(tv3, in_wp)
    camPos = b.shuffle(tv3, camPosFog, camPosFog, 0, 1, 2)
    camVec = b.fsub(tv3, camPos, wp)
    V = b.glsl(tv3, GLSL_Normalize, camVec)

    rough = b.glsl(tf, GLSL_FClamp, b.extract(tf, matParam, 0), b.const_f32(0.12), b.const_f32(0.96))
    metal = b.extract(tf, matParam, 1)
    shininess = b.glsl(tf, GLSL_FMix, b.const_f32(72.0), b.const_f32(8.0), rough)
    diffCol = b.vscale(tv3, alb, b.fsub(tf, b.const_f32(1.0), b.fmul(tf, b.const_f32(0.85), metal)))
    specCol = b.glsl(tv3, GLSL_FMix, b.const_vec3f(0.04, 0.04, 0.04), alb, b.compose(tv3, metal, metal, metal))

    Ls = b.glsl(tv3, GLSL_Normalize, b.shuffle(tv3, sunDir4, sunDir4, 0, 1, 2))
    ndotlS = b.glsl(tf, GLSL_FClamp, b.dot(N, Ls), b.const_f32(0.0), b.const_f32(1.0))

    # Inline branchless 2x2 PCF shadow evaluation
    lp = b.load(tv4, in_lp)
    lpw = b.glsl(tf, GLSL_FMax, b.const_f32(1e-4), b.extract(tf, lp, 3))
    ndc = b.vscale(tv3, b.shuffle(tv3, lp, lp, 0, 1, 2), b.fdiv(tf, b.const_f32(1.0), lpw))
    ndc_xy = b.shuffle(tv2, ndc, ndc, 0, 1)
    suv = b.fadd(tv2, b.vscale(tv2, ndc_xy, b.const_f32(0.5)), b.const_vec2f(0.5, 0.5))
    su = b.extract(tf, suv, 0); sv = b.extract(tf, suv, 1); ndcz = b.extract(tf, ndc, 2)
    bias = b.glsl(tf, GLSL_FMax, b.const_f32(0.0015), b.fmul(tf, b.const_f32(0.005), b.fsub(tf, b.const_f32(1.0), ndotlS)))
    dRef = b.fsub(tf, ndcz, bias)
    o = b.fdiv(tf, b.const_f32(1.25), b.glsl(tf, GLSL_FMax, b.const_f32(256.0), b.extract(tf, matParam, 2)))
    sh_simg = b.load(s2d, u_shad)
    s_sum = b.const_f32(0.0)
    for ox, oy in [(-1.0, -1.0), (1.0, -1.0), (-1.0, 1.0), (1.0, 1.0)]:
        offv = b.const_vec2f(ox, oy)
        c = b.fadd(tv2, suv, b.vscale(tv2, offv, o))
        d = b.extract(tf, b.sample_lod(tv4, sh_simg, c, b.const_f32(0.0)), 0)
        cmp_ok = b.new_id(); b.op(OpFOrdGreaterThanEqual, tb, cmp_ok, d, dRef)
        s_sum = b.fadd(tf, s_sum, b.select(tf, cmp_ok, b.const_f32(1.0), b.const_f32(0.0)))
    pcf = b.fmul(tf, b.const_f32(0.25), s_sum)

    # Check bounds & shadowEnabled
    def in_01(val):
        ge0 = b.new_id(); b.op(OpFOrdGreaterThanEqual, tb, ge0, val, b.const_f32(0.0))
        le1 = b.new_id(); b.op(OpFOrdLessThanEqual, tb, le1, val, b.const_f32(1.0))
        ok = b.new_id(); b.op(OpLogicalAnd, tb, ok, ge0, le1)
        return ok
    in_b = b.new_id(); b.op(OpLogicalAnd, tb, in_b, in_01(su), in_01(sv))
    in_bz = b.new_id(); b.op(OpLogicalAnd, tb, in_bz, in_b, in_01(ndcz))
    sh_en = b.new_id(); b.op(OpFOrdGreaterThanEqual, tb, sh_en, b.extract(tf, matParam, 3), b.const_f32(0.5))
    sh_active = b.new_id(); b.op(OpLogicalAnd, tb, sh_active, in_bz, sh_en)
    shadow = b.select(tf, sh_active, pcf, b.const_f32(1.0))

    Hs = b.glsl(tv3, GLSL_Normalize, b.fadd(tv3, Ls, V))
    specS = b.fmul(tf, b.glsl(tf, GLSL_Pow, b.glsl(tf, GLSL_FClamp, b.dot(N, Hs), b.const_f32(0.0), b.const_f32(1.0)), shininess),
                   b.glsl(tf, GLSL_FMix, b.const_f32(0.85), b.const_f32(0.12), rough))
    lit = b.vscale(tv3,
                   b.fmul(tv3,
                          b.fadd(tv3, b.vscale(tv3, diffCol, ndotlS), b.vscale(tv3, specCol, specS)),
                          b.shuffle(tv3, sunCol4, sunCol4, 0, 1, 2)),
                   shadow)

    def add_pt(pos4, col4, att_k):
        d = b.fsub(tv3, b.shuffle(tv3, pos4, pos4, 0, 1, 2), wp)
        att = b.fdiv(tf, b.const_f32(1.0), b.fadd(tf, b.const_f32(1.0), b.fmul(tf, b.const_f32(att_k), b.dot(d, d))))
        Lp = b.glsl(tv3, GLSL_Normalize, d)
        ndl = b.glsl(tf, GLSL_FClamp, b.dot(N, Lp), b.const_f32(0.0), b.const_f32(1.0))
        Hp = b.glsl(tv3, GLSL_Normalize, b.fadd(tv3, Lp, V))
        sp = b.fmul(tf, b.glsl(tf, GLSL_Pow, b.glsl(tf, GLSL_FClamp, b.dot(N, Hp), b.const_f32(0.0), b.const_f32(1.0)), shininess),
                    b.glsl(tf, GLSL_FMix, b.const_f32(0.70), b.const_f32(0.10), rough))
        contrib = b.vscale(tv3,
                           b.fmul(tv3,
                                  b.fadd(tv3, b.vscale(tv3, diffCol, ndl), b.vscale(tv3, specCol, sp)),
                                  b.shuffle(tv3, col4, col4, 0, 1, 2)),
                           att)
        return contrib

    lit = b.fadd(tv3, lit, add_pt(pt0Pos4, pt0Col4, 0.18))
    lit = b.fadd(tv3, lit, add_pt(pt1Pos4, pt1Col4, 0.22))

    hemi = b.fadd(tf, b.const_f32(0.5), b.fmul(tf, b.const_f32(0.5), b.extract(tf, N, 1)))
    hemiCol = b.glsl(tv3, GLSL_FMix, b.const_vec3f(0.06, 0.07, 0.10), b.const_vec3f(0.18, 0.20, 0.25), b.compose(tv3, hemi, hemi, hemi))
    lit = b.fadd(tv3, lit, b.fmul(tv3, diffCol, hemiCol))

    emis = b.extract(tf, tintEmis, 3)
    albB = b.extract(tf, alb, 2); albR = b.extract(tf, alb, 0)
    runeGlow = b.fmul(tf, b.glsl(tf, GLSL_FClamp, b.fmul(tf, b.fsub(tf, albB, albR), b.const_f32(1.8)), b.const_f32(0.0), b.const_f32(1.0)), emis)
    glowGain = b.fadd(tf, b.fmul(tf, runeGlow, b.const_f32(1.45)), b.fmul(tf, b.glsl(tf, GLSL_FMax, b.const_f32(0.0), b.fsub(tf, emis, b.const_f32(0.9))), b.const_f32(0.5)))
    lit = b.fadd(tv3, lit, b.vscale(tv3, alb, glowGain))

    dist = b.glsl(tf, GLSL_Length, camVec)
    fogDens = b.extract(tf, camPosFog, 3)
    fogT = b.glsl(tf, GLSL_FClamp,
                  b.fsub(tf, b.const_f32(1.0), b.glsl(tf, GLSL_Exp, b.fneg(tf, b.glsl(tf, GLSL_Pow, b.fmul(tf, dist, fogDens), b.const_f32(1.4))))),
                  b.const_f32(0.0), b.const_f32(1.0))
    lit = b.glsl(tv3, GLSL_FMix, lit, b.shuffle(tv3, fogCol4, fogCol4, 0, 1, 2), b.compose(tv3, fogT, fogT, fogT))
    cl = b.glsl(tv3, GLSL_FClamp, lit, b.const_vec3f(0.0, 0.0, 0.0), b.const_vec3f(1.0, 1.0, 1.0))
    b.store(out_col, b.compose(tv4, b.extract(tf, cl, 0), b.extract(tf, cl, 1), b.extract(tf, cl, 2), b.const_f32(1.0)))
    b.op(OpReturn)
    return b.build()


SHADERS = [
    ("kSpvVerifyVS", "verify.vert", build_verify_vs),
    ("kSpvVerifyFS", "verify.frag", build_verify_fs),
    ("kSpvPpDrawParamsVS", "pp_draw_params.vert", build_pp_draw_params_vs),
    ("kSpvPpColorVS", "pp_color.vert", build_pp_color_vs),
    ("kSpvPpColorFS", "pp_color.frag", build_pp_color_fs),
    ("kSpvPpPosUboVS", "pp_pos_ubo.vert", build_pp_pos_ubo_vs),
    ("kSpvPpBorderVS", "pp_border.vert", build_pp_border_vs),
    ("kSpvPpBorderFS", "pp_border.frag", build_pp_border_fs),
    ("kSpvPpGsLayersVS", "pp_gs_layers.vert", build_pp_gs_layers_vs),
    ("kSpvPpGsLayersGS", "pp_gs_layers.geom", build_pp_gs_layers_gs),
    ("kSpvPpGsLayersFS", "pp_gs_layers.frag", build_pp_gs_layers_fs),
    ("kSpvPpTessVS", "pp_tess.vert", build_pp_tess_vs),
    ("kSpvPpTessTCS", "pp_tess.tesc", build_pp_tess_tcs),
    ("kSpvPpTessTES", "pp_tess.tese", build_pp_tess_tes),
    ("kSpvPpTessFS", "pp_tess.frag", build_pp_tess_fs),
    ("kSpvCubeVS", "cube.vert", build_cube_vs),
    ("kSpvCubeFS", "cube.frag", build_cube_fs),
    ("kSpvCourtyardShadowVS", "courtyard_shadow.vert", build_courtyard_shadow_vs),
    ("kSpvCourtyardShadowFS", "courtyard_shadow.frag", build_courtyard_shadow_fs),
    ("kSpvCourtyardVS", "courtyard.vert", build_courtyard_vs),
    ("kSpvCourtyardFS", "courtyard.frag", build_courtyard_fs),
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
        "// bcn_vk_spirv.hpp — Precompiled SPIR-V 1.0 shader modules for Vulkan verification & 3D scene",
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
