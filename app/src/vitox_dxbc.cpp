// Vitox SM 5.1 mode (Xbox One family, EXPERIMENT): the console's D3D12 has no DXIL (Shader Model 5.1 only), so Dozen
// hands each SPIR-V stage to this hook instead of nir_to_dxil: SPIRV-Cross -> HLSL (SM 5.1, Dozen's register layout)
// -> D3DCompile (packaged d3dcompiler_47.dll) -> DXBC.
#include "vitox_dxbc.h"

#include "common.h"

#include <windows.h>
#include <d3dcompiler.h>

#include <spirv_hlsl.hpp>
#include <set>
#include <map>
#include <vector>
#include <cstdio>

#include <algorithm>
#include <atomic>
#include <thread>
#include <chrono>
#include <cmath>
#include <cctype>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <string>
#include <vector>


namespace vitox {
namespace {

// DXBC linkage: FXC gives signature registers in struct order and SPIRV-Cross declares built-ins after the locations, so a
// pixel shader reading gl_FragCoord would put SV_Position at a different register than the vertex shader wrote it
// (D3D12 then rejects the pair with E_INVALIDARG). Put SV_Position first on both sides; a pixel shader with inputs but
// no SV_Position gets an unused one so its other inputs keep the vertex shader's registers.
// 0.5.0.44 (One X, Catherine's washed-out characters): Vita3K packs two f16 values into one f32 register, so many shader
// constants are f32 DENORMALS (e.g. 2.2958874e-41f = bits 0x00004000 = halves (2.0, 0.0)). SPIRV-Cross prints them as
// decimal literals and FXC flushes denormal literals to 0, which zeroes material/lighting constants. Dozen's DXIL path
// keeps the bits. Rewrite every denormal float literal as asfloat(0x...u) (a leading unary minus folds into the bits).
static unsigned vitox_exact_denormal_literals(std::string &h) {
    std::string out;
    out.reserve(h.size() + 256);
    unsigned n = 0;
    const auto ident = [](char c) { return std::isalnum(static_cast<unsigned char>(c)) || c == '_' || c == '.'; };
    size_t i = 0;
    while (i < h.size()) {
        const char c = h[i];
        if (std::isdigit(static_cast<unsigned char>(c)) && (i == 0 || !ident(h[i - 1]))) {
            size_t j = i;
            while (j < h.size() && std::isdigit(static_cast<unsigned char>(h[j])))
                j++;
            bool is_float = false;
            if (j < h.size() && h[j] == '.') {
                is_float = true;
                j++;
                while (j < h.size() && std::isdigit(static_cast<unsigned char>(h[j])))
                    j++;
            }
            if (j < h.size() && (h[j] == 'e' || h[j] == 'E')) {
                size_t k = j + 1;
                if (k < h.size() && (h[k] == '-' || h[k] == '+'))
                    k++;
                if (k < h.size() && std::isdigit(static_cast<unsigned char>(h[k]))) {
                    is_float = true;
                    j = k;
                    while (j < h.size() && std::isdigit(static_cast<unsigned char>(h[j])))
                        j++;
                }
            }
            if (is_float && j < h.size() && h[j] == 'f') {
                const std::string lit = h.substr(i, j - i);
                const float v = std::strtof(lit.c_str(), nullptr);
                if (v != 0.0f && std::fabs(v) < 1.17549435e-38f) {
                    uint32_t bits;
                    std::memcpy(&bits, &v, 4);
                    // unary minus right before the literal (after '(' ',' '=' '?' ':' or an operator): fold it into the sign bit
                    size_t m = out.size();
                    while (m > 0 && out[m - 1] == ' ')
                        m--;
                    if (m > 0 && out[m - 1] == '-') {
                        size_t p = m - 1;
                        while (p > 0 && out[p - 1] == ' ')
                            p--;
                        const char before = p > 0 ? out[p - 1] : '(';
                        if (std::strchr("(,=?:+-*/<>&|!{[", before)) {
                            out.resize(m - 1);
                            bits ^= 0x80000000u;
                        }
                    }
                    char buf[40];
                    std::snprintf(buf, sizeof(buf), "asfloat(0x%08Xu)", bits);
                    out += buf;
                    n++;
                    i = j + 1;
                    continue;
                }
            }
            out.append(h, i, j - i);
            i = j;
            continue;
        }
        out += c;
        i++;
    }
    h.swap(out);
    return n;
}

static void vitox_position_first(std::string &hlsl, const char *struct_name, bool add_if_missing) {
    const std::string head = std::string("struct ") + struct_name + "\n{\n";
    const size_t s = hlsl.find(head);
    if (s == std::string::npos)
        return;
    const size_t body = s + head.size();
    const size_t end = hlsl.find("};", body);
    if (end == std::string::npos)
        return;
    const size_t pos = hlsl.find(": SV_Position;", body);
    if (pos != std::string::npos && pos < end) {
        const size_t ls = hlsl.rfind('\n', pos) + 1;
        const size_t le = hlsl.find('\n', pos) + 1;
        const std::string line = hlsl.substr(ls, le - ls);
        hlsl.erase(ls, le - ls);
        hlsl.insert(body, line);
    } else if (add_if_missing) {
        hlsl.insert(body, "    float4 vx_unused_position : SV_Position;\n");
    }
}


// Mirrors VkSpecializationMapEntry / VkSpecializationInfo (same layout)
struct SpecEntry {
    uint32_t constantID;
    uint32_t offset;
    size_t size;
};
struct VkSpecInfo {
    uint32_t mapEntryCount;
    const SpecEntry *pMapEntries;
    size_t dataSize;
    const void *pData;
};

// Must match struct vitox_dxbc_request in Vitox-M6 mesa src/microsoft/vulkan/dzn_private.h (MAX_SETS = 8 there;
// 0.5.0.6-0.5.0.22 wrongly used 4, which shifted every field after base_reg). abi_size guards the layout.
constexpr uint32_t kMaxSets = 8;
struct DxbcRequest {
    uint32_t abi_size;
    const uint32_t *spirv;
    size_t spirv_size;
    const char *entry;
    uint32_t stage; // mesa_shader_stage: 0 VS, 1 HS, 2 DS, 3 GS, 4 PS, 5 CS
    const VkSpecInfo *spec;
    uint32_t set_count;
    const uint32_t *base_reg[kMaxSets];
    uint32_t binding_count[kMaxSets];
    uint32_t push_constant_space;
    uint32_t sysval_space;
    bool flip_y;
    int32_t vs_input_semantic[32];
    const uint32_t *next_spirv; // last pre-raster stage: the fragment shader (output/input linkage)
    size_t next_spirv_size;
    const char *next_entry;
    bool flip_y_conditional;
};

using PFN_D3DCompile = HRESULT(WINAPI *)(LPCVOID, SIZE_T, LPCSTR, const D3D_SHADER_MACRO *, ID3DInclude *, LPCSTR, LPCSTR, UINT, UINT,
    ID3DBlob **, ID3DBlob **);
PFN_D3DCompile g_compile = nullptr;
std::atomic<unsigned long> g_ok{ 0 }, g_fail{ 0 }, g_skipopt_fallbacks{ 0 };


// ---- 0.5.0.30 DXBC disk cache (One X load times) ----
// FXC costs ~1 s per shader on the Xbox One X, and Dozen's own pipeline cache is thrown away whenever Dozen is rebuilt.
// This cache is keyed by everything the output depends on: the request's inputs plus kBridgeVersion, which MUST be
// bumped whenever the SPIR-V -> HLSL -> DXBC translation changes (SPIRV-Cross options, HLSL fix-ups, FXC flags).
constexpr const char *kBridgeVersion = "vitox-dxbc-bridge-2b spirv-cross-hlsl51 fxc-skipopt posfirst flipcond exact-denormals";
struct Hash128 {
    uint64_t a = 1469598103934665603ull, b = 0x9E3779B97F4A7C15ull;
    void add(const void *p, size_t n) {
        const auto *c = static_cast<const uint8_t *>(p);
        for (size_t i = 0; i < n; ++i) {
            a = (a ^ c[i]) * 1099511628211ull;
            b = (b ^ c[i]) * 0x100000001B3ull;
            b ^= b >> 29;
        }
        add_len(n);
    }
    void add_len(size_t n) { // length-prefix every field so field boundaries are part of the key
        for (int i = 0; i < 8; ++i) {
            a = (a ^ ((n >> (8 * i)) & 0xFF)) * 1099511628211ull;
            b = (b ^ (((n >> (8 * i)) & 0xFF) + 0x5A)) * 0x100000001B3ull;
        }
    }
    void add_str(const char *s) { add(s ? s : "", s ? std::strlen(s) : 0); }
    template <typename T> void add_val(const T &v) { add(&v, sizeof(v)); }
};
std::wstring cache_dir() {
    static const std::wstring dir = [] {
        wchar_t ls[1024] = {};
        if (!GetEnvironmentVariableW(L"VITOX_LOCALSTATE", ls, 1024))
            return std::wstring();
        std::wstring d = std::wstring(ls) + L"\\dxbc-cache";
        CreateDirectoryW(d.c_str(), nullptr);
        return d;
    }();
    return dir;
}
std::wstring cache_path(const DxbcRequest *rq) {
    const std::wstring dir = cache_dir();
    if (dir.empty())
        return {};
    Hash128 h;
    h.add_str(kBridgeVersion);
    h.add(rq->spirv, rq->spirv_size);
    h.add_str(rq->entry);
    h.add_val(rq->stage);
    if (rq->spec) {
        h.add_val(rq->spec->mapEntryCount);
        for (uint32_t i = 0; i < rq->spec->mapEntryCount; ++i) {
            h.add_val(rq->spec->pMapEntries[i].constantID);
            h.add_val(rq->spec->pMapEntries[i].offset);
            h.add_val(rq->spec->pMapEntries[i].size);
        }
        h.add(rq->spec->pData, rq->spec->pData ? rq->spec->dataSize : 0);
    } else {
        h.add_len(0xFFFFFFFF);
    }
    h.add_val(rq->set_count);
    for (uint32_t i = 0; i < kMaxSets; ++i) {
        const uint32_t n = i < rq->set_count ? rq->binding_count[i] : 0;
        h.add_val(n);
        h.add(rq->base_reg[i], rq->base_reg[i] ? n * sizeof(uint32_t) : 0);
    }
    h.add_val(rq->push_constant_space);
    h.add_val(rq->sysval_space);
    h.add_val(rq->flip_y);
    h.add_val(rq->flip_y_conditional);
    h.add(rq->vs_input_semantic, sizeof(rq->vs_input_semantic));
    h.add(rq->next_spirv, rq->next_spirv ? rq->next_spirv_size : 0);
    h.add_str(rq->next_entry);
    wchar_t name[64];
    swprintf(name, 64, L"\\%016llx%016llx.dxbc", static_cast<unsigned long long>(h.a), static_cast<unsigned long long>(h.b));
    return dir + name;
}
bool cache_load(const std::wstring &path, void **blob, size_t *size) {
    HANDLE f = CreateFile2(path.c_str(), GENERIC_READ, FILE_SHARE_READ, OPEN_EXISTING, nullptr);
    if (f == INVALID_HANDLE_VALUE)
        return false;
    LARGE_INTEGER sz{};
    bool ok = GetFileSizeEx(f, &sz) && sz.QuadPart > 20 && sz.QuadPart < (16 << 20);
    void *p = ok ? std::malloc(static_cast<size_t>(sz.QuadPart)) : nullptr;
    DWORD got = 0;
    ok = p && ReadFile(f, p, static_cast<DWORD>(sz.QuadPart), &got, nullptr) && got == sz.QuadPart && std::memcmp(p, "DXBC", 4) == 0;
    CloseHandle(f);
    if (!ok) {
        std::free(p);
        return false;
    }
    *blob = p;
    *size = static_cast<size_t>(sz.QuadPart);
    return true;
}
void cache_store(const std::wstring &path, const void *blob, size_t size) {
    const std::wstring tmp = path + L".tmp" + std::to_wstring(GetCurrentThreadId());
    HANDLE f = CreateFile2(tmp.c_str(), GENERIC_WRITE, 0, CREATE_ALWAYS, nullptr);
    if (f == INVALID_HANDLE_VALUE)
        return;
    DWORD put = 0;
    const bool ok = WriteFile(f, blob, static_cast<DWORD>(size), &put, nullptr) && put == size;
    CloseHandle(f);
    if (!ok || !MoveFileExW(tmp.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING))
        DeleteFileW(tmp.c_str());
}
std::atomic<unsigned long> g_cache_hits{ 0 }, g_cache_stores{ 0 };

void copy_err(char *err, size_t n, const std::string &s) {
    if (!err || !n)
        return;
    const size_t k = std::min(n - 1, s.size());
    std::memcpy(err, s.data(), k);
    err[k] = 0;
}

spv::ExecutionModel model_for(uint32_t stage) {
    switch (stage) {
    case 0: return spv::ExecutionModelVertex;
    case 1: return spv::ExecutionModelTessellationControl;
    case 2: return spv::ExecutionModelTessellationEvaluation;
    case 3: return spv::ExecutionModelGeometry;
    case 4: return spv::ExecutionModelFragment;
    default: return spv::ExecutionModelGLCompute;
    }
}

const char *target_for(uint32_t stage) {
    switch (stage) {
    case 0: return "vs_5_1";
    case 1: return "hs_5_1";
    case 2: return "ds_5_1";
    case 3: return "gs_5_1";
    case 4: return "ps_5_1";
    default: return "cs_5_1";
    }
}

int compile(const DxbcRequest *rq, void **blob, size_t *size, char *err, size_t err_size) {
    *blob = nullptr;
    *size = 0;
    if (!g_compile) {
        copy_err(err, err_size, "d3dcompiler_47.dll not loaded");
        return 0;
    }
    if (rq->abi_size != sizeof(DxbcRequest)) {
        copy_err(err, err_size, "request layout mismatch: Dozen " + std::to_string(rq->abi_size) + " B, app " + std::to_string(sizeof(DxbcRequest)) + " B");
        g_fail++;
        return 0;
    }
    const std::wstring cpath = cache_path(rq);
    if (!cpath.empty() && cache_load(cpath, blob, size)) {
        const unsigned long h = ++g_cache_hits;
        if (h <= 3 || (h % 100) == 0)
            log_line(Log::Lifecycle, "vitox-dxbc: disk cache hit #%lu (%zu B)", h, *size);
        return 1;
    }
    std::string hlsl;
    try {
        spirv_cross::CompilerHLSL c(rq->spirv, rq->spirv_size / 4);
        const spv::ExecutionModel model = model_for(rq->stage);
        c.set_entry_point(rq->entry, model);

        spirv_cross::CompilerHLSL::Options ho;
        ho.shader_model = 51;
        ho.force_storage_buffer_as_uav = false; // read-only SSBOs -> SRV (Dozen's alt descriptor at the same register); writable -> UAV
        ho.nonwritable_uav_texture_as_srv = true; // ... and declared read-only images as SRVs
        ho.point_size_compat = true;
        ho.point_coord_compat = true;
        c.set_hlsl_options(ho);
        auto co = c.get_common_options();
        co.vertex.flip_vert_y = rq->flip_y; // Dozen's yz-flip (Vulkan y-down -> D3D y-up)
        c.set_common_options(co);

        // Specialization constants (32-bit scalars, incl. VkBool32)
        if (rq->spec && rq->spec->mapEntryCount) {
            for (const auto &sc : c.get_specialization_constants()) {
                for (uint32_t i = 0; i < rq->spec->mapEntryCount; i++) {
                    const auto &me = rq->spec->pMapEntries[i];
                    if (me.constantID != sc.constant_id || me.offset + me.size > rq->spec->dataSize)
                        continue;
                    uint32_t v = 0;
                    std::memcpy(&v, static_cast<const uint8_t *>(rq->spec->pData) + me.offset, std::min<size_t>(me.size, 4));
                    c.get_constant(sc.id).m.c[0].r[0].u32 = v;
                }
            }
        }

        // Dozen's layout: register space = descriptor set, register = base_reg[set][binding] (same number for t/s/u/b)
        const auto res = c.get_shader_resources();
        const bool dbg = g_ok.load() + g_fail.load() < 12; // 0.5.0.24 DIAGNOSTIC: binding map of the first shaders
        if (dbg) {
            std::fprintf(stderr, "[vitox-dxbc-map] %s: set_count=%u counts", target_for(rq->stage), rq->set_count);
            for (uint32_t i = 0; i < rq->set_count && i < kMaxSets; i++)
                std::fprintf(stderr, " %u", rq->binding_count[i]);
            std::fprintf(stderr, "\n");
        }
        auto bind = [&](const spirv_cross::SmallVector<spirv_cross::Resource> &list) {
            for (const auto &r : list) {
                const uint32_t set = c.get_decoration(r.id, spv::DecorationDescriptorSet);
                const uint32_t b = c.get_decoration(r.id, spv::DecorationBinding);
                const bool ok = !(set >= rq->set_count || set >= kMaxSets || b >= rq->binding_count[set] || !rq->base_reg[set]);
                if (dbg)
                    std::fprintf(stderr, "[vitox-dxbc-map]   '%s' set %u binding %u -> %s%u\n", r.name.c_str(), set, b,
                        ok ? "reg " : "UNMAPPED ", ok ? rq->base_reg[set][b] : 0u);
                if (!ok)
                    continue;
                spirv_cross::HLSLResourceBinding hb;
                hb.stage = model;
                hb.desc_set = set;
                hb.binding = b;
                const uint32_t reg = rq->base_reg[set][b];
                // HLSLResourceBinding::Binding is { register_space, register_binding } (0.5.0.6-0.5.0.24 had them swapped)
                for (auto *bd : { &hb.cbv, &hb.uav, &hb.srv, &hb.sampler }) {
                    bd->register_space = set;
                    bd->register_binding = reg;
                }
                c.add_hlsl_resource_binding(hb);
            }
        };
        bind(res.uniform_buffers);
        bind(res.storage_buffers);
        bind(res.sampled_images);
        bind(res.separate_images);
        bind(res.separate_samplers);
        bind(res.storage_images);
        if (!res.push_constant_buffers.empty()) {
            spirv_cross::HLSLResourceBinding hb;
            hb.stage = model;
            hb.desc_set = spirv_cross::ResourceBindingPushConstantDescriptorSet;
            hb.binding = spirv_cross::ResourceBindingPushConstantBinding;
            hb.cbv.register_space = rq->push_constant_space;
            hb.cbv.register_binding = 0;
            c.add_hlsl_resource_binding(hb);
        }
        c.set_hlsl_aux_buffer_binding(spirv_cross::HLSL_AUX_BINDING_BASE_VERTEX_INSTANCE, 0, rq->sysval_space);
        if (rq->stage == 0) {
            for (uint32_t loc = 0; loc < 32; loc++) {
                if (rq->vs_input_semantic[loc] < 0)
                    continue;
                spirv_cross::HLSLVertexAttributeRemap rm;
                rm.location = loc;
                rm.semantic = "TEXCOORD" + std::to_string(rq->vs_input_semantic[loc]);
                c.add_vertex_attribute_remap(rm);
            }
        }
        // DXBC linkage: D3D12 rejects a VS/PS pair whose signatures do not line up register for register, and FXC
        // assigns registers in location order. Stages are compiled one by one (Dozen's DXIL path links them), and
        // SPIRV-Cross's HLSL backend ignores output masks, so renumber locations the same way on both sides:
        // the fragment shader's inputs (sorted) become 0..k-1; the pre-raster stage's outputs that it consumes get the
        // same numbers, unconsumed outputs follow. Semantics (TEXCOORD<location>) and registers then match.
        auto loc_count = [](spirv_cross::Compiler &cc, uint32_t type_id) {
            const auto &t = cc.get_type(type_id);
            uint32_t n = std::max<uint32_t>(1u, t.columns);
            for (uint32_t d : t.array)
                n *= std::max<uint32_t>(1u, d);
            return n;
        };
        auto sorted_locations = [](spirv_cross::Compiler &cc, const spirv_cross::SmallVector<spirv_cross::Resource> &list) {
            std::vector<std::pair<uint32_t, spirv_cross::Resource>> v;
            for (const auto &r : list)
                if (cc.has_decoration(r.id, spv::DecorationLocation))
                    v.emplace_back(cc.get_decoration(r.id, spv::DecorationLocation), r);
            std::stable_sort(v.begin(), v.end(), [](const auto &x, const auto &y) { return x.first < y.first; });
            return v;
        };
        if (rq->stage == 4) {
            uint32_t next = 0;
            for (auto &[loc, r] : sorted_locations(c, res.stage_inputs)) {
                c.set_decoration(r.id, spv::DecorationLocation, next);
                next += loc_count(c, r.type_id);
            }
        } else if (rq->next_spirv && rq->next_spirv_size >= 20) {
            spirv_cross::Compiler fs(rq->next_spirv, rq->next_spirv_size / 4);
            fs.set_entry_point(rq->next_entry ? rq->next_entry : "main", spv::ExecutionModelFragment);
            std::map<uint32_t, uint32_t> fs_map; // fragment input location -> renumbered location
            uint32_t next = 0;
            for (auto &[loc, r] : sorted_locations(fs, fs.get_shader_resources().stage_inputs)) {
                fs_map[loc] = next;
                next += loc_count(fs, r.type_id);
            }
            auto outs = sorted_locations(c, res.stage_outputs);
            for (auto &[loc, r] : outs) {
                auto it = fs_map.find(loc);
                if (it != fs_map.end())
                    c.set_decoration(r.id, spv::DecorationLocation, it->second);
            }
            for (auto &[loc, r] : outs) {
                if (fs_map.count(loc))
                    continue;
                c.set_decoration(r.id, spv::DecorationLocation, next);
                next += loc_count(c, r.type_id);
            }
        }
        hlsl = c.compile();
        if (rq->flip_y && rq->flip_y_conditional) {
            // Dozen flips Y only for viewports whose yz_flip_mask bit is set (sysvals: first_vertex, base_instance,
            // is_indexed_draw, yz_flip_mask); SPIRV-Cross can only flip always, so make its flip conditional.
            const std::string flip = "gl_Position.y = -gl_Position.y;";
            size_t at = hlsl.find(flip);
            if (at != std::string::npos) {
                hlsl.replace(at, flip.size(), "if (vx_yz_flip_mask & 1u) gl_Position.y = -gl_Position.y;");
                const std::string vi = "int SPIRV_Cross_BaseInstance;";
                const size_t vat = hlsl.find(vi);
                if (vat != std::string::npos)
                    hlsl.insert(vat + vi.size(), "\n    uint vx_is_indexed_draw;\n    uint vx_yz_flip_mask;");
                else
                    hlsl = "cbuffer VitoxSysvals : register(b0, space" + std::to_string(rq->sysval_space) +
                        ")\n{\n    uint vx_first_vertex;\n    uint vx_base_instance;\n    uint vx_is_indexed_draw;\n    uint vx_yz_flip_mask;\n};\n\n" + hlsl;
            }
        }
    } catch (const std::exception &e) {
        copy_err(err, err_size, std::string("SPIRV-Cross: ") + e.what() + " (spirv " + std::to_string(rq->spirv_size) + " B, next " +
            std::to_string(reinterpret_cast<uintptr_t>(rq->next_spirv)) + "/" + std::to_string(rq->next_spirv_size) + " B, entry " +
            (rq->next_entry ? rq->next_entry : "-") + ")");
        g_fail++;
        return 0;
    }

    if (rq->stage == 4)
        vitox_position_first(hlsl, "SPIRV_Cross_Input", true);
    else
        vitox_position_first(hlsl, "SPIRV_Cross_Output", false);
    vitox_exact_denormal_literals(hlsl);
    ID3DBlob *code = nullptr, *errors = nullptr;
    // 0.5.0.29 (One X load times): FXC's optimizer is most of its time and the console's driver optimizes the DXBC again,
    // so compile unoptimized first; the optimized compile stays as the fallback.
    HRESULT hr = g_compile(hlsl.data(), hlsl.size(), "vitox", nullptr, nullptr, "main", target_for(rq->stage),
        D3DCOMPILE_SKIP_OPTIMIZATION | D3DCOMPILE_ENABLE_UNBOUNDED_DESCRIPTOR_TABLES, 0, &code, &errors);
    if (FAILED(hr) || !code) {
        if (errors)
            errors->Release();
        if (code)
            code->Release();
        errors = code = nullptr;
        g_skipopt_fallbacks++;
        hr = g_compile(hlsl.data(), hlsl.size(), "vitox", nullptr, nullptr, "main", target_for(rq->stage),
            D3DCOMPILE_OPTIMIZATION_LEVEL1 | D3DCOMPILE_ENABLE_UNBOUNDED_DESCRIPTOR_TABLES, 0, &code, &errors);
    }
    if (FAILED(hr) || !code) {
        std::string msg = "D3DCompile hr=" + std::to_string(static_cast<long>(hr));
        if (errors)
            msg += ": " + std::string(static_cast<const char *>(errors->GetBufferPointer()), errors->GetBufferSize());
        if (g_fail.load() < 8) // the first few failing sources go to the log in full
            log_line(Log::Lifecycle, "vitox-dxbc: FAILED %s\n%s\n---- HLSL ----\n%s", target_for(rq->stage), msg.c_str(), hlsl.c_str());
        copy_err(err, err_size, msg);
        if (errors)
            errors->Release();
        if (code)
            code->Release();
        g_fail++;
        return 0;
    }
    if (errors)
        errors->Release();
    *size = code->GetBufferSize();
    *blob = std::malloc(*size);
    if (*blob)
        std::memcpy(*blob, code->GetBufferPointer(), *size);
    code->Release();
    if (*blob && !cpath.empty()) {
        cache_store(cpath, *blob, *size);
        ++g_cache_stores;
    }
    const unsigned long n = ++g_ok;
    if (n <= 3 || (n % 200) == 0)
        log_line(Log::Lifecycle, "vitox-dxbc: %lu shader(s) compiled (%lu failed), last %s %zu B", n, g_fail.load(), target_for(rq->stage), *size);
    return *blob ? 1 : 0;
}

int compile_c(const void *rq, void **blob, size_t *size, char *err, size_t err_size) {
    return compile(static_cast<const DxbcRequest *>(rq), blob, size, err, err_size);
}
void free_c(void *p) { std::free(p); }

} // namespace

static std::atomic<bool> g_active{false};
bool dxbc_active() { return g_active.load(); }



bool dxbc_install() {
    static std::once_flag once;
    static bool ok = false;
    std::call_once(once, [] {
        HMODULE dc = LoadPackagedLibrary(L"d3dcompiler_47.dll", 0);
        if (dc)
            g_compile = reinterpret_cast<PFN_D3DCompile>(GetProcAddress(dc, "D3DCompile"));
        HMODULE dzn = LoadPackagedLibrary(L"vulkan_dzn.dll", 0); // stays loaded: Dozen keeps the hook in a global
        using PFN_set = void (*)(int (*)(const void *, void **, size_t *, char *, size_t), void (*)(void *));
        auto set = dzn ? reinterpret_cast<PFN_set>(GetProcAddress(dzn, "vitox_dzn_set_dxbc_compiler")) : nullptr;
        if (set && g_compile)
            set(compile_c, free_c);
        ok = set && g_compile;
        g_active = ok;
        log_line(Log::Lifecycle, "vitox-dxbc: SM 5.1 shader path %s (d3dcompiler_47 %s, Dozen hook %s)", ok ? "INSTALLED" : "NOT installed",
            g_compile ? "ok" : (dc ? "no D3DCompile" : "not loaded"), set ? "ok" : (dzn ? "missing" : "dzn not loaded"));
    });
    return ok;
}

} // namespace vitox
