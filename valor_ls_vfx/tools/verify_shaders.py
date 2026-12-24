"""
Verifies all GLSL 460 shaders in valor_ls_shaders.c by compiling them to SPIR-V
through MHGURecomp's exact runtime libshaderc_shared.dll.
"""
import ctypes
import os
import re
import sys

DLL_PATH = r"D:\Games\V0.20.0\runtime\libshaderc_shared.dll"
SHADERS_C = r"D:\Games\mhgu_mod_dev\valor_ls_vfx\src\valor_ls_shaders.c"

SHADERC_VERTEX_SHADER = 0
SHADERC_FRAGMENT_SHADER = 1


def extract_c_string_var(src: str, var_name: str) -> str:
    m = re.search(
        rf'static\s+const\s+char\s*\*\s*{re.escape(var_name)}\s*=\s*((?:\s*"(?:\\.|[^"\\])*")+)\s*;',
        src,
        re.S,
    )
    if not m:
        raise RuntimeError(f"Could not find {var_name} in {SHADERS_C}")
    block = m.group(1)
    parts = re.findall(r'"((?:\\.|[^"\\])*)"', block)
    raw = "".join(parts)
    return raw.encode("utf-8").decode("unicode_escape")


def main() -> int:
    if not os.path.exists(DLL_PATH):
        print(f"[ERROR] Missing {DLL_PATH}")
        return 2

    with open(SHADERS_C, "r", encoding="utf-8") as f:
        c_src = f.read()

    vs_src = extract_c_string_var(c_src, "k_valor_vfx_vert_glsl")
    fs_src = extract_c_string_var(c_src, "k_valor_vfx_frag_glsl")
    ef2_snippet = extract_c_string_var(c_src, "k_valor_ef2_character_snippet_glsl")

    # Wrap the EF2 character drop-in snippet in a harness matching gilberta_ef2_shaders.c
    ef2_harness = (
        "#version 460\n"
        "layout(std140, set = 0, binding = 0) uniform SceneUBO {\n"
        "    mat4 u_view_proj;\n"
        "    mat4 u_world_root;\n"
        "    vec4 u_camera_pos;\n"
        "    vec4 u_valor_vfx;\n"
        "};\n"
        "layout(location = 0) in vec3 v_world_pos;\n"
        "layout(location = 1) in vec3 v_world_nrm;\n"
        "layout(location = 2) in vec2 v_uv0;\n"
        "layout(location = 3) in float v_bind_y;\n"
        "layout(location = 0) out vec4 frag_color;\n"
        + ef2_snippet
        + "\nvoid main() {\n"
        "    vec3 col = vec3(0.6, 0.1, 0.1);\n"
        "    col += eval_valor_skirt_lattice(v_uv0, v_bind_y, col, u_camera_pos.w, u_valor_vfx.x);\n"
        "    col += eval_valor_burst_point_light(v_world_pos, normalize(v_world_nrm), v_bind_y, u_valor_vfx.y, u_valor_vfx.z);\n"
        "    frag_color = vec4(col, 1.0);\n"
        "}\n"
    )

    sh = ctypes.CDLL(DLL_PATH)
    sh.shaderc_compiler_initialize.restype = ctypes.c_void_p
    sh.shaderc_compiler_release.argtypes = [ctypes.c_void_p]
    sh.shaderc_compile_options_initialize.restype = ctypes.c_void_p
    sh.shaderc_compile_options_release.argtypes = [ctypes.c_void_p]
    sh.shaderc_compile_into_spv.argtypes = [
        ctypes.c_void_p,
        ctypes.c_char_p,
        ctypes.c_size_t,
        ctypes.c_int,
        ctypes.c_char_p,
        ctypes.c_char_p,
        ctypes.c_void_p,
    ]
    sh.shaderc_compile_into_spv.restype = ctypes.c_void_p
    sh.shaderc_result_get_compilation_status.argtypes = [ctypes.c_void_p]
    sh.shaderc_result_get_compilation_status.restype = ctypes.c_int
    sh.shaderc_result_get_length.argtypes = [ctypes.c_void_p]
    sh.shaderc_result_get_length.restype = ctypes.c_size_t
    sh.shaderc_result_get_error_message.argtypes = [ctypes.c_void_p]
    sh.shaderc_result_get_error_message.restype = ctypes.c_char_p
    sh.shaderc_result_release.argtypes = [ctypes.c_void_p]

    compiler = sh.shaderc_compiler_initialize()
    opts = sh.shaderc_compile_options_initialize()
    tests = [
        ("valor_vfx.vert", vs_src, SHADERC_VERTEX_SHADER),
        ("valor_vfx.frag", fs_src, SHADERC_FRAGMENT_SHADER),
        ("valor_ef2_character_harness.frag", ef2_harness, SHADERC_FRAGMENT_SHADER),
    ]
    ok = True
    try:
        for name, glsl, kind in tests:
            b = glsl.encode("utf-8")
            res = sh.shaderc_compile_into_spv(
                compiler, b, len(b), kind, name.encode("utf-8"), b"main", opts
            )
            status = sh.shaderc_result_get_compilation_status(res)
            spv_len = sh.shaderc_result_get_length(res)
            err = sh.shaderc_result_get_error_message(res)
            err_str = err.decode("utf-8", errors="replace") if err else ""
            sh.shaderc_result_release(res)
            if status != 0 or spv_len == 0:
                print(f"[FAIL] {name}: status={status}\n{err_str}")
                ok = False
            else:
                print(f"[OK] {name}: SPIR-V {spv_len} bytes")
    finally:
        sh.shaderc_compile_options_release(opts)
        sh.shaderc_compiler_release(compiler)

    return 0 if ok else 1


if __name__ == "__main__":
    sys.exit(main())
