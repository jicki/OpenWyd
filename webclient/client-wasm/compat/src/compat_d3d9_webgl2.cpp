#include "compat_internal.h"
#include "OpenWydNativeRenderer.h"

#include <emscripten.h>
#include <emscripten/html5.h>
#include <GLES3/gl3.h>

#ifndef GL_MIN
#define GL_MIN 0x8007
#endif
#ifndef GL_MAX
#define GL_MAX 0x8008
#endif
#ifndef GL_TEXTURE_MAX_ANISOTROPY_EXT
#define GL_TEXTURE_MAX_ANISOTROPY_EXT 0x84FE
#endif
#ifndef GL_MAX_TEXTURE_MAX_ANISOTROPY_EXT
#define GL_MAX_TEXTURE_MAX_ANISOTROPY_EXT 0x84FF
#endif

#include <algorithm>
#include <array>
#include <atomic>
#include <cctype>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <filesystem>
#include <fstream>
#include <limits>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace {
using namespace wyd_compat;

uint64_t g_tex_decode_success = 0;
uint64_t g_tex_decode_fail = 0;
uint64_t g_tex_upload_count = 0;
uint64_t g_tex_draw_count = 0;
uint64_t g_tex_alpha_promoted_opaque = 0;
uint64_t g_optimized_ui_sharpened_textures = 0;
uint64_t g_optimized_ui_sharpened_pixels = 0;
int g_optimized_ui_sharpen_override = -1;
uint64_t g_optimized_ui_hd_textures = 0;
uint64_t g_optimized_ui_hd_source_pixels = 0;
uint64_t g_optimized_ui_hd_physical_pixels = 0;
uint64_t g_optimized_ui_hd_microseconds = 0;
int g_optimized_ui_hd_override = -1;
uint64_t g_optimized_material_hd_textures = 0;
uint64_t g_optimized_material_hd_source_pixels = 0;
uint64_t g_optimized_material_hd_physical_pixels = 0;
uint64_t g_optimized_material_hd_microseconds = 0;
uint64_t g_optimized_material_hd_repeat_x = 0;
uint64_t g_optimized_material_hd_repeat_y = 0;
uint64_t g_optimized_material_hd_model_textures = 0;
uint64_t g_optimized_material_hd_model_source_pixels = 0;
std::vector<std::string> g_optimized_material_hd_samples;
int g_optimized_material_hd_override = -1;
// Every shipped derivative passed the normal-camera A/B gate. The loader is
// still restricted to Optimized + Native WebGL2 and rejects stale source
// identities, so Legacy always renders the untouched official asset.
bool g_optimized_offline_hd_enabled = true;
uint64_t g_optimized_offline_hd_loaded = 0;
uint64_t g_optimized_offline_hd_rejected = 0;
uint64_t g_optimized_offline_hd_source_pixels = 0;
uint64_t g_optimized_offline_hd_physical_pixels = 0;
std::vector<std::string> g_optimized_offline_hd_samples;
std::vector<std::string> g_drawn_texture_paths;
std::unordered_set<std::string> g_drawn_texture_path_seen;
uint64_t g_native_buffer_uploads = 0;
uint64_t g_native_buffer_upload_bytes = 0;
uint64_t g_native_resident_draws = 0;
uint32_t g_native_actor_failure_reason = 0;
char g_native_actor_error[1024]{};
uint64_t g_draw_fvf_xyzrhw = 0;
uint64_t g_draw_fvf_weighted = 0;
uint64_t g_draw_fvf_tex2plus = 0;
uint64_t g_stage1_generated_tci_draws = 0;
uint64_t g_stage1_textransform_draws = 0;
uint64_t g_stage1_tci0_draws = 0;
uint64_t g_stage1_tci1_draws = 0;
uint64_t g_stage1_tci_other_draws = 0;
uint64_t g_decl_draw_calls = 0;
uint64_t g_decl_skinned_draw_calls = 0;
uint64_t g_decl_vertices_total = 0;
uint64_t g_decl_vertices_in_clip = 0;
uint64_t g_decl_rgba_index_order_draws = 0;
uint64_t g_decl_bgra_index_order_draws = 0;
uint64_t g_invalid_indexed_draws = 0;
uint64_t g_invalid_indices_total = 0;
uint64_t g_fvf_3d_vertices_total = 0;
uint64_t g_fvf_3d_vertices_in_clip = 0;
uint64_t g_indexed_compact_draws = 0;
uint64_t g_indexed_compact_source_vertices = 0;
uint64_t g_indexed_compact_vertices_decoded = 0;
uint64_t g_indexed_compact_vertices_saved = 0;
uint64_t g_decl_indexed_compact_draws = 0;
uint64_t g_decl_indexed_compact_source_vertices = 0;
uint64_t g_decl_indexed_compact_vertices_decoded = 0;
uint64_t g_decl_indexed_compact_vertices_saved = 0;
uint64_t g_draw_alpha_test_enabled = 0;
uint64_t g_draw_alpha_test_disabled = 0;
uint64_t g_draw_blend_enabled = 0;
uint64_t g_draw_vegetation_alpha_mask = 0;
uint64_t g_draw_vegetation_alpha_blend = 0;
uint64_t g_draw_vegetation_total = 0;
uint64_t g_draw_depth_test_disabled = 0;
uint64_t g_draw_depth_write_disabled = 0;
uint64_t g_depth_write_guard_forced_draws = 0;
uint64_t g_draw_order_serial = 0;
uint64_t g_draw_order_first_sky = 0;
uint64_t g_draw_order_first_skin = 0;
uint64_t g_draw_order_first_terrain594 = 0;
uint64_t g_draw_order_first_water578 = 0;
uint64_t g_draw_order_first_fvf530 = 0;
uint64_t g_draw_order_first_fvf322 = 0;
uint64_t g_draw_order_count_sky = 0;
uint64_t g_draw_order_count_skin = 0;
uint64_t g_draw_order_count_terrain594 = 0;
uint64_t g_draw_order_count_water578 = 0;
uint64_t g_draw_order_count_fvf530 = 0;
uint64_t g_draw_order_count_fvf322 = 0;
uint64_t g_draw_order_frame_first_sky = 0;
uint64_t g_draw_order_frame_first_skin = 0;
uint64_t g_draw_order_frame_first_terrain594 = 0;
uint64_t g_draw_order_frame_first_water578 = 0;
uint64_t g_draw_order_frame_first_fvf530 = 0;
uint64_t g_draw_order_frame_first_fvf322 = 0;
uint64_t g_draw_order_frame_count_sky = 0;
uint64_t g_draw_order_frame_count_skin = 0;
uint64_t g_draw_order_frame_count_terrain594 = 0;
uint64_t g_draw_order_frame_count_water578 = 0;
uint64_t g_draw_order_frame_count_fvf530 = 0;
uint64_t g_draw_order_frame_count_fvf322 = 0;
uint64_t g_draw_lighting_enabled = 0;
uint64_t g_draw_stage0_color_selectarg1 = 0;
uint64_t g_draw_stage0_color_modulate = 0;
uint64_t g_draw_stage0_alpha_selectarg1 = 0;
uint64_t g_draw_stage0_alpha_modulate = 0;
uint64_t g_draw_cull_none = 0;
uint64_t g_draw_cull_cw = 0;
uint64_t g_draw_cull_ccw = 0;
uint64_t g_cull_mirror_worldview_draws = 0;
uint64_t g_cull_frontface_flipped_draws = 0;
uint64_t g_material_set_calls = 0;
uint64_t g_light_set_calls = 0;
uint64_t g_light_enable_calls = 0;
uint64_t g_lighted_vertices = 0;
uint64_t g_directional_lighted_vertices = 0;
uint64_t g_point_lighted_vertices = 0;
uint64_t g_spot_lighted_vertices = 0;
uint64_t g_specular_lighted_vertices = 0;
uint64_t g_draw_fog_enabled = 0;
uint64_t g_fog_skin_draws = 0;
uint64_t g_draw_wireframe = 0;
uint64_t g_debug_skip_fvf_draws = 0;
uint64_t g_fvf322_draw_primitive_up = 0;
uint64_t g_fvf322_draw_indexed_primitive_up = 0;
uint64_t g_fvf322_draw_indexed_primitive = 0;
uint64_t g_fvf322_with_stage0_texture = 0;
uint64_t g_fvf322_without_stage0_texture = 0;
uint64_t g_fvf322_screenlike_vertices = 0;
uint64_t g_fvf322_screenlike_draws = 0;
uint64_t g_fvf322_screenlike_replay_draws = 0;
uint64_t g_fvf322_requested_depth_write_enabled = 0;
uint64_t g_fvf322_requested_depth_write_disabled = 0;
uint64_t g_fvf322_forced_depth_write_disabled = 0;
std::array<uint64_t, 8> g_fvf322_requested_depth_write_enabled_by_class{};
std::array<uint64_t, 8> g_fvf322_requested_depth_write_disabled_by_class{};
uint64_t g_fvf322_auto_clipw_draws = 0;
uint64_t g_fvf322_auto_clipw_reject_draws = 0;
uint64_t g_fvf530_auto_clipw_draws = 0;
uint64_t g_fvf530_auto_clipw_reject_draws = 0;
uint64_t g_fvf530_draws = 0;
uint64_t g_fvf530_large_bounds_draws = 0;
uint64_t g_fvf530_large_bounds_skip_draws = 0;
uint64_t g_fvf530_unstable_w_draws = 0;
uint64_t g_fvf530_inside_vertices = 0;
uint64_t g_fvf530_vertices = 0;
uint64_t g_fvf530_indexed_compact_draws = 0;
uint64_t g_fvf530_indexed_compact_source_vertices = 0;
uint64_t g_fvf530_indexed_compact_vertices_decoded = 0;
uint64_t g_fvf530_indexed_compact_vertices_saved = 0;
std::vector<std::string> g_fvf530_large_bound_samples;
std::unordered_set<std::string> g_fvf530_large_bound_seen;
uint32_t g_fvf530_last_vertex_count = 0;
uint32_t g_fvf530_last_index_count = 0;
uint32_t g_fvf530_last_stable_w_vertices = 0;
uint32_t g_fvf530_last_inside_vertices = 0;
uint32_t g_fvf530_last_large_ndc_vertices = 0;
float g_fvf530_last_min_ndc_x = 0.0f;
float g_fvf530_last_max_ndc_x = 0.0f;
float g_fvf530_last_min_ndc_y = 0.0f;
float g_fvf530_last_max_ndc_y = 0.0f;
float g_fvf530_last_min_ndc_z = 0.0f;
float g_fvf530_last_max_ndc_z = 0.0f;
uint64_t g_fvf594_auto_clipw_draws = 0;
uint64_t g_fvf594_auto_clipw_reject_draws = 0;
uint64_t g_up_reset_stream0_calls = 0;
uint64_t g_up_reset_indices_calls = 0;
uint64_t g_clip_w_reject_draws = 0;
uint64_t g_clip_w_reject_triangles = 0;
uint64_t g_clip_w_keep_triangles = 0;
uint32_t g_debug_ffp_flags = 0;
uint32_t g_debug_skip_fvf = 0;
std::unordered_map<uint32_t, uint64_t> g_fvf_histogram;
std::unordered_map<uint32_t, uint64_t> g_fvf_depth_write_enabled_histogram;
std::unordered_map<uint32_t, uint64_t> g_fvf_depth_write_disabled_histogram;
constexpr size_t kDrawTraceMaxProbes = 16;
constexpr size_t kDrawTraceMaxTopSamples = 96;

struct DrawTraceProbe {
  bool enabled = false;
  float x = 0.0f;
  float y = 0.0f;
  bool depth_valid = false;
  float depth = 1.0f;
  uint64_t draw_serial = 0;
  std::string result;
  uint64_t hit_count = 0;
  uint64_t first_hit_draw_serial = 0;
  uint64_t nearest_hit_draw_serial = 0;
  uint64_t nearest_zwrite_draw_serial = 0;
  float nearest_hit_depth = 1.0f;
  float nearest_zwrite_depth = 1.0f;
  std::string first_hit_result;
  std::string nearest_hit_result;
  std::string nearest_zwrite_result;
};

struct DrawTraceTopSample {
  double score = 0.0;
  uint64_t draw_serial = 0;
  std::string text;
};

bool g_draw_trace_enabled = false;
uint64_t g_draw_trace_serial = 0;
std::string g_draw_trace_scope;
std::string g_draw_trace_label;
std::array<DrawTraceProbe, kDrawTraceMaxProbes> g_draw_trace_probes{};
std::vector<DrawTraceTopSample> g_draw_trace_top_samples;
std::vector<std::string> g_draw_trace_top_export_cache;

struct ShaderTelemetryEntry {
  uint64_t creates = 0;
  uint64_t binds = 0;
  uint64_t draws_used = 0;
  uint64_t draws_skipped = 0;
  uint32_t dword_count = 0;
  uint32_t version_token = 0;
};

std::unordered_map<uint64_t, ShaderTelemetryEntry> g_vs_telemetry;
std::unordered_map<uint64_t, ShaderTelemetryEntry> g_ps_telemetry;
uint64_t g_vs_bind_calls = 0;
uint64_t g_ps_bind_calls = 0;
uint64_t g_draws_with_vs = 0;
uint64_t g_draws_with_ps = 0;
uint64_t g_active_vs_hash = 0;
uint64_t g_active_ps_hash = 0;

uint64_t g_gl_error_total = 0;
uint64_t g_gl_error_draw_calls = 0;
uint32_t g_gl_error_last = 0;
uint64_t g_debug_clear_calls = 0;
uint64_t g_debug_present_calls = 0;
uint64_t g_debug_begin_scene_calls = 0;
uint64_t g_debug_end_scene_calls = 0;
DWORD g_debug_last_clear_color = 0;
DWORD g_debug_last_clear_flags = 0;
float g_debug_last_clear_z = 1.0f;
DWORD g_debug_last_clear_time_ms = 0;
DWORD g_debug_last_present_time_ms = 0;
uint32_t g_debug_last_present_blend_enabled = 0;
uint32_t g_debug_last_present_depth_enabled = 0;
uint32_t g_debug_last_present_depth_write = 0;
uint32_t g_debug_last_present_alpha_test = 0;
uint32_t g_debug_last_present_fog = 0;
uint32_t g_debug_last_present_src_blend = 0;
uint32_t g_debug_last_present_dst_blend = 0;
uint64_t g_texture_draws_sky = 0;
uint64_t g_texture_draws_water = 0;
uint64_t g_texture_draws_bright = 0;
uint64_t g_draw_water_stage1_disable = 0;
uint64_t g_draw_water_stage1_modulate = 0;
uint64_t g_draw_water_stage1_modulate2x = 0;
uint64_t g_draw_water_stage1_add = 0;
uint64_t g_draw_water_blend_enabled = 0;
uint64_t g_draw_water_blend_disabled = 0;
uint64_t g_draw_water_depth_write_disabled = 0;
uint64_t g_draw_water_fog_disabled = 0;
uint64_t g_fvf322_bright_draws = 0;
uint64_t g_effect_draws = 0;
uint64_t g_fvf322_effect_draws = 0;
uint64_t g_static_object_draws = 0;
constexpr size_t kFvf322ClassCount = 8;
std::array<uint64_t, kFvf322ClassCount> g_fvf322_class_draws{};
uint64_t g_fvf322_screenlike_replay_suppressed = 0;
uint64_t g_stage0_colorop8_draws = 0;
uint64_t g_stage0_colorop8_with_texture = 0;
uint64_t g_stage0_colorop8_without_texture = 0;
uint64_t g_stage0_colorop8_pathless_texture = 0;
uint32_t g_stage0_colorop8_last_fvf = 0;
uint32_t g_stage0_colorop8_last_width = 0;
uint32_t g_stage0_colorop8_last_height = 0;
uint32_t g_stage0_colorop8_last_path_len = 0;
uint64_t g_set_stage0_colorop8_calls = 0;
uint64_t g_set_stage0_colorop4_calls = 0;
uint64_t g_terrain_stage1_modulate_draws = 0;
uint64_t g_terrain_stage1_modulate2x_draws = 0;
uint64_t g_terrain_stage1_disable_draws = 0;
uint64_t g_fvf322_lightmap_heuristic_draws = 0;
uint32_t g_set_stage0_colorop_last_value = 0;
uint64_t g_set_texture_stage0_sky_calls = 0;
uint64_t g_set_texture_stage1_sky_calls = 0;
uint64_t g_draw_attempts_with_sky_texture = 0;
uint64_t g_draw_attempts_with_sky_texture_indexed = 0;
uint64_t g_draw_attempts_with_sky_texture_up = 0;
uint32_t g_draw_attempts_with_sky_last_fvf = 0;
uint64_t g_sky_clip_draws = 0;
uint32_t g_sky_clip_last_vertex_count = 0;
uint32_t g_sky_clip_last_index_count = 0;
uint32_t g_sky_clip_last_stable_w_vertices = 0;
uint32_t g_sky_clip_last_negative_w_vertices = 0;
uint32_t g_sky_clip_last_near_w_vertices = 0;
uint32_t g_sky_clip_last_inside_vertices = 0;
uint32_t g_sky_clip_last_large_ndc_vertices = 0;
uint32_t g_sky_clip_last_triangle_count = 0;
uint32_t g_sky_clip_last_triangles_all_stable_w = 0;
uint32_t g_sky_clip_last_triangles_any_unstable_w = 0;
uint32_t g_sky_clip_last_triangles_any_outside = 0;
float g_sky_clip_last_min_w = 0.0f;
float g_sky_clip_last_max_w = 0.0f;
float g_sky_clip_last_min_ndc_x = 0.0f;
float g_sky_clip_last_max_ndc_x = 0.0f;
float g_sky_clip_last_min_ndc_y = 0.0f;
float g_sky_clip_last_max_ndc_y = 0.0f;
float g_sky_clip_last_min_ndc_z = 0.0f;
float g_sky_clip_last_max_ndc_z = 0.0f;
bool g_mark_next_draw_sky = false;
std::unordered_map<std::string, uint64_t> g_clipw_empty_signature_histogram;
std::vector<std::string> g_clipw_empty_signature_export_cache;
uint64_t g_skin_suspicious_texture_draws = 0;
std::vector<std::string> g_skin_suspicious_texture_samples;
std::unordered_set<std::string> g_skin_suspicious_texture_seen;

uint64_t g_field_visual_frame_total = 0;
uint64_t g_field_visual_frame_terrain = 0;
uint64_t g_field_visual_frame_ground = 0;
uint64_t g_field_visual_frame_water = 0;
uint64_t g_field_visual_frame_sky = 0;
uint64_t g_field_visual_frame_human = 0;
uint64_t g_field_visual_frame_object = 0;
uint64_t g_field_visual_frame_effect = 0;
uint64_t g_field_visual_frame_hud = 0;
uint64_t g_field_visual_frame_hud_art = 0;

uint64_t g_field_visual_tex_bucket_env = 0;
uint64_t g_field_visual_tex_bucket_effect = 0;
uint64_t g_field_visual_tex_bucket_ui = 0;
uint64_t g_field_visual_tex_bucket_char = 0;
uint64_t g_field_visual_tex_bucket_sky = 0;
uint64_t g_field_visual_tex_bucket_water = 0;
uint64_t g_field_visual_tex_bucket_other = 0;

std::unordered_map<uint32_t, uint64_t> g_field_visual_fvf_histogram;
std::vector<std::pair<uint32_t, uint64_t>> g_field_visual_fvf_export_cache;
bool g_field_visual_fvf_cache_dirty = true;

constexpr uint32_t kDebugDisableAlphaTest = 1u << 0;
constexpr uint32_t kDebugDisableDepthTest = 1u << 1;
constexpr uint32_t kDebugDisableDepthWrite = 1u << 2;
constexpr uint32_t kDebugForceOpaqueTextureAlpha = 1u << 3;
constexpr uint32_t kDebugDisableCull = 1u << 4;
constexpr uint32_t kDebugDisableFog = 1u << 5;
constexpr uint32_t kDebugDisableBlend = 1u << 6;
constexpr uint32_t kDebugSwapTextureRB = 1u << 7;
constexpr uint32_t kDebugEnableClipWReject = 1u << 8;
constexpr uint32_t kDebugDisableStage1 = 1u << 9;
constexpr uint32_t kDebugDisableDepthWriteGuard = 1u << 10;
constexpr uint32_t kDebugUseRawClipZ = 1u << 11;
constexpr uint32_t kDebugDepthGuardOnly322 = 1u << 12;
constexpr uint32_t kDebugDepthGuardOnly594 = 1u << 13;
constexpr uint32_t kDebugDisableAutoClipWReject = 1u << 14;
constexpr uint32_t kDebugDisableFvf322ScreenlikeReplay = 1u << 15;
constexpr uint32_t kDebugClipTriangleRepair = 1u << 16;
constexpr uint32_t kDebugSkipSkyDraw = 1u << 17;
constexpr uint32_t kDebugForceFvf322DepthWriteOff = 1u << 19;
constexpr uint32_t kDebugForceFVF594White = 1u << 24;
constexpr uint32_t kDebugDisableFVF530LargeBoundsSkip = 1u << 20;
constexpr uint32_t kDebugEnableDrawTrace = 1u << 21;
constexpr uint32_t kDebugGuardSkinDepthWrite = 1u << 23;
constexpr uint32_t kDebugEnableLegacyDepthWriteGuard = 1u << 25;
constexpr uint32_t kDebugEnableSkyScreenQuad = 1u << 26;
constexpr uint32_t kDebugTerrainDepthTestOff = 1u << 27;
constexpr uint32_t kDebugEnableFVF530LargeBoundsSkip = 1u << 28;
constexpr uint32_t kDebugCollectFVF530Stats = 1u << 29;
constexpr uint32_t kDebugTrackGlErrorsPerDraw = 1u << 31;
bool g_debug_collect_detailed_telemetry = false;

bool CollectDetailedTelemetry() {
  return g_debug_collect_detailed_telemetry;
}

bool DrawTraceIsEnabled();
void ResetDrawOrderFrame();
void BeginCompare3DStateFrame();


class DummyDirect3D9 final : public IDirect3D9, private ComRefBase {
 public:
  HRESULT QueryInterface(REFIID, void** ppvObject) override { return QueryInterfaceImpl(ppvObject); }
  ULONG AddRef() override { return AddRefImpl(); }
  ULONG Release() override { return ReleaseImpl(); }
};

class DummyDirect3DDevice9 final : public IDirect3DDevice9, private ComRefBase {
 public:
  HRESULT QueryInterface(REFIID, void** ppvObject) override { return QueryInterfaceImpl(ppvObject); }
  ULONG AddRef() override { return AddRefImpl(); }
  ULONG Release() override { return ReleaseImpl(); }
};

int BytesPerPixelForFormat(D3DFORMAT format) {
  switch (format) {
    case D3DFMT_R5G6B5:
    case D3DFMT_X1R5G5B5:
    case D3DFMT_A1R5G5B5:
    case D3DFMT_A4R4G4B4:
      return 2;
    default:
      return 4;
  }
}

class DummyDirect3DTexture9;

struct DecodedTextureMip {
  uint32_t width = 0;
  uint32_t height = 0;
  std::vector<uint8_t> rgba;
};

class DummyDirect3DSurface9 final : public IDirect3DSurface9, private ComRefBase {
 public:
  DummyDirect3DSurface9() = default;
  ~DummyDirect3DSurface9() override;

  HRESULT QueryInterface(REFIID, void** ppvObject) override { return QueryInterfaceImpl(ppvObject); }
  ULONG AddRef() override { return AddRefImpl(); }
  ULONG Release() override { return ReleaseImpl(); }

  DummyDirect3DTexture9* owner = nullptr;
  UINT width = 1;
  UINT height = 1;
  D3DFORMAT format = D3DFMT_A8R8G8B8;
  UINT pitch = 4;
  std::vector<uint8_t> stand_alone_data;
  bool locked = false;
  bool is_backbuffer = false;
};

class DummyDirect3DVertexBuffer9 final : public IDirect3DVertexBuffer9, private ComRefBase {
 public:
  DummyDirect3DVertexBuffer9(UINT byte_size, DWORD in_usage, DWORD in_fvf, D3DPOOL in_pool)
      : usage(in_usage), fvf(in_fvf), pool(in_pool), data(byte_size, 0) {}

  HRESULT QueryInterface(REFIID, void** ppvObject) override { return QueryInterfaceImpl(ppvObject); }
  ULONG AddRef() override { return AddRefImpl(); }
  ULONG Release() override { return ReleaseImpl(); }

  ~DummyDirect3DVertexBuffer9() override {
    if (native_gl_buffer != 0) glDeleteBuffers(1, &native_gl_buffer);
  }

  DWORD usage = 0;
  DWORD fvf = 0;
  D3DPOOL pool = D3DPOOL_MANAGED;
  std::vector<uint8_t> data;
  bool locked = false;
  WydGeometryHandle native_geometry = OpenWydNativeRendererAllocateGeometry();
  uint32_t native_generation = 1;
  GLuint native_gl_buffer = 0;
  uint32_t native_uploaded_generation = 0;
};

class DummyDirect3DIndexBuffer9 final : public IDirect3DIndexBuffer9, private ComRefBase {
 public:
  DummyDirect3DIndexBuffer9(UINT byte_size, DWORD in_usage, D3DFORMAT in_format, D3DPOOL in_pool)
      : usage(in_usage), format(in_format), pool(in_pool), data(byte_size, 0) {}

  HRESULT QueryInterface(REFIID, void** ppvObject) override { return QueryInterfaceImpl(ppvObject); }
  ULONG AddRef() override { return AddRefImpl(); }
  ULONG Release() override { return ReleaseImpl(); }

  ~DummyDirect3DIndexBuffer9() override {
    if (native_gl_buffer != 0) glDeleteBuffers(1, &native_gl_buffer);
  }

  DWORD usage = 0;
  D3DFORMAT format = D3DFMT_INDEX16;
  D3DPOOL pool = D3DPOOL_MANAGED;
  std::vector<uint8_t> data;
  bool locked = false;
  WydGeometryHandle native_geometry = OpenWydNativeRendererAllocateGeometry();
  uint32_t native_generation = 1;
  GLuint native_gl_buffer = 0;
  uint32_t native_uploaded_generation = 0;
};

class DummyDirect3DVertexDeclaration9 final : public IDirect3DVertexDeclaration9, private ComRefBase {
 public:
  DummyDirect3DVertexDeclaration9() = default;
  explicit DummyDirect3DVertexDeclaration9(const D3DVERTEXELEMENT9* declaration) {
    if (!declaration) return;
    constexpr size_t kMaxElements = 64;
    for (size_t i = 0; i < kMaxElements; ++i) {
      const D3DVERTEXELEMENT9 elem = declaration[i];
      elements.push_back(elem);
      if (elem.Stream == 0xFFu && elem.Type == 17u) break;
    }
  }

  HRESULT QueryInterface(REFIID, void** ppvObject) override { return QueryInterfaceImpl(ppvObject); }
  ULONG AddRef() override { return AddRefImpl(); }
  ULONG Release() override { return ReleaseImpl(); }

  std::vector<D3DVERTEXELEMENT9> elements;
};

uint64_t HashShaderBytecode(const std::vector<DWORD>& bytecode);
uint64_t Fnv1a64(const uint8_t* data, size_t size);
uint64_t HashTextureSourceFile(const std::string& source_path);

class DummyDirect3DVertexShader9 final : public IDirect3DVertexShader9, private ComRefBase {
 public:
  explicit DummyDirect3DVertexShader9(const DWORD* function_code) {
    if (!function_code) return;
    // Preserve bytecode blob for future translation/execution paths.
    const size_t max_dwords = 4096;
    for (size_t i = 0; i < max_dwords; ++i) {
      const DWORD token = function_code[i];
      bytecode.push_back(token);
      // DX9 shader end token.
      if (token == 0x0000FFFFu) break;
    }
    dword_count = static_cast<uint32_t>(bytecode.size());
    version_token = bytecode.empty() ? 0u : bytecode[0];
    hash = HashShaderBytecode(bytecode);
  }

  HRESULT QueryInterface(REFIID, void** ppvObject) override { return QueryInterfaceImpl(ppvObject); }
  ULONG AddRef() override { return AddRefImpl(); }
  ULONG Release() override { return ReleaseImpl(); }

  std::vector<DWORD> bytecode;
  uint64_t hash = 0;
  uint32_t dword_count = 0;
  uint32_t version_token = 0;
};

class DummyDirect3DPixelShader9 final : public IDirect3DPixelShader9, private ComRefBase {
 public:
  explicit DummyDirect3DPixelShader9(const DWORD* function_code) {
    if (!function_code) return;
    const size_t max_dwords = 4096;
    for (size_t i = 0; i < max_dwords; ++i) {
      const DWORD token = function_code[i];
      bytecode.push_back(token);
      if (token == 0x0000FFFFu) break;
    }
    dword_count = static_cast<uint32_t>(bytecode.size());
    version_token = bytecode.empty() ? 0u : bytecode[0];
    hash = HashShaderBytecode(bytecode);
  }

  HRESULT QueryInterface(REFIID, void** ppvObject) override { return QueryInterfaceImpl(ppvObject); }
  ULONG AddRef() override { return AddRefImpl(); }
  ULONG Release() override { return ReleaseImpl(); }

  std::vector<DWORD> bytecode;
  uint64_t hash = 0;
  uint32_t dword_count = 0;
  uint32_t version_token = 0;
};

class DummyDirect3DTexture9 final : public IDirect3DTexture9, private ComRefBase {
 public:
  DummyDirect3DTexture9(
      UINT in_width,
      UINT in_height,
      UINT in_mip_levels,
      D3DFORMAT in_format,
      D3DPOOL in_pool)
      : width(std::max<UINT>(1, in_width)),
        height(std::max<UINT>(1, in_height)),
        mip_levels(in_mip_levels),
        format(in_format == D3DFMT_UNKNOWN ? D3DFMT_A8R8G8B8 : in_format),
        pool(in_pool) {
    bytes_per_pixel = BytesPerPixelForFormat(format);
    pitch = width * static_cast<UINT>(bytes_per_pixel);
    pixels.resize(static_cast<size_t>(pitch) * static_cast<size_t>(height), 0xFF);
  }

  ~DummyDirect3DTexture9() override {
    if (gl_texture != 0) {
      glDeleteTextures(1, &gl_texture);
      gl_texture = 0;
    }
  }

  HRESULT QueryInterface(REFIID, void** ppvObject) override { return QueryInterfaceImpl(ppvObject); }
  ULONG AddRef() override { return AddRefImpl(); }
  ULONG Release() override { return ReleaseImpl(); }

  UINT width = 1;
  UINT height = 1;
  // D3DX uses zero to request the complete mip chain and one for a texture
  // containing only its base level. Keep that distinction: repeat support is
  // unrelated to whether sampling from mip levels is legal.
  UINT mip_levels = 1;
  D3DFORMAT format = D3DFMT_A8R8G8B8;
  D3DPOOL pool = D3DPOOL_MANAGED;
  int bytes_per_pixel = 4;
  UINT pitch = 4;
  std::vector<uint8_t> pixels;
  std::vector<DecodedTextureMip> embedded_mips;
  std::vector<DecodedTextureMip> optimized_hd_mips;
  uint64_t source_file_hash = 0;
  bool optimized_hd_checked = false;
  bool optimized_hd_valid = false;
  bool locked = false;
  GLuint gl_texture = 0;
  bool gl_dirty = true;
  GLint gl_wrap_s = -1;
  GLint gl_wrap_t = -1;
  GLint gl_min_filter = -1;
  GLint gl_mag_filter = -1;
  GLfloat gl_anisotropy = -1.0f;
  std::string debug_source_path;
  uint32_t debug_category_flags = 0;
  mutable int debug_alpha_opaque = -1;
};

DummyDirect3DSurface9::~DummyDirect3DSurface9() {
  if (owner) {
    owner->Release();
    owner = nullptr;
  }
}

class DummyD3DXBuffer final : public ID3DXBuffer, private ComRefBase {
 public:
  explicit DummyD3DXBuffer(DWORD n) {
    size = n;
    if (n == 0) {
      data = nullptr;
      return;
    }
    data = std::calloc(1, n);
  }

  ~DummyD3DXBuffer() override {
    if (data) {
      std::free(data);
      data = nullptr;
      size = 0;
    }
  }

  HRESULT QueryInterface(REFIID, void** ppvObject) override { return QueryInterfaceImpl(ppvObject); }
  ULONG AddRef() override { return AddRefImpl(); }
  ULONG Release() override { return ReleaseImpl(); }
};

class DummyD3DXSprite final : public ID3DXSprite, private ComRefBase {
 public:
  explicit DummyD3DXSprite(IDirect3DDevice9* device) : device_(device) {
    if (device_) device_->AddRef();
  }
  ~DummyD3DXSprite() override {
    if (device_) {
      device_->Release();
      device_ = nullptr;
    }
  }

  HRESULT QueryInterface(REFIID, void** ppvObject) override { return QueryInterfaceImpl(ppvObject); }
  ULONG AddRef() override { return AddRefImpl(); }
  ULONG Release() override { return ReleaseImpl(); }

  HRESULT GetDevice(IDirect3DDevice9** pp_device) override {
    if (!pp_device) return E_POINTER;
    *pp_device = device_;
    if (device_) device_->AddRef();
    return device_ ? S_OK : D3DERR_INVALIDCALL;
  }

  HRESULT Begin(DWORD) override {
    if (!device_) return D3DERR_INVALIDCALL;
    if (!snapshot_valid_) {
      SaveDeviceState();
      snapshot_valid_ = true;
    }
    in_begin_ = true;
    return S_OK;
  }

  HRESULT Draw(
      IDirect3DTexture9* texture,
      const RECT* src_rect_opt,
      const D3DXVECTOR2* scaling_opt,
      const D3DXVECTOR2* rotation_center_opt,
      float rotation,
      const D3DXVECTOR2* translation_opt,
      D3DCOLOR color) override {
    if (!device_ || !texture) return D3DERR_INVALIDCALL;
    if (!in_begin_) return D3DERR_INVALIDCALL;

    D3DSURFACE_DESC desc{};
    if (FAILED(texture->GetLevelDesc(0, &desc))) return D3DERR_INVALIDCALL;
    const float tex_w = std::max(1.0f, static_cast<float>(desc.Width));
    const float tex_h = std::max(1.0f, static_cast<float>(desc.Height));

    RECT src{};
    if (src_rect_opt) src = *src_rect_opt;
    else {
      src.left = 0;
      src.top = 0;
      src.right = static_cast<LONG>(desc.Width);
      src.bottom = static_cast<LONG>(desc.Height);
    }
    if (src.right <= src.left || src.bottom <= src.top) return S_OK;

    const D3DXVECTOR2 scaling = scaling_opt ? *scaling_opt : D3DXVECTOR2(1.0f, 1.0f);
    const D3DXVECTOR2 rotation_center =
        rotation_center_opt ? *rotation_center_opt : D3DXVECTOR2(0.0f, 0.0f);
    const D3DXVECTOR2 translation =
        translation_opt ? *translation_opt : D3DXVECTOR2(0.0f, 0.0f);

    struct SpriteVertex {
      float x;
      float y;
      float z;
      float rhw;
      D3DCOLOR diffuse;
      float u;
      float v;
    };

    auto transform_point = [&](float sx, float sy, float* out_x, float* out_y) {
      const float dx = (sx - rotation_center.x) * scaling.x;
      const float dy = (sy - rotation_center.y) * scaling.y;
      const float cs = std::cos(rotation);
      const float sn = std::sin(rotation);
      const float rx = dx * cs - dy * sn;
      const float ry = dx * sn + dy * cs;
      *out_x = translation.x + rotation_center.x * scaling.x + rx;
      *out_y = translation.y + rotation_center.y * scaling.y + ry;
    };

    const float src_w = static_cast<float>(src.right - src.left);
    const float src_h = static_cast<float>(src.bottom - src.top);

    float x0 = 0.0f, y0 = 0.0f;
    float x1 = 0.0f, y1 = 0.0f;
    float x2 = 0.0f, y2 = 0.0f;
    float x3 = 0.0f, y3 = 0.0f;
    transform_point(0.0f, 0.0f, &x0, &y0);
    transform_point(src_w, 0.0f, &x1, &y1);
    transform_point(src_w, src_h, &x2, &y2);
    transform_point(0.0f, src_h, &x3, &y3);

    const float u0 = static_cast<float>(src.left) / tex_w;
    const float v0 = static_cast<float>(src.top) / tex_h;
    const float u1 = static_cast<float>(src.right) / tex_w;
    const float v1 = static_cast<float>(src.bottom) / tex_h;

    SpriteVertex verts[4]{};
    verts[0] = {x0, y0, 0.0f, 1.0f, color, u0, v0};
    verts[1] = {x1, y1, 0.0f, 1.0f, color, u1, v0};
    verts[2] = {x2, y2, 0.0f, 1.0f, color, u1, v1};
    verts[3] = {x3, y3, 0.0f, 1.0f, color, u0, v1};

    // D3DXSprite default path is a 2D overlay pass; force common sprite states.
    device_->SetRenderState(D3DRS_ZENABLE, D3DZB_FALSE);
    device_->SetRenderState(D3DRS_ZWRITEENABLE, 0u);
    device_->SetRenderState(D3DRS_ALPHABLENDENABLE, 1u);
    device_->SetRenderState(D3DRS_SRCBLEND, D3DBLEND_SRCALPHA);
    device_->SetRenderState(D3DRS_DESTBLEND, D3DBLEND_INVSRCALPHA);
    device_->SetRenderState(D3DRS_ALPHATESTENABLE, 0u);
    device_->SetRenderState(D3DRS_LIGHTING, 0u);
    device_->SetVertexShader(nullptr);
    device_->SetPixelShader(nullptr);

    device_->SetTexture(0, texture);
    device_->SetTexture(1, nullptr);
    device_->SetTextureStageState(0, D3DTSS_COLOROP, D3DTOP_MODULATE);
    device_->SetTextureStageState(0, D3DTSS_COLORARG1, D3DTA_TEXTURE);
    device_->SetTextureStageState(0, D3DTSS_COLORARG2, D3DTA_DIFFUSE);
    device_->SetTextureStageState(0, D3DTSS_ALPHAOP, D3DTOP_MODULATE);
    device_->SetTextureStageState(0, D3DTSS_ALPHAARG1, D3DTA_TEXTURE);
    device_->SetTextureStageState(0, D3DTSS_ALPHAARG2, D3DTA_DIFFUSE);
    device_->SetTextureStageState(1, D3DTSS_COLOROP, D3DTOP_DISABLE);
    device_->SetTextureStageState(1, D3DTSS_ALPHAOP, D3DTOP_DISABLE);
    device_->SetTextureStageState(0, D3DTSS_TEXCOORDINDEX, 0u);
    device_->SetTextureStageState(1, D3DTSS_TEXCOORDINDEX, 1u);
    device_->SetFVF(324u);  // D3DFVF_XYZRHW | D3DFVF_DIFFUSE | D3DFVF_TEX1
    return device_->DrawPrimitiveUP(D3DPT_TRIANGLEFAN, 2u, verts, sizeof(SpriteVertex));
  }

  HRESULT DrawTransform(
      IDirect3DTexture9* texture,
      const RECT* src_rect,
      const D3DXMATRIX* transform,
      D3DCOLOR color) override {
    if (!transform) return D3DERR_INVALIDCALL;
    const D3DXVECTOR2 unit_scale(1.0f, 1.0f);
    D3DXVECTOR2 center(0.0f, 0.0f);
    D3DXVECTOR2 translation(transform->_41, transform->_42);
    return Draw(texture, src_rect, &unit_scale, &center, 0.0f, &translation, color);
  }

  HRESULT End() override {
    if (snapshot_valid_) {
      RestoreDeviceState();
      ReleaseSnapshotRefs();
      snapshot_valid_ = false;
    }
    in_begin_ = false;
    return S_OK;
  }

  HRESULT OnLostDevice() override { return S_OK; }
  HRESULT OnResetDevice() override { return S_OK; }

 private:
  struct SpriteStateSnapshot {
    DWORD current_fvf = 0;
    bool z_enable = true;
    bool z_write_enable = true;
    DWORD src_blend = D3DBLEND_SRCALPHA;
    DWORD dst_blend = D3DBLEND_INVSRCALPHA;
    DWORD blend_op = D3DBLENDOP_ADD;
    DWORD blend_factor = 0xFFFFFFFFu;
    DWORD separate_alpha_blend_enable = 0;
    DWORD src_blend_alpha = D3DBLEND_ONE;
    DWORD dst_blend_alpha = D3DBLEND_ZERO;
    DWORD blend_op_alpha = D3DBLENDOP_ADD;
    bool blend_enabled = false;
    DWORD alpha_test_enable = 0;
    DWORD alpha_ref = 0;
    DWORD alpha_func = D3DCMP_ALWAYS;
    DWORD lighting_enable = 0;
    IDirect3DBaseTexture9* texture0 = nullptr;
    IDirect3DBaseTexture9* texture1 = nullptr;
    std::array<DWORD, 32> stage0{};
    std::array<DWORD, 32> stage1{};
    IDirect3DVertexShader9* vertex_shader = nullptr;
    IDirect3DPixelShader9* pixel_shader = nullptr;
  };

  void SaveDeviceState();
  void RestoreDeviceState();
  void ReleaseSnapshotRefs();

  IDirect3DDevice9* device_ = nullptr;
  bool in_begin_ = false;
  bool snapshot_valid_ = false;
  SpriteStateSnapshot saved_state_{};
};

float Clamp01(float t) {
  return std::max(0.0f, std::min(1.0f, t));
}

float FloatFromDWORD(DWORD value) {
  float out = 0.0f;
  std::memcpy(&out, &value, sizeof(out));
  return out;
}

D3DXVECTOR3 Normalize3(const D3DXVECTOR3& v) {
  float len = std::sqrt(v.x * v.x + v.y * v.y + v.z * v.z);
  if (len <= 1.0e-7f) return D3DXVECTOR3(0.0f, 0.0f, 0.0f);
  float inv = 1.0f / len;
  return D3DXVECTOR3(v.x * inv, v.y * inv, v.z * inv);
}

float Dot3(const D3DXVECTOR3& a, const D3DXVECTOR3& b) {
  return a.x * b.x + a.y * b.y + a.z * b.z;
}

D3DXVECTOR3 Cross3(const D3DXVECTOR3& a, const D3DXVECTOR3& b) {
  return D3DXVECTOR3(
      a.y * b.z - a.z * b.y,
      a.z * b.x - a.x * b.z,
      a.x * b.y - a.y * b.x);
}

uint16_t ReadLE16(const uint8_t* p) {
  if (!p) return 0;
  return static_cast<uint16_t>(p[0] | (static_cast<uint16_t>(p[1]) << 8));
}

uint32_t ReadLE32(const uint8_t* p) {
  if (!p) return 0;
  return static_cast<uint32_t>(p[0]) |
         (static_cast<uint32_t>(p[1]) << 8) |
         (static_cast<uint32_t>(p[2]) << 16) |
         (static_cast<uint32_t>(p[3]) << 24);
}

void Decode565(uint16_t c, uint8_t* r, uint8_t* g, uint8_t* b) {
  const uint8_t r5 = static_cast<uint8_t>((c >> 11) & 0x1Fu);
  const uint8_t g6 = static_cast<uint8_t>((c >> 5) & 0x3Fu);
  const uint8_t b5 = static_cast<uint8_t>(c & 0x1Fu);
  if (r) *r = static_cast<uint8_t>((r5 << 3) | (r5 >> 2));
  if (g) *g = static_cast<uint8_t>((g6 << 2) | (g6 >> 4));
  if (b) *b = static_cast<uint8_t>((b5 << 3) | (b5 >> 2));
}

bool DecodeTGAtoRGBA(const uint8_t* data, size_t size, uint32_t* out_w, uint32_t* out_h, std::vector<uint8_t>* out_rgba) {
  if (!data || size < 18 || !out_w || !out_h || !out_rgba) return false;

  const uint8_t id_len = data[0];
  const uint8_t color_map_type = data[1];
  const uint8_t image_type = data[2];
  if (color_map_type != 0) return false;
  const bool grayscale = image_type == 3 || image_type == 11;
  const bool rle = image_type == 10 || image_type == 11;
  if (image_type != 2 && image_type != 3 && image_type != 10 && image_type != 11) return false;

  const uint16_t width = ReadLE16(data + 12);
  const uint16_t height = ReadLE16(data + 14);
  const uint8_t bpp = data[16];
  if (width == 0 || height == 0) return false;
  if (grayscale) {
    if (bpp != 8 && bpp != 16) return false;
  } else if (bpp != 16 && bpp != 24 && bpp != 32) {
    return false;
  }

  const bool top_origin = (data[17] & 0x20u) != 0;
  const size_t px_bytes = static_cast<size_t>(bpp / 8);
  size_t cursor = 18u + static_cast<size_t>(id_len);
  if (cursor >= size) return false;

  out_rgba->assign(static_cast<size_t>(width) * static_cast<size_t>(height) * 4u, 0);

  auto write_pixel = [&](size_t sequential_index, uint8_t b, uint8_t g, uint8_t r, uint8_t a) {
    const uint32_t x = static_cast<uint32_t>(sequential_index % width);
    const uint32_t src_y = static_cast<uint32_t>(sequential_index / width);
    const uint32_t y = top_origin ? src_y : (static_cast<uint32_t>(height) - 1u - src_y);
    const size_t dst = (static_cast<size_t>(y) * static_cast<size_t>(width) + static_cast<size_t>(x)) * 4u;
    (*out_rgba)[dst + 0] = r;
    (*out_rgba)[dst + 1] = g;
    (*out_rgba)[dst + 2] = b;
    (*out_rgba)[dst + 3] = a;
  };

  const size_t total = static_cast<size_t>(width) * static_cast<size_t>(height);
  size_t written = 0;

  auto write_source_pixel = [&](size_t sequential_index, const uint8_t* pixel) {
    if (grayscale) {
      const uint8_t intensity = pixel[0];
      const uint8_t alpha = (px_bytes == 2) ? pixel[1] : 0xFFu;
      write_pixel(sequential_index, intensity, intensity, intensity, alpha);
    } else if (px_bytes == 2) {
      // The two official UI textures hanui.wyt and joyui.wyt use TGA's
      // A1R5G5B5 layout.  DirectX accepted this natively; retain the same bit
      // interpretation when expanding it for WebGL.
      const uint16_t packed = ReadLE16(pixel);
      const uint8_t b5 = static_cast<uint8_t>(packed & 0x1Fu);
      const uint8_t g5 = static_cast<uint8_t>((packed >> 5) & 0x1Fu);
      const uint8_t r5 = static_cast<uint8_t>((packed >> 10) & 0x1Fu);
      const uint8_t alpha = (packed & 0x8000u) != 0u ? 0xFFu : 0u;
      write_pixel(
          sequential_index,
          static_cast<uint8_t>((b5 << 3) | (b5 >> 2)),
          static_cast<uint8_t>((g5 << 3) | (g5 >> 2)),
          static_cast<uint8_t>((r5 << 3) | (r5 >> 2)),
          alpha);
    } else {
      const uint8_t alpha = (px_bytes == 4) ? pixel[3] : 0xFFu;
      write_pixel(sequential_index, pixel[0], pixel[1], pixel[2], alpha);
    }
  };

  if (!rle) {
    const size_t need = total * px_bytes;
    if (cursor + need > size) return false;
    for (size_t i = 0; i < total; ++i) {
      write_source_pixel(i, data + cursor + i * px_bytes);
    }
    *out_w = width;
    *out_h = height;
    return true;
  }

  while (written < total && cursor < size) {
    const uint8_t packet = data[cursor++];
    const size_t run = static_cast<size_t>((packet & 0x7Fu) + 1u);
    if ((packet & 0x80u) != 0u) {
      if (cursor + px_bytes > size) return false;
      const uint8_t* pixel = data + cursor;
      cursor += px_bytes;
      for (size_t i = 0; i < run && written < total; ++i, ++written) {
        write_source_pixel(written, pixel);
      }
    } else {
      const size_t block = run * px_bytes;
      if (cursor + block > size) return false;
      for (size_t i = 0; i < run && written < total; ++i, ++written) {
        write_source_pixel(written, data + cursor + i * px_bytes);
      }
      cursor += block;
    }
  }

  if (written != total) return false;
  *out_w = width;
  *out_h = height;
  return true;
}

void DecodeDXTColorBlock(const uint8_t* block, uint8_t out_rgba[16][4], bool dxt1_alpha_mode) {
  const uint16_t c0 = ReadLE16(block + 0);
  const uint16_t c1 = ReadLE16(block + 2);
  const uint32_t bits = ReadLE32(block + 4);

  uint8_t palette[4][4]{};
  Decode565(c0, &palette[0][0], &palette[0][1], &palette[0][2]);
  palette[0][3] = 255;
  Decode565(c1, &palette[1][0], &palette[1][1], &palette[1][2]);
  palette[1][3] = 255;

  if (dxt1_alpha_mode && c0 <= c1) {
    palette[2][0] = static_cast<uint8_t>((palette[0][0] + palette[1][0]) / 2u);
    palette[2][1] = static_cast<uint8_t>((palette[0][1] + palette[1][1]) / 2u);
    palette[2][2] = static_cast<uint8_t>((palette[0][2] + palette[1][2]) / 2u);
    palette[2][3] = 255;
    palette[3][0] = 0;
    palette[3][1] = 0;
    palette[3][2] = 0;
    palette[3][3] = 0;
  } else {
    palette[2][0] = static_cast<uint8_t>((2u * palette[0][0] + palette[1][0]) / 3u);
    palette[2][1] = static_cast<uint8_t>((2u * palette[0][1] + palette[1][1]) / 3u);
    palette[2][2] = static_cast<uint8_t>((2u * palette[0][2] + palette[1][2]) / 3u);
    palette[2][3] = 255;
    palette[3][0] = static_cast<uint8_t>((palette[0][0] + 2u * palette[1][0]) / 3u);
    palette[3][1] = static_cast<uint8_t>((palette[0][1] + 2u * palette[1][1]) / 3u);
    palette[3][2] = static_cast<uint8_t>((palette[0][2] + 2u * palette[1][2]) / 3u);
    palette[3][3] = 255;
  }

  for (int i = 0; i < 16; ++i) {
    const uint32_t idx = (bits >> (i * 2)) & 0x3u;
    out_rgba[i][0] = palette[idx][0];
    out_rgba[i][1] = palette[idx][1];
    out_rgba[i][2] = palette[idx][2];
    out_rgba[i][3] = palette[idx][3];
  }
}

bool DecodeDDSDXTtoRGBA(const uint8_t* data, size_t size, uint32_t* out_w, uint32_t* out_h, std::vector<uint8_t>* out_rgba) {
  if (!data || size < 128 || !out_w || !out_h || !out_rgba) return false;
  if (std::memcmp(data, "DDS ", 4) != 0) return false;

  const uint32_t height = ReadLE32(data + 12);
  const uint32_t width = ReadLE32(data + 16);
  if (width == 0 || height == 0 || width > 8192 || height > 8192) return false;

  const uint32_t fourcc = ReadLE32(data + 84);
  const uint32_t kDXT1 = static_cast<uint32_t>('D') |
                         (static_cast<uint32_t>('X') << 8) |
                         (static_cast<uint32_t>('T') << 16) |
                         (static_cast<uint32_t>('1') << 24);
  const uint32_t kDXT3 = static_cast<uint32_t>('D') |
                         (static_cast<uint32_t>('X') << 8) |
                         (static_cast<uint32_t>('T') << 16) |
                         (static_cast<uint32_t>('3') << 24);
  if (fourcc != kDXT1 && fourcc != kDXT3) return false;

  const bool is_dxt1 = (fourcc == kDXT1);
  const size_t block_bytes = is_dxt1 ? 8u : 16u;
  const uint32_t bx_count = (width + 3u) / 4u;
  const uint32_t by_count = (height + 3u) / 4u;
  const size_t required = 128u + static_cast<size_t>(bx_count) * static_cast<size_t>(by_count) * block_bytes;
  if (required > size) return false;

  out_rgba->assign(static_cast<size_t>(width) * static_cast<size_t>(height) * 4u, 0);
  const uint8_t* src = data + 128;

  for (uint32_t by = 0; by < by_count; ++by) {
    for (uint32_t bx = 0; bx < bx_count; ++bx) {
      uint8_t px[16][4]{};
      if (is_dxt1) {
        DecodeDXTColorBlock(src, px, true);
      } else {
        uint8_t alpha[16]{};
        for (int i = 0; i < 16; ++i) {
          const uint8_t nibble = static_cast<uint8_t>((src[i / 2] >> ((i % 2) * 4)) & 0xFu);
          alpha[i] = static_cast<uint8_t>((nibble << 4) | nibble);
        }
        DecodeDXTColorBlock(src + 8, px, false);
        for (int i = 0; i < 16; ++i) px[i][3] = alpha[i];
      }

      for (uint32_t py = 0; py < 4; ++py) {
        for (uint32_t pxi = 0; pxi < 4; ++pxi) {
          const uint32_t x = bx * 4u + pxi;
          const uint32_t y = by * 4u + py;
          if (x >= width || y >= height) continue;
          const size_t dst = (static_cast<size_t>(y) * static_cast<size_t>(width) + static_cast<size_t>(x)) * 4u;
          const int block_i = static_cast<int>(py * 4u + pxi);
          (*out_rgba)[dst + 0] = px[block_i][0];
          (*out_rgba)[dst + 1] = px[block_i][1];
          (*out_rgba)[dst + 2] = px[block_i][2];
          (*out_rgba)[dst + 3] = px[block_i][3];
        }
      }

      src += block_bytes;
    }
  }

  *out_w = width;
  *out_h = height;
  return true;
}

bool DecodeDDSDXTMipsToRGBA(
    const uint8_t* data,
    size_t size,
    std::vector<DecodedTextureMip>* out_mips) {
  if (!data || size < 128 || !out_mips || std::memcmp(data, "DDS ", 4) != 0) return false;

  uint32_t width = ReadLE32(data + 16);
  uint32_t height = ReadLE32(data + 12);
  const uint32_t declared_mips = std::max<uint32_t>(1u, ReadLE32(data + 28));
  const uint32_t fourcc = ReadLE32(data + 84);
  const uint32_t kDXT1 = static_cast<uint32_t>('D') |
                         (static_cast<uint32_t>('X') << 8) |
                         (static_cast<uint32_t>('T') << 16) |
                         (static_cast<uint32_t>('1') << 24);
  const uint32_t kDXT3 = static_cast<uint32_t>('D') |
                         (static_cast<uint32_t>('X') << 8) |
                         (static_cast<uint32_t>('T') << 16) |
                         (static_cast<uint32_t>('3') << 24);
  if ((fourcc != kDXT1 && fourcc != kDXT3) || width == 0 || height == 0 ||
      width > 8192 || height > 8192) {
    return false;
  }

  const bool is_dxt1 = fourcc == kDXT1;
  const size_t block_bytes = is_dxt1 ? 8u : 16u;
  size_t cursor = 128u;
  out_mips->clear();
  out_mips->reserve(declared_mips);

  for (uint32_t level = 0; level < declared_mips; ++level) {
    const uint32_t bx_count = (width + 3u) / 4u;
    const uint32_t by_count = (height + 3u) / 4u;
    const size_t level_bytes = static_cast<size_t>(bx_count) * by_count * block_bytes;
    if (cursor + level_bytes > size) {
      out_mips->clear();
      return false;
    }

    DecodedTextureMip mip;
    mip.width = width;
    mip.height = height;
    mip.rgba.assign(static_cast<size_t>(width) * height * 4u, 0u);
    const uint8_t* src = data + cursor;
    for (uint32_t by = 0; by < by_count; ++by) {
      for (uint32_t bx = 0; bx < bx_count; ++bx) {
        uint8_t px[16][4]{};
        if (is_dxt1) {
          DecodeDXTColorBlock(src, px, true);
        } else {
          DecodeDXTColorBlock(src + 8, px, false);
          for (int i = 0; i < 16; ++i) {
            const uint8_t nibble = static_cast<uint8_t>((src[i / 2] >> ((i % 2) * 4)) & 0xFu);
            px[i][3] = static_cast<uint8_t>((nibble << 4) | nibble);
          }
        }
        for (uint32_t py = 0; py < 4; ++py) {
          for (uint32_t pxi = 0; pxi < 4; ++pxi) {
            const uint32_t x = bx * 4u + pxi;
            const uint32_t y = by * 4u + py;
            if (x >= width || y >= height) continue;
            const size_t dst = (static_cast<size_t>(y) * width + x) * 4u;
            const int block_i = static_cast<int>(py * 4u + pxi);
            std::memcpy(mip.rgba.data() + dst, px[block_i], 4u);
          }
        }
        src += block_bytes;
      }
    }
    out_mips->push_back(std::move(mip));
    cursor += level_bytes;
    width = std::max<uint32_t>(1u, width / 2u);
    height = std::max<uint32_t>(1u, height / 2u);
  }
  return !out_mips->empty();
}

bool DecodeTextureToRGBA(const void* src_data, size_t src_size, uint32_t* out_w, uint32_t* out_h, std::vector<uint8_t>* out_rgba) {
  if (!src_data || src_size == 0) return false;
  const auto* bytes = static_cast<const uint8_t*>(src_data);
  if (DecodeTGAtoRGBA(bytes, src_size, out_w, out_h, out_rgba)) return true;
  if (DecodeDDSDXTtoRGBA(bytes, src_size, out_w, out_h, out_rgba)) return true;
  return false;
}

bool TextureAlphaAllZero(const std::vector<uint8_t>& rgba) {
  if (rgba.empty()) return false;
  for (size_t i = 3; i < rgba.size(); i += 4) {
    if (rgba[i] != 0u) return false;
  }
  return true;
}

void PackRGBAForTexture(
    const std::vector<uint8_t>& rgba,
    uint32_t src_w,
    uint32_t src_h,
    DummyDirect3DTexture9* texture) {
  if (!texture || src_w == 0 || src_h == 0 || rgba.size() < static_cast<size_t>(src_w) * static_cast<size_t>(src_h) * 4u) {
    return;
  }

  texture->pixels.assign(static_cast<size_t>(texture->pitch) * static_cast<size_t>(texture->height), 0);

  for (UINT y = 0; y < texture->height; ++y) {
    const uint32_t src_y = static_cast<uint32_t>((static_cast<uint64_t>(y) * src_h) / std::max<uint32_t>(1u, texture->height));
    uint8_t* row = texture->pixels.data() + static_cast<size_t>(y) * static_cast<size_t>(texture->pitch);
    for (UINT x = 0; x < texture->width; ++x) {
      const uint32_t src_x = static_cast<uint32_t>((static_cast<uint64_t>(x) * src_w) / std::max<uint32_t>(1u, texture->width));
      const size_t src_i = (static_cast<size_t>(src_y) * static_cast<size_t>(src_w) + static_cast<size_t>(src_x)) * 4u;
      const uint8_t r = rgba[src_i + 0];
      const uint8_t g = rgba[src_i + 1];
      const uint8_t b = rgba[src_i + 2];
      const uint8_t a = rgba[src_i + 3];
      uint8_t* dst = row + static_cast<size_t>(x) * static_cast<size_t>(texture->bytes_per_pixel);

      switch (texture->format) {
        case D3DFMT_R5G6B5: {
          const uint16_t v = static_cast<uint16_t>(((r >> 3) << 11) | ((g >> 2) << 5) | (b >> 3));
          std::memcpy(dst, &v, sizeof(v));
          break;
        }
        case D3DFMT_X1R5G5B5:
        case D3DFMT_A1R5G5B5: {
          uint16_t v = static_cast<uint16_t>(((r >> 3) << 10) | ((g >> 3) << 5) | (b >> 3));
          if (texture->format == D3DFMT_A1R5G5B5 && a >= 128) v |= 0x8000u;
          if (texture->format == D3DFMT_X1R5G5B5) v |= 0x8000u;
          std::memcpy(dst, &v, sizeof(v));
          break;
        }
        case D3DFMT_A4R4G4B4: {
          const uint16_t v = static_cast<uint16_t>(((a >> 4) << 12) | ((r >> 4) << 8) | ((g >> 4) << 4) | (b >> 4));
          std::memcpy(dst, &v, sizeof(v));
          break;
        }
        case D3DFMT_A8B8G8R8:
          dst[0] = r;
          dst[1] = g;
          dst[2] = b;
          dst[3] = a;
          break;
        case D3DFMT_X8R8G8B8:
          dst[0] = b;
          dst[1] = g;
          dst[2] = r;
          dst[3] = 0xFFu;
          break;
        case D3DFMT_A8R8G8B8:
        default:
          dst[0] = b;
          dst[1] = g;
          dst[2] = r;
          dst[3] = a;
          break;
      }
    }
  }

  texture->gl_dirty = true;
}

void ApplyColorKeyRGBA(std::vector<uint8_t>* rgba, D3DCOLOR color_key) {
  if (!rgba || rgba->empty() || color_key == 0) return;
  const uint8_t key_r = static_cast<uint8_t>((color_key >> 16) & 0xFFu);
  const uint8_t key_g = static_cast<uint8_t>((color_key >> 8) & 0xFFu);
  const uint8_t key_b = static_cast<uint8_t>(color_key & 0xFFu);

  for (size_t i = 0; i + 3 < rgba->size(); i += 4) {
    if ((*rgba)[i + 0] == key_r &&
        (*rgba)[i + 1] == key_g &&
        (*rgba)[i + 2] == key_b) {
      (*rgba)[i + 3] = 0;
    }
  }
}

}  // namespace

extern "C" {

IDirect3D9* Direct3DCreate9(UINT) {
  return new DummyDirect3D9();
}

IDirect3DDevice9* WydCreateDummyD3DDevice() {
  return new DummyDirect3DDevice9();
}

HRESULT D3DXCreateTexture(IDirect3DDevice9*,
                          UINT Width,
                          UINT Height,
                          UINT MipLevels,
                          DWORD,
                          D3DFORMAT Format,
                          D3DPOOL Pool,
                          IDirect3DTexture9** ppTexture) {
  if (!ppTexture) return E_POINTER;
  *ppTexture = nullptr;

  const UINT w = (Width == 0 || Width == static_cast<UINT>(-1)) ? 64u : Width;
  const UINT h = (Height == 0 || Height == static_cast<UINT>(-1)) ? 64u : Height;
  auto* tex = new DummyDirect3DTexture9(w, h, MipLevels, Format, Pool);
  if (!tex) return E_OUTOFMEMORY;
  *ppTexture = tex;
  return S_OK;
}

HRESULT D3DXCreateTextureFromFileInMemoryEx(IDirect3DDevice9*,
                                            LPCVOID pSrcData,
                                            UINT SrcDataSize,
                                            UINT Width,
                                            UINT Height,
                                            UINT MipLevels,
                                            DWORD,
                                            D3DFORMAT Format,
                                            D3DPOOL Pool,
                                            DWORD,
                                            DWORD,
                                            D3DCOLOR ColorKey,
                                            void*,
                                            PALETTEENTRY*,
                                            IDirect3DTexture9** ppTexture) {
  if (!ppTexture) return E_POINTER;
  *ppTexture = nullptr;

  const bool default_w = (Width == 0 || Width == static_cast<UINT>(-1));
  const bool default_h = (Height == 0 || Height == static_cast<UINT>(-1));
  UINT decoded_w = 0;
  UINT decoded_h = 0;
  std::vector<uint8_t> decoded_rgba;
  std::vector<DecodedTextureMip> decoded_mips;

  if (pSrcData && SrcDataSize > 0) {
    if (DecodeTextureToRGBA(
        pSrcData,
        static_cast<size_t>(SrcDataSize),
        &decoded_w,
        &decoded_h,
        &decoded_rgba)) {
      g_tex_decode_success += 1;
      // D3DX uses zero to request every mip level stored in the source.  The
      // old bridge treated zero as "no mipmaps", so the most common/default
      // D3DX request silently uploaded level zero only.  Preserve the authored
      // DDS chain for both an explicit multi-level request and D3DX_DEFAULT.
      if (MipLevels == 0u || MipLevels > 1u) {
        DecodeDDSDXTMipsToRGBA(
            static_cast<const uint8_t*>(pSrcData),
            static_cast<size_t>(SrcDataSize),
            &decoded_mips);
      }
    } else {
      g_tex_decode_fail += 1;
    }
  }

  const UINT w = default_w ? (decoded_w > 0 ? decoded_w : 64u) : Width;
  const UINT h = default_h ? (decoded_h > 0 ? decoded_h : 64u) : Height;
  bool force_opaque_format = false;
  if (!decoded_rgba.empty() && ColorKey == 0 && Format == D3DFMT_UNKNOWN && TextureAlphaAllZero(decoded_rgba)) {
    force_opaque_format = true;
    g_tex_alpha_promoted_opaque += 1;
  }
  const D3DFORMAT texture_format =
      (Format == D3DFMT_UNKNOWN) ? (force_opaque_format ? D3DFMT_X8R8G8B8 : D3DFMT_A8R8G8B8) : Format;

  auto* tex = new DummyDirect3DTexture9(w, h, MipLevels, texture_format, Pool);
  if (!tex) return E_OUTOFMEMORY;
  if (pSrcData && SrcDataSize > 0) {
    tex->source_file_hash = Fnv1a64(
        static_cast<const uint8_t*>(pSrcData),
        static_cast<size_t>(SrcDataSize));
  }
  const std::string last_closed_path = ConsumeLastClosedDebugSourcePath();
  if (pSrcData && SrcDataSize > 0 && !last_closed_path.empty()) {
    tex->debug_source_path = last_closed_path;
    tex->debug_category_flags = ComputeTextureCategoryFlags(tex->debug_source_path);
    const uint64_t file_hash = HashTextureSourceFile(tex->debug_source_path);
    if (file_hash != 0) tex->source_file_hash = file_hash;
      }
  // TMFont2 owns a single-line 512x64 atlas in Legacy and a 512x128 2x-raster
  // atlas in Optimized.  Keep both separate from
  // ordinary RC art so optimized font smoothing does not blur every panel,
  // icon and border in the interface.
  if ((w == 512u || w == 1024u) && (h == 64u || h == 128u) && MipLevels == 1u &&
      (texture_format == D3DFMT_A4R4G4B4 ||
       texture_format == D3DFMT_A8R8G8B8)) {
    tex->debug_category_flags |= kTexCatFont | kTexCatUi;
  }
  if (!decoded_rgba.empty() && decoded_w > 0 && decoded_h > 0) {
    ApplyColorKeyRGBA(&decoded_rgba, ColorKey);
    PackRGBAForTexture(decoded_rgba, decoded_w, decoded_h, tex);
    if (!decoded_mips.empty()) {
      const size_t requested_levels = MipLevels == 0u
          ? decoded_mips.size()
          : static_cast<size_t>(MipLevels);
      decoded_mips.resize(std::min(requested_levels, decoded_mips.size()));
      for (DecodedTextureMip& mip : decoded_mips) ApplyColorKeyRGBA(&mip.rgba, ColorKey);
      tex->embedded_mips = std::move(decoded_mips);
    }
  } else {
    tex->gl_dirty = true;
  }
  *ppTexture = tex;
  return S_OK;
}

HRESULT D3DXCreateBuffer(DWORD NumBytes, ID3DXBuffer** ppBuffer) {
  if (!ppBuffer) return E_POINTER;
  *ppBuffer = new DummyD3DXBuffer(NumBytes);
  if (!*ppBuffer) return E_OUTOFMEMORY;
  return S_OK;
}

HRESULT D3DXCreateSprite(IDirect3DDevice9* device, ID3DXSprite** ppSprite) {
  if (!ppSprite) return E_POINTER;
  *ppSprite = new DummyD3DXSprite(device);
  return (*ppSprite) ? S_OK : E_OUTOFMEMORY;
}

HRESULT D3DXSaveSurfaceToFile(LPCSTR filename,
                              D3DXIMAGE_FILEFORMAT format,
                              IDirect3DSurface9* surface,
                              const PALETTEENTRY*,
                              const RECT* source_rect) {
  if (!filename || !surface) return D3DERR_INVALIDCALL;
  if (format != D3DXIFF_BMP) return E_NOTIMPL;

  auto* src = static_cast<DummyDirect3DSurface9*>(surface);
  if (!src->is_backbuffer || src->width == 0u || src->height == 0u) {
    return D3DERR_INVALIDCALL;
  }

  LONG left = 0;
  LONG top = 0;
  LONG right = static_cast<LONG>(src->width);
  LONG bottom = static_cast<LONG>(src->height);
  if (source_rect) {
    left = std::max<LONG>(0, source_rect->left);
    top = std::max<LONG>(0, source_rect->top);
    right = std::min<LONG>(static_cast<LONG>(src->width), source_rect->right);
    bottom = std::min<LONG>(static_cast<LONG>(src->height), source_rect->bottom);
  }
  if (right <= left || bottom <= top) return D3DERR_INVALIDCALL;

  const uint32_t width = static_cast<uint32_t>(right - left);
  const uint32_t height = static_cast<uint32_t>(bottom - top);
  std::vector<uint8_t> rgba(static_cast<size_t>(width) * height * 4u);

  GLint previous_pack_alignment = 4;
  glGetIntegerv(GL_PACK_ALIGNMENT, &previous_pack_alignment);
  glPixelStorei(GL_PACK_ALIGNMENT, 1);
  glReadPixels(
      left,
      static_cast<GLint>(src->height) - bottom,
      static_cast<GLsizei>(width),
      static_cast<GLsizei>(height),
      GL_RGBA,
      GL_UNSIGNED_BYTE,
      rgba.data());
  glPixelStorei(GL_PACK_ALIGNMENT, previous_pack_alignment);
  if (glGetError() != GL_NO_ERROR) return E_FAIL;

  const uint32_t row_bytes = ((width * 3u) + 3u) & ~3u;
  const uint32_t pixel_bytes = row_bytes * height;
  const uint32_t file_bytes = 14u + 40u + pixel_bytes;
  std::vector<uint8_t> bmp(file_bytes, 0u);
  const auto put16 = [&bmp](size_t offset, uint16_t value) {
    bmp[offset + 0u] = static_cast<uint8_t>(value & 0xFFu);
    bmp[offset + 1u] = static_cast<uint8_t>((value >> 8u) & 0xFFu);
  };
  const auto put32 = [&bmp](size_t offset, uint32_t value) {
    bmp[offset + 0u] = static_cast<uint8_t>(value & 0xFFu);
    bmp[offset + 1u] = static_cast<uint8_t>((value >> 8u) & 0xFFu);
    bmp[offset + 2u] = static_cast<uint8_t>((value >> 16u) & 0xFFu);
    bmp[offset + 3u] = static_cast<uint8_t>((value >> 24u) & 0xFFu);
  };

  bmp[0] = 'B';
  bmp[1] = 'M';
  put32(2u, file_bytes);
  put32(10u, 54u);
  put32(14u, 40u);
  put32(18u, width);
  put32(22u, height);  // positive height: rows are stored bottom-up
  put16(26u, 1u);
  put16(28u, 24u);
  put32(34u, pixel_bytes);

  for (uint32_t y = 0; y < height; ++y) {
    const uint8_t* in = rgba.data() + static_cast<size_t>(y) * width * 4u;
    uint8_t* out = bmp.data() + 54u + static_cast<size_t>(y) * row_bytes;
    for (uint32_t x = 0; x < width; ++x) {
      out[x * 3u + 0u] = in[x * 4u + 2u];
      out[x * 3u + 1u] = in[x * 4u + 1u];
      out[x * 3u + 2u] = in[x * 4u + 0u];
    }
  }

  const std::string normalized = NormalizeWinPath(filename);
  const std::filesystem::path output_path(normalized);
  std::error_code directory_error;
  if (output_path.has_parent_path()) {
    std::filesystem::create_directories(output_path.parent_path(), directory_error);
  }
  FILE* fp = std::fopen(output_path.string().c_str(), "wb");
  if (!fp) return E_FAIL;
  const size_t written = std::fwrite(bmp.data(), 1u, bmp.size(), fp);
  std::fclose(fp);
  if (written != bmp.size()) return E_FAIL;

  // MEMFS is not directly visible to the player. Mirror the original
  // PrintScreen behavior by downloading the generated file as well.
  EM_ASM({
    try {
      const path = UTF8ToString($0);
      const bytes = FS.readFile(path);
      const url = URL.createObjectURL(new Blob([bytes], {type: 'image/bmp'}));
      const anchor = document.createElement('a');
      anchor.href = url;
      anchor.download = path.split('/').pop() || 'Capture.bmp';
      anchor.style.display = 'none';
      document.body.appendChild(anchor);
      anchor.click();
      anchor.remove();
      setTimeout(() => URL.revokeObjectURL(url), 1000);
    } catch (_) {}
  }, normalized.c_str());
  return S_OK;
}

HRESULT D3DXCreateFont(...) {
  return E_NOTIMPL;
}

}  // extern "C"

namespace {

struct WasmD3D9State {
  EMSCRIPTEN_WEBGL_CONTEXT_HANDLE ctx = 0;
  bool webgl2 = false;
  bool scene_active = false;
  D3DVIEWPORT9 viewport{0, 0, static_cast<DWORD>(kDefaultWidth), static_cast<DWORD>(kDefaultHeight), 0.0f, 1.0f};
  DWORD src_blend = D3DBLEND_SRCALPHA;
  DWORD dst_blend = D3DBLEND_INVSRCALPHA;
  DWORD blend_op = D3DBLENDOP_ADD;
  DWORD blend_factor = 0xFFFFFFFFu;
  DWORD separate_alpha_blend_enable = 0;
  DWORD src_blend_alpha = D3DBLEND_ONE;
  DWORD dst_blend_alpha = D3DBLEND_ZERO;
  DWORD blend_op_alpha = D3DBLENDOP_ADD;
  bool blend_enabled = false;
  bool z_enable = true;
  bool z_write_enable = true;
  DWORD z_func = D3DCMP_LESSEQUAL;
  DWORD alpha_test_enable = 0;
  DWORD alpha_ref = 0;
  DWORD alpha_func = D3DCMP_ALWAYS;
  DWORD lighting_enable = 1;
  DWORD fill_mode = D3DFILL_SOLID;
  DWORD shade_mode = D3DSHADE_GOURAUD;
  DWORD specular_enable = 0;
  DWORD dither_enable = 1;
  DWORD stencil_enable = 0;
  DWORD clipping_enable = 1;
  DWORD multisample_antialias = 0;
  DWORD antialiased_line_enable = 0;
  DWORD vertex_blend = 0;
  DWORD indexed_vertex_blend_enable = 0;
  DWORD normalize_normals = 0;
  DWORD local_viewer = 0;
  DWORD fog_enable = 0;
  DWORD fog_vertex_mode = D3DFOG_NONE;
  DWORD fog_table_mode = D3DFOG_NONE;
  D3DCOLOR fog_color = 0x00000000u;
  float fog_start = 0.0f;
  float fog_end = 10000.0f;
  float fog_density = 1.0f;
  DWORD range_fog_enable = 0;
  DWORD cull_mode = D3DCULL_CCW;
  D3DCOLOR ambient = 0xFFFFFFFFu;
  D3DCOLOR texture_factor = 0xFFFFFFFFu;
  DWORD color_vertex = 1u;
  DWORD diffuse_material_source = D3DMCS_COLOR1;
  DWORD ambient_material_source = D3DMCS_MATERIAL;
  DWORD emissive_material_source = D3DMCS_MATERIAL;
  DWORD specular_material_source = D3DMCS_COLOR2;
  D3DMATERIAL9 material{
      {1.0f, 1.0f, 1.0f, 1.0f},
      {1.0f, 1.0f, 1.0f, 1.0f},
      {0.0f, 0.0f, 0.0f, 1.0f},
      {0.0f, 0.0f, 0.0f, 1.0f},
      0.0f};
  std::array<D3DLIGHT9, 8> lights{};
  std::array<BOOL, 8> light_enabled{};
};

WasmD3D9State g_wasm_d3d9_state;
bool g_texture_anisotropy_supported = false;
GLfloat g_texture_anisotropy_max = 1.0f;

struct OptimizedWorldTarget {
  GLuint draw_framebuffer = 0;
  GLuint draw_color_renderbuffer = 0;
  GLuint resolve_framebuffer = 0;
  GLuint resolve_color_texture = 0;
  GLuint depth_renderbuffer = 0;
  int width = 0;
  int height = 0;
  int samples = 1;
  bool active = false;
};

OptimizedWorldTarget g_optimized_world_target;
struct OptimizedPresentProgram {
  GLuint program = 0;
  GLint source = -1;
  GLint texel_size = -1;
  GLint sharpness = -1;
  bool ready = false;
  bool failed = false;
};
OptimizedPresentProgram g_optimized_present_program;
int g_optimized_sharpen_override = -1;
std::array<D3DXVECTOR3, 8> g_directional_to_light_view{};
bool g_directional_light_view_dirty = true;

struct WasmGLStateCache {
  struct Capability {
    bool valid = false;
    bool enabled = false;
  };

  Capability depth_test;
  Capability blend;
  Capability dither;
  Capability stencil_test;
  Capability sample_alpha_to_coverage;
  bool depth_mask_valid = false;
  GLboolean depth_mask = GL_TRUE;
  bool depth_func_valid = false;
  GLenum depth_func = GL_LEQUAL;
  bool blend_func_valid = false;
  GLenum blend_src_rgb = GL_ONE;
  GLenum blend_dst_rgb = GL_ZERO;
  GLenum blend_src_alpha = GL_ONE;
  GLenum blend_dst_alpha = GL_ZERO;
  bool blend_equation_valid = false;
  GLenum blend_equation_rgb = GL_FUNC_ADD;
  GLenum blend_equation_alpha = GL_FUNC_ADD;
  bool blend_color_valid = false;
  std::array<float, 4> blend_color{};
};

WasmGLStateCache g_gl_state_cache;

WasmGLStateCache::Capability* CachedCapability(GLenum capability) {
  switch (capability) {
    case GL_DEPTH_TEST:
      return &g_gl_state_cache.depth_test;
    case GL_BLEND:
      return &g_gl_state_cache.blend;
    case GL_DITHER:
      return &g_gl_state_cache.dither;
    case GL_STENCIL_TEST:
      return &g_gl_state_cache.stencil_test;
    case GL_SAMPLE_ALPHA_TO_COVERAGE:
      return &g_gl_state_cache.sample_alpha_to_coverage;
    default:
      return nullptr;
  }
}

void SetCapabilityCached(GLenum capability, bool enabled) {
  WasmGLStateCache::Capability* cached = CachedCapability(capability);
  if (cached && cached->valid && cached->enabled == enabled) return;

  if (enabled) glEnable(capability);
  else glDisable(capability);

  if (cached) {
    cached->valid = true;
    cached->enabled = enabled;
  }
}

void SetDepthMaskCached(GLboolean enabled) {
  if (g_gl_state_cache.depth_mask_valid && g_gl_state_cache.depth_mask == enabled) return;
  glDepthMask(enabled);
  g_gl_state_cache.depth_mask_valid = true;
  g_gl_state_cache.depth_mask = enabled;
}

void SetDepthFuncCached(GLenum func) {
  if (g_gl_state_cache.depth_func_valid && g_gl_state_cache.depth_func == func) return;
  glDepthFunc(func);
  g_gl_state_cache.depth_func_valid = true;
  g_gl_state_cache.depth_func = func;
}

void SetBlendColorCached(float r, float g, float b, float a) {
  const std::array<float, 4> color{r, g, b, a};
  if (g_gl_state_cache.blend_color_valid &&
      std::memcmp(g_gl_state_cache.blend_color.data(), color.data(), sizeof(color)) == 0) {
    return;
  }
  glBlendColor(r, g, b, a);
  g_gl_state_cache.blend_color_valid = true;
  g_gl_state_cache.blend_color = color;
}

void SetBlendFuncCached(
    GLenum src_rgb,
    GLenum dst_rgb,
    GLenum src_alpha,
    GLenum dst_alpha) {
  if (g_gl_state_cache.blend_func_valid &&
      g_gl_state_cache.blend_src_rgb == src_rgb &&
      g_gl_state_cache.blend_dst_rgb == dst_rgb &&
      g_gl_state_cache.blend_src_alpha == src_alpha &&
      g_gl_state_cache.blend_dst_alpha == dst_alpha) {
    return;
  }

  if (src_rgb != src_alpha || dst_rgb != dst_alpha) {
    glBlendFuncSeparate(src_rgb, dst_rgb, src_alpha, dst_alpha);
  } else {
    glBlendFunc(src_rgb, dst_rgb);
  }

  g_gl_state_cache.blend_func_valid = true;
  g_gl_state_cache.blend_src_rgb = src_rgb;
  g_gl_state_cache.blend_dst_rgb = dst_rgb;
  g_gl_state_cache.blend_src_alpha = src_alpha;
  g_gl_state_cache.blend_dst_alpha = dst_alpha;
}

void SetBlendEquationCached(GLenum rgb, GLenum alpha) {
  if (g_gl_state_cache.blend_equation_valid &&
      g_gl_state_cache.blend_equation_rgb == rgb &&
      g_gl_state_cache.blend_equation_alpha == alpha) {
    return;
  }

  if (rgb != alpha) glBlendEquationSeparate(rgb, alpha);
  else glBlendEquation(rgb);

  g_gl_state_cache.blend_equation_valid = true;
  g_gl_state_cache.blend_equation_rgb = rgb;
  g_gl_state_cache.blend_equation_alpha = alpha;
}

GLenum BlendFactorFromD3DRgb(DWORD blend) {
  switch (blend) {
    case D3DBLEND_ZERO: return GL_ZERO;
    case D3DBLEND_ONE: return GL_ONE;
    case D3DBLEND_SRCCOLOR: return GL_SRC_COLOR;
    case D3DBLEND_SRCCOLOR2: return GL_SRC_COLOR;
    case D3DBLEND_INVSRCCOLOR: return GL_ONE_MINUS_SRC_COLOR;
    case D3DBLEND_INVSRCCOLOR2: return GL_ONE_MINUS_SRC_COLOR;
    case D3DBLEND_SRCALPHA: return GL_SRC_ALPHA;
    case D3DBLEND_BOTHSRCALPHA: return GL_SRC_ALPHA;
    case D3DBLEND_INVSRCALPHA: return GL_ONE_MINUS_SRC_ALPHA;
    case D3DBLEND_BOTHINVSRCALPHA: return GL_ONE_MINUS_SRC_ALPHA;
    case D3DBLEND_DESTALPHA: return GL_DST_ALPHA;
    case D3DBLEND_INVDESTALPHA: return GL_ONE_MINUS_DST_ALPHA;
    case D3DBLEND_DESTCOLOR: return GL_DST_COLOR;
    case D3DBLEND_INVDESTCOLOR: return GL_ONE_MINUS_DST_COLOR;
    case D3DBLEND_SRCALPHASAT: return GL_SRC_ALPHA_SATURATE;
    case D3DBLEND_BLENDFACTOR: return GL_CONSTANT_COLOR;
    case D3DBLEND_INVBLENDFACTOR: return GL_ONE_MINUS_CONSTANT_COLOR;
    default: return GL_ONE;
  }
}

GLenum BlendFactorFromD3DAlpha(DWORD blend) {
  switch (blend) {
    case D3DBLEND_SRCCOLOR:
    case D3DBLEND_SRCALPHASAT:
    case D3DBLEND_SRCCOLOR2:
      return GL_SRC_ALPHA;
    case D3DBLEND_INVSRCCOLOR:
    case D3DBLEND_INVSRCCOLOR2:
      return GL_ONE_MINUS_SRC_ALPHA;
    case D3DBLEND_DESTCOLOR:
      return GL_DST_ALPHA;
    case D3DBLEND_INVDESTCOLOR:
      return GL_ONE_MINUS_DST_ALPHA;
    case D3DBLEND_BLENDFACTOR:
      return GL_CONSTANT_ALPHA;
    case D3DBLEND_INVBLENDFACTOR:
      return GL_ONE_MINUS_CONSTANT_ALPHA;
    default:
      return BlendFactorFromD3DRgb(blend);
  }
}

GLenum BlendOpFromD3D(DWORD op) {
  switch (op) {
    case D3DBLENDOP_SUBTRACT: return GL_FUNC_SUBTRACT;
    case D3DBLENDOP_REVSUBTRACT: return GL_FUNC_REVERSE_SUBTRACT;
    case D3DBLENDOP_MIN: return GL_MIN;
    case D3DBLENDOP_MAX: return GL_MAX;
    case D3DBLENDOP_ADD:
    default:
      return GL_FUNC_ADD;
  }
}

void ApplyBothSourceAlphaBlendPair(DWORD blend, GLenum* src_factor, GLenum* dst_factor) {
  if (!src_factor || !dst_factor) return;
  if (blend == D3DBLEND_BOTHSRCALPHA) {
    *src_factor = GL_SRC_ALPHA;
    *dst_factor = GL_ONE_MINUS_SRC_ALPHA;
  } else if (blend == D3DBLEND_BOTHINVSRCALPHA) {
    *src_factor = GL_ONE_MINUS_SRC_ALPHA;
    *dst_factor = GL_SRC_ALPHA;
  }
}

bool BlendFactorUsesConstantColor(GLenum factor) {
  return factor == GL_CONSTANT_COLOR ||
         factor == GL_ONE_MINUS_CONSTANT_COLOR ||
         factor == GL_CONSTANT_ALPHA ||
         factor == GL_ONE_MINUS_CONSTANT_ALPHA;
}

void ApplyBlendState() {
  GLenum src_rgb = BlendFactorFromD3DRgb(g_wasm_d3d9_state.src_blend);
  GLenum dst_rgb = BlendFactorFromD3DRgb(g_wasm_d3d9_state.dst_blend);
  ApplyBothSourceAlphaBlendPair(g_wasm_d3d9_state.src_blend, &src_rgb, &dst_rgb);

  const bool separate_alpha = g_wasm_d3d9_state.separate_alpha_blend_enable != 0;
  const DWORD src_alpha_state = separate_alpha ? g_wasm_d3d9_state.src_blend_alpha : g_wasm_d3d9_state.src_blend;
  const DWORD dst_alpha_state = separate_alpha ? g_wasm_d3d9_state.dst_blend_alpha : g_wasm_d3d9_state.dst_blend;
  GLenum src_alpha = BlendFactorFromD3DAlpha(src_alpha_state);
  GLenum dst_alpha = BlendFactorFromD3DAlpha(dst_alpha_state);
  ApplyBothSourceAlphaBlendPair(src_alpha_state, &src_alpha, &dst_alpha);

  const GLenum rgb_op = BlendOpFromD3D(g_wasm_d3d9_state.blend_op);
  const GLenum alpha_op = BlendOpFromD3D(separate_alpha ? g_wasm_d3d9_state.blend_op_alpha : g_wasm_d3d9_state.blend_op);

  if (BlendFactorUsesConstantColor(src_rgb) ||
      BlendFactorUsesConstantColor(dst_rgb) ||
      BlendFactorUsesConstantColor(src_alpha) ||
      BlendFactorUsesConstantColor(dst_alpha)) {
    const DWORD c = g_wasm_d3d9_state.blend_factor;
    const float a = static_cast<float>((c >> 24) & 0xFFu) / 255.0f;
    const float r = static_cast<float>((c >> 16) & 0xFFu) / 255.0f;
    const float g = static_cast<float>((c >> 8) & 0xFFu) / 255.0f;
    const float b = static_cast<float>(c & 0xFFu) / 255.0f;
    SetBlendColorCached(r, g, b, a);
  }

  SetBlendFuncCached(src_rgb, dst_rgb, src_alpha, dst_alpha);
  SetBlendEquationCached(rgb_op, alpha_op);
}

GLenum FrontFaceFromCullMode(DWORD cull_mode) {
  switch (cull_mode) {
    case D3DCULL_CW:
      return GL_CCW;
    case D3DCULL_CCW:
    default:
      return GL_CW;
  }
}

void ApplyCullState(bool mirrored_winding = false) {
  if ((g_debug_ffp_flags & kDebugDisableCull) != 0u) {
    glDisable(GL_CULL_FACE);
    return;
  }
  switch (g_wasm_d3d9_state.cull_mode) {
    case D3DCULL_NONE:
      glDisable(GL_CULL_FACE);
      return;
    case D3DCULL_CW:
    case D3DCULL_CCW:
    default: {
      GLenum front_face = FrontFaceFromCullMode(g_wasm_d3d9_state.cull_mode);
      if (mirrored_winding) {
        front_face = (front_face == GL_CCW) ? GL_CW : GL_CCW;
      }
      glEnable(GL_CULL_FACE);
      glCullFace(GL_BACK);
      glFrontFace(front_face);
      return;
    }
  }
}

GLenum DepthFuncFromD3D(DWORD func) {
  switch (func) {
    case D3DCMP_NEVER: return GL_NEVER;
    case D3DCMP_LESS: return GL_LESS;
    case D3DCMP_EQUAL: return GL_EQUAL;
    case D3DCMP_LESSEQUAL: return GL_LEQUAL;
    case D3DCMP_GREATER: return GL_GREATER;
    case D3DCMP_NOTEQUAL: return GL_NOTEQUAL;
    case D3DCMP_GREATEREQUAL: return GL_GEQUAL;
    case D3DCMP_ALWAYS: return GL_ALWAYS;
    default: return GL_LEQUAL;
  }
}

bool EnsureWasmContext() {
  if (g_wasm_d3d9_state.ctx > 0) {
    emscripten_webgl_make_context_current(g_wasm_d3d9_state.ctx);
    return true;
  }

  EmscriptenWebGLContextAttributes attrs;
  emscripten_webgl_init_context_attributes(&attrs);
  attrs.alpha = EM_FALSE;
  attrs.depth = EM_TRUE;
  attrs.stencil = EM_FALSE;
  // The original 800x600 baseline uses D3DMULTISAMPLE_NONE. Requesting MSAA
  // unconditionally changed thin geometry (especially leaves and grass) and
  // made native/WebGL pixel comparisons depend on browser sample count.
  // The optimized path resolves a separately sized world framebuffer into
  // the browser backbuffer before drawing the UI. WebGL2 forbids resolving a
  // single-sample source into a multisampled default framebuffer, so MSAA is
  // provided by the world target itself in profiles that request it instead
  // of by implicit context samples.
  attrs.antialias = EM_FALSE;
  attrs.premultipliedAlpha = EM_FALSE;
  attrs.preserveDrawingBuffer = EM_FALSE;
  attrs.failIfMajorPerformanceCaveat = EM_FALSE;
  attrs.powerPreference = wyd_optimized_view_enabled() != 0
      ? EM_WEBGL_POWER_PREFERENCE_HIGH_PERFORMANCE
      : EM_WEBGL_POWER_PREFERENCE_DEFAULT;
  attrs.majorVersion = 2;
  attrs.minorVersion = 0;

  EMSCRIPTEN_WEBGL_CONTEXT_HANDLE ctx = emscripten_webgl_create_context("#canvas", &attrs);
  if (ctx <= 0 && attrs.powerPreference != EM_WEBGL_POWER_PREFERENCE_DEFAULT) {
    attrs.powerPreference = EM_WEBGL_POWER_PREFERENCE_DEFAULT;
    ctx = emscripten_webgl_create_context("#canvas", &attrs);
  }
  bool webgl2 = (ctx > 0);
  if (ctx <= 0) {
    attrs.powerPreference = EM_WEBGL_POWER_PREFERENCE_DEFAULT;
    attrs.majorVersion = 1;
    attrs.minorVersion = 0;
    ctx = emscripten_webgl_create_context("#canvas", &attrs);
    webgl2 = false;
  }
  if (ctx <= 0) return false;

  g_wasm_d3d9_state.ctx = ctx;
  g_wasm_d3d9_state.webgl2 = webgl2;
  if (emscripten_webgl_make_context_current(ctx) != EMSCRIPTEN_RESULT_SUCCESS) return false;
  g_gl_state_cache = {};
  g_texture_anisotropy_supported =
      webgl2 &&
      emscripten_webgl_enable_extension(ctx, "EXT_texture_filter_anisotropic") == EM_TRUE;
  g_texture_anisotropy_max = 1.0f;
  if (g_texture_anisotropy_supported) {
    glGetFloatv(GL_MAX_TEXTURE_MAX_ANISOTROPY_EXT, &g_texture_anisotropy_max);
    if (!std::isfinite(g_texture_anisotropy_max) || g_texture_anisotropy_max < 1.0f) {
      g_texture_anisotropy_max = 1.0f;
    }
  }

  int canvas_w = kDefaultWidth;
  int canvas_h = kDefaultHeight;
  emscripten_get_canvas_element_size("#canvas", &canvas_w, &canvas_h);
  if (canvas_w <= 0) canvas_w = kDefaultWidth;
  if (canvas_h <= 0) canvas_h = kDefaultHeight;

  g_wasm_d3d9_state.viewport.X = 0;
  g_wasm_d3d9_state.viewport.Y = 0;
  g_wasm_d3d9_state.viewport.Width = static_cast<DWORD>(canvas_w);
  g_wasm_d3d9_state.viewport.Height = static_cast<DWORD>(canvas_h);
  g_wasm_d3d9_state.viewport.MinZ = 0.0f;
  g_wasm_d3d9_state.viewport.MaxZ = 1.0f;

  glViewport(0, 0, canvas_w, canvas_h);
  ApplyCullState();
  SetCapabilityCached(GL_DEPTH_TEST, g_wasm_d3d9_state.z_enable);
  SetDepthFuncCached(DepthFuncFromD3D(g_wasm_d3d9_state.z_func));
  SetDepthMaskCached(g_wasm_d3d9_state.z_write_enable ? GL_TRUE : GL_FALSE);
  SetCapabilityCached(GL_BLEND, false);
  ApplyBlendState();
  return true;
}

void ApplyViewport() {
  int canvas_w = static_cast<int>(std::max<DWORD>(1, g_wasm_d3d9_state.viewport.Width));
  int canvas_h = static_cast<int>(std::max<DWORD>(1, g_wasm_d3d9_state.viewport.Height));
  emscripten_get_canvas_element_size("#canvas", &canvas_w, &canvas_h);
  if (canvas_w <= 0) canvas_w = static_cast<int>(std::max<DWORD>(1, g_wasm_d3d9_state.viewport.Width));
  if (canvas_h <= 0) canvas_h = static_cast<int>(std::max<DWORD>(1, g_wasm_d3d9_state.viewport.Height));

  const bool optimized = wyd_optimized_view_enabled() != 0;
  const int logical_w = optimized ? std::max(1, wyd_optimized_css_width()) : canvas_w;
  const int logical_h = optimized ? std::max(1, wyd_optimized_css_height()) : canvas_h;
  const float scale_x = optimized
      ? static_cast<float>(canvas_w) / static_cast<float>(logical_w)
      : 1.0f;
  const float scale_y = optimized
      ? static_cast<float>(canvas_h) / static_cast<float>(logical_h)
      : 1.0f;

  const GLint vp_x = static_cast<GLint>(std::lround(
      static_cast<float>(g_wasm_d3d9_state.viewport.X) * scale_x));
  const long scaled_vp_w = std::lround(
      static_cast<float>(std::max<DWORD>(1, g_wasm_d3d9_state.viewport.Width)) * scale_x);
  const long scaled_vp_h = std::lround(
      static_cast<float>(std::max<DWORD>(1, g_wasm_d3d9_state.viewport.Height)) * scale_y);
  const GLsizei vp_w = static_cast<GLsizei>(std::max<long>(1, scaled_vp_w));
  const GLsizei vp_h = static_cast<GLsizei>(std::max<long>(1, scaled_vp_h));
  GLint vp_y = static_cast<GLint>(std::lround(
      (static_cast<float>(logical_h) -
       static_cast<float>(g_wasm_d3d9_state.viewport.Y) -
       static_cast<float>(g_wasm_d3d9_state.viewport.Height)) * scale_y));
  if (vp_y < 0) vp_y = 0;
  glViewport(vp_x, vp_y, vp_w, vp_h);

  float min_z = g_wasm_d3d9_state.viewport.MinZ;
  float max_z = g_wasm_d3d9_state.viewport.MaxZ;
  if (min_z < 0.0f) min_z = 0.0f;
  if (min_z > 1.0f) min_z = 1.0f;
  if (max_z < 0.0f) max_z = 0.0f;
  if (max_z > 1.0f) max_z = 1.0f;
  if (max_z < min_z) std::swap(min_z, max_z);
  glDepthRangef(min_z, max_z);
}

void DestroyOptimizedWorldTarget() {
  if (g_optimized_world_target.draw_color_renderbuffer != 0) {
    glDeleteRenderbuffers(1, &g_optimized_world_target.draw_color_renderbuffer);
  }
  if (g_optimized_world_target.resolve_color_texture != 0) {
    glDeleteTextures(1, &g_optimized_world_target.resolve_color_texture);
  }
  if (g_optimized_world_target.depth_renderbuffer != 0) {
    glDeleteRenderbuffers(1, &g_optimized_world_target.depth_renderbuffer);
  }
  if (g_optimized_world_target.draw_framebuffer != 0 &&
      g_optimized_world_target.draw_framebuffer !=
          g_optimized_world_target.resolve_framebuffer) {
    glDeleteFramebuffers(1, &g_optimized_world_target.draw_framebuffer);
  }
  if (g_optimized_world_target.resolve_framebuffer != 0) {
    glDeleteFramebuffers(1, &g_optimized_world_target.resolve_framebuffer);
  }
  g_optimized_world_target = {};
}

bool PresentOptimizedWorld(int canvas_width, int canvas_height, float sharpness);

float RequestedOptimizedWorldSharpness() {
  // Screen-space sharpening cannot restore geometry, normals or texture
  // detail discarded by the legacy bridge. It also amplifies ground shimmer
  // and UI halos, so the stabilized optimized path resolves without it.
  return 0.0f;
}

int RequestedOptimizedWorldSamples() {
  GLint maximum = 1;
  glGetIntegerv(GL_MAX_SAMPLES, &maximum);
  maximum = std::max(1, maximum);
  int requested = 1;
  switch (wyd_optimized_quality_profile()) {
    case 0:
      requested = wyd_optimized_world_scale() >= 0.95f ? 2 : 1;
      break;
    case 1:
      requested = 1;
      break;
    case 2:
      requested = 4;
      break;
    case 3:
      requested = maximum;
      break;
    default:
      break;
  }
  return std::max(1, std::min(requested, maximum));
}

bool EnsureOptimizedWorldTarget(int width, int height, int samples) {
  width = std::max(1, width);
  height = std::max(1, height);
  samples = std::max(1, samples);
  if (g_optimized_world_target.resolve_framebuffer != 0 &&
      g_optimized_world_target.width == width &&
      g_optimized_world_target.height == height &&
      g_optimized_world_target.samples == samples) {
    return true;
  }

  DestroyOptimizedWorldTarget();
  glGenFramebuffers(1, &g_optimized_world_target.resolve_framebuffer);
  glBindFramebuffer(GL_FRAMEBUFFER, g_optimized_world_target.resolve_framebuffer);
  glGenTextures(1, &g_optimized_world_target.resolve_color_texture);
  glBindTexture(GL_TEXTURE_2D, g_optimized_world_target.resolve_color_texture);
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
  // The official X8R8G8B8 backbuffer has no destination alpha channel.  An
  // RGBA offscreen target let earlier world draws leak alpha into subsequent
  // D3D blend factors and changed equipment materials only in Optimized.
  glTexImage2D(
      GL_TEXTURE_2D,
      0,
      GL_RGB8,
      width,
      height,
      0,
      GL_RGB,
      GL_UNSIGNED_BYTE,
      nullptr);
  glFramebufferTexture2D(
      GL_FRAMEBUFFER,
      GL_COLOR_ATTACHMENT0,
      GL_TEXTURE_2D,
      g_optimized_world_target.resolve_color_texture,
      0);

  bool complete = glCheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE;

  if (samples > 1) {
    glGenFramebuffers(1, &g_optimized_world_target.draw_framebuffer);
    glBindFramebuffer(GL_FRAMEBUFFER, g_optimized_world_target.draw_framebuffer);
    glGenRenderbuffers(1, &g_optimized_world_target.draw_color_renderbuffer);
    glBindRenderbuffer(GL_RENDERBUFFER, g_optimized_world_target.draw_color_renderbuffer);
    glRenderbufferStorageMultisample(
        GL_RENDERBUFFER, samples, GL_RGB8, width, height);
    glFramebufferRenderbuffer(
        GL_FRAMEBUFFER,
        GL_COLOR_ATTACHMENT0,
        GL_RENDERBUFFER,
        g_optimized_world_target.draw_color_renderbuffer);
  } else {
    g_optimized_world_target.draw_framebuffer =
        g_optimized_world_target.resolve_framebuffer;
  }

  glGenRenderbuffers(1, &g_optimized_world_target.depth_renderbuffer);
  glBindRenderbuffer(GL_RENDERBUFFER, g_optimized_world_target.depth_renderbuffer);
  const GLenum depth_format = wyd_optimized_quality_profile() == 1
      ? GL_DEPTH_COMPONENT16
      : GL_DEPTH_COMPONENT24;
  if (samples > 1) {
    glRenderbufferStorageMultisample(
        GL_RENDERBUFFER, samples, depth_format, width, height);
  } else {
    glRenderbufferStorage(GL_RENDERBUFFER, depth_format, width, height);
  }
  glFramebufferRenderbuffer(
      GL_FRAMEBUFFER,
      GL_DEPTH_ATTACHMENT,
      GL_RENDERBUFFER,
      g_optimized_world_target.depth_renderbuffer);

  complete = complete &&
      glCheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE;
  glBindTexture(GL_TEXTURE_2D, 0);
  glBindRenderbuffer(GL_RENDERBUFFER, 0);
  glBindFramebuffer(GL_FRAMEBUFFER, 0);
  if (!complete) {
    DestroyOptimizedWorldTarget();
    return false;
  }

  g_optimized_world_target.width = width;
  g_optimized_world_target.height = height;
  g_optimized_world_target.samples = samples;
  return true;
}

void TrackGLErrorsPostFrame();

}  // namespace

HRESULT WydD3D9Device_TestCooperativeLevel(IDirect3DDevice9*) {
  return S_OK;
}

HRESULT WydD3D9Device_Present(IDirect3DDevice9*, const RECT*, const RECT*, HWND, const void*) {
  if (!EnsureWasmContext()) return E_FAIL;
  g_debug_present_calls += 1;
  g_debug_last_present_time_ms = MillisecondsSinceStart();
  g_debug_last_present_blend_enabled = g_wasm_d3d9_state.blend_enabled ? 1u : 0u;
  g_debug_last_present_depth_enabled = g_wasm_d3d9_state.z_enable ? 1u : 0u;
  g_debug_last_present_depth_write = g_wasm_d3d9_state.z_write_enable ? 1u : 0u;
  g_debug_last_present_alpha_test = g_wasm_d3d9_state.alpha_test_enable ? 1u : 0u;
  g_debug_last_present_fog = g_wasm_d3d9_state.fog_enable ? 1u : 0u;
  g_debug_last_present_src_blend = g_wasm_d3d9_state.src_blend;
  g_debug_last_present_dst_blend = g_wasm_d3d9_state.dst_blend;
  glFlush();
  return S_OK;
}

HRESULT WydD3D9Device_BeginScene(IDirect3DDevice9*) {
  if (!EnsureWasmContext()) return E_FAIL;
  g_debug_begin_scene_calls += 1;
  BeginCompare3DStateFrame();
  ResetDrawOrderFrame();
  OpenWydNativeRendererBeginFrame();
  OpenWydNativeRendererSetPass(WydRenderPass::OpaqueWorld);
  g_wasm_d3d9_state.scene_active = true;
  return S_OK;
}

HRESULT WydD3D9Device_EndScene(IDirect3DDevice9*) {
  if (!EnsureWasmContext()) return E_FAIL;
  g_debug_end_scene_calls += 1;
  g_wasm_d3d9_state.scene_active = false;
  OpenWydNativeRendererEndFrame();
  if (CollectDetailedTelemetry() ||
      (g_debug_ffp_flags & kDebugTrackGlErrorsPerDraw) != 0u) {
    TrackGLErrorsPostFrame();
  }
  return S_OK;
}

HRESULT WydD3D9Device_Clear(
    IDirect3DDevice9*,
    DWORD,
    const D3DRECT*,
    DWORD flags,
    D3DCOLOR color,
    float z,
    DWORD) {
  if (!EnsureWasmContext()) return E_FAIL;
  g_debug_clear_calls += 1;
  g_debug_last_clear_color = color;
  g_debug_last_clear_flags = flags;
  g_debug_last_clear_z = z;
  g_debug_last_clear_time_ms = MillisecondsSinceStart();
  ApplyViewport();

  float a = static_cast<float>((color >> 24) & 0xFFu) / 255.0f;
  float r = static_cast<float>((color >> 16) & 0xFFu) / 255.0f;
  float g = static_cast<float>((color >> 8) & 0xFFu) / 255.0f;
  float b = static_cast<float>(color & 0xFFu) / 255.0f;

  GLbitfield mask = 0;
  if (flags & D3DCLEAR_TARGET) {
    glClearColor(r, g, b, a);
    mask |= GL_COLOR_BUFFER_BIT;
  }
  if (flags & D3DCLEAR_ZBUFFER) {
    glClearDepthf(z);
    SetDepthMaskCached(GL_TRUE);
    mask |= GL_DEPTH_BUFFER_BIT;
  }
  if (mask == 0) return S_OK;

  glClear(mask);
  if (flags & D3DCLEAR_ZBUFFER) {
    SetDepthMaskCached(g_wasm_d3d9_state.z_write_enable ? GL_TRUE : GL_FALSE);
  }
  if (DrawTraceIsEnabled()) {
    g_draw_trace_top_samples.clear();
    g_draw_trace_top_export_cache.clear();
    for (auto& probe : g_draw_trace_probes) {
      probe.depth_valid = false;
      probe.depth = 1.0f;
      probe.draw_serial = 0;
      probe.result.clear();
      probe.hit_count = 0;
      probe.first_hit_draw_serial = 0;
      probe.nearest_hit_draw_serial = 0;
      probe.nearest_zwrite_draw_serial = 0;
      probe.nearest_hit_depth = 1.0f;
      probe.nearest_zwrite_depth = 1.0f;
      probe.first_hit_result.clear();
      probe.nearest_hit_result.clear();
      probe.nearest_zwrite_result.clear();
    }
  }
  return S_OK;
}

HRESULT WydD3D9Device_GetDeviceCaps(IDirect3DDevice9*, D3DCAPS9* caps) {
  if (!caps) return E_POINTER;
  std::memset(caps, 0, sizeof(*caps));
  caps->DeviceType = D3DDEVTYPE_HAL;
  caps->AdapterOrdinal = 0;
  caps->MaxTextureBlendStages = 8;
  caps->MaxTextureWidth = 4096;
  caps->MaxVertexBlendMatrices = 4;
  // WYD v769 ships ps_1_1/vs_1_1 bytecode, so advertise that baseline.
  caps->PixelShaderVersion = 0xFFFF0101u;
  caps->VertexShaderVersion = 0xFFFE0101u;
  return S_OK;
}

HRESULT WydD3D9Device_SetViewport(IDirect3DDevice9*, const D3DVIEWPORT9* vp) {
  if (vp) g_wasm_d3d9_state.viewport = *vp;
  if (!EnsureWasmContext()) return E_FAIL;
  ApplyViewport();
  return S_OK;
}

HRESULT WydD3D9Device_SetMaterial(IDirect3DDevice9*, const D3DMATERIAL9* material) {
  if (!material) return E_POINTER;
  g_wasm_d3d9_state.material = *material;
  g_material_set_calls += 1;
  return S_OK;
}

HRESULT WydD3D9Device_GetMaterial(IDirect3DDevice9*, D3DMATERIAL9* material) {
  if (!material) return E_POINTER;
  *material = g_wasm_d3d9_state.material;
  return S_OK;
}

HRESULT WydD3D9Device_SetLight(IDirect3DDevice9*, DWORD index, const D3DLIGHT9* light) {
  if (!light) return E_POINTER;
  if (index >= g_wasm_d3d9_state.lights.size()) return D3DERR_INVALIDCALL;
  g_wasm_d3d9_state.lights[index] = *light;
  g_directional_light_view_dirty = true;
  g_light_set_calls += 1;
  return S_OK;
}

HRESULT WydD3D9Device_GetLight(IDirect3DDevice9*, DWORD index, D3DLIGHT9* light) {
  if (!light) return E_POINTER;
  if (index >= g_wasm_d3d9_state.lights.size()) return D3DERR_INVALIDCALL;
  *light = g_wasm_d3d9_state.lights[index];
  return S_OK;
}

HRESULT WydD3D9Device_LightEnable(IDirect3DDevice9*, DWORD index, BOOL enable) {
  if (index >= g_wasm_d3d9_state.light_enabled.size()) return D3DERR_INVALIDCALL;
  g_wasm_d3d9_state.light_enabled[index] = enable ? 1 : 0;
  g_light_enable_calls += 1;
  return S_OK;
}

HRESULT WydD3D9Device_GetLightEnable(IDirect3DDevice9*, DWORD index, BOOL* enable) {
  if (!enable) return E_POINTER;
  if (index >= g_wasm_d3d9_state.light_enabled.size()) return D3DERR_INVALIDCALL;
  *enable = g_wasm_d3d9_state.light_enabled[index] ? 1 : 0;
  return S_OK;
}

HRESULT WydD3D9Device_SetRenderState(IDirect3DDevice9*, D3DRENDERSTATETYPE state, DWORD value) {
  if (!EnsureWasmContext()) return E_FAIL;

  switch (state) {
    case D3DRS_ZENABLE:
      g_wasm_d3d9_state.z_enable = (value != 0);
      SetCapabilityCached(GL_DEPTH_TEST, g_wasm_d3d9_state.z_enable);
      break;
    case D3DRS_ZWRITEENABLE:
      g_wasm_d3d9_state.z_write_enable = (value != 0);
      SetDepthMaskCached(g_wasm_d3d9_state.z_write_enable ? GL_TRUE : GL_FALSE);
      break;
    case D3DRS_ZFUNC:
      g_wasm_d3d9_state.z_func = value;
      SetDepthFuncCached(DepthFuncFromD3D(value));
      break;
    case D3DRS_ALPHABLENDENABLE:
      g_wasm_d3d9_state.blend_enabled = (value != 0);
      SetCapabilityCached(GL_BLEND, g_wasm_d3d9_state.blend_enabled);
      ApplyBlendState();
      break;
    case D3DRS_SRCBLEND:
      g_wasm_d3d9_state.src_blend = value;
      ApplyBlendState();
      break;
    case D3DRS_DESTBLEND:
      g_wasm_d3d9_state.dst_blend = value;
      ApplyBlendState();
      break;
    case D3DRS_BLENDOP:
      g_wasm_d3d9_state.blend_op = value;
      ApplyBlendState();
      break;
    case D3DRS_BLENDFACTOR:
      g_wasm_d3d9_state.blend_factor = value;
      ApplyBlendState();
      break;
    case D3DRS_SEPARATEALPHABLENDENABLE:
      g_wasm_d3d9_state.separate_alpha_blend_enable = value;
      ApplyBlendState();
      break;
    case D3DRS_SRCBLENDALPHA:
      g_wasm_d3d9_state.src_blend_alpha = value;
      ApplyBlendState();
      break;
    case D3DRS_DESTBLENDALPHA:
      g_wasm_d3d9_state.dst_blend_alpha = value;
      ApplyBlendState();
      break;
    case D3DRS_BLENDOPALPHA:
      g_wasm_d3d9_state.blend_op_alpha = value;
      ApplyBlendState();
      break;
    case D3DRS_ALPHATESTENABLE:
      g_wasm_d3d9_state.alpha_test_enable = value;
      break;
    case D3DRS_ALPHAREF:
      g_wasm_d3d9_state.alpha_ref = value;
      break;
    case D3DRS_ALPHAFUNC:
      g_wasm_d3d9_state.alpha_func = value;
      break;
    case D3DRS_LIGHTING:
      g_wasm_d3d9_state.lighting_enable = value;
      break;
    case D3DRS_FILLMODE:
      g_wasm_d3d9_state.fill_mode = value;
      break;
    case D3DRS_SHADEMODE:
      g_wasm_d3d9_state.shade_mode = value;
      break;
    case D3DRS_SPECULARENABLE:
      g_wasm_d3d9_state.specular_enable = value;
      break;
    case D3DRS_DITHERENABLE:
      g_wasm_d3d9_state.dither_enable = value;
      SetCapabilityCached(GL_DITHER, value != 0);
      break;
    case D3DRS_STENCILENABLE:
      g_wasm_d3d9_state.stencil_enable = value;
      SetCapabilityCached(GL_STENCIL_TEST, value != 0);
      break;
    case D3DRS_CLIPPING:
      g_wasm_d3d9_state.clipping_enable = value;
      break;
    case D3DRS_MULTISAMPLEANTIALIAS:
      g_wasm_d3d9_state.multisample_antialias = value;
      break;
    case D3DRS_ANTIALIASEDLINEENABLE:
      g_wasm_d3d9_state.antialiased_line_enable = value;
      break;
    case D3DRS_VERTEXBLEND:
      g_wasm_d3d9_state.vertex_blend = value;
      break;
    case D3DRS_INDEXEDVERTEXBLENDENABLE:
      g_wasm_d3d9_state.indexed_vertex_blend_enable = value;
      break;
    case D3DRS_NORMALIZENORMALS:
      g_wasm_d3d9_state.normalize_normals = value;
      break;
    case D3DRS_LOCALVIEWER:
      g_wasm_d3d9_state.local_viewer = value;
      break;
    case D3DRS_FOGENABLE:
      g_wasm_d3d9_state.fog_enable = value;
      break;
    case D3DRS_FOGCOLOR:
      g_wasm_d3d9_state.fog_color = value;
      break;
    case D3DRS_FOGVERTEXMODE:
      g_wasm_d3d9_state.fog_vertex_mode = value;
      break;
    case D3DRS_FOGTABLEMODE:
      g_wasm_d3d9_state.fog_table_mode = value;
      break;
    case D3DRS_FOGSTART:
      g_wasm_d3d9_state.fog_start = FloatFromDWORD(value);
      break;
    case D3DRS_FOGEND:
      g_wasm_d3d9_state.fog_end = FloatFromDWORD(value);
      break;
    case D3DRS_FOGDENSITY:
      g_wasm_d3d9_state.fog_density = FloatFromDWORD(value);
      break;
    case D3DRS_RANGEFOGENABLE:
      g_wasm_d3d9_state.range_fog_enable = value;
      break;
    case D3DRS_AMBIENT:
      g_wasm_d3d9_state.ambient = value;
      break;
    case D3DRS_TEXTUREFACTOR:
      g_wasm_d3d9_state.texture_factor = value;
      break;
    case D3DRS_CULLMODE:
      g_wasm_d3d9_state.cull_mode = value;
      ApplyCullState();
      break;
    case D3DRS_COLORVERTEX:
      g_wasm_d3d9_state.color_vertex = value ? 1u : 0u;
      break;
    case D3DRS_DIFFUSEMATERIALSOURCE:
      g_wasm_d3d9_state.diffuse_material_source = value;
      break;
    case D3DRS_AMBIENTMATERIALSOURCE:
      g_wasm_d3d9_state.ambient_material_source = value;
      break;
    case D3DRS_EMISSIVEMATERIALSOURCE:
      g_wasm_d3d9_state.emissive_material_source = value;
      break;
    case D3DRS_SPECULARMATERIALSOURCE:
      g_wasm_d3d9_state.specular_material_source = value;
      break;
    default:
      break;
  }

  return S_OK;
}

namespace {

constexpr int kMaxTextureStages = 8;
constexpr int kMaxWorldMatrices = 32;
constexpr float kEpsilonW = 1.0e-7f;

struct FFPVertex {
  float x = 0.0f;
  float y = 0.0f;
  float z = 0.0f;
  float w = 1.0f;
  float u0 = 0.0f;
  float v0 = 0.0f;
  float u1 = 0.0f;
  float v1 = 0.0f;
  float cam_pos_x = 0.0f;
  float cam_pos_y = 0.0f;
  float cam_pos_z = 1.0f;
  float cam_nrm_x = 0.0f;
  float cam_nrm_y = 0.0f;
  float cam_nrm_z = 1.0f;
  // Negative means that the fixed-function fog equation should be used.
  // Legacy programmable shaders can provide their oFog result here.
  float shader_fog_factor = -1.0f;
  uint8_t r = 255;
  uint8_t g = 255;
  uint8_t b = 255;
  uint8_t a = 255;
};

struct WasmDrawScratch {
  std::vector<FFPVertex> decoded_vertices;
  std::vector<uint32_t> decoded_indices;
  std::vector<uint8_t> raw_color_vertices;
};

WasmDrawScratch g_draw_scratch;

struct WasmFFPProgram {
  struct UniformCacheEntry {
    bool valid = false;
    uint8_t kind = 0;
    uint8_t bytes = 0;
    std::array<uint8_t, 64> data{};
  };

  GLuint program = 0;
  std::array<GLuint, 3> vbo{};
  std::array<GLuint, 3> ibo{};
  size_t dynamic_buffer_index = 0;
  bool program_bound = false;
  bool vertex_input_bound = false;
  bool index_buffer_bound = false;
  GLint attr_pos = -1;
  GLint attr_uv0 = -1;
  GLint attr_uv1 = -1;
  GLint attr_cam_pos = -1;
  GLint attr_cam_nrm = -1;
  GLint attr_color = -1;
  GLint attr_shader_fog = -1;
  GLint uni_sampler0 = -1;
  GLint uni_sampler1 = -1;
  GLint uni_use_texture0 = -1;
  GLint uni_use_texture1 = -1;
  GLint uni_color_op0 = -1;
  GLint uni_color_arg10 = -1;
  GLint uni_color_arg20 = -1;
  GLint uni_alpha_op0 = -1;
  GLint uni_alpha_arg10 = -1;
  GLint uni_alpha_arg20 = -1;
  GLint uni_color_op1 = -1;
  GLint uni_color_arg11 = -1;
  GLint uni_color_arg21 = -1;
  GLint uni_alpha_op1 = -1;
  GLint uni_alpha_arg11 = -1;
  GLint uni_alpha_arg21 = -1;
  GLint uni_stage0_texcoord_set = -1;
  GLint uni_stage1_texcoord_set = -1;
  GLint uni_stage0_tci_mode = -1;
  GLint uni_stage1_tci_mode = -1;
  GLint uni_tex_transform0 = -1;
  GLint uni_tex_transform1 = -1;
  GLint uni_tex_transform_flags0 = -1;
  GLint uni_tex_transform_flags1 = -1;
  GLint uni_texture_factor = -1;
  GLint uni_ambient = -1;
  GLint uni_lighting_enable = -1;
  GLint uni_blend_enable = -1;
  GLint uni_alpha_test_enable = -1;
  GLint uni_alpha_ref = -1;
  GLint uni_alpha_func = -1;
  GLint uni_debug_flags = -1;
  GLint uni_fog_color = -1;
  GLint uni_fog_enable = -1;
  GLint uni_fog_mode = -1;
  GLint uni_fog_start = -1;
  GLint uni_fog_end = -1;
  GLint uni_fog_density = -1;
  GLint uni_range_fog_enable = -1;
  std::array<UniformCacheEntry, 128> uniform_cache{};
  bool ready = false;
};

struct WasmFixedFunctionState {
  D3DMATRIX world[kMaxWorldMatrices]{};
  D3DMATRIX view{};
  D3DMATRIX proj{};
  D3DMATRIX tex[kMaxTextureStages]{};
  DWORD current_fvf = D3DFVF_XYZ | D3DFVF_DIFFUSE;
  IDirect3DVertexDeclaration9* vertex_decl = nullptr;
  IDirect3DVertexShader9* vertex_shader = nullptr;
  IDirect3DPixelShader9* pixel_shader = nullptr;
  std::array<float, 256 * 4> vertex_shader_constants{};
  IDirect3DVertexBuffer9* stream0 = nullptr;
  UINT stream0_offset = 0;
  UINT stream0_stride = 0;
  IDirect3DIndexBuffer9* indices = nullptr;
  std::array<IDirect3DBaseTexture9*, kMaxTextureStages> textures{};
  std::array<std::array<DWORD, 32>, kMaxTextureStages> tex_stage{};
  std::array<std::array<DWORD, 16>, kMaxTextureStages> sampler{};
  uint64_t draw_calls = 0;
  uint64_t primitive_count = 0;
  uint64_t shader_draw_skipped = 0;
};

struct WasmNativeActorProgram {
  GLuint program = 0;
  GLuint bone_ubo = 0;
  GLint uni_clip_rows = -1;
  GLint uni_normal_rows = -1;
  GLint uni_c0 = -1;
  GLint uni_light = -1;
  GLint uni_fog_params = -1;
  GLint uni_ambient = -1;
  GLint uni_diffuse = -1;
  GLint uni_material_specular = -1;
  GLint uni_material_power = -1;
  GLint uni_viewport_inv = -1;
  GLint uni_influence_count = -1;
  GLint uni_palette_size = -1;
  GLint uni_index_swizzle = -1;
  GLint uni_skinmesh_variant = -1;
  GLint uni_sampler0 = -1;
  GLint uni_sampler1 = -1;
  GLint uni_use_texture0 = -1;
  GLint uni_use_texture1 = -1;
  GLint uni_color_op0 = -1;
  GLint uni_color_arg10 = -1;
  GLint uni_color_arg20 = -1;
  GLint uni_alpha_op0 = -1;
  GLint uni_alpha_arg10 = -1;
  GLint uni_alpha_arg20 = -1;
  GLint uni_color_op1 = -1;
  GLint uni_color_arg11 = -1;
  GLint uni_color_arg21 = -1;
  GLint uni_alpha_op1 = -1;
  GLint uni_alpha_arg11 = -1;
  GLint uni_alpha_arg21 = -1;
  GLint uni_texture_factor = -1;
  GLint uni_alpha_test_enable = -1;
  GLint uni_alpha_ref = -1;
  GLint uni_alpha_func = -1;
  GLint uni_fog_color = -1;
  GLint uni_fog_enable = -1;
  GLint uni_additive_bright = -1;
  GLint uni_linear_color = -1;
  bool ready = false;
  bool failed = false;
};

struct WasmNativeTerrainProgram {
  GLuint program = 0;
  std::array<GLuint, 3> vbo{};
  std::array<GLsizeiptr, 3> capacities{};
  size_t ring_index = 0;
  GLint uni_world_view = -1;
  GLint uni_world_view_normal = -1;
  GLint uni_wvp = -1;
  GLint uni_viewport_inv = -1;
  GLint uni_sampler0 = -1;
  GLint uni_sampler1 = -1;
  GLint uni_use_texture0 = -1;
  GLint uni_use_texture1 = -1;
  GLint uni_color_op0 = -1;
  GLint uni_color_op1 = -1;
  GLint uni_lighting_enable = -1;
  GLint uni_global_ambient = -1;
  GLint uni_material_diffuse = -1;
  GLint uni_material_ambient = -1;
  GLint uni_material_emissive = -1;
  GLint uni_diffuse_source = -1;
  GLint uni_ambient_source = -1;
  GLint uni_emissive_source = -1;
  GLint uni_light_count = -1;
  GLint uni_light_type = -1;
  GLint uni_light_position = -1;
  GLint uni_light_direction = -1;
  GLint uni_light_diffuse = -1;
  GLint uni_light_ambient = -1;
  GLint uni_light_range = -1;
  GLint uni_light_attenuation = -1;
  GLint uni_light_spot = -1;
  GLint uni_fog_enable = -1;
  GLint uni_fog_mode = -1;
  GLint uni_fog_start = -1;
  GLint uni_fog_end = -1;
  GLint uni_fog_density = -1;
  GLint uni_range_fog_enable = -1;
  GLint uni_fog_color = -1;
  GLint uni_alpha_test_enable = -1;
  GLint uni_alpha_ref = -1;
  GLint uni_alpha_func = -1;
  GLint uni_linear_color = -1;
  bool ready = false;
  bool failed = false;
};

struct WasmNativeColorProgram {
  GLuint program = 0;
  std::array<GLuint, 3> vbo{};
  std::array<GLsizeiptr, 3> capacities{};
  size_t ring_index = 0;
  GLint uni_wvp = -1;
  GLint uni_world_view = -1;
  GLint uni_viewport_inv = -1;
  GLint uni_viewport_origin = -1;
  GLint uni_screen_space = -1;
  GLint uni_sampler0 = -1;
  GLint uni_use_texture0 = -1;
  GLint uni_color_op0 = -1;
  GLint uni_color_arg10 = -1;
  GLint uni_color_arg20 = -1;
  GLint uni_alpha_op0 = -1;
  GLint uni_alpha_arg10 = -1;
  GLint uni_alpha_arg20 = -1;
  GLint uni_texture_factor = -1;
  GLint uni_fog_enable = -1;
  GLint uni_fog_mode = -1;
  GLint uni_fog_start = -1;
  GLint uni_fog_end = -1;
  GLint uni_fog_density = -1;
  GLint uni_range_fog_enable = -1;
  GLint uni_fog_color = -1;
  GLint uni_alpha_test_enable = -1;
  GLint uni_alpha_ref = -1;
  GLint uni_alpha_func = -1;
  bool ready = false;
  bool failed = false;
};

struct Compare3DState {
  bool armed = false;
  bool valid = false;
  uint32_t sequence = 0;
  uint32_t frame_serial = 0;
  uint32_t draw_serial = 0;
  uint64_t begin_draw_calls = 0;
  std::array<D3DMATRIX, 3> matrices{};
};

WasmFFPProgram g_ffp_program;
WasmNativeActorProgram g_native_actor_program;
WasmNativeTerrainProgram g_native_terrain_program;
WasmNativeColorProgram g_native_color_program;
WasmFixedFunctionState g_ffp_state;
Compare3DState g_compare_3d_state;
DummyDirect3DSurface9* g_default_color_surface = nullptr;
DummyDirect3DSurface9* g_default_depth_surface = nullptr;
bool g_ffp_state_initialized = false;

bool UpdateUniformCache(GLint location, uint8_t kind, const void* data, size_t bytes) {
  if (location < 0 || !data || bytes == 0) return false;
  if (location >= static_cast<GLint>(g_ffp_program.uniform_cache.size()) ||
      bytes > g_ffp_program.uniform_cache[0].data.size()) {
    return true;
  }

  auto& cached = g_ffp_program.uniform_cache[static_cast<size_t>(location)];
  if (cached.valid &&
      cached.kind == kind &&
      cached.bytes == bytes &&
      std::memcmp(cached.data.data(), data, bytes) == 0) {
    return false;
  }

  cached.valid = true;
  cached.kind = kind;
  cached.bytes = static_cast<uint8_t>(bytes);
  std::memcpy(cached.data.data(), data, bytes);
  return true;
}

void SetUniform1iCached(GLint location, GLint value) {
  if (location >= 0 && UpdateUniformCache(location, 1, &value, sizeof(value)))
    glUniform1i(location, value);
}

void SetUniform1fCached(GLint location, GLfloat value) {
  if (location >= 0 && UpdateUniformCache(location, 2, &value, sizeof(value)))
    glUniform1f(location, value);
}

void SetUniform4fCached(GLint location, GLfloat x, GLfloat y, GLfloat z, GLfloat w) {
  const GLfloat values[4]{x, y, z, w};
  if (location >= 0 && UpdateUniformCache(location, 3, values, sizeof(values)))
    glUniform4fv(location, 1, values);
}

void SetUniformMatrix4Cached(GLint location, const GLfloat* value) {
  if (location >= 0 && value &&
      UpdateUniformCache(location, 4, value, sizeof(GLfloat) * 16u)) {
    glUniformMatrix4fv(location, 1, GL_FALSE, value);
  }
}

template <typename T>
T ReadUnaligned(const uint8_t* ptr) {
  T out{};
  if (!ptr) return out;
  std::memcpy(&out, ptr, sizeof(T));
  return out;
}

uint64_t Fnv1a64(const uint8_t* data, size_t size) {
  // 64-bit FNV-1a offset basis.  Keep this in hexadecimal so a missing
  // decimal digit cannot silently disable every hash-selected shader path.
  constexpr uint64_t kOffset = 0xcbf29ce484222325ull;
  constexpr uint64_t kPrime = 1099511628211ull;
  uint64_t h = kOffset;
  for (size_t i = 0; i < size; ++i) {
    h ^= static_cast<uint64_t>(data[i]);
    h *= kPrime;
  }
  return h;
}

uint64_t HashShaderBytecode(const std::vector<DWORD>& bytecode) {
  if (bytecode.empty()) return 0;
  return Fnv1a64(
      reinterpret_cast<const uint8_t*>(bytecode.data()),
      bytecode.size() * sizeof(DWORD));
}

uint64_t HashTextureSourceFile(const std::string& source_path) {
  if (source_path.empty()) return 0;
  const std::filesystem::path resolved = ResolveCaseInsensitivePath(source_path.c_str());
  std::ifstream input(resolved, std::ios::binary);
  if (!input) return 0;
  std::vector<uint8_t> bytes(
      (std::istreambuf_iterator<char>(input)),
      std::istreambuf_iterator<char>());
  return bytes.empty() ? 0 : Fnv1a64(bytes.data(), bytes.size());
}

std::string OptimizedHdVirtualPath(const std::string& source_path) {
  std::string normalized = ToLowerCopy(NormalizeWinPath(source_path.c_str()));
  while (!normalized.empty() && normalized.front() == '/') normalized.erase(normalized.begin());
  static constexpr std::array<const char*, 5> kAssetRoots{
      "mesh/", "env/", "effect/", "ui/", "nui/"};
  size_t asset_offset = std::string::npos;
  for (const char* root : kAssetRoots) {
    const size_t found = normalized.find(root);
    if (found != std::string::npos &&
        (asset_offset == std::string::npos || found < asset_offset)) {
      asset_offset = found;
    }
  }
  if (asset_offset == std::string::npos) return {};
  normalized.erase(0, asset_offset);
  if (normalized.find("..") != std::string::npos) return {};
  return "/OptimizedHD/" + normalized + ".owhd";
}

void TrackOptimizedHdSample(const std::string& value) {
  if (g_optimized_offline_hd_samples.size() < 64u)
    g_optimized_offline_hd_samples.push_back(value);
}

bool EnsureOptimizedOfflineHdTexture(DummyDirect3DTexture9* tex) {
  if (!tex || tex->optimized_hd_checked) return tex && tex->optimized_hd_valid;
  tex->optimized_hd_checked = true;
  if (!g_optimized_offline_hd_enabled || wyd_optimized_view_enabled() == 0 ||
      !OpenWydNativeRendererEnabled() || tex->source_file_hash == 0 ||
      tex->debug_source_path.empty()) {
    return false;
  }

  const std::string virtual_path = OptimizedHdVirtualPath(tex->debug_source_path);
  if (virtual_path.empty()) return false;
  const std::filesystem::path resolved = ResolveCaseInsensitivePath(virtual_path.c_str());
  std::error_code file_error;
  if (!std::filesystem::is_regular_file(resolved, file_error) || file_error) return false;
  const uintmax_t file_size = std::filesystem::file_size(resolved, file_error);
  constexpr uintmax_t kMaxOptimizedHdBytes = 256u * 1024u * 1024u;
  if (file_error || file_size < 40u || file_size > kMaxOptimizedHdBytes) {
    ++g_optimized_offline_hd_rejected;
    TrackOptimizedHdSample(tex->debug_source_path + " rejected:size");
    return false;
  }

  std::ifstream input(resolved, std::ios::binary);
  std::vector<uint8_t> bytes(
      (std::istreambuf_iterator<char>(input)),
      std::istreambuf_iterator<char>());
  static constexpr std::array<uint8_t, 8> kMagic{
      'O', 'W', 'H', 'D', 'v', '1', 0, 0};
  const auto reject = [&](const char* reason) {
    ++g_optimized_offline_hd_rejected;
    TrackOptimizedHdSample(tex->debug_source_path + " rejected:" + reason);
    return false;
  };
  if (bytes.size() != static_cast<size_t>(file_size) || bytes.size() < 40u ||
      std::memcmp(bytes.data(), kMagic.data(), kMagic.size()) != 0) {
    return reject("header");
  }

  const uint32_t version = ReadUnaligned<uint32_t>(bytes.data() + 8u);
  const uint32_t header_size = ReadUnaligned<uint32_t>(bytes.data() + 12u);
  const uint64_t source_hash = ReadUnaligned<uint64_t>(bytes.data() + 16u);
  const uint32_t source_width = ReadUnaligned<uint32_t>(bytes.data() + 24u);
  const uint32_t source_height = ReadUnaligned<uint32_t>(bytes.data() + 28u);
  const uint32_t mip_count = ReadUnaligned<uint32_t>(bytes.data() + 32u);
  if (version != 1u || header_size != 40u || source_hash != tex->source_file_hash ||
      source_width != tex->width || source_height != tex->height ||
      mip_count == 0u || mip_count > 16u) {
    return reject("identity");
  }

  GLint max_texture_size = 0;
  glGetIntegerv(GL_MAX_TEXTURE_SIZE, &max_texture_size);
  size_t cursor = header_size;
  std::vector<DecodedTextureMip> mips;
  mips.reserve(mip_count);
  uint32_t previous_width = 0;
  uint32_t previous_height = 0;
  for (uint32_t level = 0; level < mip_count; ++level) {
    if (cursor > bytes.size() || bytes.size() - cursor < 12u) return reject("truncated");
    const uint32_t width = ReadUnaligned<uint32_t>(bytes.data() + cursor);
    const uint32_t height = ReadUnaligned<uint32_t>(bytes.data() + cursor + 4u);
    const uint32_t rgba_bytes = ReadUnaligned<uint32_t>(bytes.data() + cursor + 8u);
    cursor += 12u;
    const uint64_t expected_bytes = static_cast<uint64_t>(width) * height * 4u;
    if (width == 0u || height == 0u || width > static_cast<uint32_t>(max_texture_size) ||
        height > static_cast<uint32_t>(max_texture_size) || expected_bytes != rgba_bytes ||
        cursor > bytes.size() || rgba_bytes > bytes.size() - cursor) {
      return reject("mip");
    }
    if (level == 0u) {
      if (width <= source_width || height <= source_height ||
          width / source_width != height / source_height) {
        return reject("scale");
      }
    } else if (width != std::max(1u, previous_width / 2u) ||
               height != std::max(1u, previous_height / 2u)) {
      return reject("chain");
    }
    DecodedTextureMip mip{};
    mip.width = width;
    mip.height = height;
    mip.rgba.assign(bytes.begin() + static_cast<ptrdiff_t>(cursor),
                    bytes.begin() + static_cast<ptrdiff_t>(cursor + rgba_bytes));
    mips.push_back(std::move(mip));
    cursor += rgba_bytes;
    previous_width = width;
    previous_height = height;
  }
  if (cursor != bytes.size()) return reject("trailing");

  tex->optimized_hd_mips = std::move(mips);
  tex->optimized_hd_valid = true;
  ++g_optimized_offline_hd_loaded;
  g_optimized_offline_hd_source_pixels +=
      static_cast<uint64_t>(source_width) * source_height;
  g_optimized_offline_hd_physical_pixels +=
      static_cast<uint64_t>(tex->optimized_hd_mips.front().width) *
      tex->optimized_hd_mips.front().height;
  TrackOptimizedHdSample(
      tex->debug_source_path + " " + std::to_string(source_width) + "x" +
      std::to_string(source_height) + "->" +
      std::to_string(tex->optimized_hd_mips.front().width) + "x" +
      std::to_string(tex->optimized_hd_mips.front().height));
  return true;
}

extern "C" void wyd_d3d9_set_optimized_offline_hd_enabled(int enabled) {
  g_optimized_offline_hd_enabled = enabled != 0;
}

extern "C" int wyd_d3d9_optimized_offline_hd_enabled() {
  return g_optimized_offline_hd_enabled ? 1 : 0;
}

extern "C" uint32_t wyd_d3d9_optimized_offline_hd_loaded() {
  return static_cast<uint32_t>(g_optimized_offline_hd_loaded);
}

extern "C" uint32_t wyd_d3d9_optimized_offline_hd_rejected() {
  return static_cast<uint32_t>(g_optimized_offline_hd_rejected);
}

extern "C" uint32_t wyd_d3d9_optimized_offline_hd_source_pixels() {
  return static_cast<uint32_t>(g_optimized_offline_hd_source_pixels);
}

extern "C" uint32_t wyd_d3d9_optimized_offline_hd_physical_pixels() {
  return static_cast<uint32_t>(g_optimized_offline_hd_physical_pixels);
}

extern "C" uint32_t wyd_d3d9_optimized_offline_hd_sample_count() {
  return static_cast<uint32_t>(g_optimized_offline_hd_samples.size());
}

extern "C" const char* wyd_d3d9_optimized_offline_hd_sample(uint32_t index) {
  return index < g_optimized_offline_hd_samples.size()
      ? g_optimized_offline_hd_samples[index].c_str()
      : "";
}

extern "C" uint32_t wyd_d3d9_drawn_texture_path_count() {
  return static_cast<uint32_t>(g_drawn_texture_paths.size());
}

extern "C" const char* wyd_d3d9_drawn_texture_path(uint32_t index) {
  return index < g_drawn_texture_paths.size() ? g_drawn_texture_paths[index].c_str() : "";
}

void TrackShaderCreate(
    std::unordered_map<uint64_t, ShaderTelemetryEntry>* map,
    uint64_t hash,
    uint32_t dword_count,
    uint32_t version_token) {
  if (!map || hash == 0) return;
  ShaderTelemetryEntry& entry = (*map)[hash];
  entry.creates += 1;
  if (entry.dword_count == 0) entry.dword_count = dword_count;
  if (entry.version_token == 0) entry.version_token = version_token;
}

void TrackShaderBind(
    std::unordered_map<uint64_t, ShaderTelemetryEntry>* map,
    uint64_t hash) {
  if (!map || hash == 0) return;
  (*map)[hash].binds += 1;
}

void TrackShaderDrawUsed(
    std::unordered_map<uint64_t, ShaderTelemetryEntry>* map,
    uint64_t hash) {
  if (!map || hash == 0) return;
  (*map)[hash].draws_used += 1;
}

void TrackShaderDrawSkipped(
    std::unordered_map<uint64_t, ShaderTelemetryEntry>* map,
    uint64_t hash) {
  if (!map || hash == 0) return;
  (*map)[hash].draws_skipped += 1;
}

std::pair<uint64_t, ShaderTelemetryEntry> TopShaderTelemetryEntry(
    const std::unordered_map<uint64_t, ShaderTelemetryEntry>& map,
    size_t rank) {
  std::vector<std::pair<uint64_t, ShaderTelemetryEntry>> entries;
  entries.reserve(map.size());
  for (const auto& kv : map) entries.push_back(kv);
  std::sort(entries.begin(), entries.end(), [](const auto& a, const auto& b) {
    if (a.second.draws_used != b.second.draws_used) return a.second.draws_used > b.second.draws_used;
    if (a.second.binds != b.second.binds) return a.second.binds > b.second.binds;
    return a.first < b.first;
  });
  if (rank >= entries.size()) return {0u, ShaderTelemetryEntry{}};
  return entries[rank];
}

void SetIdentity(D3DMATRIX* mat) {
  if (!mat) return;
  std::memset(mat, 0, sizeof(*mat));
  mat->_11 = mat->_22 = mat->_33 = mat->_44 = 1.0f;
}

void EnsureFFPStateInitialized() {
  if (g_ffp_state_initialized) return;
  for (int i = 0; i < kMaxWorldMatrices; ++i) SetIdentity(&g_ffp_state.world[i]);
  SetIdentity(&g_ffp_state.view);
  SetIdentity(&g_ffp_state.proj);
  for (int i = 0; i < kMaxTextureStages; ++i) SetIdentity(&g_ffp_state.tex[i]);
  for (int i = 0; i < kMaxTextureStages; ++i) {
    g_ffp_state.tex_stage[i].fill(0);
    g_ffp_state.sampler[i].fill(0);
    g_ffp_state.sampler[i][D3DSAMP_ADDRESSU] = D3DTADDRESS_WRAP;
    g_ffp_state.sampler[i][D3DSAMP_ADDRESSV] = D3DTADDRESS_WRAP;
    g_ffp_state.sampler[i][D3DSAMP_MAGFILTER] = D3DTEXF_LINEAR;
    g_ffp_state.sampler[i][D3DSAMP_MINFILTER] = D3DTEXF_LINEAR;
    g_ffp_state.sampler[i][D3DSAMP_MIPFILTER] = D3DTEXF_LINEAR;
    g_ffp_state.tex_stage[i][D3DTSS_COLORARG1] = D3DTA_TEXTURE;
    g_ffp_state.tex_stage[i][D3DTSS_COLORARG2] = D3DTA_CURRENT;
    g_ffp_state.tex_stage[i][D3DTSS_ALPHAARG1] = D3DTA_TEXTURE;
    g_ffp_state.tex_stage[i][D3DTSS_ALPHAARG2] = D3DTA_CURRENT;
    g_ffp_state.tex_stage[i][D3DTSS_COLOROP] = D3DTOP_DISABLE;
    g_ffp_state.tex_stage[i][D3DTSS_ALPHAOP] = D3DTOP_DISABLE;
  }
  g_ffp_state.tex_stage[0][D3DTSS_COLOROP] = D3DTOP_MODULATE;
  g_ffp_state.tex_stage[0][D3DTSS_COLORARG1] = D3DTA_TEXTURE;
  g_ffp_state.tex_stage[0][D3DTSS_COLORARG2] = D3DTA_DIFFUSE;
  g_ffp_state.tex_stage[0][D3DTSS_ALPHAOP] = D3DTOP_SELECTARG1;
  g_ffp_state.tex_stage[0][D3DTSS_ALPHAARG1] = D3DTA_TEXTURE;
  g_ffp_state.tex_stage[0][D3DTSS_ALPHAARG2] = D3DTA_DIFFUSE;
  g_ffp_state_initialized = true;
}

void BeginCompare3DStateFrame() {
  EnsureFFPStateInitialized();
  g_compare_3d_state.armed = true;
  g_compare_3d_state.valid = false;
  g_compare_3d_state.frame_serial =
      static_cast<uint32_t>(g_debug_begin_scene_calls);
  g_compare_3d_state.draw_serial = 0;
  g_compare_3d_state.begin_draw_calls = g_ffp_state.draw_calls;
}

void DummyD3DXSprite::SaveDeviceState() {
  saved_state_ = SpriteStateSnapshot{};
  saved_state_.current_fvf = g_ffp_state.current_fvf;
  saved_state_.z_enable = g_wasm_d3d9_state.z_enable;
  saved_state_.z_write_enable = g_wasm_d3d9_state.z_write_enable;
  saved_state_.src_blend = g_wasm_d3d9_state.src_blend;
  saved_state_.dst_blend = g_wasm_d3d9_state.dst_blend;
  saved_state_.blend_op = g_wasm_d3d9_state.blend_op;
  saved_state_.blend_factor = g_wasm_d3d9_state.blend_factor;
  saved_state_.separate_alpha_blend_enable = g_wasm_d3d9_state.separate_alpha_blend_enable;
  saved_state_.src_blend_alpha = g_wasm_d3d9_state.src_blend_alpha;
  saved_state_.dst_blend_alpha = g_wasm_d3d9_state.dst_blend_alpha;
  saved_state_.blend_op_alpha = g_wasm_d3d9_state.blend_op_alpha;
  saved_state_.blend_enabled = g_wasm_d3d9_state.blend_enabled;
  saved_state_.alpha_test_enable = g_wasm_d3d9_state.alpha_test_enable;
  saved_state_.alpha_ref = g_wasm_d3d9_state.alpha_ref;
  saved_state_.alpha_func = g_wasm_d3d9_state.alpha_func;
  saved_state_.lighting_enable = g_wasm_d3d9_state.lighting_enable;
  saved_state_.texture0 = g_ffp_state.textures[0];
  saved_state_.texture1 = g_ffp_state.textures[1];
  if (saved_state_.texture0) saved_state_.texture0->AddRef();
  if (saved_state_.texture1) saved_state_.texture1->AddRef();
  saved_state_.stage0 = g_ffp_state.tex_stage[0];
  saved_state_.stage1 = g_ffp_state.tex_stage[1];
  saved_state_.vertex_shader = g_ffp_state.vertex_shader;
  saved_state_.pixel_shader = g_ffp_state.pixel_shader;
  if (saved_state_.vertex_shader) saved_state_.vertex_shader->AddRef();
  if (saved_state_.pixel_shader) saved_state_.pixel_shader->AddRef();
}

void DummyD3DXSprite::RestoreDeviceState() {
  device_->SetRenderState(D3DRS_ZENABLE, saved_state_.z_enable ? D3DZB_TRUE : D3DZB_FALSE);
  device_->SetRenderState(D3DRS_ZWRITEENABLE, saved_state_.z_write_enable ? 1u : 0u);
  device_->SetRenderState(D3DRS_ALPHABLENDENABLE, saved_state_.blend_enabled ? 1u : 0u);
  device_->SetRenderState(D3DRS_SRCBLEND, saved_state_.src_blend);
  device_->SetRenderState(D3DRS_DESTBLEND, saved_state_.dst_blend);
  device_->SetRenderState(D3DRS_BLENDOP, saved_state_.blend_op);
  device_->SetRenderState(D3DRS_BLENDFACTOR, saved_state_.blend_factor);
  device_->SetRenderState(D3DRS_SEPARATEALPHABLENDENABLE, saved_state_.separate_alpha_blend_enable);
  device_->SetRenderState(D3DRS_SRCBLENDALPHA, saved_state_.src_blend_alpha);
  device_->SetRenderState(D3DRS_DESTBLENDALPHA, saved_state_.dst_blend_alpha);
  device_->SetRenderState(D3DRS_BLENDOPALPHA, saved_state_.blend_op_alpha);
  device_->SetRenderState(D3DRS_ALPHATESTENABLE, saved_state_.alpha_test_enable);
  device_->SetRenderState(D3DRS_ALPHAREF, saved_state_.alpha_ref);
  device_->SetRenderState(D3DRS_ALPHAFUNC, saved_state_.alpha_func);
  device_->SetRenderState(D3DRS_LIGHTING, saved_state_.lighting_enable);
  device_->SetTexture(0, saved_state_.texture0);
  device_->SetTexture(1, saved_state_.texture1);
  for (int i = 0; i < 32; ++i) {
    device_->SetTextureStageState(0, static_cast<D3DTEXTURESTAGESTATETYPE>(i), saved_state_.stage0[i]);
    device_->SetTextureStageState(1, static_cast<D3DTEXTURESTAGESTATETYPE>(i), saved_state_.stage1[i]);
  }
  device_->SetFVF(saved_state_.current_fvf);
  device_->SetVertexShader(saved_state_.vertex_shader);
  device_->SetPixelShader(saved_state_.pixel_shader);
}

void DummyD3DXSprite::ReleaseSnapshotRefs() {
  if (saved_state_.texture0) {
    saved_state_.texture0->Release();
    saved_state_.texture0 = nullptr;
  }
  if (saved_state_.texture1) {
    saved_state_.texture1->Release();
    saved_state_.texture1 = nullptr;
  }
  if (saved_state_.vertex_shader) {
    saved_state_.vertex_shader->Release();
    saved_state_.vertex_shader = nullptr;
  }
  if (saved_state_.pixel_shader) {
    saved_state_.pixel_shader->Release();
    saved_state_.pixel_shader = nullptr;
  }
}

DummyDirect3DVertexBuffer9* AsVertexBuffer(IDirect3DVertexBuffer9* vb) {
  return vb ? static_cast<DummyDirect3DVertexBuffer9*>(vb) : nullptr;
}

DummyDirect3DIndexBuffer9* AsIndexBuffer(IDirect3DIndexBuffer9* ib) {
  return ib ? static_cast<DummyDirect3DIndexBuffer9*>(ib) : nullptr;
}

DummyDirect3DVertexDeclaration9* AsVertexDeclaration(IDirect3DVertexDeclaration9* decl) {
  return decl ? static_cast<DummyDirect3DVertexDeclaration9*>(decl) : nullptr;
}

DummyDirect3DVertexShader9* AsVertexShader(IDirect3DVertexShader9* shader) {
  return shader ? static_cast<DummyDirect3DVertexShader9*>(shader) : nullptr;
}

DummyDirect3DPixelShader9* AsPixelShader(IDirect3DPixelShader9* shader) {
  return shader ? static_cast<DummyDirect3DPixelShader9*>(shader) : nullptr;
}

DummyDirect3DTexture9* AsTexture(IDirect3DBaseTexture9* texture) {
  return texture ? static_cast<DummyDirect3DTexture9*>(texture) : nullptr;
}

bool TexturePathContains(IDirect3DBaseTexture9* texture, const char* needle) {
  auto* tex = AsTexture(texture);
  if (!tex || !needle || *needle == '\0') return false;
  return tex->debug_source_path.find(needle) != std::string::npos;
}

bool TextureHasCategory(IDirect3DBaseTexture9* texture, uint32_t category) {
  auto* tex = AsTexture(texture);
  return tex && ((tex->debug_category_flags & category) != 0u);
}

bool CurrentDrawUsesTexturePath(const char* needle) {
  for (auto* texture : g_ffp_state.textures) {
    if (TexturePathContains(texture, needle)) return true;
  }
  return false;
}

bool CurrentDrawUsesTextureCategory(uint32_t category) {
  for (auto* texture : g_ffp_state.textures) {
    if (TextureHasCategory(texture, category)) return true;
  }
  return false;
}

uint32_t CurrentDrawTextureCategoryFlags() {
  uint32_t flags = 0;
  for (auto* texture : g_ffp_state.textures) {
    auto* tex = AsTexture(texture);
    if (tex) flags |= tex->debug_category_flags;
  }
  return flags;
}

bool CurrentDrawUsesSnowBillboardTexture() {
  // TMSnow renders 3D billboards with Effect/bright.wys and FVF322. Their
  // local vertices look screen-like, but must still go through the world matrix.
  return CurrentDrawUsesTextureCategory(kTexCatBright);
}

bool CurrentDrawUsesEffectTexture() {
  // All billboard/particle effect textures live under Effect/ directory.
  // Their local vertices may look screen-like, but the world matrix carries
  // the camera-facing rotation and must not be bypassed by screen-like replay.
  return CurrentDrawUsesTextureCategory(kTexCatEffect);
}

bool CurrentDrawUsesSkyTexture() {
  // TMSky is also FVF322 and can look screen-like in raw local coordinates.
  // Replaying it as 2D screen geometry expands the sky dome into huge planes.
  return CurrentDrawUsesTextureCategory(kTexCatSky);
}

void TrackSpecialTextureDraws(DWORD active_fvf) {
  bool saw_sky = false;
  bool saw_water = false;
  bool saw_bright = false;
  bool saw_effect = false;
  for (auto* texture : g_ffp_state.textures) {
    saw_sky = saw_sky || TextureHasCategory(texture, kTexCatSky);
    saw_water = saw_water || TextureHasCategory(texture, kTexCatWater);
    saw_bright = saw_bright || TextureHasCategory(texture, kTexCatBright);
    saw_effect = saw_effect || TextureHasCategory(texture, kTexCatEffect);
  }
  if (saw_sky) g_texture_draws_sky += 1;
  if (saw_water) g_texture_draws_water += 1;
  if (saw_bright) {
    g_texture_draws_bright += 1;
    if (active_fvf == 322u) g_fvf322_bright_draws += 1;
  }
  if (saw_effect) {
    g_effect_draws += 1;
    if (active_fvf == 322u) g_fvf322_effect_draws += 1;
  }
}

DummyDirect3DSurface9* AsSurface(IDirect3DSurface9* surface) {
  return surface ? static_cast<DummyDirect3DSurface9*>(surface) : nullptr;
}

DWORD PositionMaskFromFVF(DWORD fvf) {
  return fvf & 0x400Eu;
}

UINT PositionBlendCountFromFVF(DWORD fvf) {
  switch (PositionMaskFromFVF(fvf)) {
    case D3DFVF_XYZB1: return 1;
    case D3DFVF_XYZB2: return 2;
    case D3DFVF_XYZB3: return 3;
    case D3DFVF_XYZB4: return 4;
    case D3DFVF_XYZB5: return 5;
    default: return 0;
  }
}

bool PositionHasRHW(DWORD fvf) {
  return PositionMaskFromFVF(fvf) == D3DFVF_XYZRHW;
}

UINT PositionBytesFromFVF(DWORD fvf) {
  if (PositionHasRHW(fvf)) return 16;
  UINT bytes = 12;
  const UINT blend_count = PositionBlendCountFromFVF(fvf);
  if (blend_count > 0) {
    const bool has_lastbeta_ubyte4 = (fvf & D3DFVF_LASTBETA_UBYTE4) != 0;
    const bool has_lastbeta_color = (fvf & D3DFVF_LASTBETA_D3DCOLOR) != 0;
    UINT float_weights = blend_count;
    if (has_lastbeta_ubyte4 || has_lastbeta_color) {
      if (float_weights > 0) float_weights -= 1;
      bytes += 4;
    }
    bytes += float_weights * 4;
  }
  return bytes;
}

UINT EffectiveStride(DWORD fvf, UINT fallback_stride) {
  if (fallback_stride > 0) return fallback_stride;
  UINT stride = PositionBytesFromFVF(fvf);
  if (stride == 0) stride = 12;
  if (fvf & D3DFVF_NORMAL) stride += 12;
  if (fvf & D3DFVF_DIFFUSE) stride += 4;
  stride += ((fvf >> 8) & 0xFu) * 8u;
  return stride;
}

void TrackDrawFVF(DWORD fvf) {
  g_fvf_histogram[static_cast<uint32_t>(fvf)] += 1;
  if (PositionHasRHW(fvf)) g_draw_fvf_xyzrhw += 1;
  if (PositionBlendCountFromFVF(fvf) > 0) g_draw_fvf_weighted += 1;
  const UINT tex_count = (fvf >> 8) & 0xFu;
  if (tex_count >= 2) g_draw_fvf_tex2plus += 1;
}

void TrackFVF322Path(DWORD fvf, int path_kind) {
  if (fvf != 322u) return;
  switch (path_kind) {
    case 0: g_fvf322_draw_primitive_up += 1; break;
    case 1: g_fvf322_draw_indexed_primitive_up += 1; break;
    case 2: g_fvf322_draw_indexed_primitive += 1; break;
    default: break;
  }
}

void ResetUPStreamState(bool reset_indices) {
  if (g_ffp_state.stream0) {
    g_ffp_state.stream0->Release();
    g_ffp_state.stream0 = nullptr;
  }
  g_ffp_state.stream0_offset = 0;
  g_ffp_state.stream0_stride = 0;
  g_up_reset_stream0_calls += 1;

  if (reset_indices && g_ffp_state.indices) {
    g_ffp_state.indices->Release();
    g_ffp_state.indices = nullptr;
    g_up_reset_indices_calls += 1;
  }
}

std::pair<uint32_t, uint64_t> TopFVFEntry(size_t rank) {
  std::vector<std::pair<uint32_t, uint64_t>> items(g_fvf_histogram.begin(), g_fvf_histogram.end());
  std::sort(
      items.begin(),
      items.end(),
      [](const auto& a, const auto& b) {
        if (a.second != b.second) return a.second > b.second;
        return a.first < b.first;
      });
  if (rank >= items.size()) return {0u, 0u};
  return items[rank];
}

std::pair<uint32_t, uint64_t> TopHistogramEntry(
    const std::unordered_map<uint32_t, uint64_t>& histogram,
    size_t rank) {
  std::vector<std::pair<uint32_t, uint64_t>> items(histogram.begin(), histogram.end());
  std::sort(
      items.begin(),
      items.end(),
      [](const auto& a, const auto& b) {
        if (a.second != b.second) return a.second > b.second;
        return a.first < b.first;
      });
  if (rank >= items.size()) return {0u, 0u};
  return items[rank];
}

bool ShouldSkipFVFDraw(DWORD fvf) {
  if (g_debug_skip_fvf == 0u) return false;
  if (static_cast<uint32_t>(fvf) != g_debug_skip_fvf) return false;
  g_debug_skip_fvf_draws += 1;
  return true;
}

float MatrixUpper3x3Determinant(const D3DMATRIX& m) {
  return
      m._11 * (m._22 * m._33 - m._23 * m._32) -
      m._12 * (m._21 * m._33 - m._23 * m._31) +
      m._13 * (m._21 * m._32 - m._22 * m._31);
}

bool IsMirroredMatrix3x3(const D3DMATRIX& m) {
  return MatrixUpper3x3Determinant(m) < 0.0f;
}

void TrackDepthWriteFVF(DWORD fvf, bool depth_write_enabled) {
  auto& histogram = depth_write_enabled
      ? g_fvf_depth_write_enabled_histogram
      : g_fvf_depth_write_disabled_histogram;
  histogram[static_cast<uint32_t>(fvf)] += 1;
}

float SafeClipW(float clip_w) {
  if (std::fabs(clip_w) > kEpsilonW) return clip_w;
  return (clip_w < 0.0f) ? -kEpsilonW : kEpsilonW;
}

void ApplyD3D9PixelCenterToClip(float clip_w, float* clip_x, float* clip_y) {
  if (!clip_x || !clip_y) return;
  const float vp_w =
      std::max(1.0f, static_cast<float>(g_wasm_d3d9_state.viewport.Width));
  const float vp_h =
      std::max(1.0f, static_cast<float>(g_wasm_d3d9_state.viewport.Height));
  // D3D9 samples pixels at integer window coordinates while WebGL samples at
  // half-integers. In homogeneous coordinates this is +0.5 pixel in the
  // top-left viewport convention: +1/width in NDC X and -1/height in NDC Y.
  *clip_x += clip_w / vp_w;
  *clip_y -= clip_w / vp_h;
}

void TrackGLErrorsPostDraw() {
  bool had_error = false;
  for (;;) {
    const GLenum err = glGetError();
    if (err == GL_NO_ERROR) break;
    had_error = true;
    g_gl_error_total += 1;
    g_gl_error_last = static_cast<uint32_t>(err);
  }
  if (had_error) g_gl_error_draw_calls += 1;
}

void TrackGLErrorsPostFrame() {
  for (;;) {
    const GLenum err = glGetError();
    if (err == GL_NO_ERROR) break;
    g_gl_error_total += 1;
    g_gl_error_last = static_cast<uint32_t>(err);
  }
}

GLenum PrimitiveToGL(D3DPRIMITIVETYPE primitive_type) {
  switch (primitive_type) {
    case D3DPT_POINTLIST: return GL_POINTS;
    case D3DPT_LINELIST: return GL_LINES;
    case D3DPT_LINESTRIP: return GL_LINE_STRIP;
    case D3DPT_TRIANGLELIST: return GL_TRIANGLES;
    case D3DPT_TRIANGLESTRIP: return GL_TRIANGLE_STRIP;
    case D3DPT_TRIANGLEFAN: return GL_TRIANGLE_FAN;
    default: return GL_TRIANGLES;
  }
}

UINT PrimitiveToVertexCount(D3DPRIMITIVETYPE primitive_type, UINT primitive_count) {
  switch (primitive_type) {
    case D3DPT_POINTLIST: return primitive_count;
    case D3DPT_LINELIST: return primitive_count * 2;
    case D3DPT_LINESTRIP: return primitive_count + 1;
    case D3DPT_TRIANGLELIST: return primitive_count * 3;
    case D3DPT_TRIANGLESTRIP:
    case D3DPT_TRIANGLEFAN: return primitive_count + 2;
    default: return 0;
  }
}

bool DrawTraceIsEnabled() {
  return g_draw_trace_enabled || ((g_debug_ffp_flags & kDebugEnableDrawTrace) != 0u);
}

DWORD StageStateValue(DWORD stage, D3DTEXTURESTAGESTATETYPE type, DWORD default_value);
void TexturePixelToRGBA(const DummyDirect3DTexture9* tex, const uint8_t* src, uint8_t* out_rgba);

std::string CurrentDrawTraceTexturePath(size_t stage) {
  if (stage >= g_ffp_state.textures.size()) return {};
  auto* tex = AsTexture(g_ffp_state.textures[stage]);
  return tex ? tex->debug_source_path : std::string{};
}

std::string CurrentDrawTraceLabel() {
  if (g_draw_trace_scope.empty()) return g_draw_trace_label;
  if (g_draw_trace_label.empty()) return g_draw_trace_scope;
  return g_draw_trace_scope + " | " + g_draw_trace_label;
}

bool ActiveFvfIsSkin(DWORD active_fvf) {
  return active_fvf >= 4370u && active_fvf <= 4388u;
}

enum Fvf322Class : uint32_t {
  kFvf322ClassSky = 0,
  kFvf322ClassShadow = 1,
  kFvf322ClassLightmap = 2,
  kFvf322ClassRain = 3,
  kFvf322ClassBright = 4,
  kFvf322ClassPattern = 5,
  kFvf322ClassBillboard = 6,
  kFvf322ClassOther = 7,
};

const char* Fvf322ClassName(uint32_t class_id) {
  switch (class_id) {
    case kFvf322ClassSky: return "sky";
    case kFvf322ClassShadow: return "shadow";
    case kFvf322ClassLightmap: return "lightmap";
    case kFvf322ClassRain: return "rain";
    case kFvf322ClassBright: return "bright";
    case kFvf322ClassPattern: return "pattern";
    case kFvf322ClassBillboard: return "billboard";
    case kFvf322ClassOther: return "other";
    default: return "unknown";
  }
}

uint32_t ClassifyFvf322Draw() {
  const uint32_t tex_flags = CurrentDrawTextureCategoryFlags();
  if ((tex_flags & kTexCatSky) != 0u) return kFvf322ClassSky;
  if ((tex_flags & kTexCatShadow) != 0u) return kFvf322ClassShadow;
  if ((tex_flags & kTexCatLightmap) != 0u) return kFvf322ClassLightmap;
  if ((tex_flags & kTexCatRain) != 0u) return kFvf322ClassRain;
  if ((tex_flags & kTexCatBright) != 0u) return kFvf322ClassBright;
  if ((tex_flags & kTexCatPattern) != 0u) return kFvf322ClassPattern;

  // Ground-projected lightmap decals (TMShade) render through FVF 322 with
  // DESTBLEND=ONE (additive).  When the texture path does not contain a
  // recognised keyword, fall back to render-state heuristics.
  const DWORD stage0_alpha_op = StageStateValue(0, D3DTSS_ALPHAOP, D3DTOP_SELECTARG1);
  const DWORD stage0_color_op = StageStateValue(0, D3DTSS_COLOROP, D3DTOP_MODULATE);
  if (g_wasm_d3d9_state.dst_blend == D3DBLEND_ONE &&
      g_wasm_d3d9_state.src_blend == D3DBLEND_SRCALPHA &&
      stage0_alpha_op == D3DTOP_SELECTARG1 &&
      stage0_color_op == D3DTOP_MODULATE &&
      tex_flags != 0u) {
    return kFvf322ClassLightmap;
  }

  if ((tex_flags & kTexCatEffect) != 0u) return kFvf322ClassBillboard;
  return kFvf322ClassOther;
}

std::string FormatDrawTraceGroup(DWORD active_fvf) {
  if (CurrentDrawUsesSkyTexture()) return "sky";
  if (ActiveFvfIsSkin(active_fvf)) return "skin";
  if (active_fvf == 594u) return "terrain594";
  if (active_fvf == 578u) return "water578";
  if (active_fvf == 530u) return "ground530";
  if (active_fvf == 322u) return std::string("fvf322/") + Fvf322ClassName(ClassifyFvf322Draw());
  return "other";
}

void ResetDrawOrderFrame() {
  g_draw_order_frame_first_sky = 0;
  g_draw_order_frame_first_skin = 0;
  g_draw_order_frame_first_terrain594 = 0;
  g_draw_order_frame_first_water578 = 0;
  g_draw_order_frame_first_fvf530 = 0;
  g_draw_order_frame_first_fvf322 = 0;
  g_draw_order_frame_count_sky = 0;
  g_draw_order_frame_count_skin = 0;
  g_draw_order_frame_count_terrain594 = 0;
  g_draw_order_frame_count_water578 = 0;
  g_draw_order_frame_count_fvf530 = 0;
  g_draw_order_frame_count_fvf322 = 0;
}

void ResetFieldVisualFrame() {
  g_field_visual_frame_total = 0;
  g_field_visual_frame_terrain = 0;
  g_field_visual_frame_ground = 0;
  g_field_visual_frame_water = 0;
  g_field_visual_frame_sky = 0;
  g_field_visual_frame_human = 0;
  g_field_visual_frame_object = 0;
  g_field_visual_frame_effect = 0;
  g_field_visual_frame_hud = 0;
  g_field_visual_frame_hud_art = 0;
  g_field_visual_tex_bucket_env = 0;
  g_field_visual_tex_bucket_effect = 0;
  g_field_visual_tex_bucket_ui = 0;
  g_field_visual_tex_bucket_char = 0;
  g_field_visual_tex_bucket_sky = 0;
  g_field_visual_tex_bucket_water = 0;
  g_field_visual_tex_bucket_other = 0;
  g_field_visual_fvf_histogram.clear();
  g_field_visual_fvf_export_cache.clear();
  g_field_visual_fvf_cache_dirty = true;
}

void TrackDrawOrder(uint64_t draw_serial, DWORD active_fvf, bool current_sky_texture_draw) {
  const auto mark_first = [draw_serial](uint64_t* first, uint64_t* count) {
    if (count) *count += 1u;
    if (first && *first == 0u) *first = draw_serial;
  };
  if (current_sky_texture_draw) mark_first(&g_draw_order_first_sky, &g_draw_order_count_sky);
  if (ActiveFvfIsSkin(active_fvf)) mark_first(&g_draw_order_first_skin, &g_draw_order_count_skin);
  if (active_fvf == 594u) mark_first(&g_draw_order_first_terrain594, &g_draw_order_count_terrain594);
  if (active_fvf == 578u) mark_first(&g_draw_order_first_water578, &g_draw_order_count_water578);
  if (active_fvf == 530u) mark_first(&g_draw_order_first_fvf530, &g_draw_order_count_fvf530);
  if (active_fvf == 322u) mark_first(&g_draw_order_first_fvf322, &g_draw_order_count_fvf322);
  if (current_sky_texture_draw) mark_first(&g_draw_order_frame_first_sky, &g_draw_order_frame_count_sky);
  if (ActiveFvfIsSkin(active_fvf)) mark_first(&g_draw_order_frame_first_skin, &g_draw_order_frame_count_skin);
  if (active_fvf == 594u) mark_first(&g_draw_order_frame_first_terrain594, &g_draw_order_frame_count_terrain594);
  if (active_fvf == 578u) mark_first(&g_draw_order_frame_first_water578, &g_draw_order_frame_count_water578);
  if (active_fvf == 530u) mark_first(&g_draw_order_frame_first_fvf530, &g_draw_order_frame_count_fvf530);
  if (active_fvf == 322u) mark_first(&g_draw_order_frame_first_fvf322, &g_draw_order_frame_count_fvf322);
}

void TrackFvf322ClassDraw(DWORD active_fvf) {
  if (active_fvf != 322u) return;
  const uint32_t class_id = ClassifyFvf322Draw();
  if (class_id < g_fvf322_class_draws.size()) g_fvf322_class_draws[class_id] += 1u;
}

bool IsSuspiciousSkinTexturePath(const std::string& path) {
  const std::string lower = ToLowerCopy(path);
  return lower.find("terrain") != std::string::npos ||
         lower.find("water") != std::string::npos ||
         lower.find("sky") != std::string::npos ||
         lower.find("env/") != std::string::npos ||
         lower.find("effect/bright") != std::string::npos ||
         lower.find("effect/rain") != std::string::npos ||
         lower.find("effect/pattern") != std::string::npos ||
         lower.find("effect/shadow") != std::string::npos ||
         lower.find("effect/lightmap") != std::string::npos;
}

void TrackSkinSuspiciousTexture(DWORD active_fvf, uint64_t draw_serial) {
  if (!ActiveFvfIsSkin(active_fvf)) return;
  const std::string stage0_path = CurrentDrawTraceTexturePath(0);
  const std::string stage1_path = CurrentDrawTraceTexturePath(1);
  if (!IsSuspiciousSkinTexturePath(stage0_path) && !IsSuspiciousSkinTexturePath(stage1_path)) return;
  g_skin_suspicious_texture_draws += 1u;

  char key[1024]{};
  std::snprintf(
      key,
      sizeof(key),
      "fvf=%u|s0=%s|s1=%s|s0c=%u|s1c=%u",
      static_cast<unsigned int>(active_fvf),
      stage0_path.empty() ? "(none)" : stage0_path.c_str(),
      stage1_path.empty() ? "(none)" : stage1_path.c_str(),
      static_cast<unsigned int>(StageStateValue(0, D3DTSS_COLOROP, D3DTOP_MODULATE)),
      static_cast<unsigned int>(StageStateValue(1, D3DTSS_COLOROP, D3DTOP_DISABLE)));
  if (g_skin_suspicious_texture_samples.size() >= 64u ||
      !g_skin_suspicious_texture_seen.insert(std::string(key)).second) {
    return;
  }

  char sample[1536]{};
  const std::string label = CurrentDrawTraceLabel();
  std::snprintf(
      sample,
      sizeof(sample),
      "draw=%llu fvf=%u stage0=%s stage1=%s s0c=%u s1c=%u label=%s",
      static_cast<unsigned long long>(draw_serial),
      static_cast<unsigned int>(active_fvf),
      stage0_path.empty() ? "(none)" : stage0_path.c_str(),
      stage1_path.empty() ? "(none)" : stage1_path.c_str(),
      static_cast<unsigned int>(StageStateValue(0, D3DTSS_COLOROP, D3DTOP_MODULATE)),
      static_cast<unsigned int>(StageStateValue(1, D3DTSS_COLOROP, D3DTOP_DISABLE)),
      label.empty() ? "(unlabeled)" : label.c_str());
  g_skin_suspicious_texture_samples.emplace_back(sample);
}

void TrackFieldVisualDraw(DWORD active_fvf, bool current_sky_texture_draw) {
  g_field_visual_frame_total += 1;

  g_field_visual_fvf_histogram[static_cast<uint32_t>(active_fvf)] += 1;
  g_field_visual_fvf_cache_dirty = true;

  bool saw_env = false;
  bool saw_effect = false;
  bool saw_ui = false;
  bool saw_char = false;
  bool saw_sky = false;
  bool saw_water = false;
  for (auto* texture : g_ffp_state.textures) {
    auto* tex = AsTexture(texture);
    const uint32_t flags = tex ? tex->debug_category_flags : 0u;
    saw_env = saw_env || ((flags & kTexCatEnv) != 0u);
    saw_effect = saw_effect || ((flags & kTexCatEffect) != 0u);
    saw_ui = saw_ui || ((flags & kTexCatUi) != 0u);
    saw_char = saw_char || ((flags & kTexCatChar) != 0u);
    saw_sky = saw_sky || ((flags & kTexCatSky) != 0u);
    saw_water = saw_water || ((flags & kTexCatWater) != 0u);
  }
  if (saw_env) g_field_visual_tex_bucket_env += 1;
  if (saw_effect) g_field_visual_tex_bucket_effect += 1;
  if (saw_ui) g_field_visual_tex_bucket_ui += 1;
  if (saw_char) g_field_visual_tex_bucket_char += 1;
  if (saw_sky) g_field_visual_tex_bucket_sky += 1;
  if (saw_water) g_field_visual_tex_bucket_water += 1;
  if (!saw_env && !saw_effect && !saw_ui && !saw_char && !saw_sky && !saw_water) {
    g_field_visual_tex_bucket_other += 1;
  }

  if (PositionHasRHW(active_fvf)) {
    g_field_visual_frame_hud += 1;
    bool has_ui_tex = false;
    for (auto* texture : g_ffp_state.textures) {
      if (TextureHasCategory(texture, kTexCatUi)) {
        has_ui_tex = true;
        break;
      }
    }
    if (has_ui_tex) g_field_visual_frame_hud_art += 1;
  } else if (active_fvf == 594u) {
    g_field_visual_frame_terrain += 1;
  } else if (active_fvf == 578u) {
    g_field_visual_frame_water += 1;
  } else if (current_sky_texture_draw) {
    g_field_visual_frame_sky += 1;
  } else if (ActiveFvfIsSkin(active_fvf)) {
    g_field_visual_frame_human += 1;
  } else if (active_fvf == 530u) {
    bool is_ground = false;
    for (auto* texture : g_ffp_state.textures) {
      if (TextureHasCategory(texture, kTexCatGround)) {
        is_ground = true;
        break;
      }
    }
    if (is_ground) g_field_visual_frame_ground += 1;
    else g_field_visual_frame_object += 1;
  } else if (active_fvf == 322u) {
    const uint32_t cls = ClassifyFvf322Draw();
    if (cls == kFvf322ClassShadow || cls == kFvf322ClassLightmap ||
        cls == kFvf322ClassBright || cls == kFvf322ClassRain ||
        cls == kFvf322ClassPattern) {
      g_field_visual_frame_effect += 1;
    } else {
      g_field_visual_frame_object += 1;
    }
  } else {
    g_field_visual_frame_object += 1;
  }
}

void TrackClipWEmptySignature(DWORD active_fvf) {
  const std::string stage0_path = CurrentDrawTraceTexturePath(0);
  const std::string stage1_path = CurrentDrawTraceTexturePath(1);
  char key[1536]{};
  std::snprintf(
      key,
      sizeof(key),
      "fvf=%u group=%s stage0=%s stage1=%s",
      static_cast<unsigned int>(active_fvf),
      FormatDrawTraceGroup(active_fvf).c_str(),
      stage0_path.empty() ? "(none)" : stage0_path.c_str(),
      stage1_path.empty() ? "(none)" : stage1_path.c_str());
  g_clipw_empty_signature_histogram[std::string(key)] += 1u;
}

void BuildClipWEmptySignatureExportCache() {
  std::vector<std::pair<std::string, uint64_t>> sorted(
      g_clipw_empty_signature_histogram.begin(),
      g_clipw_empty_signature_histogram.end());
  std::sort(
      sorted.begin(),
      sorted.end(),
      [](const std::pair<std::string, uint64_t>& a, const std::pair<std::string, uint64_t>& b) {
        if (a.second != b.second) return a.second > b.second;
        return a.first < b.first;
      });
  g_clipw_empty_signature_export_cache.clear();
  for (const auto& entry : sorted) {
    if (g_clipw_empty_signature_export_cache.size() >= 64u) break;
    char line[1700]{};
    std::snprintf(
        line,
        sizeof(line),
        "count=%llu %s",
        static_cast<unsigned long long>(entry.second),
        entry.first.c_str());
    g_clipw_empty_signature_export_cache.emplace_back(line);
  }
}

void ResetDrawTraceResults(bool clear_probes) {
  g_draw_trace_serial = 0;
  g_draw_trace_top_samples.clear();
  g_draw_trace_top_export_cache.clear();
  g_draw_trace_label.clear();
  g_draw_trace_scope.clear();
  for (auto& probe : g_draw_trace_probes) {
    if (clear_probes) {
      probe.enabled = false;
      probe.x = 0.0f;
      probe.y = 0.0f;
    }
    probe.depth_valid = false;
    probe.depth = 1.0f;
    probe.draw_serial = 0;
    probe.result.clear();
    probe.hit_count = 0;
    probe.first_hit_draw_serial = 0;
    probe.nearest_hit_draw_serial = 0;
    probe.nearest_zwrite_draw_serial = 0;
    probe.nearest_hit_depth = 1.0f;
    probe.nearest_zwrite_depth = 1.0f;
    probe.first_hit_result.clear();
    probe.nearest_hit_result.clear();
    probe.nearest_zwrite_result.clear();
  }
}

void AddDrawTraceTopSample(double score, uint64_t draw_serial, const std::string& text) {
  if (score <= 0.0 || text.empty()) return;
  DrawTraceTopSample sample{};
  sample.score = score;
  sample.draw_serial = draw_serial;
  sample.text = text;

  if (g_draw_trace_top_samples.size() < kDrawTraceMaxTopSamples) {
    g_draw_trace_top_samples.push_back(sample);
    return;
  }

  auto min_it = std::min_element(
      g_draw_trace_top_samples.begin(),
      g_draw_trace_top_samples.end(),
      [](const DrawTraceTopSample& a, const DrawTraceTopSample& b) {
        return a.score < b.score;
      });
  if (min_it != g_draw_trace_top_samples.end() && score > min_it->score) {
    *min_it = sample;
  }
}

struct DrawTraceScreenVertex {
  float x = 0.0f;
  float y = 0.0f;
  float z = 1.0f;
  bool valid = false;
};

DrawTraceScreenVertex ToDrawTraceScreenVertex(const FFPVertex& vertex, float width, float height) {
  DrawTraceScreenVertex out{};
  const float safe_w = SafeClipW(vertex.w);
  const float ndc_x = vertex.x / safe_w;
  const float ndc_y = vertex.y / safe_w;
  const float ndc_z = vertex.z / safe_w;
  if (!std::isfinite(ndc_x) || !std::isfinite(ndc_y) || !std::isfinite(ndc_z)) return out;
  out.x = (ndc_x * 0.5f + 0.5f) * width;
  out.y = (0.5f - ndc_y * 0.5f) * height;
  out.z = ndc_z * 0.5f + 0.5f;
  out.valid = std::isfinite(out.x) && std::isfinite(out.y) && std::isfinite(out.z);
  return out;
}

bool DrawTracePointInTriangle(
    const DrawTraceScreenVertex& a,
    const DrawTraceScreenVertex& b,
    const DrawTraceScreenVertex& c,
    float px,
    float py,
    float* out_depth,
    float* out_wa = nullptr,
    float* out_wb = nullptr,
    float* out_wc = nullptr) {
  if (!a.valid || !b.valid || !c.valid || !out_depth) return false;
  const float denom =
      (b.y - c.y) * (a.x - c.x) +
      (c.x - b.x) * (a.y - c.y);
  if (std::fabs(denom) < 1.0e-5f) return false;

  const float wa =
      ((b.y - c.y) * (px - c.x) +
       (c.x - b.x) * (py - c.y)) / denom;
  const float wb =
      ((c.y - a.y) * (px - c.x) +
       (a.x - c.x) * (py - c.y)) / denom;
  const float wc = 1.0f - wa - wb;
  constexpr float eps = -1.0e-4f;
  if (wa < eps || wb < eps || wc < eps) return false;
  *out_depth = wa * a.z + wb * b.z + wc * c.z;
  if (*out_depth < -1.0e-4f || *out_depth > 1.0f + 1.0e-4f) return false;
  if (out_wa) *out_wa = wa;
  if (out_wb) *out_wb = wb;
  if (out_wc) *out_wc = wc;
  return std::isfinite(*out_depth);
}

bool DrawTraceComputeBounds(
    const std::vector<FFPVertex>& vertices,
    const std::vector<uint32_t>* indices,
    float width,
    float height,
    float* out_min_x,
    float* out_min_y,
    float* out_max_x,
    float* out_max_y) {
  if (!out_min_x || !out_min_y || !out_max_x || !out_max_y || vertices.empty()) return false;

  bool have = false;
  const auto visit = [&](uint32_t idx) {
    if (idx >= vertices.size()) return;
    const DrawTraceScreenVertex sv = ToDrawTraceScreenVertex(vertices[idx], width, height);
    if (!sv.valid) return;
    if (!have) {
      *out_min_x = *out_max_x = sv.x;
      *out_min_y = *out_max_y = sv.y;
      have = true;
      return;
    }
    *out_min_x = std::min(*out_min_x, sv.x);
    *out_max_x = std::max(*out_max_x, sv.x);
    *out_min_y = std::min(*out_min_y, sv.y);
    *out_max_y = std::max(*out_max_y, sv.y);
  };

  if (indices && !indices->empty()) {
    for (uint32_t idx : *indices) visit(idx);
  } else {
    for (uint32_t i = 0; i < vertices.size(); ++i) visit(i);
  }
  return have;
}

std::string FormatDrawTraceVertexColorStats(
    const std::vector<FFPVertex>& vertices,
    const std::vector<uint32_t>* indices) {
  if (vertices.empty()) return {};

  uint64_t count = 0;
  uint64_t sum_r = 0;
  uint64_t sum_g = 0;
  uint64_t sum_b = 0;
  uint64_t sum_a = 0;
  uint32_t min_r = 255;
  uint32_t min_g = 255;
  uint32_t min_b = 255;
  uint32_t min_a = 255;
  uint32_t max_r = 0;
  uint32_t max_g = 0;
  uint32_t max_b = 0;
  uint32_t max_a = 0;
  uint64_t grayish = 0;
  uint64_t colored = 0;
  uint64_t alpha_zero = 0;

  const auto visit = [&](uint32_t idx) {
    if (idx >= vertices.size()) return;
    const FFPVertex& v = vertices[idx];
    const uint32_t r = v.r;
    const uint32_t g = v.g;
    const uint32_t b = v.b;
    const uint32_t a = v.a;
    const uint32_t max_rgb = std::max(r, std::max(g, b));
    const uint32_t min_rgb = std::min(r, std::min(g, b));
    const uint32_t luma = (r + g + b) / 3u;
    sum_r += r;
    sum_g += g;
    sum_b += b;
    sum_a += a;
    min_r = std::min(min_r, r);
    min_g = std::min(min_g, g);
    min_b = std::min(min_b, b);
    min_a = std::min(min_a, a);
    max_r = std::max(max_r, r);
    max_g = std::max(max_g, g);
    max_b = std::max(max_b, b);
    max_a = std::max(max_a, a);
    if (max_rgb - min_rgb <= 12u && luma >= 25u && luma <= 210u) grayish += 1u;
    if (max_rgb - min_rgb > 35u && luma >= 25u) colored += 1u;
    if (a == 0u) alpha_zero += 1u;
    count += 1u;
  };

  if (indices && !indices->empty()) {
    for (uint32_t idx : *indices) visit(idx);
  } else {
    for (uint32_t i = 0; i < vertices.size(); ++i) visit(i);
  }

  if (count == 0u) return {};
  char buf[320]{};
  std::snprintf(
      buf,
      sizeof(buf),
      " vcol=n%llu avg=%u,%u,%u,%u min=%u,%u,%u,%u max=%u,%u,%u,%u gray=%.1f colored=%.1f a0=%.1f",
      static_cast<unsigned long long>(count),
      static_cast<unsigned int>(sum_r / count),
      static_cast<unsigned int>(sum_g / count),
      static_cast<unsigned int>(sum_b / count),
      static_cast<unsigned int>(sum_a / count),
      static_cast<unsigned int>(min_r),
      static_cast<unsigned int>(min_g),
      static_cast<unsigned int>(min_b),
      static_cast<unsigned int>(min_a),
      static_cast<unsigned int>(max_r),
      static_cast<unsigned int>(max_g),
      static_cast<unsigned int>(max_b),
      static_cast<unsigned int>(max_a),
      (static_cast<double>(grayish) * 100.0) / static_cast<double>(count),
      (static_cast<double>(colored) * 100.0) / static_cast<double>(count),
      (static_cast<double>(alpha_zero) * 100.0) / static_cast<double>(count));
  return std::string(buf);
}

std::string FormatDrawTraceClipStats(
    DWORD active_fvf,
    const std::vector<FFPVertex>& vertices,
    const std::vector<uint32_t>* indices) {
  const bool skinned_fvf = (active_fvf >= 4370u && active_fvf <= 4388u);
  const bool terrain_or_water_fvf = (active_fvf == 594u || active_fvf == 578u);
  if ((!skinned_fvf && !terrain_or_water_fvf) || vertices.empty()) return {};

  uint64_t count = 0;
  uint64_t positive_w = 0;
  uint64_t negative_w = 0;
  uint64_t near_w = 0;
  uint64_t inside = 0;
  uint64_t large_ndc = 0;
  float min_w = std::numeric_limits<float>::infinity();
  float max_w = -std::numeric_limits<float>::infinity();
  float min_ndc_x = std::numeric_limits<float>::infinity();
  float max_ndc_x = -std::numeric_limits<float>::infinity();
  float min_ndc_y = std::numeric_limits<float>::infinity();
  float max_ndc_y = -std::numeric_limits<float>::infinity();
  float min_ndc_z = std::numeric_limits<float>::infinity();
  float max_ndc_z = -std::numeric_limits<float>::infinity();

  const auto visit = [&](uint32_t idx) {
    if (idx >= vertices.size()) return;
    const FFPVertex& v = vertices[idx];
    if (!std::isfinite(v.x) || !std::isfinite(v.y) || !std::isfinite(v.z) || !std::isfinite(v.w)) return;
    count += 1u;
    min_w = std::min(min_w, v.w);
    max_w = std::max(max_w, v.w);
    if (v.w > kEpsilonW) positive_w += 1u;
    else if (v.w < -kEpsilonW) negative_w += 1u;
    else near_w += 1u;

    const float safe_w = SafeClipW(v.w);
    const float ndc_x = v.x / safe_w;
    const float ndc_y = v.y / safe_w;
    const float ndc_z = v.z / safe_w;
    if (!std::isfinite(ndc_x) || !std::isfinite(ndc_y) || !std::isfinite(ndc_z)) return;
    min_ndc_x = std::min(min_ndc_x, ndc_x);
    max_ndc_x = std::max(max_ndc_x, ndc_x);
    min_ndc_y = std::min(min_ndc_y, ndc_y);
    max_ndc_y = std::max(max_ndc_y, ndc_y);
    min_ndc_z = std::min(min_ndc_z, ndc_z);
    max_ndc_z = std::max(max_ndc_z, ndc_z);
    if (std::fabs(ndc_x) <= 1.25f &&
        std::fabs(ndc_y) <= 1.25f &&
        ndc_z >= -1.25f &&
        ndc_z <= 1.25f &&
        v.w > kEpsilonW) {
      inside += 1u;
    }
    if (std::fabs(ndc_x) > 8.0f || std::fabs(ndc_y) > 8.0f || std::fabs(ndc_z) > 8.0f) {
      large_ndc += 1u;
    }
  };

  if (indices && !indices->empty()) {
    for (uint32_t idx : *indices) visit(idx);
  } else {
    for (uint32_t i = 0; i < vertices.size(); ++i) visit(i);
  }

  if (count == 0u) return {};
  char buf[384]{};
  std::snprintf(
      buf,
      sizeof(buf),
      " %s=n%llu w+%llu w-%llu w0%llu inside%llu large%llu w%.3f..%.3f ndcX%.2f..%.2f ndcY%.2f..%.2f ndcZ%.2f..%.2f",
      skinned_fvf ? "skinclip" : "worldclip",
      static_cast<unsigned long long>(count),
      static_cast<unsigned long long>(positive_w),
      static_cast<unsigned long long>(negative_w),
      static_cast<unsigned long long>(near_w),
      static_cast<unsigned long long>(inside),
      static_cast<unsigned long long>(large_ndc),
      min_w,
      max_w,
      min_ndc_x,
      max_ndc_x,
      min_ndc_y,
      max_ndc_y,
      min_ndc_z,
      max_ndc_z);
  return std::string(buf);
}

std::string FormatDrawTraceTextureStats(size_t stage, const char* prefix) {
  if (stage >= g_ffp_state.textures.size()) return {};
  auto* tex = AsTexture(g_ffp_state.textures[stage]);
  if (!tex || tex->pixels.empty() || tex->width == 0u || tex->height == 0u || tex->bytes_per_pixel <= 0) {
    return {};
  }

  const uint64_t total_pixels = static_cast<uint64_t>(tex->width) * static_cast<uint64_t>(tex->height);
  const uint64_t step = std::max<uint64_t>(1u, total_pixels / 4096u);
  uint64_t count = 0;
  uint64_t sum_r = 0;
  uint64_t sum_g = 0;
  uint64_t sum_b = 0;
  uint64_t sum_a = 0;
  uint64_t grayish = 0;
  uint64_t colored = 0;
  uint64_t alpha_zero = 0;

  for (uint64_t i = 0; i < total_pixels; i += step) {
    const UINT x = static_cast<UINT>(i % tex->width);
    const UINT y = static_cast<UINT>(i / tex->width);
    const uint8_t* row = tex->pixels.data() + static_cast<size_t>(y) * static_cast<size_t>(tex->pitch);
    const uint8_t* src = row + static_cast<size_t>(x) * static_cast<size_t>(tex->bytes_per_pixel);
    uint8_t rgba[4]{};
    TexturePixelToRGBA(tex, src, rgba);

    const uint32_t r = rgba[0];
    const uint32_t g = rgba[1];
    const uint32_t b = rgba[2];
    const uint32_t a = rgba[3];
    const uint32_t max_rgb = std::max(r, std::max(g, b));
    const uint32_t min_rgb = std::min(r, std::min(g, b));
    const uint32_t luma = (r + g + b) / 3u;
    sum_r += r;
    sum_g += g;
    sum_b += b;
    sum_a += a;
    if (max_rgb - min_rgb <= 12u && luma >= 25u && luma <= 210u) grayish += 1u;
    if (max_rgb - min_rgb > 35u && luma >= 25u) colored += 1u;
    if (a == 0u) alpha_zero += 1u;
    count += 1u;
  }

  if (count == 0u) return {};
  char buf[256]{};
  std::snprintf(
      buf,
      sizeof(buf),
      " %s=%ux%u/f%u avg=%u,%u,%u,%u gray=%.1f colored=%.1f a0=%.1f",
      prefix ? prefix : "tex",
      static_cast<unsigned int>(tex->width),
      static_cast<unsigned int>(tex->height),
      static_cast<unsigned int>(tex->format),
      static_cast<unsigned int>(sum_r / count),
      static_cast<unsigned int>(sum_g / count),
      static_cast<unsigned int>(sum_b / count),
      static_cast<unsigned int>(sum_a / count),
      (static_cast<double>(grayish) * 100.0) / static_cast<double>(count),
      (static_cast<double>(colored) * 100.0) / static_cast<double>(count),
      (static_cast<double>(alpha_zero) * 100.0) / static_cast<double>(count));
  return std::string(buf);
}

uint8_t ClampTraceByte(float value) {
  const float clamped = std::max(0.0f, std::min(255.0f, value));
  return static_cast<uint8_t>(clamped + 0.5f);
}

float ResolveTraceAddress(float value, DWORD address_mode) {
  if (address_mode == 1u) {
    float wrapped = value - std::floor(value);
    if (wrapped < 0.0f) wrapped += 1.0f;
    return wrapped;
  }
  return std::max(0.0f, std::min(1.0f, value));
}

bool SampleTraceTexture(size_t stage, float u, float v, uint8_t out_rgba[4]) {
  if (!out_rgba || stage >= g_ffp_state.textures.size()) return false;
  auto* tex = AsTexture(g_ffp_state.textures[stage]);
  if (!tex || tex->pixels.empty() || tex->width == 0u || tex->height == 0u || tex->bytes_per_pixel <= 0) return false;

  const DWORD addr_u = g_ffp_state.sampler[stage][D3DSAMP_ADDRESSU];
  const DWORD addr_v = g_ffp_state.sampler[stage][D3DSAMP_ADDRESSV];
  const float su = ResolveTraceAddress(u, addr_u);
  const float sv = ResolveTraceAddress(v, addr_v);
  const UINT x = std::min<UINT>(tex->width - 1u, static_cast<UINT>(su * static_cast<float>(tex->width)));
  const UINT y = std::min<UINT>(tex->height - 1u, static_cast<UINT>(sv * static_cast<float>(tex->height)));
  const uint8_t* row = tex->pixels.data() + static_cast<size_t>(y) * static_cast<size_t>(tex->pitch);
  const uint8_t* src = row + static_cast<size_t>(x) * static_cast<size_t>(tex->bytes_per_pixel);
  TexturePixelToRGBA(tex, src, out_rgba);
  return true;
}

std::string FormatDrawTraceProbeSample(
    const FFPVertex& a,
    const FFPVertex& b,
    const FFPVertex& c,
    float wa,
    float wb,
    float wc) {
  const auto interp = [&](float av, float bv, float cv) {
    return wa * av + wb * bv + wc * cv;
  };
  const float u0 = interp(a.u0, b.u0, c.u0);
  const float v0 = interp(a.v0, b.v0, c.v0);
  const float u1 = interp(a.u1, b.u1, c.u1);
  const float v1 = interp(a.v1, b.v1, c.v1);
  const uint8_t diffuse[4] = {
      ClampTraceByte(interp(static_cast<float>(a.r), static_cast<float>(b.r), static_cast<float>(c.r))),
      ClampTraceByte(interp(static_cast<float>(a.g), static_cast<float>(b.g), static_cast<float>(c.g))),
      ClampTraceByte(interp(static_cast<float>(a.b), static_cast<float>(b.b), static_cast<float>(c.b))),
      ClampTraceByte(interp(static_cast<float>(a.a), static_cast<float>(b.a), static_cast<float>(c.a))),
  };
  uint8_t tex0[4]{255, 255, 255, 255};
  uint8_t tex1[4]{255, 255, 255, 255};
  const bool has0 = SampleTraceTexture(0, u0, v0, tex0);
  const bool has1 = SampleTraceTexture(1, u1, v1, tex1);

  char buf[384]{};
  std::snprintf(
      buf,
      sizeof(buf),
      " pix=uv0=%.3f,%.3f t0=%s:%u,%u,%u,%u uv1=%.3f,%.3f t1=%s:%u,%u,%u,%u dif=%u,%u,%u,%u",
      u0,
      v0,
      has0 ? "hit" : "none",
      static_cast<unsigned int>(tex0[0]),
      static_cast<unsigned int>(tex0[1]),
      static_cast<unsigned int>(tex0[2]),
      static_cast<unsigned int>(tex0[3]),
      u1,
      v1,
      has1 ? "hit" : "none",
      static_cast<unsigned int>(tex1[0]),
      static_cast<unsigned int>(tex1[1]),
      static_cast<unsigned int>(tex1[2]),
      static_cast<unsigned int>(tex1[3]),
      static_cast<unsigned int>(diffuse[0]),
      static_cast<unsigned int>(diffuse[1]),
      static_cast<unsigned int>(diffuse[2]),
      static_cast<unsigned int>(diffuse[3]));
  return std::string(buf);
}

std::string FormatDrawTraceProbeHitEntry(const std::string& entry, float depth) {
  char prefix[96]{};
  std::snprintf(prefix, sizeof(prefix), "probeDepth=%.5f ", depth);
  return std::string(prefix) + entry;
}

void DrawTraceRecordProbeHit(
    DrawTraceProbe* probe,
    float depth,
    bool depth_write_enabled,
    uint64_t draw_serial,
    const std::string& entry) {
  if (!probe || !probe->enabled) return;
  if (!std::isfinite(depth)) return;

  const std::string hit_entry = FormatDrawTraceProbeHitEntry(entry, depth);
  probe->hit_count += 1u;

  if (probe->first_hit_draw_serial == 0u) {
    probe->first_hit_draw_serial = draw_serial;
    probe->first_hit_result = hit_entry;
  }

  if (probe->nearest_hit_draw_serial == 0u || depth < probe->nearest_hit_depth) {
    probe->nearest_hit_draw_serial = draw_serial;
    probe->nearest_hit_depth = depth;
    probe->nearest_hit_result = hit_entry;
  }

  if (depth_write_enabled &&
      (probe->nearest_zwrite_draw_serial == 0u || depth < probe->nearest_zwrite_depth)) {
    probe->nearest_zwrite_draw_serial = draw_serial;
    probe->nearest_zwrite_depth = depth;
    probe->nearest_zwrite_result = hit_entry;
  }
}

std::string FormatDrawTraceEntry(
    uint64_t draw_serial,
    DWORD active_fvf,
    bool depth_test_enabled,
    bool depth_write_enabled,
    bool blend_enabled,
    bool alpha_test_enabled,
    bool skipped,
    const char* skip_reason,
    float min_x,
    float min_y,
    float max_x,
    float max_y,
    const std::string& clip_stats,
    const std::string& vertex_color_stats,
    double coverage) {
  const std::string stage0_path = CurrentDrawTraceTexturePath(0);
  const std::string stage1_path = CurrentDrawTraceTexturePath(1);
  const std::string label = CurrentDrawTraceLabel();
  const std::string group = FormatDrawTraceGroup(active_fvf);
  const std::string texture_stats =
      FormatDrawTraceTextureStats(0, "tex0") + FormatDrawTraceTextureStats(1, "tex1");
  const DWORD s0_color_op = StageStateValue(0, D3DTSS_COLOROP, D3DTOP_MODULATE);
  const DWORD s0_color_arg1 = StageStateValue(0, D3DTSS_COLORARG1, D3DTA_TEXTURE);
  const DWORD s0_color_arg2 = StageStateValue(0, D3DTSS_COLORARG2, D3DTA_DIFFUSE);
  const DWORD s0_alpha_op = StageStateValue(0, D3DTSS_ALPHAOP, D3DTOP_SELECTARG1);
  const DWORD s0_alpha_arg1 = StageStateValue(0, D3DTSS_ALPHAARG1, D3DTA_TEXTURE);
  const DWORD s0_alpha_arg2 = StageStateValue(0, D3DTSS_ALPHAARG2, D3DTA_DIFFUSE);
  const DWORD s1_color_op = StageStateValue(1, D3DTSS_COLOROP, D3DTOP_DISABLE);
  const DWORD s1_color_arg1 = StageStateValue(1, D3DTSS_COLORARG1, D3DTA_TEXTURE);
  const DWORD s1_color_arg2 = StageStateValue(1, D3DTSS_COLORARG2, D3DTA_CURRENT);
  const DWORD s1_alpha_op = StageStateValue(1, D3DTSS_ALPHAOP, D3DTOP_DISABLE);
  const DWORD s1_alpha_arg1 = StageStateValue(1, D3DTSS_ALPHAARG1, D3DTA_TEXTURE);
  const DWORD s1_alpha_arg2 = StageStateValue(1, D3DTSS_ALPHAARG2, D3DTA_CURRENT);
  char fvf530_stats[384]{};
  if (active_fvf == 530u) {
    std::snprintf(
        fvf530_stats,
        sizeof(fvf530_stats),
        " fvf530=v%u/i%u stableW%u inside%u large%u ndcX%.2f..%.2f ndcY%.2f..%.2f ndcZ%.2f..%.2f",
        g_fvf530_last_vertex_count,
        g_fvf530_last_index_count,
        g_fvf530_last_stable_w_vertices,
        g_fvf530_last_inside_vertices,
        g_fvf530_last_large_ndc_vertices,
        g_fvf530_last_min_ndc_x,
        g_fvf530_last_max_ndc_x,
        g_fvf530_last_min_ndc_y,
        g_fvf530_last_max_ndc_y,
        g_fvf530_last_min_ndc_z,
        g_fvf530_last_max_ndc_z);
  }
  char buf[4096]{};
  std::snprintf(
      buf,
      sizeof(buf),
      "draw=%llu fvf=%u group=%s coverage=%.5f bbox=%.1f,%.1f..%.1f,%.1f depthTest=%u zwrite=%u zFunc=%u blend=%u alphaTest=%u skipped=%u reason=%s s0c=%u/%u/%u s0a=%u/%u/%u s1c=%u/%u/%u s1a=%u/%u/%u stage0=%s stage1=%s%s%s%s%s label=%s",
      static_cast<unsigned long long>(draw_serial),
      static_cast<unsigned int>(active_fvf),
      group.c_str(),
      coverage,
      min_x,
      min_y,
      max_x,
      max_y,
      depth_test_enabled ? 1u : 0u,
      depth_write_enabled ? 1u : 0u,
      static_cast<unsigned int>(g_wasm_d3d9_state.z_func),
      blend_enabled ? 1u : 0u,
      alpha_test_enabled ? 1u : 0u,
      skipped ? 1u : 0u,
      skip_reason && *skip_reason ? skip_reason : "-",
      static_cast<unsigned int>(s0_color_op),
      static_cast<unsigned int>(s0_color_arg1),
      static_cast<unsigned int>(s0_color_arg2),
      static_cast<unsigned int>(s0_alpha_op),
      static_cast<unsigned int>(s0_alpha_arg1),
      static_cast<unsigned int>(s0_alpha_arg2),
      static_cast<unsigned int>(s1_color_op),
      static_cast<unsigned int>(s1_color_arg1),
      static_cast<unsigned int>(s1_color_arg2),
      static_cast<unsigned int>(s1_alpha_op),
      static_cast<unsigned int>(s1_alpha_arg1),
      static_cast<unsigned int>(s1_alpha_arg2),
      stage0_path.empty() ? "(none)" : stage0_path.c_str(),
      stage1_path.empty() ? "(none)" : stage1_path.c_str(),
      fvf530_stats,
      clip_stats.c_str(),
      vertex_color_stats.c_str(),
      texture_stats.c_str(),
      label.empty() ? "(unlabeled)" : label.c_str());
  return std::string(buf);
}

void DrawTraceUpdateProbe(
    DrawTraceProbe* probe,
    float depth,
    bool depth_test_enabled,
    bool depth_write_enabled,
    uint64_t draw_serial,
    const std::string& entry) {
  if (!probe || !probe->enabled) return;
  bool visible = true;
  if (depth_test_enabled) {
    const float current_depth = probe->depth_valid ? probe->depth : 1.0f;
    visible = depth <= current_depth + 1.0e-4f;
  }
  if (!visible) return;

  probe->draw_serial = draw_serial;
  probe->result = entry;
  if (depth_test_enabled && depth_write_enabled) {
    probe->depth = depth;
    probe->depth_valid = true;
  }
}

void DrawTraceVisitTriangle(
    const DrawTraceScreenVertex& a,
    const DrawTraceScreenVertex& b,
    const DrawTraceScreenVertex& c,
    const FFPVertex* va,
    const FFPVertex* vb,
    const FFPVertex* vc,
    bool depth_test_enabled,
    bool depth_write_enabled,
    uint64_t draw_serial,
    const std::string& entry) {
  for (auto& probe : g_draw_trace_probes) {
    if (!probe.enabled) continue;
    float depth = 1.0f;
    float wa = 0.0f;
    float wb = 0.0f;
    float wc = 0.0f;
    if (DrawTracePointInTriangle(a, b, c, probe.x, probe.y, &depth, &wa, &wb, &wc)) {
      std::string probe_entry = entry;
      if (va && vb && vc) {
        probe_entry += FormatDrawTraceProbeSample(*va, *vb, *vc, wa, wb, wc);
      }
      DrawTraceRecordProbeHit(&probe, depth, depth_write_enabled, draw_serial, probe_entry);
      DrawTraceUpdateProbe(&probe, depth, depth_test_enabled, depth_write_enabled, draw_serial, probe_entry);
    }
  }
}

void RecordDrawTrace(
    GLenum draw_mode,
    const std::vector<FFPVertex>& vertices,
    const std::vector<uint32_t>* indices,
    DWORD active_fvf,
    bool depth_test_enabled,
    bool depth_write_enabled,
    bool blend_enabled,
    bool alpha_test_enabled,
    bool skipped,
    const char* skip_reason) {
  if (!DrawTraceIsEnabled()) return;
  if (vertices.empty()) return;

  const uint64_t draw_serial = ++g_draw_trace_serial;
  const float width = static_cast<float>(std::max<DWORD>(1, g_wasm_d3d9_state.viewport.Width));
  const float height = static_cast<float>(std::max<DWORD>(1, g_wasm_d3d9_state.viewport.Height));

  float min_x = 0.0f;
  float min_y = 0.0f;
  float max_x = 0.0f;
  float max_y = 0.0f;
  const bool have_bounds = DrawTraceComputeBounds(vertices, indices, width, height, &min_x, &min_y, &max_x, &max_y);
  double coverage = 0.0;
  if (have_bounds) {
    const float clipped_min_x = std::max(0.0f, std::min(width, min_x));
    const float clipped_max_x = std::max(0.0f, std::min(width, max_x));
    const float clipped_min_y = std::max(0.0f, std::min(height, min_y));
    const float clipped_max_y = std::max(0.0f, std::min(height, max_y));
    const float clipped_w = std::max(0.0f, clipped_max_x - clipped_min_x);
    const float clipped_h = std::max(0.0f, clipped_max_y - clipped_min_y);
    coverage = static_cast<double>(clipped_w) * static_cast<double>(clipped_h) /
        std::max(1.0, static_cast<double>(width) * static_cast<double>(height));
  }

  const std::string entry = FormatDrawTraceEntry(
      draw_serial,
      active_fvf,
      depth_test_enabled,
      depth_write_enabled,
      blend_enabled,
      alpha_test_enabled,
      skipped,
      skip_reason,
      min_x,
      min_y,
      max_x,
      max_y,
      FormatDrawTraceClipStats(active_fvf, vertices, indices),
      FormatDrawTraceVertexColorStats(vertices, indices),
      coverage);

  double score = coverage;
  const std::string stage0_path = CurrentDrawTraceTexturePath(0);
  if (active_fvf == 530u) score *= 3.0;
  if (active_fvf >= 4370u && active_fvf <= 4388u) {
    score *= 4.0;
    if (depth_write_enabled) score += 0.5;
  }
  if (stage0_path.find("mesh/hs0037") != std::string::npos ||
      stage0_path.find("mesh/hs0045") != std::string::npos ||
      stage0_path.find("mesh/hs0054") != std::string::npos) {
    score += 0.25;
  }
  if (skipped) score += 0.5;
  if (coverage >= 0.005 || active_fvf == 530u || (active_fvf >= 4370u && active_fvf <= 4388u) || skipped) {
    AddDrawTraceTopSample(score, draw_serial, entry);
  }

  if (skipped || draw_mode == GL_LINES || draw_mode == GL_POINTS) {
    g_draw_trace_label.clear();
    return;
  }

  std::vector<DrawTraceScreenVertex> screen_vertices;
  screen_vertices.reserve(vertices.size());
  for (const FFPVertex& vertex : vertices) {
    screen_vertices.push_back(ToDrawTraceScreenVertex(vertex, width, height));
  }

  const auto vertex_at = [&](uint32_t index) -> DrawTraceScreenVertex {
    if (index >= screen_vertices.size()) return DrawTraceScreenVertex{};
    return screen_vertices[index];
  };
  const auto ffp_at = [&](uint32_t index) -> const FFPVertex* {
    if (index >= vertices.size()) return nullptr;
    return &vertices[index];
  };
  const auto index_at = [&](size_t position) -> uint32_t {
    if (indices && position < indices->size()) return (*indices)[position];
    return static_cast<uint32_t>(position);
  };
  const size_t count = indices && !indices->empty() ? indices->size() : vertices.size();

  if (draw_mode == GL_TRIANGLES) {
    for (size_t i = 0; i + 2u < count; i += 3u) {
      const uint32_t ia = index_at(i);
      const uint32_t ib = index_at(i + 1u);
      const uint32_t ic = index_at(i + 2u);
      DrawTraceVisitTriangle(
          vertex_at(ia),
          vertex_at(ib),
          vertex_at(ic),
          ffp_at(ia),
          ffp_at(ib),
          ffp_at(ic),
          depth_test_enabled,
          depth_write_enabled,
          draw_serial,
          entry);
    }
  } else if (draw_mode == GL_TRIANGLE_STRIP) {
    for (size_t i = 0; i + 2u < count; ++i) {
      const uint32_t ia = index_at(i);
      const uint32_t ib = index_at(i + 1u);
      const uint32_t ic = index_at(i + 2u);
      const DrawTraceScreenVertex a = vertex_at(ia);
      const DrawTraceScreenVertex b = vertex_at(ib);
      const DrawTraceScreenVertex c = vertex_at(ic);
      if ((i & 1u) == 0u) {
        DrawTraceVisitTriangle(a, b, c, ffp_at(ia), ffp_at(ib), ffp_at(ic), depth_test_enabled, depth_write_enabled, draw_serial, entry);
      } else {
        DrawTraceVisitTriangle(b, a, c, ffp_at(ib), ffp_at(ia), ffp_at(ic), depth_test_enabled, depth_write_enabled, draw_serial, entry);
      }
    }
  } else if (draw_mode == GL_TRIANGLE_FAN && count >= 3u) {
    const uint32_t ibase = index_at(0u);
    const DrawTraceScreenVertex base = vertex_at(ibase);
    for (size_t i = 1u; i + 1u < count; ++i) {
      const uint32_t ib = index_at(i);
      const uint32_t ic = index_at(i + 1u);
      DrawTraceVisitTriangle(
          base,
          vertex_at(ib),
          vertex_at(ic),
          ffp_at(ibase),
          ffp_at(ib),
          ffp_at(ic),
          depth_test_enabled,
          depth_write_enabled,
          draw_serial,
          entry);
    }
  }
  g_draw_trace_label.clear();
}

void BuildDrawTraceTopExportCache() {
  std::vector<DrawTraceTopSample> sorted = g_draw_trace_top_samples;
  std::sort(
      sorted.begin(),
      sorted.end(),
      [](const DrawTraceTopSample& a, const DrawTraceTopSample& b) {
        if (a.score == b.score) return a.draw_serial < b.draw_serial;
        return a.score > b.score;
      });
  g_draw_trace_top_export_cache.clear();
  g_draw_trace_top_export_cache.reserve(sorted.size());
  for (const DrawTraceTopSample& sample : sorted) {
    char prefix[96]{};
    std::snprintf(
        prefix,
        sizeof(prefix),
        "score=%.5f rankDraw=%llu ",
        sample.score,
        static_cast<unsigned long long>(sample.draw_serial));
    g_draw_trace_top_export_cache.push_back(std::string(prefix) + sample.text);
  }
}

constexpr BYTE kDeclTypeFloat1 = 0u;
constexpr BYTE kDeclTypeFloat2 = 1u;
constexpr BYTE kDeclTypeFloat3 = 2u;
constexpr BYTE kDeclTypeFloat4 = 3u;
constexpr BYTE kDeclTypeD3DColor = 4u;
constexpr BYTE kDeclTypeUByte4 = 5u;
constexpr BYTE kDeclTypeUnused = 17u;

constexpr BYTE kDeclUsagePosition = 0u;
constexpr BYTE kDeclUsageBlendWeight = 1u;
constexpr BYTE kDeclUsageBlendIndices = 2u;
constexpr BYTE kDeclUsageNormal = 3u;
constexpr BYTE kDeclUsageTexCoord = 5u;
constexpr BYTE kDeclUsageColor = 10u;

struct DeclDecodedVertex {
  D3DXVECTOR3 position{0.0f, 0.0f, 0.0f};
  D3DXVECTOR3 normal{0.0f, 0.0f, 1.0f};
  float tex0_u = 0.0f;
  float tex0_v = 0.0f;
  float tex1_u = 0.0f;
  float tex1_v = 0.0f;
  DWORD diffuse = 0xFFFFFFFFu;
  std::array<float, 4> weights{1.0f, 0.0f, 0.0f, 0.0f};
  std::array<uint8_t, 4> indices{0u, 0u, 0u, 0u};
  UINT influence_count = 1;
  bool has_position = false;
  bool has_normal = false;
  bool has_tex0 = false;
  bool has_tex1 = false;
  bool has_diffuse = false;
  bool has_blend_indices = false;
};

bool IsDeclEnd(const D3DVERTEXELEMENT9& elem) {
  return elem.Stream == 0xFFu && elem.Type == kDeclTypeUnused;
}

void ARGBToRGBA8(uint32_t color, uint8_t* r, uint8_t* g, uint8_t* b, uint8_t* a);

size_t VertexDeclTypeSize(BYTE type) {
  switch (type) {
    case kDeclTypeFloat1: return 4u;
    case kDeclTypeFloat2: return 8u;
    case kDeclTypeFloat3: return 12u;
    case kDeclTypeFloat4: return 16u;
    case kDeclTypeD3DColor: return 4u;
    case kDeclTypeUByte4: return 4u;
    default: return 0u;
  }
}

UINT BlendInfluenceCountFromDeclaration(const DummyDirect3DVertexDeclaration9& decl) {
  UINT influences = 1;
  for (const D3DVERTEXELEMENT9& elem : decl.elements) {
    if (IsDeclEnd(elem)) break;
    if (elem.Usage != kDeclUsageBlendWeight) continue;
    switch (elem.Type) {
      case kDeclTypeFloat1:
        influences = 2;
        break;
      case kDeclTypeFloat2:
        influences = 3;
        break;
      case kDeclTypeFloat3:
        influences = 4;
        break;
      case kDeclTypeFloat4:
        influences = 4;
        break;
      default:
        break;
    }
  }
  return influences;
}

std::array<uint8_t, 4> DecodePackedIndices(DWORD packed, bool rgba_order) {
  const uint8_t a = static_cast<uint8_t>((packed >> 24) & 0xFFu);
  const uint8_t r = static_cast<uint8_t>((packed >> 16) & 0xFFu);
  const uint8_t g = static_cast<uint8_t>((packed >> 8) & 0xFFu);
  const uint8_t b = static_cast<uint8_t>(packed & 0xFFu);
  if (rgba_order) return {r, g, b, a};
  return {b, g, r, a};
}

UINT EstimateSkinPaletteSizeFromConstants() {
  UINT last_non_zero = 0;
  for (UINT bone = 0; bone < 80; ++bone) {
    const size_t base = static_cast<size_t>(9 + bone * 3) * 4u;
    if (base + 11 >= g_ffp_state.vertex_shader_constants.size()) break;
    bool non_zero = false;
    for (size_t i = 0; i < 12; ++i) {
      if (std::fabs(g_ffp_state.vertex_shader_constants[base + i]) > 1.0e-6f) {
        non_zero = true;
        break;
      }
    }
    if (non_zero) last_non_zero = bone + 1;
  }
  return last_non_zero > 0 ? last_non_zero : 1u;
}

bool DeclarationUsesD3DColorBlendIndices(const DummyDirect3DVertexDeclaration9& decl, WORD* out_offset) {
  if (out_offset) *out_offset = 0;
  for (const D3DVERTEXELEMENT9& elem : decl.elements) {
    if (IsDeclEnd(elem)) break;
    if (elem.Stream != 0) continue;
    if (elem.Usage == kDeclUsageBlendIndices && elem.Type == kDeclTypeD3DColor) {
      if (out_offset) *out_offset = elem.Offset;
      return true;
    }
  }
  return false;
}

bool PreferRGBAIndexOrder(
    const DummyDirect3DVertexDeclaration9& decl,
    const uint8_t* src,
    UINT vertex_count,
    UINT stride,
    UINT palette_size) {
  WORD blend_offset = 0;
  (void)src;
  (void)vertex_count;
  (void)stride;
  (void)palette_size;
  if (!DeclarationUsesD3DColorBlendIndices(decl, &blend_offset)) return true;

  // The shipped skinmesh shaders read the D3DCOLOR blend-index register as
  // v2.zyxw before multiplying by 765.01, so the packed byte order is B,G,R,A.
  return false;
}

float ShaderConst(UINT reg, UINT component) {
  const size_t index = static_cast<size_t>(reg) * 4u + component;
  if (index >= g_ffp_state.vertex_shader_constants.size()) return 0.0f;
  return g_ffp_state.vertex_shader_constants[index];
}

D3DXVECTOR3 TransformPositionBySkinMatrix(const D3DXVECTOR3& position, UINT bone_index) {
  const UINT safe_bone = std::min<UINT>(bone_index, 79u);
  const UINT reg = 9u + safe_bone * 3u;
  const float x = position.x;
  const float y = position.y;
  const float z = position.z;
  return D3DXVECTOR3(
      x * ShaderConst(reg + 0, 0) + y * ShaderConst(reg + 0, 1) + z * ShaderConst(reg + 0, 2) + ShaderConst(reg + 0, 3),
      x * ShaderConst(reg + 1, 0) + y * ShaderConst(reg + 1, 1) + z * ShaderConst(reg + 1, 2) + ShaderConst(reg + 1, 3),
      x * ShaderConst(reg + 2, 0) + y * ShaderConst(reg + 2, 1) + z * ShaderConst(reg + 2, 2) + ShaderConst(reg + 2, 3));
}

D3DXVECTOR3 TransformNormalBySkinMatrix(const D3DXVECTOR3& normal, UINT bone_index) {
  const UINT safe_bone = std::min<UINT>(bone_index, 79u);
  const UINT reg = 9u + safe_bone * 3u;
  const float x = normal.x;
  const float y = normal.y;
  const float z = normal.z;
  return D3DXVECTOR3(
      x * ShaderConst(reg + 0, 0) + y * ShaderConst(reg + 0, 1) + z * ShaderConst(reg + 0, 2),
      x * ShaderConst(reg + 1, 0) + y * ShaderConst(reg + 1, 1) + z * ShaderConst(reg + 1, 2),
      x * ShaderConst(reg + 2, 0) + y * ShaderConst(reg + 2, 1) + z * ShaderConst(reg + 2, 2));
}

D3DXVECTOR4 TransformPositionByShaderMatrix4(const D3DXVECTOR3& position, UINT start_reg) {
  const float x = position.x;
  const float y = position.y;
  const float z = position.z;
  return D3DXVECTOR4(
      x * ShaderConst(start_reg + 0, 0) + y * ShaderConst(start_reg + 0, 1) + z * ShaderConst(start_reg + 0, 2) + ShaderConst(start_reg + 0, 3),
      x * ShaderConst(start_reg + 1, 0) + y * ShaderConst(start_reg + 1, 1) + z * ShaderConst(start_reg + 1, 2) + ShaderConst(start_reg + 1, 3),
      x * ShaderConst(start_reg + 2, 0) + y * ShaderConst(start_reg + 2, 1) + z * ShaderConst(start_reg + 2, 2) + ShaderConst(start_reg + 2, 3),
      x * ShaderConst(start_reg + 3, 0) + y * ShaderConst(start_reg + 3, 1) + z * ShaderConst(start_reg + 3, 2) + ShaderConst(start_reg + 3, 3));
}

void EncodeFloatColor(
    float r,
    float g,
    float b,
    float a,
    uint8_t* out_r,
    uint8_t* out_g,
    uint8_t* out_b,
    uint8_t* out_a) {
  const auto clamp8 = [](float v) -> uint8_t {
    const float clamped = std::max(0.0f, std::min(1.0f, v));
    return static_cast<uint8_t>(clamped * 255.0f + 0.5f);
  };
  if (out_r) *out_r = clamp8(r);
  if (out_g) *out_g = clamp8(g);
  if (out_b) *out_b = clamp8(b);
  if (out_a) *out_a = clamp8(a);
}

D3DCOLORVALUE ColorValue(float r, float g, float b, float a) {
  D3DCOLORVALUE out{};
  out.r = r;
  out.g = g;
  out.b = b;
  out.a = a;
  return out;
}

D3DCOLORVALUE ColorValueFromARGB(uint32_t color) {
  return ColorValue(
      static_cast<float>((color >> 16) & 0xFFu) / 255.0f,
      static_cast<float>((color >> 8) & 0xFFu) / 255.0f,
      static_cast<float>(color & 0xFFu) / 255.0f,
      static_cast<float>((color >> 24) & 0xFFu) / 255.0f);
}

D3DCOLORVALUE ColorValueFromVertex(const FFPVertex& vertex) {
  return ColorValue(
      static_cast<float>(vertex.r) / 255.0f,
      static_cast<float>(vertex.g) / 255.0f,
      static_cast<float>(vertex.b) / 255.0f,
      static_cast<float>(vertex.a) / 255.0f);
}

D3DCOLORVALUE SelectMaterialSource(
    DWORD source,
    const D3DCOLORVALUE& material_color,
    bool has_color1,
    const D3DCOLORVALUE& color1) {
  if (g_wasm_d3d9_state.color_vertex && source == D3DMCS_COLOR1 && has_color1) return color1;
  return material_color;
}

extern "C" int wyd_d3d9_optimized_begin_world() {
  if (wyd_optimized_view_enabled() == 0 || !EnsureWasmContext() ||
      !g_wasm_d3d9_state.webgl2) {
    return 0;
  }

  if (g_ffp_program.ready) {
    g_ffp_program.dynamic_buffer_index =
        (g_ffp_program.dynamic_buffer_index + 1u) % g_ffp_program.vbo.size();
    g_ffp_program.vertex_input_bound = false;
    g_ffp_program.index_buffer_bound = false;
  }

  // Render at the physical backing resolution. Runtime downscale/upscale was
  // masking the bridge's real limitations and made quality depend on the
  // adaptive scheduler rather than the scene data.
  const float scale = 1.0f;
  int canvas_w = 0;
  int canvas_h = 0;
  emscripten_get_canvas_element_size("#canvas", &canvas_w, &canvas_h);
  const int world_w = std::max(1, static_cast<int>(std::lround(canvas_w * scale)));
  const int world_h = std::max(1, static_cast<int>(std::lround(canvas_h * scale)));
  const int samples = RequestedOptimizedWorldSamples();
  if (!EnsureOptimizedWorldTarget(world_w, world_h, samples)) return 0;

  glBindFramebuffer(GL_FRAMEBUFFER, g_optimized_world_target.draw_framebuffer);
  glViewport(0, 0, world_w, world_h);
  g_optimized_world_target.active = true;
  return 1;
}

extern "C" void wyd_d3d9_optimized_end_world_begin_ui() {
  if (!g_optimized_world_target.active) return;

  SetCapabilityCached(GL_SAMPLE_ALPHA_TO_COVERAGE, false);

  int canvas_w = 0;
  int canvas_h = 0;
  emscripten_get_canvas_element_size("#canvas", &canvas_w, &canvas_h);
  canvas_w = std::max(1, canvas_w);
  canvas_h = std::max(1, canvas_h);

  if (g_optimized_world_target.samples > 1) {
    glBindFramebuffer(GL_READ_FRAMEBUFFER, g_optimized_world_target.draw_framebuffer);
    glBindFramebuffer(GL_DRAW_FRAMEBUFFER, g_optimized_world_target.resolve_framebuffer);
    glBlitFramebuffer(
        0,
        0,
        g_optimized_world_target.width,
        g_optimized_world_target.height,
        0,
        0,
        g_optimized_world_target.width,
        g_optimized_world_target.height,
        GL_COLOR_BUFFER_BIT,
        GL_NEAREST);
  }

  const float sharpness = RequestedOptimizedWorldSharpness();
  if (sharpness <= 0.0f ||
      !PresentOptimizedWorld(canvas_w, canvas_h, sharpness)) {
    glBindFramebuffer(GL_READ_FRAMEBUFFER, g_optimized_world_target.resolve_framebuffer);
    glBindFramebuffer(GL_DRAW_FRAMEBUFFER, 0);
    glBlitFramebuffer(
        0,
        0,
        g_optimized_world_target.width,
        g_optimized_world_target.height,
        0,
        0,
        canvas_w,
        canvas_h,
        GL_COLOR_BUFFER_BIT,
        GL_LINEAR);
  }
  glBindFramebuffer(GL_FRAMEBUFFER, 0);
  g_optimized_world_target.active = false;
  OpenWydNativeRendererSetPass(WydRenderPass::Ui);

  glDepthMask(GL_TRUE);
  glClearDepthf(1.0f);
  glClear(GL_DEPTH_BUFFER_BIT);
  g_gl_state_cache = {};
  ApplyViewport();
  ApplyCullState();
  SetCapabilityCached(GL_DEPTH_TEST, g_wasm_d3d9_state.z_enable);
  SetDepthFuncCached(DepthFuncFromD3D(g_wasm_d3d9_state.z_func));
  SetDepthMaskCached(g_wasm_d3d9_state.z_write_enable ? GL_TRUE : GL_FALSE);
  SetCapabilityCached(GL_BLEND, g_wasm_d3d9_state.blend_enabled);
  ApplyBlendState();
}

extern "C" unsigned int wyd_d3d9_optimized_world_samples() {
  return g_optimized_world_target.samples;
}

extern "C" void wyd_d3d9_set_optimized_sharpen_enabled(int enabled) {
  g_optimized_sharpen_override = enabled < 0 ? -1 : (enabled != 0 ? 1 : 0);
}

extern "C" int wyd_d3d9_optimized_sharpen_enabled() {
  return RequestedOptimizedWorldSharpness() > 0.0f ? 1 : 0;
}

extern "C" float wyd_d3d9_optimized_sharpen_strength() {
  return RequestedOptimizedWorldSharpness();
}

extern "C" unsigned int wyd_d3d9_has_context() {
  return g_wasm_d3d9_state.ctx > 0 ? 1u : 0u;
}

extern "C" unsigned int wyd_d3d9_is_webgl2() {
  return g_wasm_d3d9_state.ctx > 0 && g_wasm_d3d9_state.webgl2 ? 1u : 0u;
}

D3DXMATRIX BuildInverseTranspose(const D3DXMATRIX& matrix) {
  D3DXMATRIX result = matrix;
  D3DXMATRIX inverse{};
  if (D3DXMatrixInverse(&inverse, nullptr, &matrix))
    D3DXMatrixTranspose(&result, &inverse);
  return result;
}

D3DXVECTOR3 TransformNormal3(
    const D3DXVECTOR3& normal,
    const D3DXMATRIX& matrix) {
  return D3DXVECTOR3(
      normal.x * matrix._11 + normal.y * matrix._21 + normal.z * matrix._31,
      normal.x * matrix._12 + normal.y * matrix._22 + normal.z * matrix._32,
      normal.x * matrix._13 + normal.y * matrix._23 + normal.z * matrix._33);
}

D3DXVECTOR3 TransformDirectionToView(const D3DVECTOR& direction) {
  return D3DXVECTOR3(
      direction.x * g_ffp_state.view._11 + direction.y * g_ffp_state.view._21 + direction.z * g_ffp_state.view._31,
      direction.x * g_ffp_state.view._12 + direction.y * g_ffp_state.view._22 + direction.z * g_ffp_state.view._32,
      direction.x * g_ffp_state.view._13 + direction.y * g_ffp_state.view._23 + direction.z * g_ffp_state.view._33);
}

D3DXVECTOR3 TransformPositionToView(const D3DVECTOR& position) {
  return D3DXVECTOR3(
      position.x * g_ffp_state.view._11 + position.y * g_ffp_state.view._21 + position.z * g_ffp_state.view._31 + g_ffp_state.view._41,
      position.x * g_ffp_state.view._12 + position.y * g_ffp_state.view._22 + position.z * g_ffp_state.view._32 + g_ffp_state.view._42,
      position.x * g_ffp_state.view._13 + position.y * g_ffp_state.view._23 + position.z * g_ffp_state.view._33 + g_ffp_state.view._43);
}

void UpdateDirectionalLightViewCache() {
  if (!g_directional_light_view_dirty) return;

  for (size_t i = 0; i < g_wasm_d3d9_state.lights.size(); ++i) {
    const D3DXVECTOR3 view_dir =
        Normalize3(TransformDirectionToView(g_wasm_d3d9_state.lights[i].Direction));
    g_directional_to_light_view[i] =
        Normalize3(D3DXVECTOR3(-view_dir.x, -view_dir.y, -view_dir.z));
  }
  g_directional_light_view_dirty = false;
}

void AccumulateLight(
    const D3DLIGHT9& light,
    const D3DXVECTOR3& cam_pos,
    const D3DXVECTOR3& unit_cam_nrm,
    const D3DXVECTOR3* directional_to_light,
    const D3DCOLORVALUE& material_diffuse,
    const D3DCOLORVALUE& material_ambient,
    const D3DCOLORVALUE& material_specular,
    float material_power,
    bool specular_enable,
    bool local_viewer,
    float* out_r,
    float* out_g,
    float* out_b) {
  if (!out_r || !out_g || !out_b) return;

  *out_r += material_ambient.r * light.Ambient.r;
  *out_g += material_ambient.g * light.Ambient.g;
  *out_b += material_ambient.b * light.Ambient.b;

  D3DXVECTOR3 to_light{};
  float attenuation = 1.0f;
  float saved_distance = 0.0f;

  if (light.Type == D3DLIGHT_DIRECTIONAL) {
    to_light = directional_to_light ? *directional_to_light : D3DXVECTOR3(0.0f, 0.0f, 1.0f);
    g_directional_lighted_vertices += 1;
  } else {
    D3DXVECTOR3 view_pos = TransformPositionToView(light.Position);
    to_light = D3DXVECTOR3(view_pos.x - cam_pos.x, view_pos.y - cam_pos.y, view_pos.z - cam_pos.z);
    const float distance = std::sqrt(Dot3(to_light, to_light));
    saved_distance = distance;
    if (light.Range > 0.0f && distance > light.Range) return;
    if (distance > 1.0e-6f) {
      to_light = D3DXVECTOR3(to_light.x / distance, to_light.y / distance, to_light.z / distance);
    } else {
      to_light = D3DXVECTOR3(0.0f, 0.0f, 1.0f);
    }

    const float denom =
        light.Attenuation0 + light.Attenuation1 * distance + light.Attenuation2 * distance * distance;
    if (denom > 1.0e-6f) attenuation = 1.0f / denom;

    if (light.Type == D3DLIGHT_SPOT) {
      D3DXVECTOR3 view_spot_dir = Normalize3(TransformDirectionToView(light.Direction));
      const float cos_rho = Dot3(view_spot_dir, D3DXVECTOR3(-to_light.x, -to_light.y, -to_light.z));
      const float cos_theta = std::cos(light.Theta * 0.5f);
      const float cos_phi = std::cos(light.Phi * 0.5f);

      float spot_factor = 1.0f;
      if (cos_rho < cos_phi) {
        spot_factor = 0.0f;
      } else if (cos_rho < cos_theta) {
        const float denom_spot = cos_theta - cos_phi;
        if (denom_spot > 1.0e-6f) {
          spot_factor = std::pow((cos_rho - cos_phi) / denom_spot, light.Falloff);
        }
      }
      attenuation *= spot_factor;
      g_spot_lighted_vertices += 1;
    } else {
      g_point_lighted_vertices += 1;
    }
  }

  const float ndotl = std::max(0.0f, Dot3(unit_cam_nrm, to_light));
  *out_r += material_diffuse.r * light.Diffuse.r * ndotl * attenuation;
  *out_g += material_diffuse.g * light.Diffuse.g * ndotl * attenuation;
  *out_b += material_diffuse.b * light.Diffuse.b * ndotl * attenuation;

  if (specular_enable && ndotl > 0.0f && material_power > 0.0f) {
    D3DXVECTOR3 view_dir(0.0f, 0.0f, 1.0f);
    if (local_viewer) {
      const float neg_cam_len = std::sqrt(cam_pos.x * cam_pos.x + cam_pos.y * cam_pos.y + cam_pos.z * cam_pos.z);
      if (neg_cam_len > 1.0e-6f) {
        view_dir = D3DXVECTOR3(-cam_pos.x / neg_cam_len, -cam_pos.y / neg_cam_len, -cam_pos.z / neg_cam_len);
      }
    }
    D3DXVECTOR3 half_vec = D3DXVECTOR3(
        to_light.x + view_dir.x,
        to_light.y + view_dir.y,
        to_light.z + view_dir.z);
    half_vec = Normalize3(half_vec);
    const float ndoth = std::max(0.0f, Dot3(unit_cam_nrm, half_vec));
    const float spec = std::pow(ndoth, material_power);
    *out_r += material_specular.r * light.Specular.r * spec * attenuation;
    *out_g += material_specular.g * light.Specular.g * spec * attenuation;
    *out_b += material_specular.b * light.Specular.b * spec * attenuation;
    g_specular_lighted_vertices += 1;
  }
}

void ApplyLegacyLightingToVertex(
    const D3DXVECTOR3& cam_pos,
    const D3DXVECTOR3& cam_nrm,
    bool has_color1,
    const D3DCOLORVALUE& color1,
    FFPVertex* out_vertex) {
  if (!out_vertex || !g_wasm_d3d9_state.lighting_enable) return;

  bool has_enabled_light = false;
  for (BOOL enabled : g_wasm_d3d9_state.light_enabled) {
    if (enabled) {
      has_enabled_light = true;
      break;
    }
  }
  if (!has_enabled_light) {
    // Startup render blocks can enable D3DRS_LIGHTING before any D3DLIGHT9 is
    // installed. Keeping the existing vertex color avoids turning the scene
    // black while still honoring real fixed-function lights once they appear.
    return;
  }

  const D3DMATERIAL9& material = g_wasm_d3d9_state.material;
  const D3DCOLORVALUE material_diffuse =
      SelectMaterialSource(g_wasm_d3d9_state.diffuse_material_source, material.Diffuse, has_color1, color1);
  const D3DCOLORVALUE material_ambient =
      SelectMaterialSource(g_wasm_d3d9_state.ambient_material_source, material.Ambient, has_color1, color1);
  const D3DCOLORVALUE material_emissive =
      SelectMaterialSource(g_wasm_d3d9_state.emissive_material_source, material.Emissive, has_color1, color1);
  const D3DCOLORVALUE material_specular =
      SelectMaterialSource(g_wasm_d3d9_state.specular_material_source, material.Specular, has_color1, color1);
  const D3DCOLORVALUE global_ambient = ColorValueFromARGB(g_wasm_d3d9_state.ambient);
  const bool specular_enable = (g_wasm_d3d9_state.specular_enable != 0);
  const bool local_viewer = (g_wasm_d3d9_state.local_viewer != 0);

  float r = material_emissive.r + material_ambient.r * global_ambient.r;
  float g = material_emissive.g + material_ambient.g * global_ambient.g;
  float b = material_emissive.b + material_ambient.b * global_ambient.b;
  const D3DXVECTOR3 lighting_nrm =
      g_wasm_d3d9_state.normalize_normals ? Normalize3(cam_nrm) : cam_nrm;
  UpdateDirectionalLightViewCache();

  for (size_t i = 0; i < g_wasm_d3d9_state.lights.size(); ++i) {
    if (!g_wasm_d3d9_state.light_enabled[i]) continue;
    const D3DLIGHT9& light = g_wasm_d3d9_state.lights[i];
    const D3DXVECTOR3* directional_to_light =
        light.Type == D3DLIGHT_DIRECTIONAL ? &g_directional_to_light_view[i] : nullptr;
    AccumulateLight(light, cam_pos, lighting_nrm, directional_to_light, material_diffuse,
                    material_ambient, material_specular, material.Power, specular_enable,
                    local_viewer, &r, &g, &b);
  }

  const float alpha = (material_diffuse.a > 0.0f) ? material_diffuse.a : ColorValueFromVertex(*out_vertex).a;
  EncodeFloatColor(r, g, b, alpha, &out_vertex->r, &out_vertex->g, &out_vertex->b, &out_vertex->a);
  g_lighted_vertices += 1;
}

bool DecodeVertexFromDeclaration(
    const uint8_t* src,
    UINT stride,
    const DummyDirect3DVertexDeclaration9& decl,
    UINT palette_size,
    bool rgba_index_order,
    const D3DXMATRIX& world_view,
    const D3DXMATRIX& normal_matrix,
    FFPVertex* out_vertex) {
  if (!src || !out_vertex || stride == 0) return false;

  DeclDecodedVertex decoded{};
  decoded.influence_count = BlendInfluenceCountFromDeclaration(decl);

  for (const D3DVERTEXELEMENT9& elem : decl.elements) {
    if (IsDeclEnd(elem)) break;
    if (elem.Stream != 0) continue;

    const size_t elem_size = VertexDeclTypeSize(elem.Type);
    if (elem_size == 0u) continue;
    if (static_cast<size_t>(elem.Offset) + elem_size > stride) return false;
    const uint8_t* field = src + elem.Offset;

    if (elem.Usage == kDeclUsagePosition && elem.Type == kDeclTypeFloat3) {
      decoded.position.x = ReadUnaligned<float>(field + 0);
      decoded.position.y = ReadUnaligned<float>(field + 4);
      decoded.position.z = ReadUnaligned<float>(field + 8);
      decoded.has_position = true;
      continue;
    }

    if (elem.Usage == kDeclUsageBlendWeight) {
      switch (elem.Type) {
        case kDeclTypeFloat1:
          decoded.weights[0] = ReadUnaligned<float>(field + 0);
          decoded.influence_count = 2;
          break;
        case kDeclTypeFloat2:
          decoded.weights[0] = ReadUnaligned<float>(field + 0);
          decoded.weights[1] = ReadUnaligned<float>(field + 4);
          decoded.influence_count = 3;
          break;
        case kDeclTypeFloat3:
          decoded.weights[0] = ReadUnaligned<float>(field + 0);
          decoded.weights[1] = ReadUnaligned<float>(field + 4);
          decoded.weights[2] = ReadUnaligned<float>(field + 8);
          decoded.influence_count = 4;
          break;
        case kDeclTypeFloat4:
          decoded.weights[0] = ReadUnaligned<float>(field + 0);
          decoded.weights[1] = ReadUnaligned<float>(field + 4);
          decoded.weights[2] = ReadUnaligned<float>(field + 8);
          decoded.weights[3] = ReadUnaligned<float>(field + 12);
          decoded.influence_count = 4;
          break;
        default:
          break;
      }
      continue;
    }

    if (elem.Usage == kDeclUsageBlendIndices) {
      DWORD packed = 0u;
      if (elem.Type == kDeclTypeD3DColor || elem.Type == kDeclTypeUByte4) {
        packed = ReadUnaligned<DWORD>(field);
        decoded.indices = DecodePackedIndices(packed, rgba_index_order);
        decoded.has_blend_indices = true;
      }
      continue;
    }

    if (elem.Usage == kDeclUsageNormal && elem.Type == kDeclTypeFloat3) {
      decoded.normal.x = ReadUnaligned<float>(field + 0);
      decoded.normal.y = ReadUnaligned<float>(field + 4);
      decoded.normal.z = ReadUnaligned<float>(field + 8);
      decoded.has_normal = true;
      continue;
    }

    if (elem.Usage == kDeclUsageTexCoord) {
      const float tu = ReadUnaligned<float>(field + 0);
      const float tv = (elem_size >= 8u) ? ReadUnaligned<float>(field + 4) : 0.0f;
      if (elem.UsageIndex == 0) {
        decoded.tex0_u = tu;
        decoded.tex0_v = tv;
        decoded.has_tex0 = true;
      } else if (elem.UsageIndex == 1) {
        decoded.tex1_u = tu;
        decoded.tex1_v = tv;
        decoded.has_tex1 = true;
      }
      continue;
    }

    if (elem.Usage == kDeclUsageColor && elem.Type == kDeclTypeD3DColor) {
      decoded.diffuse = ReadUnaligned<DWORD>(field);
      decoded.has_diffuse = true;
      continue;
    }
  }

  if (!decoded.has_position) return false;

  if (!decoded.has_tex1) {
    decoded.tex1_u = decoded.tex0_u;
    decoded.tex1_v = decoded.tex0_v;
  }

  if (decoded.influence_count > 1) {
    float explicit_sum = 0.0f;
    for (UINT i = 0; i + 1 < decoded.influence_count && i < 4; ++i) explicit_sum += decoded.weights[i];
    // skinmesh2/3/4 compute this with an ADD instruction and do not saturate
    // it. Some legacy meshes intentionally contain explicit weights whose
    // rounded sum is slightly above one, so the final influence is negative.
    const float inferred = 1.0f - explicit_sum;
    decoded.weights[decoded.influence_count - 1] = inferred;
  } else {
    decoded.weights[0] = 1.0f;
  }

  float weight_sum = 0.0f;
  for (UINT i = 0; i < decoded.influence_count && i < 4; ++i) weight_sum += decoded.weights[i];
  if (weight_sum <= 1.0e-6f) {
    decoded.weights = {1.0f, 0.0f, 0.0f, 0.0f};
    decoded.influence_count = 1;
    weight_sum = 1.0f;
  }

  const bool use_skinning = decoded.has_blend_indices && (g_ffp_state.vertex_shader != nullptr);
  D3DXVECTOR3 cam_pos{};
  D3DXVECTOR3 cam_nrm(0.0f, 0.0f, 1.0f);

  if (use_skinning) {
    D3DXVECTOR3 accum_pos(0.0f, 0.0f, 0.0f);
    D3DXVECTOR3 accum_nrm(0.0f, 0.0f, 0.0f);
    for (UINT i = 0; i < decoded.influence_count && i < 4; ++i) {
      float w = decoded.weights[i];
      if (std::fabs(w) <= 1.0e-6f) continue;
      const UINT bone_index = (palette_size > 0u) ? std::min<UINT>(decoded.indices[i], palette_size - 1u) : decoded.indices[i];
      const D3DXVECTOR3 bone_pos = TransformPositionBySkinMatrix(decoded.position, bone_index);
      const D3DXVECTOR3 bone_nrm = TransformNormalBySkinMatrix(decoded.normal, bone_index);
      accum_pos.x += bone_pos.x * w;
      accum_pos.y += bone_pos.y * w;
      accum_pos.z += bone_pos.z * w;
      accum_nrm.x += bone_nrm.x * w;
      accum_nrm.y += bone_nrm.y * w;
      accum_nrm.z += bone_nrm.z * w;
    }
    cam_pos = accum_pos;
    cam_nrm = accum_nrm;
    if (std::fabs(cam_nrm.x) > 1.0e-6f || std::fabs(cam_nrm.y) > 1.0e-6f || std::fabs(cam_nrm.z) > 1.0e-6f) {
      D3DXVec3Normalize(&cam_nrm, &cam_nrm);
    } else {
      cam_nrm = D3DXVECTOR3(0.0f, 0.0f, 1.0f);
    }
  } else {
    D3DXVec3TransformCoord(&cam_pos, &decoded.position, &world_view);
    cam_nrm = TransformNormal3(decoded.normal, normal_matrix);
    if (g_wasm_d3d9_state.normalize_normals)
      D3DXVec3Normalize(&cam_nrm, &cam_nrm);
  }

  D3DXVECTOR4 clip{};
  if (use_skinning) {
    clip = TransformPositionByShaderMatrix4(cam_pos, 2u);
  } else {
    D3DXVec3Transform(&clip, &cam_pos, reinterpret_cast<const D3DXMATRIX*>(&g_ffp_state.proj));
  }
  out_vertex->w = std::isfinite(clip.w) ? clip.w : 1.0e-5f;
  out_vertex->x = clip.x;
  out_vertex->y = clip.y;
  ApplyD3D9PixelCenterToClip(
      out_vertex->w,
      &out_vertex->x,
      &out_vertex->y);
  out_vertex->z = ((g_debug_ffp_flags & kDebugUseRawClipZ) != 0u) ? clip.z : (2.0f * clip.z - clip.w);
  out_vertex->u0 = decoded.tex0_u;
  out_vertex->v0 = decoded.tex0_v;
  out_vertex->u1 = decoded.tex1_u;
  out_vertex->v1 = decoded.tex1_v;
  out_vertex->cam_pos_x = cam_pos.x;
  out_vertex->cam_pos_y = cam_pos.y;
  out_vertex->cam_pos_z = cam_pos.z;
  out_vertex->cam_nrm_x = cam_nrm.x;
  out_vertex->cam_nrm_y = cam_nrm.y;
  out_vertex->cam_nrm_z = cam_nrm.z;

  if (use_skinning) {
    constexpr uint64_t kSkinMesh1Hash = 0x1c5fbfa394385e90ull;
    constexpr uint64_t kSkinMesh2Hash = 0x851b469b88956e6aull;
    constexpr uint64_t kSkinMesh3Hash = 0x7502e7de3a0f9798ull;
    constexpr uint64_t kSkinMesh4Hash = 0xc73a19e04a083e83ull;
    constexpr uint64_t kSkinMesh5Hash = 0x64c1cfa12def9648ull;
    constexpr uint64_t kSkinMesh6Hash = 0xe5a5dfb6b216f392ull;
    constexpr uint64_t kSkinMesh7Hash = 0x2dd04e906789c060ull;
    constexpr uint64_t kSkinMesh8Hash = 0xecfd7d76250484cbull;
    const bool official_skinmesh_shader =
        g_active_vs_hash == kSkinMesh1Hash ||
        g_active_vs_hash == kSkinMesh2Hash ||
        g_active_vs_hash == kSkinMesh3Hash ||
        g_active_vs_hash == kSkinMesh4Hash ||
        g_active_vs_hash == kSkinMesh5Hash ||
        g_active_vs_hash == kSkinMesh6Hash ||
        g_active_vs_hash == kSkinMesh7Hash ||
        g_active_vs_hash == kSkinMesh8Hash;
    const bool unlit_vegetation_shader =
        g_active_vs_hash == kSkinMesh5Hash ||
        g_active_vs_hash == kSkinMesh6Hash ||
        g_active_vs_hash == kSkinMesh7Hash ||
        g_active_vs_hash == kSkinMesh8Hash;

    // All eight official skinmesh shaders generate the second texture
    // coordinate from the normalized skinned normal and position. Shaders
    // 1 uses material power (c0.y); shaders 2-8 use the time progress (c0.z).
    // This coordinate drives the original equipment/vegetation overlay path.
    if (official_skinmesh_shader) {
      const float generated_uv_offset =
          (g_active_vs_hash == kSkinMesh1Hash) ? ShaderConst(0u, 1) : ShaderConst(0u, 2);
      out_vertex->u1 = cam_nrm.x + generated_uv_offset;
      out_vertex->v1 = cam_pos.y + generated_uv_offset;

      // skinmesh1-8 all write oFog explicitly:
      //   min(max((c6.y - viewZ) * c6.z, c6.w), c6.x)
      // D3D consumes that value even though FOGVERTEXMODE is NONE. The old
      // WebGL path fell back to no fog in this state, making vegetation and
      // distant skinned objects substantially darker and denser.
      if (g_wasm_d3d9_state.fog_enable != 0u) {
        out_vertex->shader_fog_factor = std::min(
            ShaderConst(6u, 0u),
            std::max(
                (ShaderConst(6u, 1u) - cam_pos.z) * ShaderConst(6u, 2u),
                ShaderConst(6u, 3u)));
      }
    }

    D3DXVECTOR3 lighting_nrm = cam_nrm;
    if (decoded.influence_count > 1u && !unlit_vegetation_shader) {
      // The official skinmesh2/3/4 vertex shaders transform the normalized
      // blended normal by c92-c94 (the transposed inverse-view matrix) before
      // evaluating c1.  Omitting this made multi-bone geometry such as capes,
      // armour and mounts much brighter than the DirectX render.
      lighting_nrm = D3DXVECTOR3(
          cam_nrm.x * ShaderConst(92u, 0) + cam_nrm.y * ShaderConst(92u, 1) +
              cam_nrm.z * ShaderConst(92u, 2),
          cam_nrm.x * ShaderConst(93u, 0) + cam_nrm.y * ShaderConst(93u, 1) +
              cam_nrm.z * ShaderConst(93u, 2),
          cam_nrm.x * ShaderConst(94u, 0) + cam_nrm.y * ShaderConst(94u, 1) +
              cam_nrm.z * ShaderConst(94u, 2));
      lighting_nrm = Normalize3(lighting_nrm);
    }
    const D3DXVECTOR3 light_dir = Normalize3(D3DXVECTOR3(ShaderConst(1u, 0), ShaderConst(1u, 1), ShaderConst(1u, 2)));
    const float ndotl = std::max(0.0f, Dot3(lighting_nrm, light_dir));
    const float diff_r = ShaderConst(8u, 0);
    const float diff_g = ShaderConst(8u, 1);
    const float diff_b = ShaderConst(8u, 2);
    const float diff_a = ShaderConst(8u, 3);
    const float amb_r = ShaderConst(7u, 0);
    const float amb_g = ShaderConst(7u, 1);
    const float amb_b = ShaderConst(7u, 2);
    const float amb_a = ShaderConst(7u, 3);
    // skinmesh1-4 use c7 + max(N.L, 0) * c8. skinmesh5-8 (the
    // vegetation family) deliberately ignore N.L and emit c7 + c8. This is
    // taken directly from the shipped vs_1_1 bytecode; treating 5-8 as the
    // character shader made grass much darker and denser in WebGL.
    const float light_scale = unlit_vegetation_shader ? 1.0f : ndotl;
    const float lit_r = amb_r + diff_r * light_scale;
    const float lit_g = amb_g + diff_g * light_scale;
    const float lit_b = amb_b + diff_b * light_scale;
    // The original effect-skin path uses SRCALPHA/ONE for EF_BRIGHT.  On the
    // reference D3D9 client these programmable-skin draws contribute their
    // fully lit RGB (the iterated alpha is effectively opaque); propagating
    // N.L into alpha applies the lighting term a second time in WebGL and
    // makes familiars and mount glows several times too dark.
    const bool additive_bright_skin =
        g_wasm_d3d9_state.blend_enabled &&
        g_wasm_d3d9_state.src_blend == D3DBLEND_SRCALPHA &&
        g_wasm_d3d9_state.dst_blend == D3DBLEND_ONE;
    const float lit_a = additive_bright_skin ? 1.0f : (amb_a + diff_a * light_scale);
    EncodeFloatColor(lit_r, lit_g, lit_b, lit_a, &out_vertex->r, &out_vertex->g, &out_vertex->b, &out_vertex->a);
  } else if (decoded.has_diffuse) {
    ARGBToRGBA8(decoded.diffuse, &out_vertex->r, &out_vertex->g, &out_vertex->b, &out_vertex->a);
  } else {
    out_vertex->r = 255;
    out_vertex->g = 255;
    out_vertex->b = 255;
    out_vertex->a = 255;
  }

  if (!use_skinning) {
    const D3DCOLORVALUE color1 = decoded.has_diffuse ? ColorValueFromARGB(decoded.diffuse) : ColorValueFromVertex(*out_vertex);
    ApplyLegacyLightingToVertex(cam_pos, cam_nrm, decoded.has_diffuse, color1, out_vertex);
  }

  return true;
}

HRESULT BuildVerticesFromDeclarationStream(
    const uint8_t* src,
    UINT vertex_count,
    UINT stride,
    const DummyDirect3DVertexDeclaration9& decl,
    std::vector<FFPVertex>* out_vertices,
    const uint8_t* rgba_probe_src = nullptr,
    UINT rgba_probe_vertex_count = 0) {
  if (!src || !out_vertices || vertex_count == 0 || stride == 0) return D3DERR_INVALIDCALL;

  const UINT palette_size = EstimateSkinPaletteSizeFromConstants();
  const uint8_t* order_probe_src = rgba_probe_src ? rgba_probe_src : src;
  const UINT order_probe_vertex_count = rgba_probe_vertex_count != 0 ? rgba_probe_vertex_count : vertex_count;
  const bool rgba_index_order = PreferRGBAIndexOrder(decl, order_probe_src, order_probe_vertex_count, stride, palette_size);
  const bool uses_skinning = (BlendInfluenceCountFromDeclaration(decl) > 1u) || DeclarationUsesD3DColorBlendIndices(decl, nullptr);
  g_decl_draw_calls += 1;
  if (uses_skinning) g_decl_skinned_draw_calls += 1;
  if (rgba_index_order) g_decl_rgba_index_order_draws += 1;
  else g_decl_bgra_index_order_draws += 1;

  out_vertices->clear();
  out_vertices->reserve(vertex_count);
  D3DXMATRIX world_view{};
  D3DXMatrixMultiply(
      &world_view,
      reinterpret_cast<const D3DXMATRIX*>(&g_ffp_state.world[0]),
      reinterpret_cast<const D3DXMATRIX*>(&g_ffp_state.view));
  const D3DXMATRIX normal_matrix = BuildInverseTranspose(world_view);
  for (UINT i = 0; i < vertex_count; ++i) {
    FFPVertex vertex{};
    if (!DecodeVertexFromDeclaration(
            src + static_cast<size_t>(i) * stride,
            stride,
            decl,
            palette_size,
            rgba_index_order,
            world_view,
            normal_matrix,
            &vertex)) {
      return D3DERR_INVALIDCALL;
    }
    out_vertices->push_back(vertex);
    g_decl_vertices_total += 1;
    const float safe_w = SafeClipW(vertex.w);
    const float ndc_x = vertex.x / safe_w;
    const float ndc_y = vertex.y / safe_w;
    const float ndc_z = vertex.z / safe_w;
    if (std::fabs(ndc_x) <= 1.25f &&
        std::fabs(ndc_y) <= 1.25f &&
        ndc_z >= -1.25f &&
        ndc_z <= 1.25f) {
      g_decl_vertices_in_clip += 1;
    }
  }
  return S_OK;
}

HRESULT BuildIndexedDrawIndices(
    const DummyDirect3DIndexBuffer9* ib,
    UINT start_index,
    UINT index_count,
    INT base_vertex_index,
    UINT vertex_total,
    std::vector<uint32_t>* out_indices,
    uint32_t* out_min_index,
    uint32_t* out_max_index,
    bool* out_invalid_index) {
  if (!ib || !out_indices || !out_min_index || !out_max_index || !out_invalid_index) {
    return D3DERR_INVALIDCALL;
  }

  out_indices->clear();
  out_indices->reserve(index_count);
  *out_min_index = std::numeric_limits<uint32_t>::max();
  *out_max_index = 0;
  *out_invalid_index = false;

  const size_t index_size = (ib->format == D3DFMT_INDEX32) ? 4u : 2u;
  if (ib->format != D3DFMT_INDEX16 && ib->format != D3DFMT_INDEX32) return D3DERR_INVALIDCALL;
  const size_t index_start_byte = static_cast<size_t>(start_index) * index_size;
  if (index_start_byte + static_cast<size_t>(index_count) * index_size > ib->data.size()) {
    return D3DERR_INVALIDCALL;
  }

  auto push_index = [&](int64_t v) {
    if (v < 0 || v >= static_cast<int64_t>(vertex_total)) {
      *out_invalid_index = true;
      g_invalid_indices_total += 1;
      return;
    }
    const uint32_t index = static_cast<uint32_t>(v);
    out_indices->push_back(index);
    *out_min_index = std::min(*out_min_index, index);
    *out_max_index = std::max(*out_max_index, index);
  };

  if (ib->format == D3DFMT_INDEX32) {
    auto* idx32 = reinterpret_cast<const uint32_t*>(ib->data.data() + index_start_byte);
    for (UINT i = 0; i < index_count; ++i) {
      push_index(static_cast<int64_t>(idx32[i]) + static_cast<int64_t>(base_vertex_index));
    }
  } else {
    auto* idx16 = reinterpret_cast<const uint16_t*>(ib->data.data() + index_start_byte);
    for (UINT i = 0; i < index_count; ++i) {
      push_index(static_cast<int64_t>(idx16[i]) + static_cast<int64_t>(base_vertex_index));
    }
  }

  if (*out_invalid_index) {
    g_invalid_indexed_draws += 1;
  }
  return S_OK;
}

bool ShouldUseIndexedCompactRange(
    const std::vector<uint32_t>& indices,
    UINT vertex_total,
    uint32_t min_index_used,
    uint32_t max_index_used,
    UINT* out_compact_vertex_count) {
  if (out_compact_vertex_count) *out_compact_vertex_count = 0;
  if (indices.empty()) return false;
  if (min_index_used > max_index_used) return false;
  const uint64_t compact_count64 =
      static_cast<uint64_t>(max_index_used) - static_cast<uint64_t>(min_index_used) + 1ull;
  if (compact_count64 == 0 || compact_count64 > static_cast<uint64_t>(vertex_total)) return false;
  const UINT compact_count = static_cast<UINT>(compact_count64);
  if (out_compact_vertex_count) *out_compact_vertex_count = compact_count;
  return min_index_used != 0u || compact_count < vertex_total;
}

void RemapIndicesToCompactRange(std::vector<uint32_t>* indices, uint32_t min_index_used) {
  if (!indices || min_index_used == 0u) return;
  for (uint32_t& index : *indices) index -= min_index_used;
}

bool CompileShader(GLuint shader, const char* source) {
  if (!source) return false;
  glShaderSource(shader, 1, &source, nullptr);
  glCompileShader(shader);
  GLint ok = GL_FALSE;
  glGetShaderiv(shader, GL_COMPILE_STATUS, &ok);
  if (ok == GL_TRUE) return true;
  char log[1024]{};
  GLsizei len = 0;
  glGetShaderInfoLog(shader, sizeof(log) - 1, &len, log);
  std::fprintf(stderr, "[WASM FFP] shader compile failed: %s\n", log);
  return false;
}

bool EnsureOptimizedPresentProgram() {
  if (g_optimized_present_program.ready) return true;
  if (g_optimized_present_program.failed || !EnsureWasmContext() ||
      !g_wasm_d3d9_state.webgl2) {
    return false;
  }

  // The world is filtered separately from the UI.  This bounded adaptive
  // unsharp pass restores detail lost by bilinear scaling while clamping the
  // result to the local neighbourhood, which prevents bright/dark halos.
  static const char* kVertex = R"GLSL(#version 300 es
precision highp float;
out vec2 vUV;
void main() {
  vec2 uv = vec2(float((gl_VertexID << 1) & 2), float(gl_VertexID & 2));
  vUV = uv;
  gl_Position = vec4(uv * 2.0 - 1.0, 0.0, 1.0);
}
)GLSL";

  static const char* kFragment = R"GLSL(#version 300 es
precision highp float;
uniform sampler2D uSource;
uniform vec2 uTexelSize;
uniform float uSharpness;
in vec2 vUV;
out vec4 outColor;

void main() {
  vec3 center = texture(uSource, vUV).rgb;
  vec3 north = texture(uSource, vUV + vec2(0.0, uTexelSize.y)).rgb;
  vec3 south = texture(uSource, vUV - vec2(0.0, uTexelSize.y)).rgb;
  vec3 east = texture(uSource, vUV + vec2(uTexelSize.x, 0.0)).rgb;
  vec3 west = texture(uSource, vUV - vec2(uTexelSize.x, 0.0)).rgb;
  vec3 localMin = min(center, min(min(north, south), min(east, west)));
  vec3 localMax = max(center, max(max(north, south), max(east, west)));
  vec3 average = (north + south + east + west) * 0.25;
  vec3 range = localMax - localMin;
  float contrast = max(range.r, max(range.g, range.b));
  float adaptive = 1.0 - smoothstep(0.45, 0.90, contrast);
  vec3 sharpened = center + (center - average) * (uSharpness * adaptive);
  outColor = vec4(clamp(sharpened, localMin, localMax), 1.0);
}
)GLSL";

  GLuint vertex = glCreateShader(GL_VERTEX_SHADER);
  GLuint fragment = glCreateShader(GL_FRAGMENT_SHADER);
  if (!CompileShader(vertex, kVertex) || !CompileShader(fragment, kFragment)) {
    if (vertex) glDeleteShader(vertex);
    if (fragment) glDeleteShader(fragment);
    g_optimized_present_program.failed = true;
    return false;
  }

  GLuint program = glCreateProgram();
  glAttachShader(program, vertex);
  glAttachShader(program, fragment);
  glLinkProgram(program);
  glDeleteShader(vertex);
  glDeleteShader(fragment);

  GLint linked = GL_FALSE;
  glGetProgramiv(program, GL_LINK_STATUS, &linked);
  if (linked != GL_TRUE) {
    char log[1024]{};
    GLsizei length = 0;
    glGetProgramInfoLog(program, sizeof(log) - 1, &length, log);
    std::fprintf(stderr, "[WASM optimized] present program link failed: %s\n", log);
    glDeleteProgram(program);
    g_optimized_present_program.failed = true;
    return false;
  }

  g_optimized_present_program.program = program;
  g_optimized_present_program.source = glGetUniformLocation(program, "uSource");
  g_optimized_present_program.texel_size = glGetUniformLocation(program, "uTexelSize");
  g_optimized_present_program.sharpness = glGetUniformLocation(program, "uSharpness");
  g_optimized_present_program.ready = true;
  return true;
}

bool PresentOptimizedWorld(int canvas_width, int canvas_height, float sharpness) {
  if (!EnsureOptimizedPresentProgram() ||
      g_optimized_world_target.resolve_color_texture == 0) {
    return false;
  }

  glBindFramebuffer(GL_FRAMEBUFFER, 0);
  glViewport(0, 0, std::max(1, canvas_width), std::max(1, canvas_height));
  // The present pass shares the bridge's GL state cache.  Mutating these
  // states with raw glDisable/glDepthMask left the cache claiming that blend
  // was still enabled at the start of the next frame.  Alpha billboards could
  // consequently render as opaque black quads until another draw happened to
  // toggle blending.  Keep the actual context and the cache synchronized.
  SetCapabilityCached(GL_DEPTH_TEST, false);
  SetCapabilityCached(GL_BLEND, false);
  SetCapabilityCached(GL_CULL_FACE, false);
  SetCapabilityCached(GL_STENCIL_TEST, false);
  SetDepthMaskCached(GL_FALSE);
  glUseProgram(g_optimized_present_program.program);
  glActiveTexture(GL_TEXTURE0);
  glBindTexture(GL_TEXTURE_2D, g_optimized_world_target.resolve_color_texture);
  glUniform1i(g_optimized_present_program.source, 0);
  glUniform2f(
      g_optimized_present_program.texel_size,
      1.0f / static_cast<float>(std::max(1, g_optimized_world_target.width)),
      1.0f / static_cast<float>(std::max(1, g_optimized_world_target.height)));
  glUniform1f(g_optimized_present_program.sharpness, sharpness);
  glDrawArrays(GL_TRIANGLES, 0, 3);

  // The fixed-function bridge caches the active program.  The post-process
  // changed it behind that cache, so force a real bind before the first UI
  // draw and invalidate its vertex/index setup as well.
  g_ffp_program.program_bound = false;
  g_ffp_program.vertex_input_bound = false;
  g_ffp_program.index_buffer_bound = false;
  return true;
}

bool EnsureFFPProgram() {
  if (g_ffp_program.ready) return true;
  if (!EnsureWasmContext()) return false;

  static const char* kVs = R"GLSL(
attribute vec4 aPos;
attribute vec2 aUV0;
attribute vec2 aUV1;
attribute vec3 aCamPos;
attribute vec3 aCamNormal;
attribute vec4 aColor;
attribute float aShaderFog;
uniform int uStage0TexcoordSet;
uniform int uStage1TexcoordSet;
uniform int uStage0TCIMode;
uniform int uStage1TCIMode;
uniform mat4 uTexTransform0;
uniform mat4 uTexTransform1;
uniform int uTexTransformFlags0;
uniform int uTexTransformFlags1;
uniform int uFogEnable;
uniform int uFogMode;
uniform float uFogStart;
uniform float uFogEnd;
uniform float uFogDensity;
uniform int uRangeFogEnable;
varying vec2 vUV0;
varying vec2 vUV1;
varying vec4 vColor;
varying float vFogFactor;

vec2 chooseBaseTexcoord(int setIndex) {
  return (setIndex == 0) ? aUV0 : aUV1;
}

vec2 generatedTexcoord(int tciMode) {
  vec3 n = normalize(aCamNormal);
  vec3 e = normalize(-aCamPos);
  if (tciMode == 1) return n.xy;
  if (tciMode == 2) return aCamPos.xy;
  if (tciMode == 3) {
    vec3 r = reflect(e, n);
    return r.xy;
  }
  return vec2(0.0);
}

vec2 resolveTexcoord(int setIndex, int tciMode) {
  if (tciMode == 0) return chooseBaseTexcoord(setIndex);
  return generatedTexcoord(tciMode);
}

vec2 transformTexcoord(vec2 uv, mat4 m, int flags) {
  int count = int(mod(float(flags), 256.0));
  bool projected = mod(floor(float(flags) / 256.0), 2.0) >= 1.0;
  vec4 t = vec4(uv, 0.0, 1.0);
  if (count != 0) {
    t = m * t;
  }
  if (projected && abs(t.w) > 1.0e-6) {
    t.xy /= t.w;
  }
  return t.xy;
}

float computeFogFactor(vec3 camPos) {
  if (uFogEnable == 0 || uFogMode == 0) return 1.0;
  float dist = (uRangeFogEnable != 0) ? length(camPos) : abs(camPos.z);
  if (uFogMode == 3) {
    float denom = max(abs(uFogEnd - uFogStart), 1.0e-6);
    return clamp((uFogEnd - dist) / denom, 0.0, 1.0);
  }
  if (uFogMode == 1) {
    return clamp(exp(-max(0.0, uFogDensity) * dist), 0.0, 1.0);
  }
  if (uFogMode == 2) {
    float d = max(0.0, uFogDensity) * dist;
    return clamp(exp(-(d * d)), 0.0, 1.0);
  }
  return 1.0;
}

void main() {
  gl_Position = aPos;
  vec2 base0 = resolveTexcoord(uStage0TexcoordSet, uStage0TCIMode);
  vec2 base1 = resolveTexcoord(uStage1TexcoordSet, uStage1TCIMode);
  vUV0 = transformTexcoord(base0, uTexTransform0, uTexTransformFlags0);
  vUV1 = transformTexcoord(base1, uTexTransform1, uTexTransformFlags1);
  vColor = aColor;
  vFogFactor = (aShaderFog >= 0.0) ? aShaderFog : computeFogFactor(aCamPos);
}
)GLSL";

  static const char* kFs = R"GLSL(
precision mediump float;
uniform sampler2D uSampler0;
uniform sampler2D uSampler1;
uniform int uUseTexture0;
uniform int uUseTexture1;
uniform int uColorOp0;
uniform int uColorArg10;
uniform int uColorArg20;
uniform int uAlphaOp0;
uniform int uAlphaArg10;
uniform int uAlphaArg20;
uniform int uColorOp1;
uniform int uColorArg11;
uniform int uColorArg21;
uniform int uAlphaOp1;
uniform int uAlphaArg11;
uniform int uAlphaArg21;
uniform vec4 uTextureFactor;
uniform vec4 uAmbient;
uniform int uLightingEnable;
uniform int uBlendEnable;
uniform int uAlphaTestEnable;
uniform float uAlphaRef;
uniform int uAlphaFunc;
uniform int uDebugFlags;
uniform vec4 uFogColor;
varying vec2 vUV0;
varying vec2 vUV1;
varying vec4 vColor;
varying float vFogFactor;

vec4 resolveArg(int arg, vec4 texel, vec4 diffuse, vec4 currentColor) {
  int src = int(mod(float(arg), 16.0));
  vec4 c = diffuse;
  if (src == 2) c = texel;
  else if (src == 1) c = currentColor;
  else if (src == 3) c = uTextureFactor;
  float farg = float(arg);
  bool complement = mod(floor(farg / 16.0), 2.0) >= 1.0;
  bool alphaReplicate = mod(floor(farg / 32.0), 2.0) >= 1.0;
  if (complement) c = vec4(1.0) - c;
  if (alphaReplicate) c = vec4(c.aaaa);
  return c;
}

vec4 applyColorOp(int op, vec4 a1, vec4 a2, vec4 currentColor, vec4 diffuse, vec4 texel) {
  if (op == 1) return currentColor;
  if (op == 2) return a1;
  if (op == 3) return a2;
  if (op == 4) return a1 * a2;
  if (op == 5) return min(a1 * a2 * 2.0, vec4(1.0));
  if (op == 6) return min(a1 * a2 * 4.0, vec4(1.0));
  if (op == 7) return min(a1 + a2, vec4(1.0));
  if (op == 8) return clamp(a1 + a2 - vec4(0.5), 0.0, 1.0);
  if (op == 9) return clamp((a1 + a2 - vec4(0.5)) * 2.0, 0.0, 1.0);
  if (op == 10) return clamp(a1 - a2, 0.0, 1.0);
  if (op == 11) return min(a1 + a2 * (vec4(1.0) - a1), vec4(1.0));
  if (op == 12) return a1 * diffuse.a + a2 * (1.0 - diffuse.a);
  if (op == 13) return a1 * texel.a + a2 * (1.0 - texel.a);
  if (op == 14) return a1 * uTextureFactor.a + a2 * (1.0 - uTextureFactor.a);
  if (op == 15) return min(a1 + a2 * (1.0 - texel.a), vec4(1.0));
  if (op == 16) return a1 * currentColor.a + a2 * (1.0 - currentColor.a);
  if (op == 18) return vec4(min(a1.rgb * a1.a + a2.rgb, vec3(1.0)), currentColor.a);
  if (op == 19) return vec4(min(a1.rgb + a2.rgb * a1.a, vec3(1.0)), currentColor.a);
  if (op == 20) return vec4(min((vec3(1.0) - a1.aaa) * a2.rgb + a1.rgb, vec3(1.0)), currentColor.a);
  if (op == 21) return vec4(min((vec3(1.0) - a1.rgb) * a2.rgb + a1.aaa, vec3(1.0)), currentColor.a);
  if (op == 24) {
    float dp = dot((a1.rgb - vec3(0.5)) * 2.0, (a2.rgb - vec3(0.5)) * 2.0);
    dp = clamp(dp, 0.0, 1.0);
    return vec4(dp, dp, dp, currentColor.a);
  }
  return a1 * a2;
}

float applyAlphaOp(int op, float a1, float a2, float currentA, float diffuseA, float texA) {
  if (op == 1) return currentA;
  if (op == 2) return a1;
  if (op == 3) return a2;
  if (op == 4) return a1 * a2;
  if (op == 5) return min(a1 * a2 * 2.0, 1.0);
  if (op == 6) return min(a1 * a2 * 4.0, 1.0);
  if (op == 7) return min(a1 + a2, 1.0);
  if (op == 8) return clamp(a1 + a2 - 0.5, 0.0, 1.0);
  if (op == 9) return clamp((a1 + a2 - 0.5) * 2.0, 0.0, 1.0);
  if (op == 10) return clamp(a1 - a2, 0.0, 1.0);
  if (op == 11) return min(a1 + a2 * (1.0 - a1), 1.0);
  if (op == 12) return a1 * diffuseA + a2 * (1.0 - diffuseA);
  if (op == 13) return a1 * texA + a2 * (1.0 - texA);
  if (op == 14) return a1 * uTextureFactor.a + a2 * (1.0 - uTextureFactor.a);
  if (op == 15) return min(a1 + a2 * (1.0 - texA), 1.0);
  if (op == 16) return a1 * currentA + a2 * (1.0 - currentA);
  return a1 * a2;
}

bool alphaTestPass(float a, float refv, int func) {
  if (func == 1) return false;
  if (func == 2) return a < refv;
  if (func == 3) return abs(a - refv) < (1.0 / 255.0);
  if (func == 4) return a <= refv;
  if (func == 5) return a > refv;
  if (func == 6) return abs(a - refv) >= (1.0 / 255.0);
  if (func == 7) return a >= refv;
  return true;
}

void main() {
  vec4 texel0 = (uUseTexture0 != 0) ? texture2D(uSampler0, vUV0) : vec4(0.0, 0.0, 0.0, 1.0);
  vec4 texel1 = (uUseTexture1 != 0) ? texture2D(uSampler1, vUV1) : vec4(0.0, 0.0, 0.0, 1.0);
  bool forceOpaqueTextureAlpha = mod(floor(float(uDebugFlags) / 8.0), 2.0) >= 1.0;
  if (forceOpaqueTextureAlpha) {
    texel0.a = 1.0;
    texel1.a = 1.0;
  }
	  vec4 diffuse = vColor;
	
	  vec3 currentRgb = diffuse.rgb;
	  float currentA = diffuse.a;

  vec4 stage0Current = vec4(currentRgb, currentA);
  vec3 stage0Rgb = currentRgb;
  float stage0A = currentA;
  if (uColorOp0 != 1) {
    vec4 c1 = resolveArg(uColorArg10, texel0, diffuse, stage0Current);
    vec4 c2 = resolveArg(uColorArg20, texel0, diffuse, stage0Current);
    stage0Rgb = applyColorOp(uColorOp0, c1, c2, stage0Current, diffuse, texel0).rgb;
  }
  if (uAlphaOp0 != 1) {
    vec4 a1v = resolveArg(uAlphaArg10, texel0, diffuse, stage0Current);
    vec4 a2v = resolveArg(uAlphaArg20, texel0, diffuse, stage0Current);
    stage0A = applyAlphaOp(uAlphaOp0, a1v.a, a2v.a, currentA, diffuse.a, texel0.a);
  }
  currentRgb = stage0Rgb;
  currentA = stage0A;

  vec4 stage1Current = vec4(currentRgb, currentA);
  vec3 stage1Rgb = currentRgb;
  float stage1A = currentA;
  if (uColorOp1 != 1) {
    vec4 c1 = resolveArg(uColorArg11, texel1, diffuse, stage1Current);
    vec4 c2 = resolveArg(uColorArg21, texel1, diffuse, stage1Current);
    stage1Rgb = applyColorOp(uColorOp1, c1, c2, stage1Current, diffuse, texel1).rgb;
  }
  if (uAlphaOp1 != 1) {
    vec4 a1v = resolveArg(uAlphaArg11, texel1, diffuse, stage1Current);
    vec4 a2v = resolveArg(uAlphaArg21, texel1, diffuse, stage1Current);
    stage1A = applyAlphaOp(uAlphaOp1, a1v.a, a2v.a, currentA, diffuse.a, texel1.a);
  }
  currentRgb = stage1Rgb;
  currentA = stage1A;

  vec4 outColor = vec4(clamp(currentRgb, 0.0, 1.0), clamp(currentA, 0.0, 1.0));
  if (uAlphaTestEnable != 0 && !alphaTestPass(outColor.a, uAlphaRef, uAlphaFunc)) discard;
  outColor.rgb = mix(uFogColor.rgb, outColor.rgb, clamp(vFogFactor, 0.0, 1.0));
  gl_FragColor = outColor;
}
)GLSL";

  GLuint vs = glCreateShader(GL_VERTEX_SHADER);
  GLuint fs = glCreateShader(GL_FRAGMENT_SHADER);
  if (!CompileShader(vs, kVs) || !CompileShader(fs, kFs)) {
    if (vs) glDeleteShader(vs);
    if (fs) glDeleteShader(fs);
    return false;
  }

  GLuint program = glCreateProgram();
  glAttachShader(program, vs);
  glAttachShader(program, fs);
  glBindAttribLocation(program, 0, "aPos");
  glBindAttribLocation(program, 1, "aUV0");
  glBindAttribLocation(program, 2, "aUV1");
  glBindAttribLocation(program, 3, "aCamPos");
  glBindAttribLocation(program, 4, "aCamNormal");
  glBindAttribLocation(program, 5, "aColor");
  glLinkProgram(program);
  glDeleteShader(vs);
  glDeleteShader(fs);

  GLint linked = GL_FALSE;
  glGetProgramiv(program, GL_LINK_STATUS, &linked);
  if (linked != GL_TRUE) {
    char log[1024]{};
    GLsizei len = 0;
    glGetProgramInfoLog(program, sizeof(log) - 1, &len, log);
    std::fprintf(stderr, "[WASM FFP] program link failed: %s\n", log);
    glDeleteProgram(program);
    return false;
  }

  std::array<GLuint, 3> vbo{};
  std::array<GLuint, 3> ibo{};
  glGenBuffers(static_cast<GLsizei>(vbo.size()), vbo.data());
  glGenBuffers(static_cast<GLsizei>(ibo.size()), ibo.data());

  g_ffp_program.program = program;
  g_ffp_program.vbo = vbo;
  g_ffp_program.ibo = ibo;
  g_ffp_program.dynamic_buffer_index = 0;
  g_ffp_program.attr_pos = 0;
  g_ffp_program.attr_uv0 = 1;
  g_ffp_program.attr_uv1 = 2;
  g_ffp_program.attr_cam_pos = 3;
  g_ffp_program.attr_cam_nrm = 4;
  g_ffp_program.attr_color = 5;
  g_ffp_program.attr_shader_fog = 6;
  g_ffp_program.uni_sampler0 = glGetUniformLocation(program, "uSampler0");
  g_ffp_program.uni_sampler1 = glGetUniformLocation(program, "uSampler1");
  g_ffp_program.uni_use_texture0 = glGetUniformLocation(program, "uUseTexture0");
  g_ffp_program.uni_use_texture1 = glGetUniformLocation(program, "uUseTexture1");
  g_ffp_program.uni_color_op0 = glGetUniformLocation(program, "uColorOp0");
  g_ffp_program.uni_color_arg10 = glGetUniformLocation(program, "uColorArg10");
  g_ffp_program.uni_color_arg20 = glGetUniformLocation(program, "uColorArg20");
  g_ffp_program.uni_alpha_op0 = glGetUniformLocation(program, "uAlphaOp0");
  g_ffp_program.uni_alpha_arg10 = glGetUniformLocation(program, "uAlphaArg10");
  g_ffp_program.uni_alpha_arg20 = glGetUniformLocation(program, "uAlphaArg20");
  g_ffp_program.uni_color_op1 = glGetUniformLocation(program, "uColorOp1");
  g_ffp_program.uni_color_arg11 = glGetUniformLocation(program, "uColorArg11");
  g_ffp_program.uni_color_arg21 = glGetUniformLocation(program, "uColorArg21");
  g_ffp_program.uni_alpha_op1 = glGetUniformLocation(program, "uAlphaOp1");
  g_ffp_program.uni_alpha_arg11 = glGetUniformLocation(program, "uAlphaArg11");
  g_ffp_program.uni_alpha_arg21 = glGetUniformLocation(program, "uAlphaArg21");
  g_ffp_program.uni_stage0_texcoord_set = glGetUniformLocation(program, "uStage0TexcoordSet");
  g_ffp_program.uni_stage1_texcoord_set = glGetUniformLocation(program, "uStage1TexcoordSet");
  g_ffp_program.uni_stage0_tci_mode = glGetUniformLocation(program, "uStage0TCIMode");
  g_ffp_program.uni_stage1_tci_mode = glGetUniformLocation(program, "uStage1TCIMode");
  g_ffp_program.uni_tex_transform0 = glGetUniformLocation(program, "uTexTransform0");
  g_ffp_program.uni_tex_transform1 = glGetUniformLocation(program, "uTexTransform1");
  g_ffp_program.uni_tex_transform_flags0 = glGetUniformLocation(program, "uTexTransformFlags0");
  g_ffp_program.uni_tex_transform_flags1 = glGetUniformLocation(program, "uTexTransformFlags1");
  g_ffp_program.uni_texture_factor = glGetUniformLocation(program, "uTextureFactor");
  g_ffp_program.uni_ambient = glGetUniformLocation(program, "uAmbient");
  g_ffp_program.uni_lighting_enable = glGetUniformLocation(program, "uLightingEnable");
  g_ffp_program.uni_blend_enable = glGetUniformLocation(program, "uBlendEnable");
  g_ffp_program.uni_alpha_test_enable = glGetUniformLocation(program, "uAlphaTestEnable");
  g_ffp_program.uni_alpha_ref = glGetUniformLocation(program, "uAlphaRef");
  g_ffp_program.uni_alpha_func = glGetUniformLocation(program, "uAlphaFunc");
  g_ffp_program.uni_debug_flags = glGetUniformLocation(program, "uDebugFlags");
  g_ffp_program.uni_fog_color = glGetUniformLocation(program, "uFogColor");
  g_ffp_program.uni_fog_enable = glGetUniformLocation(program, "uFogEnable");
  g_ffp_program.uni_fog_mode = glGetUniformLocation(program, "uFogMode");
  g_ffp_program.uni_fog_start = glGetUniformLocation(program, "uFogStart");
  g_ffp_program.uni_fog_end = glGetUniformLocation(program, "uFogEnd");
  g_ffp_program.uni_fog_density = glGetUniformLocation(program, "uFogDensity");
  g_ffp_program.uni_range_fog_enable = glGetUniformLocation(program, "uRangeFogEnable");
  g_ffp_program.ready = true;
  return true;
}

void BuildWorldViewProj(D3DXMATRIX* out) {
  if (!out) return;
  EnsureFFPStateInitialized();
  D3DXMATRIX mat_wv{};
  D3DXMatrixMultiply(&mat_wv, reinterpret_cast<const D3DXMATRIX*>(&g_ffp_state.world[0]), reinterpret_cast<const D3DXMATRIX*>(&g_ffp_state.view));
  D3DXMatrixMultiply(out, &mat_wv, reinterpret_cast<const D3DXMATRIX*>(&g_ffp_state.proj));
}

void ARGBToRGBA8(uint32_t color, uint8_t* r, uint8_t* g, uint8_t* b, uint8_t* a) {
  if (a) *a = static_cast<uint8_t>((color >> 24) & 0xFFu);
  if (r) *r = static_cast<uint8_t>((color >> 16) & 0xFFu);
  if (g) *g = static_cast<uint8_t>((color >> 8) & 0xFFu);
  if (b) *b = static_cast<uint8_t>(color & 0xFFu);
}

void TexturePixelToRGBA(const DummyDirect3DTexture9* tex, const uint8_t* src, uint8_t* out_rgba) {
  if (!tex || !src || !out_rgba) return;
  switch (tex->format) {
    case D3DFMT_R5G6B5: {
      const uint16_t v = ReadUnaligned<uint16_t>(src);
      Decode565(v, &out_rgba[0], &out_rgba[1], &out_rgba[2]);
      out_rgba[3] = 255;
      break;
    }
    case D3DFMT_X1R5G5B5:
    case D3DFMT_A1R5G5B5: {
      const uint16_t v = ReadUnaligned<uint16_t>(src);
      out_rgba[0] = static_cast<uint8_t>((((v >> 10) & 0x1Fu) << 3) | (((v >> 10) & 0x1Fu) >> 2));
      out_rgba[1] = static_cast<uint8_t>((((v >> 5) & 0x1Fu) << 3) | (((v >> 5) & 0x1Fu) >> 2));
      out_rgba[2] = static_cast<uint8_t>(((v & 0x1Fu) << 3) | ((v & 0x1Fu) >> 2));
      out_rgba[3] = (tex->format == D3DFMT_A1R5G5B5) ? ((v & 0x8000u) ? 255 : 0) : 255;
      break;
    }
    case D3DFMT_A4R4G4B4: {
      const uint16_t v = ReadUnaligned<uint16_t>(src);
      const uint8_t a4 = static_cast<uint8_t>((v >> 12) & 0x0Fu);
      const uint8_t r4 = static_cast<uint8_t>((v >> 8) & 0x0Fu);
      const uint8_t g4 = static_cast<uint8_t>((v >> 4) & 0x0Fu);
      const uint8_t b4 = static_cast<uint8_t>(v & 0x0Fu);
      out_rgba[0] = static_cast<uint8_t>((r4 << 4) | r4);
      out_rgba[1] = static_cast<uint8_t>((g4 << 4) | g4);
      out_rgba[2] = static_cast<uint8_t>((b4 << 4) | b4);
      out_rgba[3] = static_cast<uint8_t>((a4 << 4) | a4);
      break;
    }
    case D3DFMT_A8B8G8R8:
      out_rgba[0] = src[0];
      out_rgba[1] = src[1];
      out_rgba[2] = src[2];
      out_rgba[3] = src[3];
      break;
    case D3DFMT_X8R8G8B8:
      if ((g_debug_ffp_flags & kDebugSwapTextureRB) != 0u) {
        out_rgba[0] = src[0];
        out_rgba[1] = src[1];
        out_rgba[2] = src[2];
      } else {
        out_rgba[0] = src[2];
        out_rgba[1] = src[1];
        out_rgba[2] = src[0];
      }
      out_rgba[3] = 255;
      break;
    case D3DFMT_A8R8G8B8:
    default:
      if ((g_debug_ffp_flags & kDebugSwapTextureRB) != 0u) {
        out_rgba[0] = src[0];
        out_rgba[1] = src[1];
        out_rgba[2] = src[2];
      } else {
        out_rgba[0] = src[2];
        out_rgba[1] = src[1];
        out_rgba[2] = src[0];
      }
      out_rgba[3] = src[3];
      break;
  }
}

void BuildGLTextureRGBA(const DummyDirect3DTexture9* tex, std::vector<uint8_t>* out_rgba) {
  if (!tex || !out_rgba) return;
  out_rgba->assign(static_cast<size_t>(tex->width) * static_cast<size_t>(tex->height) * 4u, 0);
  uint8_t decoded[4]{};
  for (UINT y = 0; y < tex->height; ++y) {
    const uint8_t* row = tex->pixels.data() + static_cast<size_t>(y) * static_cast<size_t>(tex->pitch);
    for (UINT x = 0; x < tex->width; ++x) {
      const uint8_t* src = row + static_cast<size_t>(x) * static_cast<size_t>(tex->bytes_per_pixel);
      TexturePixelToRGBA(tex, src, decoded);
      const size_t dst = (static_cast<size_t>(y) * static_cast<size_t>(tex->width) + static_cast<size_t>(x)) * 4u;
      (*out_rgba)[dst + 0] = decoded[0];
      (*out_rgba)[dst + 1] = decoded[1];
      (*out_rgba)[dst + 2] = decoded[2];
      (*out_rgba)[dst + 3] = decoded[3];
    }
  }
}

float RequestedOptimizedUiSharpness() {
  return 0.0f;
}

void ApplyOptimizedUiSharpen(
    const DummyDirect3DTexture9* tex,
    std::vector<uint8_t>* rgba) {
  const float strength = RequestedOptimizedUiSharpness();
  if (!tex || !rgba || strength <= 0.0f || tex->width < 3u || tex->height < 3u ||
      (tex->debug_category_flags & kTexCatUi) == 0u ||
      (tex->debug_category_flags & kTexCatFont) != 0u) {
    return;
  }

  const std::vector<uint8_t> source = *rgba;
  const size_t row_stride = static_cast<size_t>(tex->width) * 4u;
  uint64_t changed_pixels = 0;
  for (UINT y = 1; y + 1u < tex->height; ++y) {
    for (UINT x = 1; x + 1u < tex->width; ++x) {
      const size_t center_offset = static_cast<size_t>(y) * row_stride +
          static_cast<size_t>(x) * 4u;
      if (source[center_offset + 3u] == 0u) continue;

      const size_t neighbors[4] = {
          center_offset - 4u,
          center_offset + 4u,
          center_offset - row_stride,
          center_offset + row_stride,
      };
      bool changed = false;
      for (size_t channel = 0; channel < 3u; ++channel) {
        const int center = source[center_offset + channel];
        int minimum = center;
        int maximum = center;
        int sum = 0;
        int count = 0;
        for (const size_t neighbor : neighbors) {
          // Transparent texels can contain arbitrary matte RGB; excluding
          // them prevents color halos around antialiased panel/icon edges.
          if (source[neighbor + 3u] == 0u) continue;
          const int value = source[neighbor + channel];
          minimum = std::min(minimum, value);
          maximum = std::max(maximum, value);
          sum += value;
          ++count;
        }
        if (count == 0) continue;
        const float average = static_cast<float>(sum) / static_cast<float>(count);
        const float candidate = static_cast<float>(center) +
            (static_cast<float>(center) - average) * strength;
        const int bounded = std::max(
            minimum,
            std::min(maximum, static_cast<int>(std::lround(candidate))));
        if (bounded != center) {
          (*rgba)[center_offset + channel] = static_cast<uint8_t>(bounded);
          changed = true;
        }
      }
      if (changed) ++changed_pixels;
    }
  }
  if (changed_pixels != 0u) {
    ++g_optimized_ui_sharpened_textures;
    g_optimized_ui_sharpened_pixels += changed_pixels;
  }
}

extern "C" void wyd_d3d9_set_optimized_ui_sharpen_enabled(int enabled) {
  g_optimized_ui_sharpen_override = enabled < 0 ? -1 : (enabled != 0 ? 1 : 0);
}

extern "C" int wyd_d3d9_optimized_ui_sharpen_enabled() {
  return RequestedOptimizedUiSharpness() > 0.0f ? 1 : 0;
}

extern "C" float wyd_d3d9_optimized_ui_sharpen_strength() {
  return RequestedOptimizedUiSharpness();
}

extern "C" uint32_t wyd_d3d9_optimized_ui_sharpened_textures() {
  return static_cast<uint32_t>(g_optimized_ui_sharpened_textures);
}

extern "C" uint32_t wyd_d3d9_optimized_ui_sharpened_pixels() {
  return static_cast<uint32_t>(g_optimized_ui_sharpened_pixels);
}

int RequestedOptimizedUiHdScale() {
  // HD derivatives are generated offline only after individual approval.
  // Reconstructing every atlas while the client runs blurred borders and
  // needlessly invalidated texture uploads.
  return 1;
}

struct PremultipliedRgbaSample {
  int alpha = 0;
  int red = 0;
  int green = 0;
  int blue = 0;
};

PremultipliedRgbaSample ReadPremultipliedRgba(const uint8_t* pixel) {
  PremultipliedRgbaSample sample{};
  if (!pixel) return sample;
  sample.alpha = pixel[3];
  sample.red = static_cast<int>(pixel[0]) * sample.alpha;
  sample.green = static_cast<int>(pixel[1]) * sample.alpha;
  sample.blue = static_cast<int>(pixel[2]) * sample.alpha;
  return sample;
}

int CubicQuarterComponent(
    int outer_left,
    int left,
    int right,
    int outer_right,
    bool favor_right) {
  // A 2x texture is sampled with the same normalized UVs as its authored
  // source. Pixel centres therefore land at -0.25/+0.25 source texels, not at
  // source centres and midpoints. These are the exact Catmull-Rom t=.75/.25
  // weights. Keeping centre alignment prevents the half-physical-pixel shift
  // that is visible on thin panel borders and shortcut-key labels.
  const int numerator = favor_right
      ? -3 * outer_left + 29 * left + 111 * right - 9 * outer_right
      : -9 * outer_left + 111 * left + 29 * right - 3 * outer_right;
  const int interpolated = numerator >= 0
      ? (numerator + 64) / 128
      : (numerator - 64) / 128;
  // Clamp to the two samples surrounding the requested coordinate so DXT
  // noise cannot create halos or new colour/alpha extrema.
  return std::max(std::min(left, right), std::min(std::max(left, right), interpolated));
}

void WritePremultipliedCubicQuarter(
    const uint8_t* outer_left,
    const uint8_t* left,
    const uint8_t* right,
    const uint8_t* outer_right,
    bool favor_right,
    uint8_t* destination) {
  if (!destination) return;
  const PremultipliedRgbaSample a = ReadPremultipliedRgba(outer_left);
  const PremultipliedRgbaSample b = ReadPremultipliedRgba(left);
  const PremultipliedRgbaSample c = ReadPremultipliedRgba(right);
  const PremultipliedRgbaSample d = ReadPremultipliedRgba(outer_right);
  const int alpha = CubicQuarterComponent(
      a.alpha, b.alpha, c.alpha, d.alpha, favor_right);
  destination[3] = static_cast<uint8_t>(alpha);
  if (alpha <= 0) {
    destination[0] = destination[1] = destination[2] = 0u;
    return;
  }
  const int premultiplied[3] = {
      CubicQuarterComponent(a.red, b.red, c.red, d.red, favor_right),
      CubicQuarterComponent(a.green, b.green, c.green, d.green, favor_right),
      CubicQuarterComponent(a.blue, b.blue, c.blue, d.blue, favor_right),
  };
  for (size_t channel = 0; channel < 3u; ++channel) {
    const int value = (premultiplied[channel] + alpha / 2) / alpha;
    destination[channel] = static_cast<uint8_t>(std::max(0, std::min(255, value)));
  }
}

UINT ResolveHdSampleIndex(int index, UINT length, bool repeat) {
  if (length == 0u) return 0u;
  if (repeat) {
    const int signed_length = static_cast<int>(length);
    int wrapped = index % signed_length;
    if (wrapped < 0) wrapped += signed_length;
    return static_cast<UINT>(wrapped);
  }
  return static_cast<UINT>(std::max(0, std::min(static_cast<int>(length) - 1, index)));
}

bool BuildOptimizedHdTexture2x(
    const DummyDirect3DTexture9* tex,
    const std::vector<uint8_t>& source,
    bool repeat_x,
    bool repeat_y,
    std::vector<uint8_t>* destination,
    UINT* destination_width,
    UINT* destination_height) {
  if (!tex || !destination || !destination_width || !destination_height ||
      tex->width < 2u || tex->height < 2u ||
      source.size() < static_cast<size_t>(tex->width) * tex->height * 4u) {
    return false;
  }

  GLint maximum_texture_size = 0;
  glGetIntegerv(GL_MAX_TEXTURE_SIZE, &maximum_texture_size);
  const UINT output_width = tex->width * 2u;
  const UINT output_height = tex->height * 2u;
  if (maximum_texture_size <= 0 ||
      output_width > static_cast<UINT>(maximum_texture_size) ||
      output_height > static_cast<UINT>(maximum_texture_size)) {
    return false;
  }

  // Separable, centre-aligned 2x Catmull-Rom. RGB is interpolated after
  // premultiplying by alpha, preventing the matte colours of transparent DXT
  // blocks from leaking into icons, rounded panels and skill silhouettes.
  std::vector<uint8_t> horizontal(
      static_cast<size_t>(output_width) * tex->height * 4u,
      0u);
  for (UINT y = 0; y < tex->height; ++y) {
    const uint8_t* source_row =
        source.data() + static_cast<size_t>(y) * tex->width * 4u;
    uint8_t* horizontal_row =
        horizontal.data() + static_cast<size_t>(y) * output_width * 4u;
    for (UINT x = 0; x < tex->width; ++x) {
      const UINT two_before = ResolveHdSampleIndex(static_cast<int>(x) - 2, tex->width, repeat_x);
      const UINT previous = ResolveHdSampleIndex(static_cast<int>(x) - 1, tex->width, repeat_x);
      const UINT next = ResolveHdSampleIndex(static_cast<int>(x) + 1, tex->width, repeat_x);
      const UINT after_next = ResolveHdSampleIndex(static_cast<int>(x) + 2, tex->width, repeat_x);
      WritePremultipliedCubicQuarter(
          source_row + static_cast<size_t>(two_before) * 4u,
          source_row + static_cast<size_t>(previous) * 4u,
          source_row + static_cast<size_t>(x) * 4u,
          source_row + static_cast<size_t>(next) * 4u,
          true,
          horizontal_row + static_cast<size_t>(x * 2u) * 4u);
      WritePremultipliedCubicQuarter(
          source_row + static_cast<size_t>(previous) * 4u,
          source_row + static_cast<size_t>(x) * 4u,
          source_row + static_cast<size_t>(next) * 4u,
          source_row + static_cast<size_t>(after_next) * 4u,
          false,
          horizontal_row + static_cast<size_t>(x * 2u + 1u) * 4u);
    }
  }

  destination->assign(
      static_cast<size_t>(output_width) * output_height * 4u,
      0u);
  const size_t horizontal_stride = static_cast<size_t>(output_width) * 4u;
  for (UINT y = 0; y < tex->height; ++y) {
    const UINT two_before = ResolveHdSampleIndex(static_cast<int>(y) - 2, tex->height, repeat_y);
    const UINT previous = ResolveHdSampleIndex(static_cast<int>(y) - 1, tex->height, repeat_y);
    const UINT next = ResolveHdSampleIndex(static_cast<int>(y) + 1, tex->height, repeat_y);
    const UINT after_next = ResolveHdSampleIndex(static_cast<int>(y) + 2, tex->height, repeat_y);
    const uint8_t* two_before_row = horizontal.data() + static_cast<size_t>(two_before) * horizontal_stride;
    const uint8_t* previous_row = horizontal.data() + static_cast<size_t>(previous) * horizontal_stride;
    const uint8_t* current_row = horizontal.data() + static_cast<size_t>(y) * horizontal_stride;
    const uint8_t* next_row = horizontal.data() + static_cast<size_t>(next) * horizontal_stride;
    const uint8_t* after_next_row = horizontal.data() + static_cast<size_t>(after_next) * horizontal_stride;
    uint8_t* even_row = destination->data() + static_cast<size_t>(y * 2u) * horizontal_stride;
    uint8_t* odd_row = even_row + horizontal_stride;
    for (UINT x = 0; x < output_width; ++x) {
      const size_t offset = static_cast<size_t>(x) * 4u;
      WritePremultipliedCubicQuarter(
          two_before_row + offset,
          previous_row + offset,
          current_row + offset,
          next_row + offset,
          true,
          even_row + offset);
      WritePremultipliedCubicQuarter(
          previous_row + offset,
          current_row + offset,
          next_row + offset,
          after_next_row + offset,
          false,
          odd_row + offset);
    }
  }

  *destination_width = output_width;
  *destination_height = output_height;
  return true;
}

bool BuildOptimizedUiHdTexture(
    const DummyDirect3DTexture9* tex,
    const std::vector<uint8_t>& source,
    std::vector<uint8_t>* destination,
    UINT* destination_width,
    UINT* destination_height) {
  if (!tex || RequestedOptimizedUiHdScale() != 2 ||
      (tex->debug_category_flags & kTexCatUi) == 0u ||
      (tex->debug_category_flags & kTexCatFont) != 0u) {
    return false;
  }
  const auto started_at = std::chrono::steady_clock::now();
  if (!BuildOptimizedHdTexture2x(
          tex,
          source,
          false,
          false,
          destination,
          destination_width,
          destination_height)) {
    return false;
  }
  ++g_optimized_ui_hd_textures;
  g_optimized_ui_hd_source_pixels += static_cast<uint64_t>(tex->width) * tex->height;
  g_optimized_ui_hd_physical_pixels +=
      static_cast<uint64_t>(*destination_width) * *destination_height;
  g_optimized_ui_hd_microseconds += static_cast<uint64_t>(
      std::chrono::duration_cast<std::chrono::microseconds>(
          std::chrono::steady_clock::now() - started_at).count());
  return true;
}

extern "C" void wyd_d3d9_set_optimized_ui_hd_enabled(int enabled) {
  g_optimized_ui_hd_override = enabled < 0 ? -1 : (enabled != 0 ? 1 : 0);
}

extern "C" int wyd_d3d9_optimized_ui_hd_enabled() {
  return RequestedOptimizedUiHdScale() == 2 ? 1 : 0;
}

extern "C" int wyd_d3d9_optimized_ui_hd_scale() {
  return RequestedOptimizedUiHdScale();
}

extern "C" uint32_t wyd_d3d9_optimized_ui_hd_textures() {
  return static_cast<uint32_t>(g_optimized_ui_hd_textures);
}

extern "C" uint32_t wyd_d3d9_optimized_ui_hd_source_pixels() {
  return static_cast<uint32_t>(g_optimized_ui_hd_source_pixels);
}

extern "C" uint32_t wyd_d3d9_optimized_ui_hd_physical_pixels() {
  return static_cast<uint32_t>(g_optimized_ui_hd_physical_pixels);
}

extern "C" uint32_t wyd_d3d9_optimized_ui_hd_microseconds() {
  return static_cast<uint32_t>(g_optimized_ui_hd_microseconds);
}

int RequestedOptimizedMaterialHdScale() {
  return 1;
}

bool OptimizedTextureIsOpaque(const DummyDirect3DTexture9* tex) {
  if (!tex) return false;
  if (tex->debug_alpha_opaque >= 0) return tex->debug_alpha_opaque != 0;
  uint8_t rgba[4]{};
  bool opaque = true;
  for (UINT y = 0; y < tex->height && opaque; ++y) {
    const uint8_t* row = tex->pixels.data() + static_cast<size_t>(y) * tex->pitch;
    for (UINT x = 0; x < tex->width; ++x) {
      TexturePixelToRGBA(
          tex,
          row + static_cast<size_t>(x) * tex->bytes_per_pixel,
          rgba);
      if (rgba[3] != 255u) {
        opaque = false;
        break;
      }
    }
  }
  tex->debug_alpha_opaque = opaque ? 1 : 0;
  return opaque;
}

uint64_t OptimizedModelHdSourcePixelBudget() {
  switch (wyd_optimized_quality_profile()) {
    case 1: return 0u;
    case 2: return 6u * 1024u * 1024u;
    case 3: return 12u * 1024u * 1024u;
    default: return 3u * 1024u * 1024u;
  }
}

bool IsOptimizedMaterialHdCandidate(const DummyDirect3DTexture9* tex) {
  if (!tex || RequestedOptimizedMaterialHdScale() != 2 ||
      tex->width < 2u || tex->height < 2u ||
      tex->width > 256u || tex->height > 256u)
    return false;
  constexpr uint32_t kUnsafeMaterialCategories =
      kTexCatEffect | kTexCatUi | kTexCatSky | kTexCatWater |
      kTexCatBright | kTexCatShadow | kTexCatLightmap | kTexCatRain |
      kTexCatPattern | kTexCatFont;
  if ((tex->debug_category_flags & kUnsafeMaterialCategories) != 0u)
    return false;
  const bool model = (tex->debug_category_flags & kTexCatModel) != 0u;
  const bool environment = (tex->debug_category_flags & kTexCatEnv) != 0u &&
      !model && (tex->debug_category_flags & kTexCatChar) == 0u;
  if (environment) return true;
  if (!model || !OptimizedTextureIsOpaque(tex)) return false;
  const uint64_t source_pixels = static_cast<uint64_t>(tex->width) * tex->height;
  return g_optimized_material_hd_model_source_pixels + source_pixels <=
      OptimizedModelHdSourcePixelBudget();
}

bool BuildOptimizedMaterialHdTexture(
    const DummyDirect3DTexture9* tex,
    const std::vector<uint8_t>& source,
    std::vector<uint8_t>* destination,
    UINT* destination_width,
    UINT* destination_height) {
  if (!IsOptimizedMaterialHdCandidate(tex)) return false;
  const auto started_at = std::chrono::steady_clock::now();
  if (!BuildOptimizedHdTexture2x(
          tex,
          source,
          tex->gl_wrap_s == GL_REPEAT,
          tex->gl_wrap_t == GL_REPEAT,
          destination,
          destination_width,
          destination_height)) {
    return false;
  }
  ++g_optimized_material_hd_textures;
  if ((tex->debug_category_flags & kTexCatModel) != 0u) {
    ++g_optimized_material_hd_model_textures;
    g_optimized_material_hd_model_source_pixels +=
        static_cast<uint64_t>(tex->width) * tex->height;
  }
  if (tex->gl_wrap_s == GL_REPEAT) ++g_optimized_material_hd_repeat_x;
  if (tex->gl_wrap_t == GL_REPEAT) ++g_optimized_material_hd_repeat_y;
  if (g_optimized_material_hd_samples.size() < 128u) {
    g_optimized_material_hd_samples.push_back(
        tex->debug_source_path + " " + std::to_string(tex->width) + "x" +
        std::to_string(tex->height) + " wrap=" +
        (tex->gl_wrap_s == GL_REPEAT ? "R" : "C") +
        (tex->gl_wrap_t == GL_REPEAT ? "R" : "C"));
  }
  g_optimized_material_hd_source_pixels +=
      static_cast<uint64_t>(tex->width) * tex->height;
  g_optimized_material_hd_physical_pixels +=
      static_cast<uint64_t>(*destination_width) * *destination_height;
  g_optimized_material_hd_microseconds += static_cast<uint64_t>(
      std::chrono::duration_cast<std::chrono::microseconds>(
          std::chrono::steady_clock::now() - started_at).count());
  return true;
}

extern "C" void wyd_d3d9_set_optimized_material_hd_enabled(int enabled) {
  g_optimized_material_hd_override = enabled < 0 ? -1 : (enabled != 0 ? 1 : 0);
}

extern "C" int wyd_d3d9_optimized_material_hd_enabled() {
  return RequestedOptimizedMaterialHdScale() == 2 ? 1 : 0;
}

extern "C" int wyd_d3d9_optimized_material_hd_scale() {
  return RequestedOptimizedMaterialHdScale();
}

extern "C" uint32_t wyd_d3d9_optimized_material_hd_textures() {
  return static_cast<uint32_t>(g_optimized_material_hd_textures);
}

extern "C" uint32_t wyd_d3d9_optimized_material_hd_source_pixels() {
  return static_cast<uint32_t>(g_optimized_material_hd_source_pixels);
}

extern "C" uint32_t wyd_d3d9_optimized_material_hd_physical_pixels() {
  return static_cast<uint32_t>(g_optimized_material_hd_physical_pixels);
}

extern "C" uint32_t wyd_d3d9_optimized_material_hd_microseconds() {
  return static_cast<uint32_t>(g_optimized_material_hd_microseconds);
}

extern "C" uint32_t wyd_d3d9_optimized_material_hd_repeat_x() {
  return static_cast<uint32_t>(g_optimized_material_hd_repeat_x);
}

extern "C" uint32_t wyd_d3d9_optimized_material_hd_repeat_y() {
  return static_cast<uint32_t>(g_optimized_material_hd_repeat_y);
}

extern "C" uint32_t wyd_d3d9_optimized_material_hd_model_textures() {
  return static_cast<uint32_t>(g_optimized_material_hd_model_textures);
}

extern "C" uint32_t wyd_d3d9_optimized_material_hd_model_source_pixels() {
  return static_cast<uint32_t>(g_optimized_material_hd_model_source_pixels);
}

extern "C" uint32_t wyd_d3d9_optimized_material_hd_sample_count() {
  return static_cast<uint32_t>(g_optimized_material_hd_samples.size());
}

extern "C" const char* wyd_d3d9_optimized_material_hd_sample(uint32_t index) {
  return index < g_optimized_material_hd_samples.size()
      ? g_optimized_material_hd_samples[index].c_str()
      : "";
}

bool IsPowerOfTwo(UINT value) {
  return value != 0u && (value & (value - 1u)) == 0u;
}

GLint D3DAddressToGL(DWORD addr) {
  if (addr == D3DTADDRESS_WRAP) return GL_REPEAT;
  if (addr == D3DTADDRESS_MIRROR) return GL_MIRRORED_REPEAT;
  return GL_CLAMP_TO_EDGE;
}

GLint D3DFilterToGLMag(DWORD mag_filter) {
  return mag_filter == D3DTEXF_POINT ? GL_NEAREST : GL_LINEAR;
}

GLint D3DFilterToGLMin(DWORD min_filter, DWORD mip_filter, bool mipmaps_available) {
  const bool point_min = min_filter == D3DTEXF_POINT;
  if (!mipmaps_available || mip_filter == D3DTEXF_NONE) {
    return point_min ? GL_NEAREST : GL_LINEAR;
  }
  if (point_min) {
    return mip_filter == D3DTEXF_POINT ? GL_NEAREST_MIPMAP_NEAREST : GL_NEAREST_MIPMAP_LINEAR;
  }
  return mip_filter == D3DTEXF_POINT ? GL_LINEAR_MIPMAP_NEAREST : GL_LINEAR_MIPMAP_LINEAR;
}

void ApplyTextureSamplerState(DWORD stage, DummyDirect3DTexture9* tex) {
  if (stage >= kMaxTextureStages) return;
  if (!tex) return;
  EnsureOptimizedOfflineHdTexture(tex);

  const DWORD addr_u = g_ffp_state.sampler[stage][D3DSAMP_ADDRESSU];
  const DWORD addr_v = g_ffp_state.sampler[stage][D3DSAMP_ADDRESSV];
  const bool can_repeat =
      tex && IsPowerOfTwo(tex->width) && IsPowerOfTwo(tex->height);
  const GLint wrap_u = can_repeat ? D3DAddressToGL(addr_u) : GL_CLAMP_TO_EDGE;
  const GLint wrap_v = can_repeat ? D3DAddressToGL(addr_v) : GL_CLAMP_TO_EDGE;

  const DWORD min_filter = g_ffp_state.sampler[stage][D3DSAMP_MINFILTER];
  const DWORD mag_filter = g_ffp_state.sampler[stage][D3DSAMP_MAGFILTER];
  const DWORD mip_filter = g_ffp_state.sampler[stage][D3DSAMP_MIPFILTER];
  const bool mipmaps_available =
      g_wasm_d3d9_state.webgl2 &&
      (tex->optimized_hd_valid
          ? tex->optimized_hd_mips.size()
          : tex->embedded_mips.size()) > 1u &&
      IsPowerOfTwo(tex->width) && IsPowerOfTwo(tex->height);
  GLint gl_min_filter = D3DFilterToGLMin(min_filter, mip_filter, mipmaps_available);
  GLint gl_mag_filter = D3DFilterToGLMag(mag_filter);
  if (wyd_optimized_view_enabled() != 0 &&
      (tex->debug_category_flags & kTexCatFont) != 0u) {
    // TMFont2 already stores antialiased A8 coverage and renders its atlas at
    // exactly one logical texel per screen pixel.  Filtering that coverage a
    // second time makes 12 px Tahoma look grey and swollen, especially around
    // vertical stems.  At 1:1 sample the authored coverage exactly.  When the
    // canvas has extra high-DPI pixels, interpolate the A8 mask across those
    // physical pixels instead of expanding each texel into a block.
    int canvas_width = 0;
    int canvas_height = 0;
    emscripten_get_canvas_element_size("#canvas", &canvas_width, &canvas_height);
    const float physical_scale_x = static_cast<float>(std::max(1, canvas_width)) /
        static_cast<float>(std::max(1, wyd_optimized_css_width()));
    const float physical_scale_y = static_cast<float>(std::max(1, canvas_height)) /
        static_cast<float>(std::max(1, wyd_optimized_css_height()));
    const float physical_scale = std::max(physical_scale_x, physical_scale_y);
    const float atlas_scale = tex->height >= 128u ? 2.0f : 1.0f;
    const bool one_to_one = std::abs(physical_scale - atlas_scale) < 0.10f;
    gl_min_filter = one_to_one ? GL_NEAREST : GL_LINEAR;
    gl_mag_filter = one_to_one ? GL_NEAREST : GL_LINEAR;
  } else if (wyd_optimized_view_enabled() != 0 &&
             (tex->debug_category_flags & kTexCatUi) != 0u) {
    // HD UI atlases are physical-resolution derivatives and should be
    // sampled continuously. Point sampling would discard the reconstructed
    // midpoint texels and recreate the blocky legacy appearance.
    gl_min_filter = GL_LINEAR;
    gl_mag_filter = GL_LINEAR;
  }

  if (tex->gl_wrap_s != wrap_u) {
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, wrap_u);
    tex->gl_wrap_s = wrap_u;
  }
  if (tex->gl_wrap_t != wrap_v) {
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, wrap_v);
    tex->gl_wrap_t = wrap_v;
  }
  if (tex->gl_min_filter != gl_min_filter) {
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, gl_min_filter);
    tex->gl_min_filter = gl_min_filter;
  }
  if (tex->gl_mag_filter != gl_mag_filter) {
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, gl_mag_filter);
    tex->gl_mag_filter = gl_mag_filter;
  }
  if (g_texture_anisotropy_supported && wyd_optimized_view_enabled() != 0) {
    GLfloat requested = 8.0f;
    switch (wyd_optimized_quality_profile()) {
      case 1: requested = 4.0f; break;
      case 2: requested = 16.0f; break;
      case 3: requested = g_texture_anisotropy_max; break;
      default: requested = 8.0f; break;
    }
    if ((tex->debug_category_flags & kTexCatUi) != 0u) requested = 1.0f;
    requested = std::max(1.0f, std::min(requested, g_texture_anisotropy_max));
    if (std::fabs(tex->gl_anisotropy - requested) > 0.01f) {
      glTexParameterf(GL_TEXTURE_2D, GL_TEXTURE_MAX_ANISOTROPY_EXT, requested);
      tex->gl_anisotropy = requested;
    }
  }
}

bool UploadBoundTexture(DummyDirect3DTexture9* tex) {
  if (!tex || tex->pixels.empty()) return false;
  if (tex->gl_texture == 0) {
    glGenTextures(1, &tex->gl_texture);
    tex->gl_dirty = true;
  }
  if (tex->gl_dirty) {
    EnsureOptimizedOfflineHdTexture(tex);
    const std::vector<DecodedTextureMip>& upload_mips = tex->optimized_hd_valid
        ? tex->optimized_hd_mips
        : tex->embedded_mips;
    const bool use_embedded_mips =
        g_wasm_d3d9_state.webgl2 && !upload_mips.empty() &&
        (tex->optimized_hd_valid || tex->mip_levels != 1u);
    if (use_embedded_mips) {
      for (size_t level = 0; level < upload_mips.size(); ++level) {
        const DecodedTextureMip& mip = upload_mips[level];
        glTexImage2D(
            GL_TEXTURE_2D,
            static_cast<GLint>(level),
            GL_RGBA,
            static_cast<GLsizei>(mip.width),
            static_cast<GLsizei>(mip.height),
            0,
            GL_RGBA,
            GL_UNSIGNED_BYTE,
            mip.rgba.data());
      }
      glTexParameteri(
          GL_TEXTURE_2D,
          0x813D, // GL_TEXTURE_MAX_LEVEL (WebGL 2 / OpenGL ES 3)
          static_cast<GLint>(upload_mips.size() - 1u));
    } else {
      std::vector<uint8_t> rgba;
      BuildGLTextureRGBA(tex, &rgba);
      if (rgba.empty()) return false;
      ApplyOptimizedUiSharpen(tex, &rgba);
      std::vector<uint8_t> hd_rgba;
      UINT upload_width = tex->width;
      UINT upload_height = tex->height;
      bool uploaded_hd = BuildOptimizedUiHdTexture(
          tex,
          rgba,
          &hd_rgba,
          &upload_width,
          &upload_height);
      if (!uploaded_hd) {
        uploaded_hd = BuildOptimizedMaterialHdTexture(
            tex,
            rgba,
            &hd_rgba,
            &upload_width,
            &upload_height);
      }
      const uint8_t* upload_pixels = uploaded_hd ? hd_rgba.data() : rgba.data();
      glTexImage2D(
          GL_TEXTURE_2D,
          0,
          GL_RGBA,
          static_cast<GLsizei>(upload_width),
          static_cast<GLsizei>(upload_height),
          0,
          GL_RGBA,
          GL_UNSIGNED_BYTE,
          upload_pixels);
      if (g_wasm_d3d9_state.webgl2)
        glTexParameteri(GL_TEXTURE_2D, 0x813D, 0); // GL_TEXTURE_MAX_LEVEL
    }
    tex->gl_dirty = false;
    g_tex_upload_count += 1;
  }

  return true;
}

bool BindTextureStage(DWORD stage) {
  if (stage >= kMaxTextureStages) return false;
  auto* tex = AsTexture(g_ffp_state.textures[stage]);
  if (!tex || tex->pixels.empty()) return false;

  if (tex->gl_texture == 0) {
    glGenTextures(1, &tex->gl_texture);
    tex->gl_dirty = true;
  }

  glActiveTexture(GL_TEXTURE0 + stage);
  glBindTexture(GL_TEXTURE_2D, tex->gl_texture);
  ApplyTextureSamplerState(stage, tex);
  if (!UploadBoundTexture(tex)) return false;

  if (stage == 0u && !tex->debug_source_path.empty() &&
      g_drawn_texture_paths.size() < 512u &&
      g_drawn_texture_path_seen.insert(tex->debug_source_path).second) {
    g_drawn_texture_paths.push_back(tex->debug_source_path);
  }

  g_tex_draw_count += 1;
  return true;
}

extern "C" int wyd_d3d9_preupload_texture(IDirect3DBaseTexture9* texture) {
  if (!EnsureWasmContext()) return 0;
  auto* tex = AsTexture(texture);
  if (!tex || tex->pixels.empty()) return 0;

  GLint previous_active = GL_TEXTURE0;
  GLint previous_binding = 0;
  glGetIntegerv(GL_ACTIVE_TEXTURE, &previous_active);
  glActiveTexture(GL_TEXTURE0);
  glGetIntegerv(GL_TEXTURE_BINDING_2D, &previous_binding);

  if (tex->gl_texture == 0) {
    glGenTextures(1, &tex->gl_texture);
    tex->gl_dirty = true;
  }
  glBindTexture(GL_TEXTURE_2D, tex->gl_texture);
  // Preloading must use the same stage-0 addressing as the first real draw.
  // Otherwise a repeating terrain tile can be reconstructed with clamped
  // edges and later switched to GL_REPEAT, exposing a seam around every tile.
  ApplyTextureSamplerState(0, tex);
  const bool uploaded = UploadBoundTexture(tex);

  glBindTexture(GL_TEXTURE_2D, static_cast<GLuint>(previous_binding));
  glActiveTexture(static_cast<GLenum>(previous_active));
  return uploaded ? 1 : 0;
}

DWORD StageStateValue(DWORD stage, D3DTEXTURESTAGESTATETYPE type, DWORD default_value) {
  if (stage >= kMaxTextureStages) return default_value;
  const int idx = static_cast<int>(type);
  if (idx < 0 || idx >= static_cast<int>(g_ffp_state.tex_stage[stage].size())) return default_value;
  return g_ffp_state.tex_stage[stage][idx];
}

float NormalizeAlphaRefValue(DWORD ref_raw) {
  // D3DRS_ALPHAREF always consumes the low eight bits, independently of the
  // render-target or texture format.
  return static_cast<float>(ref_raw & 0xFFu) / 255.0f;
}

void DecodeD3DColor(D3DCOLOR color, float* out_r, float* out_g, float* out_b, float* out_a) {
  if (out_a) *out_a = static_cast<float>((color >> 24) & 0xFFu) / 255.0f;
  if (out_r) *out_r = static_cast<float>((color >> 16) & 0xFFu) / 255.0f;
  if (out_g) *out_g = static_cast<float>((color >> 8) & 0xFFu) / 255.0f;
  if (out_b) *out_b = static_cast<float>(color & 0xFFu) / 255.0f;
}

struct StageTexCoordBinding {
  GLint set_index = 0;
  GLint tci_mode = 0;
};

StageTexCoordBinding ResolveStageTexCoordBinding(DWORD stage, DWORD default_set) {
  const DWORD raw = StageStateValue(stage, D3DTSS_TEXCOORDINDEX, default_set);
  const DWORD set_raw = (raw & 0xFFFFu);
  const DWORD mode_raw = ((raw >> 16) & 0xFFFFu);
  StageTexCoordBinding out{};
  out.set_index = (set_raw == 0u) ? 0 : 1;
  switch (mode_raw) {
    case 1u:
      out.tci_mode = 1;
      break;
    case 2u:
      out.tci_mode = 2;
      break;
    case 3u:
      out.tci_mode = 3;
      break;
    default:
      out.tci_mode = 0;
      break;
  }
  return out;
}

void UploadTexTransformUniforms(
    DWORD stage,
    GLint uni_matrix,
    GLint uni_flags) {
  const DWORD ttf = StageStateValue(stage, D3DTSS_TEXTURETRANSFORMFLAGS, D3DTTFF_DISABLE);
  const GLint flags_uniform = static_cast<GLint>(ttf & 0x1FFu);
  SetUniform1iCached(uni_flags, flags_uniform);
  SetUniformMatrix4Cached(
      uni_matrix,
      reinterpret_cast<const GLfloat*>(&g_ffp_state.tex[stage]));
}

struct ResolvedTextureStageState {
  DWORD color_op = D3DTOP_DISABLE;
  DWORD color_arg1 = D3DTA_TEXTURE;
  DWORD color_arg2 = D3DTA_CURRENT;
  DWORD alpha_op = D3DTOP_DISABLE;
  DWORD alpha_arg1 = D3DTA_TEXTURE;
  DWORD alpha_arg2 = D3DTA_CURRENT;
};

ResolvedTextureStageState ResolveTextureStageState(
    DWORD stage,
    bool has_texture,
    bool force_disable = false) {
  const DWORD default_color_op =
      (stage == 0) ? D3DTOP_MODULATE : D3DTOP_DISABLE;
  const DWORD default_alpha_op =
      (stage == 0) ? D3DTOP_SELECTARG1 : D3DTOP_DISABLE;
  ResolvedTextureStageState state{};
  state.color_op = StageStateValue(
      stage, D3DTSS_COLOROP, default_color_op);
  state.color_arg1 = StageStateValue(
      stage, D3DTSS_COLORARG1, D3DTA_TEXTURE);
  state.color_arg2 = StageStateValue(
      stage, D3DTSS_COLORARG2,
      (stage == 0) ? D3DTA_DIFFUSE : D3DTA_CURRENT);
  state.alpha_op = StageStateValue(
      stage, D3DTSS_ALPHAOP, default_alpha_op);
  state.alpha_arg1 = StageStateValue(
      stage, D3DTSS_ALPHAARG1, D3DTA_TEXTURE);
  state.alpha_arg2 = StageStateValue(
      stage, D3DTSS_ALPHAARG2,
      (stage == 0) ? D3DTA_DIFFUSE : D3DTA_CURRENT);
  if (state.color_op == 0) state.color_op = D3DTOP_DISABLE;
  if (state.alpha_op == 0) state.alpha_op = D3DTOP_DISABLE;
  if (force_disable) {
    state.color_op = D3DTOP_DISABLE;
    state.alpha_op = D3DTOP_DISABLE;
  }

  if (!has_texture) {
    // A NULL texture terminates a stage whose COLORARG1 selects it. This is
    // how the original client safely leaves stale stage operations behind.
    if ((state.color_arg1 & 0xFu) == D3DTA_TEXTURE) {
      state.color_op = D3DTOP_DISABLE;
      state.alpha_op = D3DTOP_DISABLE;
    } else if ((state.alpha_arg1 & 0xFu) == D3DTA_TEXTURE) {
      state.alpha_arg1 = D3DTA_DIFFUSE;
    }
  }
  if (state.color_op == D3DTOP_DISABLE)
    state.alpha_op = D3DTOP_DISABLE;
  return state;
}

bool ApplyStageUniforms(
    DWORD stage,
    bool has_texture,
    bool force_disable,
    GLint uni_use_texture,
    GLint uni_color_op,
    GLint uni_color_arg1,
    GLint uni_color_arg2,
    GLint uni_alpha_op,
    GLint uni_alpha_arg1,
    GLint uni_alpha_arg2) {
  const ResolvedTextureStageState state = ResolveTextureStageState(
      stage, has_texture, force_disable);
  // D3DTOP_DISABLE for alpha means the alpha value from the previous stage
  // passes through unchanged (D3D9 spec).  The shader already handles this
  // by skipping the alpha operation when uAlphaOp == 1.

  SetUniform1iCached(uni_use_texture, has_texture ? 1 : 0);
  SetUniform1iCached(uni_color_op, static_cast<GLint>(state.color_op));
  SetUniform1iCached(uni_color_arg1, static_cast<GLint>(state.color_arg1));
  SetUniform1iCached(uni_color_arg2, static_cast<GLint>(state.color_arg2));
  SetUniform1iCached(uni_alpha_op, static_cast<GLint>(state.alpha_op));
  SetUniform1iCached(uni_alpha_arg1, static_cast<GLint>(state.alpha_arg1));
  SetUniform1iCached(uni_alpha_arg2, static_cast<GLint>(state.alpha_arg2));
  return state.color_op != D3DTOP_DISABLE;
}

void ApplyFFPUniforms(bool has_stage0_texture, bool has_stage1_texture) {
  const bool stage0_active = ApplyStageUniforms(
      0,
      has_stage0_texture,
      false,
      g_ffp_program.uni_use_texture0,
      g_ffp_program.uni_color_op0,
      g_ffp_program.uni_color_arg10,
      g_ffp_program.uni_color_arg20,
      g_ffp_program.uni_alpha_op0,
      g_ffp_program.uni_alpha_arg10,
      g_ffp_program.uni_alpha_arg20);
  const bool disable_stage1 =
      !stage0_active || ((g_debug_ffp_flags & kDebugDisableStage1) != 0u);
  ApplyStageUniforms(
      1,
      disable_stage1 ? false : has_stage1_texture,
      disable_stage1,
      g_ffp_program.uni_use_texture1,
      g_ffp_program.uni_color_op1,
      g_ffp_program.uni_color_arg11,
      g_ffp_program.uni_color_arg21,
      g_ffp_program.uni_alpha_op1,
      g_ffp_program.uni_alpha_arg11,
      g_ffp_program.uni_alpha_arg21);

  const StageTexCoordBinding stage0_bind = ResolveStageTexCoordBinding(0, 0u);
  const StageTexCoordBinding stage1_bind = ResolveStageTexCoordBinding(1, 1u);
  SetUniform1iCached(g_ffp_program.uni_stage0_texcoord_set, stage0_bind.set_index);
  SetUniform1iCached(g_ffp_program.uni_stage1_texcoord_set, stage1_bind.set_index);
  SetUniform1iCached(g_ffp_program.uni_stage0_tci_mode, stage0_bind.tci_mode);
  SetUniform1iCached(g_ffp_program.uni_stage1_tci_mode, stage1_bind.tci_mode);

  if (stage1_bind.tci_mode != 0) g_stage1_generated_tci_draws += 1;
  if (stage1_bind.set_index == 0) g_stage1_tci0_draws += 1;
  else if (stage1_bind.set_index == 1) g_stage1_tci1_draws += 1;
  else g_stage1_tci_other_draws += 1;

  const DWORD stage1_ttf = StageStateValue(1, D3DTSS_TEXTURETRANSFORMFLAGS, D3DTTFF_DISABLE);
  if (stage1_ttf != D3DTTFF_DISABLE) g_stage1_textransform_draws += 1;
  UploadTexTransformUniforms(0, g_ffp_program.uni_tex_transform0, g_ffp_program.uni_tex_transform_flags0);
  UploadTexTransformUniforms(1, g_ffp_program.uni_tex_transform1, g_ffp_program.uni_tex_transform_flags1);

  float tf_r = 1.0f, tf_g = 1.0f, tf_b = 1.0f, tf_a = 1.0f;
  DecodeD3DColor(g_wasm_d3d9_state.texture_factor, &tf_r, &tf_g, &tf_b, &tf_a);
  SetUniform4fCached(g_ffp_program.uni_texture_factor, tf_r, tf_g, tf_b, tf_a);

  float amb_r = 1.0f, amb_g = 1.0f, amb_b = 1.0f, amb_a = 1.0f;
  DecodeD3DColor(g_wasm_d3d9_state.ambient, &amb_r, &amb_g, &amb_b, &amb_a);
  SetUniform4fCached(g_ffp_program.uni_ambient, amb_r, amb_g, amb_b, amb_a);
  SetUniform1iCached(
      g_ffp_program.uni_lighting_enable,
      g_wasm_d3d9_state.lighting_enable ? 1 : 0);
  SetUniform1iCached(
      g_ffp_program.uni_blend_enable,
      g_wasm_d3d9_state.blend_enabled ? 1 : 0);

  const bool alpha_test_active =
      ((g_debug_ffp_flags & kDebugDisableAlphaTest) == 0u) &&
      (g_wasm_d3d9_state.alpha_test_enable != 0) &&
      (g_wasm_d3d9_state.alpha_func != D3DCMP_ALWAYS);
  SetUniform1iCached(g_ffp_program.uni_alpha_test_enable, alpha_test_active ? 1 : 0);
  SetUniform1fCached(
      g_ffp_program.uni_alpha_ref,
      NormalizeAlphaRefValue(g_wasm_d3d9_state.alpha_ref));
  SetUniform1iCached(
      g_ffp_program.uni_alpha_func,
      static_cast<GLint>(g_wasm_d3d9_state.alpha_func));
  const uint32_t shader_debug_flags = g_debug_ffp_flags & kDebugForceOpaqueTextureAlpha;
  SetUniform1iCached(
      g_ffp_program.uni_debug_flags,
      static_cast<GLint>(shader_debug_flags));
  DWORD effective_fog_vertex_mode = g_wasm_d3d9_state.fog_vertex_mode;
  float effective_fog_start = g_wasm_d3d9_state.fog_start;
  float effective_fog_end = g_wasm_d3d9_state.fog_end;

  // Skin mesh fog override: when FFP vertex fog is disabled but a vertex shader
  // is active, check VS register 6 for custom skin mesh fog parameters.
  // CMesh::SetMaterial() sets reg 6 = {1.0f, fEnd, 1.0f/(fEnd-fStart), 0.0f}
  // and CMesh::Draw() disables FOGVERTEXMODE for the skin mesh draw.
  if (g_wasm_d3d9_state.fog_enable != 0 &&
      effective_fog_vertex_mode == D3DFOG_NONE &&
      g_ffp_state.vertex_shader != nullptr) {
    const float skin_fog_flag = ShaderConst(6u, 0u);
    if (skin_fog_flag >= 0.999f) {
      effective_fog_vertex_mode = D3DFOG_LINEAR;
      effective_fog_end = ShaderConst(6u, 1u);
      const float skin_inv_distance = ShaderConst(6u, 2u);
      effective_fog_start = effective_fog_end - ((skin_inv_distance > 1.0e-6f) ? (1.0f / skin_inv_distance) : 0.0f);
    }
  }

  float fog_r = 0.0f, fog_g = 0.0f, fog_b = 0.0f, fog_a = 1.0f;
  DecodeD3DColor(g_wasm_d3d9_state.fog_color, &fog_r, &fog_g, &fog_b, &fog_a);
  SetUniform4fCached(g_ffp_program.uni_fog_color, fog_r, fog_g, fog_b, fog_a);
  const bool fog_active =
      ((g_debug_ffp_flags & kDebugDisableFog) == 0u) &&
      (g_wasm_d3d9_state.fog_enable != 0) &&
      (effective_fog_vertex_mode != D3DFOG_NONE);
  SetUniform1iCached(g_ffp_program.uni_fog_enable, fog_active ? 1 : 0);
  SetUniform1iCached(
      g_ffp_program.uni_fog_mode,
      static_cast<GLint>(effective_fog_vertex_mode));
  SetUniform1fCached(g_ffp_program.uni_fog_start, effective_fog_start);
  SetUniform1fCached(g_ffp_program.uni_fog_end, effective_fog_end);
  SetUniform1fCached(g_ffp_program.uni_fog_density, g_wasm_d3d9_state.fog_density);
  SetUniform1iCached(
      g_ffp_program.uni_range_fog_enable,
      g_wasm_d3d9_state.range_fog_enable ? 1 : 0);
}

bool DecodeVertexFromFVF(
    const uint8_t* src,
    UINT stride,
    DWORD fvf,
    const D3DXMATRIX& world_view,
    const D3DXMATRIX& normal_matrix,
    const D3DXMATRIX& wvp,
    FFPVertex* out_vertex,
    bool* out_forced_screen_like,
    bool force_screen_space) {
  if (!src || !out_vertex || stride < 12) return false;
  if (out_forced_screen_like) *out_forced_screen_like = false;
  const bool has_xyzrhw = PositionHasRHW(fvf);
  const bool has_normal = (fvf & D3DFVF_NORMAL) != 0;
  const bool has_diffuse = (fvf & D3DFVF_DIFFUSE) != 0;
  const UINT tex_count = (fvf >> 8) & 0xFu;

  float vx = ReadUnaligned<float>(src + 0);
  float vy = ReadUnaligned<float>(src + 4);
  float vz = ReadUnaligned<float>(src + 8);
  const UINT position_bytes = PositionBytesFromFVF(fvf);
  size_t offset = position_bytes;
  if (position_bytes > stride) return false;

  D3DXVECTOR3 normal(0.0f, 0.0f, 1.0f);
  if (has_normal) {
    if (offset + 12 > stride) return false;
    normal.x = ReadUnaligned<float>(src + offset + 0);
    normal.y = ReadUnaligned<float>(src + offset + 4);
    normal.z = ReadUnaligned<float>(src + offset + 8);
    offset += 12;
  }

  uint32_t diffuse = 0xFFFFFFFFu;
  if (has_diffuse) {
    if (offset + 4 > stride) return false;
    diffuse = ReadUnaligned<uint32_t>(src + offset);
    offset += 4;
  }

  float tu0 = 0.0f;
  float tv0 = 0.0f;
  float tu1 = 0.0f;
  float tv1 = 0.0f;
  if (tex_count > 0 && offset + 8u <= stride) {
    tu0 = ReadUnaligned<float>(src + offset + 0);
    tv0 = ReadUnaligned<float>(src + offset + 4);
    if (tex_count > 1 && offset + 16u <= stride) {
      tu1 = ReadUnaligned<float>(src + offset + 8);
      tv1 = ReadUnaligned<float>(src + offset + 12);
    } else {
      tu1 = tu0;
      tv1 = tv0;
    }
  }

  const size_t tex_bytes = static_cast<size_t>(tex_count) * 8u;
  if (offset + tex_bytes > stride) {
    // Some legacy meshes have larger runtime stride than strict FVF decode path;
    // keep compatibility by not hard-failing here.
  }

  float clip_x = 0.0f;
  float clip_y = 0.0f;
  float clip_z = 0.0f;
  float clip_w = 1.0f;
  D3DXVECTOR3 cam_pos(vx, vy, vz);
  D3DXVECTOR3 cam_nrm(0.0f, 0.0f, 1.0f);

  if (!has_xyzrhw && fvf == 322u) {
    const float vp_w = std::max(1.0f, static_cast<float>(g_wasm_d3d9_state.viewport.Width));
    const float vp_h = std::max(1.0f, static_cast<float>(g_wasm_d3d9_state.viewport.Height));
    const bool screen_xy = (vx >= -64.0f && vx <= (vp_w + 64.0f)) &&
                           (vy >= -64.0f && vy <= (vp_h + 64.0f));
    const bool depth_01 = (vz >= -0.01f && vz <= 1.01f);
    if (screen_xy && depth_01) {
      g_fvf322_screenlike_vertices += 1;
      if (out_forced_screen_like) *out_forced_screen_like = true;
    }
  }

  if (has_xyzrhw || force_screen_space) {
    const float vp_w = std::max(1.0f, static_cast<float>(g_wasm_d3d9_state.viewport.Width));
    const float vp_h = std::max(1.0f, static_cast<float>(g_wasm_d3d9_state.viewport.Height));
    // D3D9 samples pixels at integer window coordinates; OpenGL/WebGL samples
    // at half-integers. Move the D3D9 position to the corresponding WebGL
    // sample centre before converting viewport coordinates to NDC.
    const float webgl_x = vx + 0.5f;
    const float webgl_y = vy + 0.5f;
    const float ndc_x = ((webgl_x - static_cast<float>(g_wasm_d3d9_state.viewport.X)) / vp_w) * 2.0f - 1.0f;
    const float ndc_y = 1.0f - ((webgl_y - static_cast<float>(g_wasm_d3d9_state.viewport.Y)) / vp_h) * 2.0f;
    const float ndc_z = vz * 2.0f - 1.0f;
    // FVF322 startup overlays can be emitted in viewport space without XYZRHW.
    // Replay them like projected quads only when the whole draw matches.
    clip_w = 1.0f;
    clip_x = ndc_x;
    clip_y = ndc_y;
    clip_z = ndc_z;
  } else {
    D3DXVECTOR3 in(vx, vy, vz);
    D3DXVECTOR4 clip{};
    D3DXVec3Transform(&clip, &in, &wvp);
    // Preserve clip-space and let GL perform clipping/perspective divide.
    clip_w = SafeClipW(clip.w);
    clip_x = clip.x;
    clip_y = clip.y;
    ApplyD3D9PixelCenterToClip(clip_w, &clip_x, &clip_y);
    // D3D clip-space z maps to [0,w], while GL expects [-w,w].
    clip_z = ((g_debug_ffp_flags & kDebugUseRawClipZ) != 0u) ? clip.z : (2.0f * clip.z - clip.w);

    D3DXVec3TransformCoord(&cam_pos, &in, &world_view);

    cam_nrm = TransformNormal3(normal, normal_matrix);
    if (g_wasm_d3d9_state.normalize_normals)
      D3DXVec3Normalize(&cam_nrm, &cam_nrm);
  }

  out_vertex->x = clip_x;
  out_vertex->y = clip_y;
  out_vertex->z = clip_z;
  out_vertex->w = clip_w;
  out_vertex->u0 = tu0;
  out_vertex->v0 = tv0;
  out_vertex->u1 = tu1;
  out_vertex->v1 = tv1;
  out_vertex->cam_pos_x = cam_pos.x;
  out_vertex->cam_pos_y = cam_pos.y;
  out_vertex->cam_pos_z = cam_pos.z;
  out_vertex->cam_nrm_x = cam_nrm.x;
  out_vertex->cam_nrm_y = cam_nrm.y;
  out_vertex->cam_nrm_z = cam_nrm.z;
  ARGBToRGBA8(diffuse, &out_vertex->r, &out_vertex->g, &out_vertex->b, &out_vertex->a);
  if (fvf == 594u && ((g_debug_ffp_flags & kDebugForceFVF594White) != 0u)) {
    out_vertex->r = 255;
    out_vertex->g = 255;
    out_vertex->b = 255;
    out_vertex->a = 255;
  }
  if (has_diffuse &&
      out_vertex->a == 0 &&
      (out_vertex->r != 0 || out_vertex->g != 0 || out_vertex->b != 0) &&
      g_wasm_d3d9_state.alpha_test_enable != 0 &&
      g_wasm_d3d9_state.alpha_func != D3DCMP_ALWAYS) {
    // Only promote alpha on alpha-test passes where a zero alpha would
    // accidentally discard tinted geometry.
    out_vertex->a = 255;
  }
  if (!has_xyzrhw && !force_screen_space) {
    ApplyLegacyLightingToVertex(cam_pos, cam_nrm, has_diffuse, ColorValueFromARGB(diffuse), out_vertex);
  }
  return true;
}

bool IsFVF322ScreenlikeRawVertex(const uint8_t* src, UINT stride) {
  if (!src || stride < 12u) return false;
  const float vx = ReadUnaligned<float>(src + 0);
  const float vy = ReadUnaligned<float>(src + 4);
  const float vz = ReadUnaligned<float>(src + 8);
  const float vp_w = std::max(1.0f, static_cast<float>(g_wasm_d3d9_state.viewport.Width));
  const float vp_h = std::max(1.0f, static_cast<float>(g_wasm_d3d9_state.viewport.Height));
  const bool screen_xy = (vx >= -64.0f && vx <= (vp_w + 64.0f)) &&
                         (vy >= -64.0f && vy <= (vp_h + 64.0f));
  const bool depth_01 = (vz >= -0.01f && vz <= 1.01f);
  return screen_xy && depth_01;
}

bool IsFVF322NearScreenlikeRawVertex(const uint8_t* src, UINT stride) {
  if (!src || stride < 12u) return false;
  const float vx = ReadUnaligned<float>(src + 0);
  const float vy = ReadUnaligned<float>(src + 4);
  const float vz = ReadUnaligned<float>(src + 8);
  const float vp_w = std::max(1.0f, static_cast<float>(g_wasm_d3d9_state.viewport.Width));
  const float vp_h = std::max(1.0f, static_cast<float>(g_wasm_d3d9_state.viewport.Height));
  const float x_margin = std::max(160.0f, vp_w * 0.5f);
  const float y_margin = std::max(160.0f, vp_h * 0.5f);
  const bool screen_xy = (vx >= -x_margin && vx <= (vp_w + x_margin)) &&
                         (vy >= -y_margin && vy <= (vp_h + y_margin));
  const bool depth_01 = (vz >= -0.25f && vz <= 1.25f);
  return screen_xy && depth_01;
}

std::vector<uint32_t> BuildWireframeTriangleListIndices(size_t vertex_count, const std::vector<uint32_t>* indices) {
  std::vector<uint32_t> lines;
  const size_t source_count = indices ? indices->size() : vertex_count;
  lines.reserve((source_count / 3u) * 6u);
  for (size_t i = 0; i + 2u < source_count; i += 3u) {
    const uint32_t i0 = indices ? (*indices)[i + 0u] : static_cast<uint32_t>(i + 0u);
    const uint32_t i1 = indices ? (*indices)[i + 1u] : static_cast<uint32_t>(i + 1u);
    const uint32_t i2 = indices ? (*indices)[i + 2u] : static_cast<uint32_t>(i + 2u);
    lines.push_back(i0);
    lines.push_back(i1);
    lines.push_back(i1);
    lines.push_back(i2);
    lines.push_back(i2);
    lines.push_back(i0);
  }
  return lines;
}

bool VertexHasStableClipW(const FFPVertex& v) {
  if (!std::isfinite(v.x) || !std::isfinite(v.y) || !std::isfinite(v.z) || !std::isfinite(v.w)) return false;
  return v.w > 1.0e-5f;
}

FFPVertex LerpFFPVertex(const FFPVertex& a, const FFPVertex& b, float t) {
  t = std::max(0.0f, std::min(1.0f, t));
  FFPVertex out{};
  auto lerpf = [&](float av, float bv) -> float { return av + (bv - av) * t; };
  out.x = lerpf(a.x, b.x);
  out.y = lerpf(a.y, b.y);
  out.z = lerpf(a.z, b.z);
  out.w = lerpf(a.w, b.w);
  out.u0 = lerpf(a.u0, b.u0);
  out.v0 = lerpf(a.v0, b.v0);
  out.u1 = lerpf(a.u1, b.u1);
  out.v1 = lerpf(a.v1, b.v1);
  out.cam_pos_x = lerpf(a.cam_pos_x, b.cam_pos_x);
  out.cam_pos_y = lerpf(a.cam_pos_y, b.cam_pos_y);
  out.cam_pos_z = lerpf(a.cam_pos_z, b.cam_pos_z);
  out.cam_nrm_x = lerpf(a.cam_nrm_x, b.cam_nrm_x);
  out.cam_nrm_y = lerpf(a.cam_nrm_y, b.cam_nrm_y);
  out.cam_nrm_z = lerpf(a.cam_nrm_z, b.cam_nrm_z);
  out.r = static_cast<uint8_t>(std::round(lerpf(static_cast<float>(a.r), static_cast<float>(b.r))));
  out.g = static_cast<uint8_t>(std::round(lerpf(static_cast<float>(a.g), static_cast<float>(b.g))));
  out.b = static_cast<uint8_t>(std::round(lerpf(static_cast<float>(a.b), static_cast<float>(b.b))));
  out.a = static_cast<uint8_t>(std::round(lerpf(static_cast<float>(a.a), static_cast<float>(b.a))));
  return out;
}

float ClipPlaneEval(const FFPVertex& v, int plane) {
  switch (plane) {
    case 0: return v.w - 1.0e-5f;   // w >= epsilon
    case 1: return v.x + v.w;       // left
    case 2: return -v.x + v.w;      // right
    case 3: return v.y + v.w;       // bottom
    case 4: return -v.y + v.w;      // top
    case 5: return v.z + v.w;       // near
    case 6: return -v.z + v.w;      // far
    default: return -1.0f;
  }
}

bool VertexInsideClipVolume(const FFPVertex& v, int plane) {
  if (!std::isfinite(v.x) || !std::isfinite(v.y) || !std::isfinite(v.z) || !std::isfinite(v.w)) return false;
  return ClipPlaneEval(v, plane) >= 0.0f;
}

bool VertexFullyInsideClipVolume(const FFPVertex& v) {
  if (!VertexHasStableClipW(v)) return false;
  for (int plane = 1; plane < 7; ++plane) {
    if (!VertexInsideClipVolume(v, plane)) return false;
  }
  return true;
}

FFPVertex IntersectEdgeWithClipPlane(const FFPVertex& a, const FFPVertex& b, int plane) {
  const float fa = ClipPlaneEval(a, plane);
  const float fb = ClipPlaneEval(b, plane);
  const float denom = (fa - fb);
  float t = 0.0f;
  if (std::fabs(denom) > 1.0e-7f) t = fa / denom;
  FFPVertex out = LerpFFPVertex(a, b, t);
  if (!std::isfinite(out.x) || !std::isfinite(out.y) || !std::isfinite(out.z) || !std::isfinite(out.w)) {
    out = a;
  }
  if (!std::isfinite(out.w) || out.w <= 1.0e-5f) out.w = 1.0e-5f;
  return out;
}

bool ClipTriangleToClipVolume(
    const FFPVertex& v0,
    const FFPVertex& v1,
    const FFPVertex& v2,
    std::vector<FFPVertex>* out_poly) {
  if (!out_poly) return false;
  out_poly->clear();
  std::vector<FFPVertex> poly;
  std::vector<FFPVertex> tmp;
  poly.reserve(8);
  tmp.reserve(8);
  poly.push_back(v0);
  poly.push_back(v1);
  poly.push_back(v2);

  for (int plane = 0; plane < 7; ++plane) {
    if (poly.empty()) return false;
    tmp.clear();
    const size_t n = poly.size();
    for (size_t i = 0; i < n; ++i) {
      const FFPVertex& a = poly[i];
      const FFPVertex& b = poly[(i + 1u) % n];
      const bool a_in = VertexInsideClipVolume(a, plane);
      const bool b_in = VertexInsideClipVolume(b, plane);
      if (a_in && b_in) {
        tmp.push_back(b);
      } else if (a_in && !b_in) {
        tmp.push_back(IntersectEdgeWithClipPlane(a, b, plane));
      } else if (!a_in && b_in) {
        tmp.push_back(IntersectEdgeWithClipPlane(a, b, plane));
        tmp.push_back(b);
      }
    }
    poly.swap(tmp);
  }

  if (poly.size() < 3u) return false;
  *out_poly = std::move(poly);
  return true;
}

bool TrianglePassesClipWReject(const std::vector<FFPVertex>& vertices, uint32_t i0, uint32_t i1, uint32_t i2) {
  if (i0 >= vertices.size() || i1 >= vertices.size() || i2 >= vertices.size()) return false;
  return VertexHasStableClipW(vertices[i0]) && VertexHasStableClipW(vertices[i1]) && VertexHasStableClipW(vertices[i2]);
}

bool BuildClipWClippedTriangles(
    GLenum mode,
    const std::vector<FFPVertex>& vertices,
    const std::vector<uint32_t>* indices,
    std::vector<FFPVertex>* out_vertices,
    std::vector<uint32_t>* out_indices,
    bool force_clip_triangle_repair = false) {
  if (!out_vertices || !out_indices) return false;

  const bool enable_clip_triangle_repair =
      force_clip_triangle_repair || ((g_debug_ffp_flags & kDebugClipTriangleRepair) != 0u);
  const size_t preflight_count = indices ? indices->size() : vertices.size();
  bool needs_rebuild = false;
  for (size_t i = 0; i < preflight_count; ++i) {
    const uint32_t idx = indices ? (*indices)[i] : static_cast<uint32_t>(i);
    if (idx >= vertices.size()) {
      needs_rebuild = true;
      break;
    }
    const bool accepted = enable_clip_triangle_repair
        ? VertexFullyInsideClipVolume(vertices[idx])
        : VertexHasStableClipW(vertices[idx]);
    if (!accepted) {
      needs_rebuild = true;
      break;
    }
  }
  if (!needs_rebuild)
    return false;

  *out_vertices = vertices;
  out_indices->clear();
  bool rejected_any = false;
  uint64_t kept = 0;
  uint64_t rejected = 0;

  auto idx_at = [&](size_t i) -> uint32_t {
    return indices ? (*indices)[i] : static_cast<uint32_t>(i);
  };

  auto vertex_fully_inside = [&](uint32_t idx) -> bool {
    if (idx >= vertices.size()) return false;
    const FFPVertex& v = vertices[idx];
    if (!VertexHasStableClipW(v)) return false;
    for (int plane = 1; plane < 7; ++plane) {
      if (!VertexInsideClipVolume(v, plane)) return false;
    }
    return true;
  };

  auto emit_triangle = [&](uint32_t ia, uint32_t ib, uint32_t ic) {
    if (!enable_clip_triangle_repair) {
      if (!TrianglePassesClipWReject(vertices, ia, ib, ic)) {
        rejected_any = true;
        rejected += 1;
        return;
      }
      out_indices->push_back(ia);
      out_indices->push_back(ib);
      out_indices->push_back(ic);
      kept += 1;
      return;
    }

    if (ia >= vertices.size() || ib >= vertices.size() || ic >= vertices.size()) {
      rejected_any = true;
      rejected += 1;
      return;
    }

    const bool fully_inside =
        vertex_fully_inside(ia) &&
        vertex_fully_inside(ib) &&
        vertex_fully_inside(ic);
    if (fully_inside) {
      out_indices->push_back(ia);
      out_indices->push_back(ib);
      out_indices->push_back(ic);
      kept += 1;
      return;
    }

    std::vector<FFPVertex> clipped_poly;
    if (!ClipTriangleToClipVolume(vertices[ia], vertices[ib], vertices[ic], &clipped_poly)) {
      rejected_any = true;
      rejected += 1;
      return;
    }

    rejected_any = true;
    const uint32_t base = static_cast<uint32_t>(out_vertices->size());
    out_vertices->insert(out_vertices->end(), clipped_poly.begin(), clipped_poly.end());
    for (size_t i = 1; i + 1 < clipped_poly.size(); ++i) {
      out_indices->push_back(base);
      out_indices->push_back(base + static_cast<uint32_t>(i));
      out_indices->push_back(base + static_cast<uint32_t>(i + 1));
      kept += 1;
    }
  };

  const size_t count = indices ? indices->size() : vertices.size();
  if (mode == GL_TRIANGLES) {
    for (size_t i = 0; i + 2u < count; i += 3u) {
      emit_triangle(idx_at(i + 0u), idx_at(i + 1u), idx_at(i + 2u));
    }
  } else if (mode == GL_TRIANGLE_STRIP) {
    for (size_t i = 0; i + 2u < count; ++i) {
      const uint32_t a = idx_at(i + 0u);
      const uint32_t b = idx_at(i + 1u);
      const uint32_t c = idx_at(i + 2u);
      if ((i & 1u) == 0u) emit_triangle(a, b, c);
      else emit_triangle(b, a, c);
    }
  } else if (mode == GL_TRIANGLE_FAN) {
    if (count >= 3u) {
      const uint32_t base = idx_at(0u);
      for (size_t i = 1u; i + 1u < count; ++i) {
        emit_triangle(base, idx_at(i), idx_at(i + 1u));
      }
    }
  } else {
    return false;
  }

  g_clip_w_reject_triangles += rejected;
  g_clip_w_keep_triangles += kept;
  return rejected_any;
}

void TrackSkyClipStats(
    GLenum mode,
    const std::vector<FFPVertex>& vertices,
    const std::vector<uint32_t>* indices) {
  g_sky_clip_draws += 1;
  g_sky_clip_last_vertex_count = static_cast<uint32_t>(std::min<size_t>(vertices.size(), UINT32_MAX));
  g_sky_clip_last_index_count = static_cast<uint32_t>(std::min<size_t>(indices ? indices->size() : 0u, UINT32_MAX));
  g_sky_clip_last_stable_w_vertices = 0;
  g_sky_clip_last_negative_w_vertices = 0;
  g_sky_clip_last_near_w_vertices = 0;
  g_sky_clip_last_inside_vertices = 0;
  g_sky_clip_last_large_ndc_vertices = 0;
  g_sky_clip_last_triangle_count = 0;
  g_sky_clip_last_triangles_all_stable_w = 0;
  g_sky_clip_last_triangles_any_unstable_w = 0;
  g_sky_clip_last_triangles_any_outside = 0;

  bool have_vertex = false;
  auto update_range = [&](float w, float ndc_x, float ndc_y, float ndc_z) {
    if (!std::isfinite(w) || !std::isfinite(ndc_x) || !std::isfinite(ndc_y) || !std::isfinite(ndc_z)) return;
    if (!have_vertex) {
      g_sky_clip_last_min_w = g_sky_clip_last_max_w = w;
      g_sky_clip_last_min_ndc_x = g_sky_clip_last_max_ndc_x = ndc_x;
      g_sky_clip_last_min_ndc_y = g_sky_clip_last_max_ndc_y = ndc_y;
      g_sky_clip_last_min_ndc_z = g_sky_clip_last_max_ndc_z = ndc_z;
      have_vertex = true;
      return;
    }
    g_sky_clip_last_min_w = std::min(g_sky_clip_last_min_w, w);
    g_sky_clip_last_max_w = std::max(g_sky_clip_last_max_w, w);
    g_sky_clip_last_min_ndc_x = std::min(g_sky_clip_last_min_ndc_x, ndc_x);
    g_sky_clip_last_max_ndc_x = std::max(g_sky_clip_last_max_ndc_x, ndc_x);
    g_sky_clip_last_min_ndc_y = std::min(g_sky_clip_last_min_ndc_y, ndc_y);
    g_sky_clip_last_max_ndc_y = std::max(g_sky_clip_last_max_ndc_y, ndc_y);
    g_sky_clip_last_min_ndc_z = std::min(g_sky_clip_last_min_ndc_z, ndc_z);
    g_sky_clip_last_max_ndc_z = std::max(g_sky_clip_last_max_ndc_z, ndc_z);
  };

  for (const FFPVertex& v : vertices) {
    if (VertexHasStableClipW(v)) g_sky_clip_last_stable_w_vertices += 1;
    if (v.w < 0.0f) g_sky_clip_last_negative_w_vertices += 1;
    if (std::fabs(v.w) <= 1.0e-5f) g_sky_clip_last_near_w_vertices += 1;
    if (VertexFullyInsideClipVolume(v)) g_sky_clip_last_inside_vertices += 1;

    const float safe_w = SafeClipW(v.w);
    const float ndc_x = v.x / safe_w;
    const float ndc_y = v.y / safe_w;
    const float ndc_z = v.z / safe_w;
    if (std::fabs(ndc_x) > 10.0f || std::fabs(ndc_y) > 10.0f || std::fabs(ndc_z) > 10.0f) {
      g_sky_clip_last_large_ndc_vertices += 1;
    }
    update_range(v.w, ndc_x, ndc_y, ndc_z);
  }

  if (!have_vertex) {
    g_sky_clip_last_min_w = g_sky_clip_last_max_w = 0.0f;
    g_sky_clip_last_min_ndc_x = g_sky_clip_last_max_ndc_x = 0.0f;
    g_sky_clip_last_min_ndc_y = g_sky_clip_last_max_ndc_y = 0.0f;
    g_sky_clip_last_min_ndc_z = g_sky_clip_last_max_ndc_z = 0.0f;
  }

  const size_t count = indices ? indices->size() : vertices.size();
  auto idx_at = [&](size_t i) -> uint32_t {
    return indices ? (*indices)[i] : static_cast<uint32_t>(i);
  };
  auto track_triangle = [&](uint32_t ia, uint32_t ib, uint32_t ic) {
    g_sky_clip_last_triangle_count += 1;
    if (ia >= vertices.size() || ib >= vertices.size() || ic >= vertices.size()) {
      g_sky_clip_last_triangles_any_unstable_w += 1;
      g_sky_clip_last_triangles_any_outside += 1;
      return;
    }
    const bool a_stable = VertexHasStableClipW(vertices[ia]);
    const bool b_stable = VertexHasStableClipW(vertices[ib]);
    const bool c_stable = VertexHasStableClipW(vertices[ic]);
    if (a_stable && b_stable && c_stable) g_sky_clip_last_triangles_all_stable_w += 1;
    else g_sky_clip_last_triangles_any_unstable_w += 1;

    const bool fully_inside =
        VertexFullyInsideClipVolume(vertices[ia]) &&
        VertexFullyInsideClipVolume(vertices[ib]) &&
        VertexFullyInsideClipVolume(vertices[ic]);
    if (!fully_inside) g_sky_clip_last_triangles_any_outside += 1;
  };

  if (mode == GL_TRIANGLES) {
    for (size_t i = 0; i + 2u < count; i += 3u) {
      track_triangle(idx_at(i + 0u), idx_at(i + 1u), idx_at(i + 2u));
    }
  } else if (mode == GL_TRIANGLE_STRIP) {
    for (size_t i = 0; i + 2u < count; ++i) {
      const uint32_t a = idx_at(i + 0u);
      const uint32_t b = idx_at(i + 1u);
      const uint32_t c = idx_at(i + 2u);
      if ((i & 1u) == 0u) track_triangle(a, b, c);
      else track_triangle(b, a, c);
    }
  } else if (mode == GL_TRIANGLE_FAN && count >= 3u) {
    const uint32_t base = idx_at(0u);
    for (size_t i = 1u; i + 1u < count; ++i) {
      track_triangle(base, idx_at(i), idx_at(i + 1u));
    }
  }
}

void TrackFVF530DrawStats(const std::vector<FFPVertex>& vertices, const std::vector<uint32_t>* indices) {
  g_fvf530_draws += 1;
  g_fvf530_last_vertex_count = static_cast<uint32_t>(std::min<size_t>(vertices.size(), UINT32_MAX));
  g_fvf530_last_index_count = static_cast<uint32_t>(std::min<size_t>(indices ? indices->size() : 0u, UINT32_MAX));
  g_fvf530_last_stable_w_vertices = 0;
  g_fvf530_last_inside_vertices = 0;
  g_fvf530_last_large_ndc_vertices = 0;

  bool have_vertex = false;
  bool unstable_w = false;
  auto update_range = [&](float ndc_x, float ndc_y, float ndc_z) {
    if (!std::isfinite(ndc_x) || !std::isfinite(ndc_y) || !std::isfinite(ndc_z)) return;
    if (!have_vertex) {
      g_fvf530_last_min_ndc_x = g_fvf530_last_max_ndc_x = ndc_x;
      g_fvf530_last_min_ndc_y = g_fvf530_last_max_ndc_y = ndc_y;
      g_fvf530_last_min_ndc_z = g_fvf530_last_max_ndc_z = ndc_z;
      have_vertex = true;
      return;
    }
    g_fvf530_last_min_ndc_x = std::min(g_fvf530_last_min_ndc_x, ndc_x);
    g_fvf530_last_max_ndc_x = std::max(g_fvf530_last_max_ndc_x, ndc_x);
    g_fvf530_last_min_ndc_y = std::min(g_fvf530_last_min_ndc_y, ndc_y);
    g_fvf530_last_max_ndc_y = std::max(g_fvf530_last_max_ndc_y, ndc_y);
    g_fvf530_last_min_ndc_z = std::min(g_fvf530_last_min_ndc_z, ndc_z);
    g_fvf530_last_max_ndc_z = std::max(g_fvf530_last_max_ndc_z, ndc_z);
  };

  for (const FFPVertex& v : vertices) {
    g_fvf530_vertices += 1;
    if (VertexHasStableClipW(v)) g_fvf530_last_stable_w_vertices += 1;
    else unstable_w = true;
    if (VertexFullyInsideClipVolume(v)) {
      g_fvf530_last_inside_vertices += 1;
      g_fvf530_inside_vertices += 1;
    }
    const float safe_w = SafeClipW(v.w);
    const float ndc_x = v.x / safe_w;
    const float ndc_y = v.y / safe_w;
    const float ndc_z = v.z / safe_w;
    if (std::fabs(ndc_x) > 10.0f || std::fabs(ndc_y) > 10.0f || std::fabs(ndc_z) > 10.0f) {
      g_fvf530_last_large_ndc_vertices += 1;
    }
    update_range(ndc_x, ndc_y, ndc_z);
  }

  if (!have_vertex) {
    g_fvf530_last_min_ndc_x = g_fvf530_last_max_ndc_x = 0.0f;
    g_fvf530_last_min_ndc_y = g_fvf530_last_max_ndc_y = 0.0f;
    g_fvf530_last_min_ndc_z = g_fvf530_last_max_ndc_z = 0.0f;
  }
  if (unstable_w) g_fvf530_unstable_w_draws += 1;
  const float width = g_fvf530_last_max_ndc_x - g_fvf530_last_min_ndc_x;
  const float height = g_fvf530_last_max_ndc_y - g_fvf530_last_min_ndc_y;
  if (width > 3.0f || height > 3.0f || g_fvf530_last_large_ndc_vertices > 0) {
    g_fvf530_large_bounds_draws += 1;
    auto* stage0 = AsTexture(g_ffp_state.textures[0]);
    auto* stage1 = AsTexture(g_ffp_state.textures[1]);
    const std::string stage0_path = stage0 ? stage0->debug_source_path : "";
    const std::string stage1_path = stage1 ? stage1->debug_source_path : "";
    char sample[768]{};
    std::snprintf(
        sample,
        sizeof(sample),
        "draw=%llu stage0=%s stage1=%s vertices=%u indices=%u stableW=%u inside=%u largeNdc=%u ndcX=%.3f..%.3f ndcY=%.3f..%.3f ndcZ=%.3f..%.3f",
        static_cast<unsigned long long>(g_fvf530_draws),
        stage0_path.empty() ? "(none)" : stage0_path.c_str(),
        stage1_path.empty() ? "(none)" : stage1_path.c_str(),
        g_fvf530_last_vertex_count,
        g_fvf530_last_index_count,
        g_fvf530_last_stable_w_vertices,
        g_fvf530_last_inside_vertices,
        g_fvf530_last_large_ndc_vertices,
        g_fvf530_last_min_ndc_x,
        g_fvf530_last_max_ndc_x,
        g_fvf530_last_min_ndc_y,
        g_fvf530_last_max_ndc_y,
        g_fvf530_last_min_ndc_z,
        g_fvf530_last_max_ndc_z);
    if (g_fvf530_large_bound_samples.size() < 64u &&
        g_fvf530_large_bound_seen.insert(sample).second) {
      g_fvf530_large_bound_samples.emplace_back(sample);
    }
  }
}

void TrackFVF530DrawSummary(const std::vector<FFPVertex>& vertices, const std::vector<uint32_t>* indices) {
  g_fvf530_draws += 1;
  g_fvf530_last_vertex_count = static_cast<uint32_t>(std::min<size_t>(vertices.size(), UINT32_MAX));
  g_fvf530_last_index_count = static_cast<uint32_t>(std::min<size_t>(indices ? indices->size() : 0u, UINT32_MAX));
  g_fvf530_last_stable_w_vertices = 0;
  g_fvf530_last_inside_vertices = 0;
  g_fvf530_last_large_ndc_vertices = 0;
  g_fvf530_last_min_ndc_x = 0.0f;
  g_fvf530_last_max_ndc_x = 0.0f;
  g_fvf530_last_min_ndc_y = 0.0f;
  g_fvf530_last_max_ndc_y = 0.0f;
  g_fvf530_last_min_ndc_z = 0.0f;
  g_fvf530_last_max_ndc_z = 0.0f;
  g_fvf530_vertices += static_cast<uint64_t>(vertices.size());
}

bool ShouldSkipFVF530LargeBoundsDraw() {
  if ((g_debug_ffp_flags & kDebugEnableFVF530LargeBoundsSkip) == 0u) return false;
  if ((g_debug_ffp_flags & kDebugDisableFVF530LargeBoundsSkip) != 0u) return false;
  if (g_fvf530_last_inside_vertices != 0u) return false;
  if (g_fvf530_last_large_ndc_vertices == 0u) return false;
  const float width = g_fvf530_last_max_ndc_x - g_fvf530_last_min_ndc_x;
  const float height = g_fvf530_last_max_ndc_y - g_fvf530_last_min_ndc_y;
  return width > 8.0f || height > 8.0f;
}

void BuildSkyScreenQuad(std::vector<FFPVertex>* out_vertices, std::vector<uint32_t>* out_indices) {
  if (!out_vertices || !out_indices) return;
  out_vertices->clear();
  out_indices->clear();

  constexpr float bottom_y = -1.0f;  // full-viewport background fill
  const auto make_vertex = [](float x, float y, float u, float v) {
    FFPVertex out{};
    out.x = x;
    out.y = y;
    out.z = 0.999f;
    out.w = 1.0f;
    out.u0 = u;
    out.v0 = v;
    out.u1 = u;
    out.v1 = v;
    out.cam_pos_x = 0.0f;
    out.cam_pos_y = 0.0f;
    out.cam_pos_z = 1.0f;
    out.cam_nrm_x = 0.0f;
    out.cam_nrm_y = 0.0f;
    out.cam_nrm_z = 1.0f;
    out.r = 128;
    out.g = 128;
    out.b = 128;
    out.a = 255;
    return out;
  };

  out_vertices->push_back(make_vertex(-1.0f, 1.0f, 0.0f, 0.0f));
  out_vertices->push_back(make_vertex(1.0f, 1.0f, 1.0f, 0.0f));
  out_vertices->push_back(make_vertex(1.0f, bottom_y, 1.0f, 1.0f));
  out_vertices->push_back(make_vertex(-1.0f, bottom_y, 0.0f, 1.0f));
  out_indices->assign({0u, 1u, 2u, 0u, 2u, 3u});
}

void BindFFPProgramAndVertexInput() {
  if (!g_ffp_program.program_bound) {
    glUseProgram(g_ffp_program.program);
    g_ffp_program.program_bound = true;
  }
  if (g_ffp_program.vertex_input_bound) return;

  glBindBuffer(
      GL_ARRAY_BUFFER,
      g_ffp_program.vbo[g_ffp_program.dynamic_buffer_index]);
  glEnableVertexAttribArray(static_cast<GLuint>(g_ffp_program.attr_pos));
  glEnableVertexAttribArray(static_cast<GLuint>(g_ffp_program.attr_uv0));
  glEnableVertexAttribArray(static_cast<GLuint>(g_ffp_program.attr_uv1));
  glEnableVertexAttribArray(static_cast<GLuint>(g_ffp_program.attr_cam_pos));
  glEnableVertexAttribArray(static_cast<GLuint>(g_ffp_program.attr_cam_nrm));
  glEnableVertexAttribArray(static_cast<GLuint>(g_ffp_program.attr_color));
  glEnableVertexAttribArray(static_cast<GLuint>(g_ffp_program.attr_shader_fog));

  glVertexAttribPointer(
      static_cast<GLuint>(g_ffp_program.attr_pos),
      4,
      GL_FLOAT,
      GL_FALSE,
      sizeof(FFPVertex),
      reinterpret_cast<const void*>(offsetof(FFPVertex, x)));
  glVertexAttribPointer(
      static_cast<GLuint>(g_ffp_program.attr_uv0),
      2,
      GL_FLOAT,
      GL_FALSE,
      sizeof(FFPVertex),
      reinterpret_cast<const void*>(offsetof(FFPVertex, u0)));
  glVertexAttribPointer(
      static_cast<GLuint>(g_ffp_program.attr_uv1),
      2,
      GL_FLOAT,
      GL_FALSE,
      sizeof(FFPVertex),
      reinterpret_cast<const void*>(offsetof(FFPVertex, u1)));
  glVertexAttribPointer(
      static_cast<GLuint>(g_ffp_program.attr_cam_pos),
      3,
      GL_FLOAT,
      GL_FALSE,
      sizeof(FFPVertex),
      reinterpret_cast<const void*>(offsetof(FFPVertex, cam_pos_x)));
  glVertexAttribPointer(
      static_cast<GLuint>(g_ffp_program.attr_cam_nrm),
      3,
      GL_FLOAT,
      GL_FALSE,
      sizeof(FFPVertex),
      reinterpret_cast<const void*>(offsetof(FFPVertex, cam_nrm_x)));
  glVertexAttribPointer(
      static_cast<GLuint>(g_ffp_program.attr_color),
      4,
      GL_UNSIGNED_BYTE,
      GL_TRUE,
      sizeof(FFPVertex),
      reinterpret_cast<const void*>(offsetof(FFPVertex, r)));
  glVertexAttribPointer(
      static_cast<GLuint>(g_ffp_program.attr_shader_fog),
      1,
      GL_FLOAT,
      GL_FALSE,
      sizeof(FFPVertex),
      reinterpret_cast<const void*>(offsetof(FFPVertex, shader_fog_factor)));
  g_ffp_program.vertex_input_bound = true;
}

bool UploadAndDraw(GLenum gl_mode, const std::vector<FFPVertex>& vertices, const std::vector<uint32_t>* indices) {
  if (!EnsureWasmContext()) return false;
  if (!EnsureFFPProgram()) return false;
  if (vertices.empty()) return true;
  BindFFPProgramAndVertexInput();

  bool depth_test_enabled =
      g_wasm_d3d9_state.z_enable && ((g_debug_ffp_flags & kDebugDisableDepthTest) == 0u);
  bool depth_write_enabled =
      g_wasm_d3d9_state.z_write_enable && ((g_debug_ffp_flags & kDebugDisableDepthWrite) == 0u);
  const DWORD active_fvf = g_ffp_state.current_fvf;
  const bool marked_sky_draw = g_mark_next_draw_sky;
  g_mark_next_draw_sky = false;
  const bool current_sky_texture_draw = marked_sky_draw || CurrentDrawUsesSkyTexture();
  const bool detailed_telemetry = CollectDetailedTelemetry();
  uint64_t draw_order_serial = 0;
  if (detailed_telemetry) {
    draw_order_serial = ++g_draw_order_serial;
    TrackDrawOrder(draw_order_serial, active_fvf, current_sky_texture_draw);
    TrackFvf322ClassDraw(active_fvf);
    TrackSkinSuspiciousTexture(active_fvf, draw_order_serial);
    if (!g_draw_trace_scope.empty() && g_draw_trace_scope.find("TMObject") != std::string::npos) {
      g_static_object_draws += 1;
    }
  }

  if (active_fvf == 594u && ((g_debug_ffp_flags & kDebugTerrainDepthTestOff) != 0u)) {
    depth_test_enabled = false;
  }
  const bool legacy_depth_guard_enabled =
      ((g_debug_ffp_flags & kDebugEnableLegacyDepthWriteGuard) != 0u) &&
      ((g_debug_ffp_flags & kDebugDisableDepthWriteGuard) == 0u);
  if (legacy_depth_guard_enabled) {
    const bool skin_depth_guard =
        ActiveFvfIsSkin(active_fvf) &&
        ((g_debug_ffp_flags & kDebugGuardSkinDepthWrite) == 0u);
    bool guard_depth_for_fvf = skin_depth_guard;
    if ((g_debug_ffp_flags & kDebugDepthGuardOnly322) != 0u) guard_depth_for_fvf = (active_fvf == 322u);
    if ((g_debug_ffp_flags & kDebugDepthGuardOnly594) != 0u) guard_depth_for_fvf = (active_fvf == 594u);
    if (depth_write_enabled && guard_depth_for_fvf) {
      depth_write_enabled = false;
      g_depth_write_guard_forced_draws += 1;
    }
  }
  if (active_fvf == 322u) {
    const uint32_t fvf322_class = ClassifyFvf322Draw();
    const size_t class_index =
        std::min<size_t>(static_cast<size_t>(fvf322_class), g_fvf322_requested_depth_write_enabled_by_class.size() - 1u);
    if (detailed_telemetry) {
      if (depth_write_enabled) {
        g_fvf322_requested_depth_write_enabled += 1;
        g_fvf322_requested_depth_write_enabled_by_class[class_index] += 1;
      } else {
        g_fvf322_requested_depth_write_disabled += 1;
        g_fvf322_requested_depth_write_disabled_by_class[class_index] += 1;
      }
    }
    if (depth_write_enabled &&
        ((g_debug_ffp_flags & kDebugForceFvf322DepthWriteOff) != 0u)) {
      depth_write_enabled = false;
      g_fvf322_forced_depth_write_disabled += 1;
    }
    if (fvf322_class == kFvf322ClassSky) {
      depth_test_enabled = false;
    }
  }
  if (active_fvf == 324u && !depth_write_enabled) {
    depth_test_enabled = false;
  }
  if (detailed_telemetry) TrackDepthWriteFVF(active_fvf, depth_write_enabled);
  if (current_sky_texture_draw && ((g_debug_ffp_flags & kDebugSkipSkyDraw) != 0u)) {
    TrackSkyClipStats(gl_mode, vertices, indices);
    return true;
  }
  const bool replace_sky_with_screen_quad =
      current_sky_texture_draw &&
      active_fvf == 322u &&
      ((g_debug_ffp_flags & kDebugEnableSkyScreenQuad) != 0u);
  SetCapabilityCached(GL_DEPTH_TEST, depth_test_enabled && !replace_sky_with_screen_quad);
  SetDepthMaskCached((depth_write_enabled && !replace_sky_with_screen_quad) ? GL_TRUE : GL_FALSE);
  const bool blend_enabled =
      g_wasm_d3d9_state.blend_enabled && ((g_debug_ffp_flags & kDebugDisableBlend) == 0u);
  const bool effective_depth_test_enabled = depth_test_enabled && !replace_sky_with_screen_quad;
  const bool effective_depth_write_enabled = depth_write_enabled && !replace_sky_with_screen_quad;
  const bool effective_blend_enabled = blend_enabled && !marked_sky_draw && !replace_sky_with_screen_quad;
  if (marked_sky_draw || replace_sky_with_screen_quad) {
    SetCapabilityCached(GL_BLEND, false);
  } else if (blend_enabled) {
    SetCapabilityCached(GL_BLEND, true);
    ApplyBlendState();
  } else {
    SetCapabilityCached(GL_BLEND, false);
  }
  D3DMATRIX world_view{};
  D3DXMatrixMultiply(
      reinterpret_cast<D3DXMATRIX*>(&world_view),
      reinterpret_cast<const D3DXMATRIX*>(&g_ffp_state.world[0]),
      reinterpret_cast<const D3DXMATRIX*>(&g_ffp_state.view));
  const bool mirrored_world_view = IsMirroredMatrix3x3(world_view);
  const bool cull_active =
      !marked_sky_draw &&
      !replace_sky_with_screen_quad &&
      ((g_debug_ffp_flags & kDebugDisableCull) == 0u) &&
      (g_wasm_d3d9_state.cull_mode != D3DCULL_NONE);
  if (mirrored_world_view) {
    g_cull_mirror_worldview_draws += 1;
    if (cull_active) g_cull_frontface_flipped_draws += 1;
  }
  if (marked_sky_draw || replace_sky_with_screen_quad) glDisable(GL_CULL_FACE);
  else ApplyCullState(mirrored_world_view);

  const DWORD saved_stage0_color_op = StageStateValue(0, D3DTSS_COLOROP, D3DTOP_MODULATE);
  const DWORD saved_stage0_color_arg1 = StageStateValue(0, D3DTSS_COLORARG1, D3DTA_TEXTURE);
  const DWORD saved_stage0_color_arg2 = StageStateValue(0, D3DTSS_COLORARG2, D3DTA_DIFFUSE);
  const DWORD saved_stage0_alpha_op = StageStateValue(0, D3DTSS_ALPHAOP, D3DTOP_SELECTARG1);
  const DWORD saved_stage0_alpha_arg1 = StageStateValue(0, D3DTSS_ALPHAARG1, D3DTA_TEXTURE);
  if (marked_sky_draw) {
    g_ffp_state.tex_stage[0][D3DTSS_COLOROP] = D3DTOP_ADDSIGNED;
    g_ffp_state.tex_stage[0][D3DTSS_COLORARG1] = D3DTA_TEXTURE;
    g_ffp_state.tex_stage[0][D3DTSS_COLORARG2] = D3DTA_DIFFUSE;
    g_ffp_state.tex_stage[0][D3DTSS_ALPHAOP] = D3DTOP_SELECTARG1;
    g_ffp_state.tex_stage[0][D3DTSS_ALPHAARG1] = D3DTA_TEXTURE;
  }
  const DWORD stage0_color_op = marked_sky_draw ? D3DTOP_ADDSIGNED : saved_stage0_color_op;
  const DWORD stage0_alpha_op = marked_sky_draw ? D3DTOP_SELECTARG1 : saved_stage0_alpha_op;
  const bool sky_like_fvf322_draw =
      marked_sky_draw ||
      (active_fvf == 322u &&
       stage0_color_op == D3DTOP_ADDSIGNED &&
       g_wasm_d3d9_state.fog_enable == 0);

  const bool has_stage0_texture = BindTextureStage(0);
  const bool has_stage1_texture = BindTextureStage(1);
  if (stage0_color_op == D3DTOP_ADDSIGNED) {
    auto* stage0_texture = AsTexture(g_ffp_state.textures[0]);
    g_stage0_colorop8_draws += 1;
    g_stage0_colorop8_last_fvf = active_fvf;
    if (has_stage0_texture) g_stage0_colorop8_with_texture += 1;
    else g_stage0_colorop8_without_texture += 1;
    if (stage0_texture) {
      g_stage0_colorop8_last_width = stage0_texture->width;
      g_stage0_colorop8_last_height = stage0_texture->height;
      g_stage0_colorop8_last_path_len = static_cast<uint32_t>(stage0_texture->debug_source_path.size());
      if (stage0_texture->debug_source_path.empty()) g_stage0_colorop8_pathless_texture += 1;
    } else {
      g_stage0_colorop8_last_width = 0;
      g_stage0_colorop8_last_height = 0;
      g_stage0_colorop8_last_path_len = 0;
    }
  }
  if (detailed_telemetry) TrackSpecialTextureDraws(active_fvf);
  if (active_fvf == 530u) {
    const bool collect_fvf530_stats =
        ((g_debug_ffp_flags & kDebugCollectFVF530Stats) != 0u) ||
        ((g_debug_ffp_flags & kDebugEnableFVF530LargeBoundsSkip) != 0u);
    if (collect_fvf530_stats) TrackFVF530DrawStats(vertices, indices);
    else if (detailed_telemetry) TrackFVF530DrawSummary(vertices, indices);
    if (collect_fvf530_stats && ShouldSkipFVF530LargeBoundsDraw()) {
      g_fvf530_large_bounds_skip_draws += 1;
      RecordDrawTrace(
          gl_mode,
          vertices,
          indices,
          active_fvf,
          effective_depth_test_enabled,
          effective_depth_write_enabled,
          effective_blend_enabled,
          false,
          true,
          "fvf530-large-bounds");
      return true;
    }
  }
  if (detailed_telemetry && current_sky_texture_draw) TrackSkyClipStats(gl_mode, vertices, indices);
  if (marked_sky_draw) g_texture_draws_sky += 1;
  if (detailed_telemetry && active_fvf == 322u) {
    if (has_stage0_texture) g_fvf322_with_stage0_texture += 1;
    else g_fvf322_without_stage0_texture += 1;
  }
  SetUniform1iCached(g_ffp_program.uni_sampler0, 0);
  SetUniform1iCached(g_ffp_program.uni_sampler1, 1);
  ApplyFFPUniforms(has_stage0_texture, has_stage1_texture);
  if (marked_sky_draw) {
    g_ffp_state.tex_stage[0][D3DTSS_COLOROP] = saved_stage0_color_op;
    g_ffp_state.tex_stage[0][D3DTSS_COLORARG1] = saved_stage0_color_arg1;
    g_ffp_state.tex_stage[0][D3DTSS_COLORARG2] = saved_stage0_color_arg2;
    g_ffp_state.tex_stage[0][D3DTSS_ALPHAOP] = saved_stage0_alpha_op;
    g_ffp_state.tex_stage[0][D3DTSS_ALPHAARG1] = saved_stage0_alpha_arg1;
  }

  const bool alpha_test_enabled =
      ((g_debug_ffp_flags & kDebugDisableAlphaTest) == 0u) &&
      (g_wasm_d3d9_state.alpha_test_enable != 0) &&
      (g_wasm_d3d9_state.alpha_func != D3DCMP_ALWAYS);
  const bool optimized_alpha_to_coverage =
      g_optimized_world_target.active &&
      g_optimized_world_target.samples > 1 &&
      alpha_test_enabled &&
      !effective_blend_enabled;
  SetCapabilityCached(GL_SAMPLE_ALPHA_TO_COVERAGE, optimized_alpha_to_coverage);
  if (alpha_test_enabled) g_draw_alpha_test_enabled += 1;
  else g_draw_alpha_test_disabled += 1;
  if (blend_enabled) g_draw_blend_enabled += 1;
  if (!depth_test_enabled) g_draw_depth_test_disabled += 1;
  if (!depth_write_enabled) g_draw_depth_write_disabled += 1;

  const bool is_vegetation_alpha_mask =
      alpha_test_enabled &&
      (g_wasm_d3d9_state.alpha_ref >= 0x80u && g_wasm_d3d9_state.alpha_ref <= 0xFFu);
  const bool is_vegetation_alpha_blend =
      blend_enabled &&
      !alpha_test_enabled &&
      g_wasm_d3d9_state.src_blend == D3DBLEND_SRCALPHA &&
      g_wasm_d3d9_state.dst_blend == D3DBLEND_INVSRCALPHA &&
      !depth_write_enabled;
  if (is_vegetation_alpha_mask) g_draw_vegetation_alpha_mask += 1;
  if (is_vegetation_alpha_blend) g_draw_vegetation_alpha_blend += 1;
  if (is_vegetation_alpha_mask || is_vegetation_alpha_blend) g_draw_vegetation_total += 1;
  if (g_wasm_d3d9_state.lighting_enable != 0) g_draw_lighting_enabled += 1;
  if (g_wasm_d3d9_state.fog_enable != 0 && g_wasm_d3d9_state.fog_vertex_mode != D3DFOG_NONE) g_draw_fog_enabled += 1;
  // Skin mesh fog: vertex_mode is NONE but VS reg 6 carries fog constants
  if (g_wasm_d3d9_state.fog_enable != 0 &&
      g_wasm_d3d9_state.fog_vertex_mode == D3DFOG_NONE &&
      g_ffp_state.vertex_shader != nullptr &&
      ShaderConst(6u, 0u) >= 0.999f) g_fog_skin_draws += 1;
  if ((g_debug_ffp_flags & kDebugDisableCull) != 0u || g_wasm_d3d9_state.cull_mode == D3DCULL_NONE) g_draw_cull_none += 1;
  else if (g_wasm_d3d9_state.cull_mode == D3DCULL_CW) g_draw_cull_cw += 1;
  else g_draw_cull_ccw += 1;
  if (stage0_color_op == D3DTOP_SELECTARG1) g_draw_stage0_color_selectarg1 += 1;
  if (stage0_color_op == D3DTOP_MODULATE) g_draw_stage0_color_modulate += 1;
  if (stage0_alpha_op == D3DTOP_SELECTARG1) g_draw_stage0_alpha_selectarg1 += 1;
  if (stage0_alpha_op == D3DTOP_MODULATE) g_draw_stage0_alpha_modulate += 1;
  if (active_fvf == 594u) {
    const DWORD s1_co = StageStateValue(1, D3DTSS_COLOROP, D3DTOP_DISABLE);
    if (s1_co == D3DTOP_MODULATE) g_terrain_stage1_modulate_draws += 1;
    else if (s1_co == D3DTOP_MODULATE2X) g_terrain_stage1_modulate2x_draws += 1;
    else if (s1_co == D3DTOP_DISABLE) g_terrain_stage1_disable_draws += 1;
  }
  if (active_fvf == 322u) {
    const std::string path = ToLowerCopy(CurrentDrawTraceTexturePath(0));
    const bool path_has_lightmap = (path.find("lightmap") != std::string::npos);
    if (!path_has_lightmap &&
        g_wasm_d3d9_state.dst_blend == D3DBLEND_ONE &&
        g_wasm_d3d9_state.src_blend == D3DBLEND_SRCALPHA &&
        stage0_alpha_op == D3DTOP_SELECTARG1 &&
        stage0_color_op == D3DTOP_MODULATE &&
        !path.empty()) {
      g_fvf322_lightmap_heuristic_draws += 1;
    }
  }

  if (detailed_telemetry) TrackFieldVisualDraw(active_fvf, current_sky_texture_draw);

  if (active_fvf == 578u) {
    const DWORD stage1_color_op = StageStateValue(1, D3DTSS_COLOROP, D3DTOP_DISABLE);
    if (stage1_color_op == D3DTOP_DISABLE) g_draw_water_stage1_disable += 1;
    else if (stage1_color_op == D3DTOP_MODULATE) g_draw_water_stage1_modulate += 1;
    else if (stage1_color_op == D3DTOP_MODULATE2X) g_draw_water_stage1_modulate2x += 1;
    else if (stage1_color_op == D3DTOP_ADD) g_draw_water_stage1_add += 1;
    if (blend_enabled) g_draw_water_blend_enabled += 1;
    else g_draw_water_blend_disabled += 1;
    if (!depth_write_enabled) g_draw_water_depth_write_disabled += 1;
    if (g_wasm_d3d9_state.fog_enable == 0) g_draw_water_fog_disabled += 1;
  }

  GLenum draw_mode = gl_mode;
  const std::vector<uint32_t>* draw_indices = indices;
  const std::vector<FFPVertex>* draw_vertices = &vertices;
  std::vector<uint32_t> wireframe_indices;
  std::vector<FFPVertex> clip_w_vertices;
  std::vector<uint32_t> clip_w_indices;
  std::vector<FFPVertex> sky_screen_vertices;
  std::vector<uint32_t> sky_screen_indices;
  if (replace_sky_with_screen_quad) {
    BuildSkyScreenQuad(&sky_screen_vertices, &sky_screen_indices);
    draw_vertices = &sky_screen_vertices;
    draw_indices = &sky_screen_indices;
    draw_mode = GL_TRIANGLES;
  } else if (g_wasm_d3d9_state.fill_mode == D3DFILL_WIREFRAME && gl_mode == GL_TRIANGLES) {
    wireframe_indices = BuildWireframeTriangleListIndices(vertices.size(), indices);
    draw_indices = &wireframe_indices;
    draw_mode = GL_LINES;
    g_draw_wireframe += 1;
  }

  bool enable_clipw_reject = ((g_debug_ffp_flags & kDebugEnableClipWReject) != 0u);
  const bool allow_auto_clipw = ((g_debug_ffp_flags & kDebugDisableAutoClipWReject) == 0u);
  const bool auto_clipw_profile =
      (active_fvf == 322u ||
       active_fvf == 530u ||
       active_fvf == 578u ||
       active_fvf == 594u ||
       (active_fvf >= 4370u && active_fvf <= 4388u));
  if (!enable_clipw_reject && allow_auto_clipw && auto_clipw_profile) {
    enable_clipw_reject = true;
    if (active_fvf == 322u) g_fvf322_auto_clipw_draws += 1;
    if (active_fvf == 530u) g_fvf530_auto_clipw_draws += 1;
    if (active_fvf == 594u) g_fvf594_auto_clipw_draws += 1;
  }
  if (enable_clipw_reject &&
      (draw_mode == GL_TRIANGLES || draw_mode == GL_TRIANGLE_STRIP || draw_mode == GL_TRIANGLE_FAN)) {
    const bool force_clip_triangle_repair =
        current_sky_texture_draw ||
        active_fvf == 578u ||
        (active_fvf == 594u && wyd_optimized_view_enabled() != 0);
    if (BuildClipWClippedTriangles(
            draw_mode,
            *draw_vertices,
            draw_indices,
            &clip_w_vertices,
            &clip_w_indices,
            force_clip_triangle_repair)) {
      g_clip_w_reject_draws += 1;
      if (auto_clipw_profile) {
        if (active_fvf == 322u) g_fvf322_auto_clipw_reject_draws += 1;
        if (active_fvf == 530u) g_fvf530_auto_clipw_reject_draws += 1;
        if (active_fvf == 594u) g_fvf594_auto_clipw_reject_draws += 1;
      }
      if (clip_w_indices.empty() || clip_w_vertices.empty()) {
        if (detailed_telemetry) TrackClipWEmptySignature(active_fvf);
        RecordDrawTrace(
            draw_mode,
            *draw_vertices,
            draw_indices,
            active_fvf,
            effective_depth_test_enabled,
            effective_depth_write_enabled,
            effective_blend_enabled,
            alpha_test_enabled,
            true,
            "clipw-empty");
        return true;
      }
      draw_mode = GL_TRIANGLES;
      draw_vertices = &clip_w_vertices;
      draw_indices = &clip_w_indices;
    }
  }

  RecordDrawTrace(
      draw_mode,
      *draw_vertices,
      draw_indices,
      active_fvf,
      effective_depth_test_enabled,
      effective_depth_write_enabled,
      effective_blend_enabled,
      alpha_test_enabled,
      false,
      nullptr);

  glBufferData(
      GL_ARRAY_BUFFER,
      static_cast<GLsizeiptr>(draw_vertices->size() * sizeof(FFPVertex)),
      draw_vertices->data(),
      GL_STREAM_DRAW);

  if (!draw_indices || draw_indices->empty()) {
    glDrawArrays(draw_mode, 0, static_cast<GLsizei>(draw_vertices->size()));
    if ((g_debug_ffp_flags & kDebugTrackGlErrorsPerDraw) != 0u) {
      TrackGLErrorsPostDraw();
    }
    return true;
  }

  if (!g_ffp_program.index_buffer_bound) {
    glBindBuffer(
        GL_ELEMENT_ARRAY_BUFFER,
        g_ffp_program.ibo[g_ffp_program.dynamic_buffer_index]);
    g_ffp_program.index_buffer_bound = true;
  }
  if (g_wasm_d3d9_state.webgl2) {
    glBufferData(
        GL_ELEMENT_ARRAY_BUFFER,
        static_cast<GLsizeiptr>(draw_indices->size() * sizeof(uint32_t)),
        draw_indices->data(),
        GL_STREAM_DRAW);
    glDrawElements(draw_mode, static_cast<GLsizei>(draw_indices->size()), GL_UNSIGNED_INT, nullptr);
  } else {
    std::vector<uint16_t> short_indices;
    short_indices.reserve(draw_indices->size());
    for (uint32_t idx : *draw_indices) short_indices.push_back(static_cast<uint16_t>(std::min<uint32_t>(idx, 0xFFFFu)));
    glBufferData(
        GL_ELEMENT_ARRAY_BUFFER,
        static_cast<GLsizeiptr>(short_indices.size() * sizeof(uint16_t)),
        short_indices.data(),
        GL_STREAM_DRAW);
    glDrawElements(draw_mode, static_cast<GLsizei>(short_indices.size()), GL_UNSIGNED_SHORT, nullptr);
  }
  if ((g_debug_ffp_flags & kDebugTrackGlErrorsPerDraw) != 0u) {
    TrackGLErrorsPostDraw();
  }

  return true;
}

HRESULT BuildVerticesFromLinearStream(
    const uint8_t* src,
    UINT vertex_count,
    UINT stride,
    DWORD fvf,
    std::vector<FFPVertex>* out_vertices) {
  if (!src || !out_vertices || vertex_count == 0) return D3DERR_INVALIDCALL;
  if (stride == 0) return D3DERR_INVALIDCALL;

  D3DXMATRIX world_view{};
  D3DXMatrixMultiply(
      &world_view,
      reinterpret_cast<const D3DXMATRIX*>(&g_ffp_state.world[0]),
      reinterpret_cast<const D3DXMATRIX*>(&g_ffp_state.view));
  D3DXMATRIX wvp{};
  D3DXMatrixMultiply(&wvp, &world_view, reinterpret_cast<const D3DXMATRIX*>(&g_ffp_state.proj));
  const D3DXMATRIX normal_matrix = BuildInverseTranspose(world_view);

  out_vertices->clear();
  out_vertices->reserve(vertex_count);
  const bool has_xyzrhw = PositionHasRHW(fvf);
  bool forced_screen_like_draw = false;
  bool replay_fvf322_screenlike_draw = false;
  const bool suppress_fvf322_screenlike_replay =
      (fvf == 322u) && (CurrentDrawUsesEffectTexture() || CurrentDrawUsesSkyTexture());
  if (fvf == 322u &&
      !suppress_fvf322_screenlike_replay &&
      ((g_debug_ffp_flags & kDebugDisableFvf322ScreenlikeReplay) == 0u)) {
    UINT strict_screenlike_vertices = 0;
    UINT near_screenlike_vertices = 0;
    for (UINT i = 0; i < vertex_count; ++i) {
      const uint8_t* raw_vertex = src + static_cast<size_t>(i) * stride;
      if (IsFVF322ScreenlikeRawVertex(raw_vertex, stride)) strict_screenlike_vertices += 1;
      if (IsFVF322NearScreenlikeRawVertex(raw_vertex, stride)) near_screenlike_vertices += 1;
    }
    replay_fvf322_screenlike_draw = (strict_screenlike_vertices == vertex_count);
    if (!replay_fvf322_screenlike_draw) {
      // Startup UI quads often have one or two vertices nudged just outside the
      // viewport while still being authored in screen space. Accept those draws
      // when the batch is mostly strict screen-space and every vertex remains
      // near the viewport/depth range.
      const bool mostly_screenlike =
          (strict_screenlike_vertices * 4u) >= (vertex_count * 3u);
      const bool all_vertices_near_screenlike =
          (near_screenlike_vertices == vertex_count);
      replay_fvf322_screenlike_draw =
          mostly_screenlike && all_vertices_near_screenlike;
    }
  } else if (suppress_fvf322_screenlike_replay) {
    g_fvf322_screenlike_replay_suppressed += 1;
  }
  for (UINT i = 0; i < vertex_count; ++i) {
    FFPVertex v{};
    bool forced_screen_like = false;
    if (!DecodeVertexFromFVF(
            src + static_cast<size_t>(i) * stride,
            stride,
            fvf,
            world_view,
            normal_matrix,
            wvp,
            &v,
            &forced_screen_like,
            replay_fvf322_screenlike_draw)) {
      return D3DERR_INVALIDCALL;
    }
    if (forced_screen_like) forced_screen_like_draw = true;
    out_vertices->push_back(v);
    if (!has_xyzrhw) {
      g_fvf_3d_vertices_total += 1;
      const float safe_w = SafeClipW(v.w);
      const float ndc_x = v.x / safe_w;
      const float ndc_y = v.y / safe_w;
      const float ndc_z = v.z / safe_w;
      if (std::fabs(ndc_x) <= 1.25f &&
          std::fabs(ndc_y) <= 1.25f &&
          ndc_z >= -1.25f &&
          ndc_z <= 1.25f) {
        g_fvf_3d_vertices_in_clip += 1;
      }
    }
  }
  if (fvf == 322u && forced_screen_like_draw) g_fvf322_screenlike_draws += 1;
  if (fvf == 322u && replay_fvf322_screenlike_draw) g_fvf322_screenlike_replay_draws += 1;
  return S_OK;
}

uint32_t CompactNativeIdentity(const std::string& value) {
  if (value.empty()) return 0;
  const uint64_t hash = Fnv1a64(
      reinterpret_cast<const uint8_t*>(value.data()), value.size());
  return static_cast<uint32_t>(hash ^ (hash >> 32u));
}

bool EnsureNativeVertexBufferResident(DummyDirect3DVertexBuffer9* buffer) {
  if (!buffer || !OpenWydNativeRendererEnabled() || !EnsureWasmContext()) return false;
  if (buffer->native_gl_buffer != 0 &&
      buffer->native_uploaded_generation == buffer->native_generation) {
    return true;
  }
  GLint previous = 0;
  glGetIntegerv(GL_ARRAY_BUFFER_BINDING, &previous);
  if (buffer->native_gl_buffer == 0)
    glGenBuffers(1, &buffer->native_gl_buffer);
  glBindBuffer(GL_ARRAY_BUFFER, buffer->native_gl_buffer);
  glBufferData(
      GL_ARRAY_BUFFER,
      static_cast<GLsizeiptr>(buffer->data.size()),
      buffer->data.empty() ? nullptr : buffer->data.data(),
      (buffer->usage & D3DUSAGE_DYNAMIC) != 0u ? GL_DYNAMIC_DRAW : GL_STATIC_DRAW);
  glBindBuffer(GL_ARRAY_BUFFER, static_cast<GLuint>(previous));
  if (glGetError() != GL_NO_ERROR) return false;
  buffer->native_uploaded_generation = buffer->native_generation;
  ++g_native_buffer_uploads;
  g_native_buffer_upload_bytes += buffer->data.size();
  return true;
}

bool EnsureNativeIndexBufferResident(DummyDirect3DIndexBuffer9* buffer) {
  if (!buffer || !OpenWydNativeRendererEnabled() || !EnsureWasmContext()) return false;
  if (buffer->native_gl_buffer != 0 &&
      buffer->native_uploaded_generation == buffer->native_generation) {
    return true;
  }
  GLint previous = 0;
  glGetIntegerv(GL_ELEMENT_ARRAY_BUFFER_BINDING, &previous);
  if (buffer->native_gl_buffer == 0)
    glGenBuffers(1, &buffer->native_gl_buffer);
  glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, buffer->native_gl_buffer);
  glBufferData(
      GL_ELEMENT_ARRAY_BUFFER,
      static_cast<GLsizeiptr>(buffer->data.size()),
      buffer->data.empty() ? nullptr : buffer->data.data(),
      (buffer->usage & D3DUSAGE_DYNAMIC) != 0u ? GL_DYNAMIC_DRAW : GL_STATIC_DRAW);
  glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, static_cast<GLuint>(previous));
  if (glGetError() != GL_NO_ERROR) return false;
  buffer->native_uploaded_generation = buffer->native_generation;
  ++g_native_buffer_uploads;
  g_native_buffer_upload_bytes += buffer->data.size();
  return true;
}

WydRenderPass ResolveNativeRenderPass() {
  uint32_t texture_flags = 0;
  for (IDirect3DBaseTexture9* base : g_ffp_state.textures) {
    if (auto* texture = AsTexture(base))
      texture_flags |= texture->debug_category_flags;
  }
  if (OpenWydNativeRendererPass() == WydRenderPass::Ui)
    return (texture_flags & kTexCatFont) != 0u
        ? WydRenderPass::Text
        : WydRenderPass::Ui;
  if ((texture_flags & kTexCatSky) != 0u) return WydRenderPass::Sky;
  if ((texture_flags & kTexCatWater) != 0u) return WydRenderPass::Water;
  if ((texture_flags & kTexCatChar) != 0u) return WydRenderPass::Actor;
  if ((texture_flags & kTexCatEffect) != 0u || g_wasm_d3d9_state.blend_enabled)
    return WydRenderPass::Transparent;
  return OpenWydNativeRendererPass();
}

void RecordNativeRenderCommand(
    DummyDirect3DVertexBuffer9* vertex_buffer,
    DummyDirect3DIndexBuffer9* index_buffer,
    UINT vertex_stride,
    UINT first_index,
    UINT index_count,
    bool supported = false) {
  if (!OpenWydNativeRendererEnabled()) return;

  const bool vertex_resident =
      !vertex_buffer || EnsureNativeVertexBufferResident(vertex_buffer);
  const bool index_resident =
      !index_buffer || EnsureNativeIndexBufferResident(index_buffer);
  if (vertex_resident && index_resident && (vertex_buffer || index_buffer))
    ++g_native_resident_draws;

  WydRenderCommand command{};
  command.pass = ResolveNativeRenderPass();
  if (vertex_buffer) {
    command.geometry = vertex_buffer->native_geometry;
    command.geometryGeneration = vertex_buffer->native_generation;
  }
  if (index_buffer) {
    command.indexGeometry = index_buffer->native_geometry;
    command.indexGeneration = index_buffer->native_generation;
  }
  command.material.vertexShaderHash = g_active_vs_hash;
  command.material.pixelShaderHash = g_active_ps_hash;
  command.material.texture0 = static_cast<uint64_t>(
      reinterpret_cast<uintptr_t>(g_ffp_state.textures[0]));
  command.material.texture1 = static_cast<uint64_t>(
      reinterpret_cast<uintptr_t>(g_ffp_state.textures[1]));
  command.material.fvf = g_ffp_state.current_fvf
      ? g_ffp_state.current_fvf
      : (vertex_buffer ? vertex_buffer->fvf : 0u);
  command.material.blend =
      (g_wasm_d3d9_state.blend_enabled ? 1u : 0u) |
      ((g_wasm_d3d9_state.src_blend & 0x1Fu) << 1u) |
      ((g_wasm_d3d9_state.dst_blend & 0x1Fu) << 6u) |
      ((g_wasm_d3d9_state.blend_op & 0x7u) << 11u) |
      ((g_wasm_d3d9_state.alpha_test_enable ? 1u : 0u) << 14u);
  command.material.depth =
      (g_wasm_d3d9_state.z_enable ? 1u : 0u) |
      ((g_wasm_d3d9_state.z_write_enable ? 1u : 0u) << 1u) |
      ((g_wasm_d3d9_state.z_func & 0xFu) << 2u);
  command.material.raster =
      (g_wasm_d3d9_state.cull_mode & 0x7u) |
      ((g_wasm_d3d9_state.fill_mode & 0x7u) << 3u) |
      ((g_wasm_d3d9_state.lighting_enable ? 1u : 0u) << 6u) |
      ((g_wasm_d3d9_state.fog_enable ? 1u : 0u) << 7u);
  command.material.textureStages =
      (g_ffp_state.tex_stage[0][D3DTSS_COLOROP] & 0x1Fu) |
      ((g_ffp_state.tex_stage[0][D3DTSS_ALPHAOP] & 0x1Fu) << 5u) |
      ((g_ffp_state.tex_stage[1][D3DTSS_COLOROP] & 0x1Fu) << 10u) |
      ((g_ffp_state.tex_stage[1][D3DTSS_ALPHAOP] & 0x1Fu) << 15u);
  static_assert(sizeof(command.world) == sizeof(g_ffp_state.world[0]));
  std::memcpy(&command.world, &g_ffp_state.world[0], sizeof(command.world));
  std::memcpy(&command.view, &g_ffp_state.view, sizeof(command.view));
  std::memcpy(&command.projection, &g_ffp_state.proj, sizeof(command.projection));
  command.firstIndex = first_index;
  command.indexCount = index_count;
  command.vertexStride = vertex_stride;
  command.originalDrawSerial = static_cast<uint32_t>(g_ffp_state.draw_calls + 1u);
  command.sceneType = static_cast<uint32_t>(std::max(0, wyd_get_scene_type()));
  command.objectIdentity = CompactNativeIdentity(
      g_draw_trace_scope + std::string("\n") + g_draw_trace_label);
  OpenWydNativeRendererRecord(command, supported);
}

constexpr uint64_t kNativeSkinMesh1Hash = 0x1c5fbfa394385e90ull;
constexpr uint64_t kNativeSkinMesh2Hash = 0x851b469b88956e6aull;
constexpr uint64_t kNativeSkinMesh3Hash = 0x7502e7de3a0f9798ull;
constexpr uint64_t kNativeSkinMesh4Hash = 0xc73a19e04a083e83ull;
constexpr uint64_t kNativeSkinMesh5Hash = 0x64c1cfa12def9648ull;
constexpr uint64_t kNativeSkinMesh6Hash = 0xe5a5dfb6b216f392ull;
constexpr uint64_t kNativeSkinMesh7Hash = 0x2dd04e906789c060ull;
constexpr uint64_t kNativeSkinMesh8Hash = 0xecfd7d76250484cbull;

bool IsNativeActorShader(uint64_t hash) {
  return hash == kNativeSkinMesh1Hash ||
         hash == kNativeSkinMesh2Hash ||
         hash == kNativeSkinMesh3Hash ||
         hash == kNativeSkinMesh4Hash ||
         hash == kNativeSkinMesh5Hash ||
         hash == kNativeSkinMesh6Hash ||
         hash == kNativeSkinMesh7Hash ||
         hash == kNativeSkinMesh8Hash;
}

const D3DVERTEXELEMENT9* FindDeclarationElement(
    const DummyDirect3DVertexDeclaration9& declaration,
    BYTE usage,
    BYTE usage_index = 0) {
  for (const D3DVERTEXELEMENT9& element : declaration.elements) {
    if (IsDeclEnd(element)) break;
    if (element.Stream == 0 && element.Usage == usage &&
        element.UsageIndex == usage_index) {
      return &element;
    }
  }
  return nullptr;
}

bool EnsureNativeActorProgram() {
  if (g_native_actor_program.ready) return true;
  if (g_native_actor_program.failed || !g_wasm_d3d9_state.webgl2 ||
      !EnsureWasmContext()) {
    return false;
  }

  static const char* kVertex = R"GLSL(#version 300 es
precision highp float;
precision highp int;

layout(location = 0) in vec4 aPosition;
layout(location = 1) in vec4 aWeights;
layout(location = 2) in uvec4 aIndices;
layout(location = 3) in vec3 aNormal;
layout(location = 4) in vec2 aUV0;

layout(std140) uniform BoneBlock {
  vec4 uBones[240];
};

uniform vec4 uClipRows[4];
uniform vec4 uNormalRows[3];
uniform vec4 uC0;
uniform vec4 uLight;
uniform vec4 uFogParams;
uniform vec2 uViewportInv;
uniform int uInfluenceCount;
uniform int uPaletteSize;
uniform int uIndexSwizzle;
uniform int uSkinMeshVariant;

out highp vec2 vUV0;
out highp vec2 vUV1;
out highp vec3 vLightNormal;
out highp vec3 vViewDirection;
out highp float vFogFactor;

int safeBone(uint value) {
  return clamp(int(value), 0, max(uPaletteSize - 1, 0));
}

vec3 bonePosition(vec3 position, int bone) {
  int row = bone * 3;
  vec4 p = vec4(position, 1.0);
  return vec3(
      dot(p, uBones[row + 0]),
      dot(p, uBones[row + 1]),
      dot(p, uBones[row + 2]));
}

vec3 boneNormal(vec3 normal, int bone) {
  int row = bone * 3;
  return vec3(
      dot(normal, uBones[row + 0].xyz),
      dot(normal, uBones[row + 1].xyz),
      dot(normal, uBones[row + 2].xyz));
}

void main() {
  uvec4 indices = (uIndexSwizzle != 0) ? aIndices.zyxw : aIndices;
  vec4 weights = vec4(1.0, 0.0, 0.0, 0.0);
  if (uInfluenceCount == 2) {
    weights = vec4(aWeights.x, 1.0 - aWeights.x, 0.0, 0.0);
  } else if (uInfluenceCount == 3) {
    weights = vec4(aWeights.xy, 1.0 - aWeights.x - aWeights.y, 0.0);
  } else if (uInfluenceCount >= 4) {
    weights = vec4(aWeights.xyz,
        1.0 - aWeights.x - aWeights.y - aWeights.z);
  }

  vec3 cameraPosition = vec3(0.0);
  vec3 cameraNormal = vec3(0.0);
  for (int influence = 0; influence < 4; ++influence) {
    if (influence >= uInfluenceCount) break;
    float weight = weights[influence];
    if (abs(weight) <= 1.0e-7) continue;
    int bone = safeBone(indices[influence]);
    cameraPosition += bonePosition(aPosition.xyz, bone) * weight;
    cameraNormal += boneNormal(aNormal, bone) * weight;
  }
  if (dot(cameraNormal, cameraNormal) <= 1.0e-12)
    cameraNormal = vec3(0.0, 0.0, 1.0);
  else
    cameraNormal = normalize(cameraNormal);

  vec4 cameraPoint = vec4(cameraPosition, 1.0);
  vec4 clip = vec4(
      dot(cameraPoint, uClipRows[0]),
      dot(cameraPoint, uClipRows[1]),
      dot(cameraPoint, uClipRows[2]),
      dot(cameraPoint, uClipRows[3]));
  clip.x += clip.w * uViewportInv.x;
  clip.y -= clip.w * uViewportInv.y;
  clip.z = 2.0 * clip.z - clip.w;
  gl_Position = clip;

  vec3 lightingNormal = cameraNormal;
  if (uInfluenceCount > 1) {
    lightingNormal = normalize(vec3(
        dot(cameraNormal, uNormalRows[0].xyz),
        dot(cameraNormal, uNormalRows[1].xyz),
        dot(cameraNormal, uNormalRows[2].xyz)));
  }
  vLightNormal = lightingNormal;
  // Bone matrices in the official skin shaders already include the view
  // transform, so cameraPosition is in view space and the eye is at origin.
  // Keep this as a varying so the optimized fragment path can evaluate the
  // official material's specular response per pixel instead of discarding it.
  vViewDirection = normalize(-cameraPosition);
  vUV0 = aUV0;
  float generatedOffset = (uSkinMeshVariant == 1) ? uC0.y : uC0.z;
  vUV1 = vec2(cameraNormal.x + generatedOffset,
              cameraPosition.y + generatedOffset);
  vFogFactor = min(uFogParams.x,
      max((uFogParams.y - cameraPosition.z) * uFogParams.z,
          uFogParams.w));
}
)GLSL";

  static const char* kFragment = R"GLSL(#version 300 es
precision highp float;
precision highp int;

uniform sampler2D uSampler0;
uniform sampler2D uSampler1;
uniform int uUseTexture0;
uniform int uUseTexture1;
uniform int uColorOp0;
uniform int uColorArg10;
uniform int uColorArg20;
uniform int uAlphaOp0;
uniform int uAlphaArg10;
uniform int uAlphaArg20;
uniform int uColorOp1;
uniform int uColorArg11;
uniform int uColorArg21;
uniform int uAlphaOp1;
uniform int uAlphaArg11;
uniform int uAlphaArg21;
uniform vec4 uTextureFactor;
uniform vec4 uLight;
uniform vec4 uAmbient;
uniform vec4 uDiffuse;
uniform vec4 uMaterialSpecular;
uniform float uMaterialPower;
uniform int uAlphaTestEnable;
uniform float uAlphaRef;
uniform int uAlphaFunc;
uniform vec4 uFogColor;
uniform int uFogEnable;
uniform int uAdditiveBright;
uniform int uLinearColor;
uniform int uSkinMeshVariant;

in highp vec2 vUV0;
in highp vec2 vUV1;
in highp vec3 vLightNormal;
in highp vec3 vViewDirection;
in highp float vFogFactor;
layout(location = 0) out vec4 outColor;

vec4 resolveArg(int arg, vec4 texel, vec4 diffuse, vec4 currentColor) {
  int source = arg & 15;
  vec4 value = diffuse;
  if (source == 2) value = texel;
  else if (source == 1) value = currentColor;
  else if (source == 3) value = uTextureFactor;
  if ((arg & 16) != 0) value = vec4(1.0) - value;
  if ((arg & 32) != 0) value = value.aaaa;
  return value;
}

vec4 applyColorOp(
    int op, vec4 a1, vec4 a2, vec4 currentColor, vec4 diffuse, vec4 texel) {
  if (op == 1) return currentColor;
  if (op == 2) return a1;
  if (op == 3) return a2;
  if (op == 4) return a1 * a2;
  if (op == 5) return min(a1 * a2 * 2.0, vec4(1.0));
  if (op == 6) return min(a1 * a2 * 4.0, vec4(1.0));
  if (op == 7) return min(a1 + a2, vec4(1.0));
  if (op == 8) return clamp(a1 + a2 - vec4(0.5), 0.0, 1.0);
  if (op == 9) return clamp((a1 + a2 - vec4(0.5)) * 2.0, 0.0, 1.0);
  if (op == 10) return clamp(a1 - a2, 0.0, 1.0);
  if (op == 11) return min(a1 + a2 * (vec4(1.0) - a1), vec4(1.0));
  if (op == 12) return a1 * diffuse.a + a2 * (1.0 - diffuse.a);
  if (op == 13) return a1 * texel.a + a2 * (1.0 - texel.a);
  if (op == 14) return a1 * uTextureFactor.a + a2 * (1.0 - uTextureFactor.a);
  if (op == 15) return min(a1 + a2 * (1.0 - texel.a), vec4(1.0));
  if (op == 16) return a1 * currentColor.a + a2 * (1.0 - currentColor.a);
  if (op == 18) return vec4(min(a1.rgb * a1.a + a2.rgb, vec3(1.0)), currentColor.a);
  if (op == 19) return vec4(min(a1.rgb + a2.rgb * a1.a, vec3(1.0)), currentColor.a);
  if (op == 20) return vec4(min((vec3(1.0) - a1.aaa) * a2.rgb + a1.rgb, vec3(1.0)), currentColor.a);
  if (op == 21) return vec4(min((vec3(1.0) - a1.rgb) * a2.rgb + a1.aaa, vec3(1.0)), currentColor.a);
  if (op == 24) {
    float value = clamp(dot((a1.rgb - vec3(0.5)) * 2.0,
                            (a2.rgb - vec3(0.5)) * 2.0), 0.0, 1.0);
    return vec4(value, value, value, currentColor.a);
  }
  return a1 * a2;
}

float applyAlphaOp(
    int op, float a1, float a2, float currentA, float diffuseA, float texA) {
  if (op == 1) return currentA;
  if (op == 2) return a1;
  if (op == 3) return a2;
  if (op == 4) return a1 * a2;
  if (op == 5) return min(a1 * a2 * 2.0, 1.0);
  if (op == 6) return min(a1 * a2 * 4.0, 1.0);
  if (op == 7) return min(a1 + a2, 1.0);
  if (op == 8) return clamp(a1 + a2 - 0.5, 0.0, 1.0);
  if (op == 9) return clamp((a1 + a2 - 0.5) * 2.0, 0.0, 1.0);
  if (op == 10) return clamp(a1 - a2, 0.0, 1.0);
  if (op == 11) return min(a1 + a2 * (1.0 - a1), 1.0);
  if (op == 12) return a1 * diffuseA + a2 * (1.0 - diffuseA);
  if (op == 13) return a1 * texA + a2 * (1.0 - texA);
  if (op == 14) return a1 * uTextureFactor.a + a2 * (1.0 - uTextureFactor.a);
  if (op == 15) return min(a1 + a2 * (1.0 - texA), 1.0);
  if (op == 16) return a1 * currentA + a2 * (1.0 - currentA);
  return a1 * a2;
}

bool alphaTestPass(float alpha, float reference, int functionValue) {
  if (functionValue == 1) return false;
  if (functionValue == 2) return alpha < reference;
  if (functionValue == 3) return abs(alpha - reference) < (1.0 / 255.0);
  if (functionValue == 4) return alpha <= reference;
  if (functionValue == 5) return alpha > reference;
  if (functionValue == 6) return abs(alpha - reference) >= (1.0 / 255.0);
  if (functionValue == 7) return alpha >= reference;
  return true;
}

vec3 srgbToLinear(vec3 value) {
  bvec3 lower = lessThanEqual(value, vec3(0.04045));
  vec3 low = value / 12.92;
  vec3 high = pow((value + 0.055) / 1.055, vec3(2.4));
  return mix(high, low, vec3(lower));
}

vec3 linearToSrgb(vec3 value) {
  value = max(value, vec3(0.0));
  bvec3 lower = lessThanEqual(value, vec3(0.0031308));
  vec3 low = value * 12.92;
  vec3 high = 1.055 * pow(value, vec3(1.0 / 2.4)) - 0.055;
  return mix(high, low, vec3(lower));
}

void main() {
  vec3 surfaceNormal = normalize(vLightNormal);
  vec3 lightDirection = normalize(uLight.xyz);
  float ndotl = max(dot(surfaceNormal, lightDirection), 0.0);
  // skinmesh5 belongs to the original vegetation family. Its vs_1_1
  // bytecode emits c7+c8 instead of applying the directional N.L term.
  float lightScale = uSkinMeshVariant >= 5 ? 1.0 : ndotl;
  vec4 diffuse = uAmbient + uDiffuse * lightScale;
  if (uAdditiveBright != 0) diffuse.a = 1.0;

  vec4 texel0 = (uUseTexture0 != 0)
      ? texture(uSampler0, vUV0) : vec4(0.0, 0.0, 0.0, 1.0);
  vec4 texel1 = (uUseTexture1 != 0)
      ? texture(uSampler1, vUV1) : vec4(0.0, 0.0, 0.0, 1.0);
  vec3 fogColor = uFogColor.rgb;
  if (uLinearColor != 0) {
    diffuse.rgb = srgbToLinear(clamp(diffuse.rgb, 0.0, 1.0));
    texel0.rgb = srgbToLinear(texel0.rgb);
    texel1.rgb = srgbToLinear(texel1.rgb);
    fogColor = srgbToLinear(fogColor);
  }
  vec4 current = diffuse;

  if (uColorOp0 != 1) {
    vec4 a1 = resolveArg(uColorArg10, texel0, diffuse, current);
    vec4 a2 = resolveArg(uColorArg20, texel0, diffuse, current);
    current.rgb = applyColorOp(uColorOp0, a1, a2, current, diffuse, texel0).rgb;
  }
  if (uAlphaOp0 != 1) {
    vec4 a1 = resolveArg(uAlphaArg10, texel0, diffuse, current);
    vec4 a2 = resolveArg(uAlphaArg20, texel0, diffuse, current);
    current.a = applyAlphaOp(
        uAlphaOp0, a1.a, a2.a, current.a, diffuse.a, texel0.a);
  }
  if (uColorOp1 != 1) {
    vec4 a1 = resolveArg(uColorArg11, texel1, diffuse, current);
    vec4 a2 = resolveArg(uColorArg21, texel1, diffuse, current);
    current.rgb = applyColorOp(uColorOp1, a1, a2, current, diffuse, texel1).rgb;
  }
  // D3D9 disables the complete texture stage when COLOROP is DISABLE;
  // ALPHAOP must not keep consuming a stale stage-1 texture by itself.
  if (uColorOp1 != 1 && uAlphaOp1 != 1) {
    vec4 a1 = resolveArg(uAlphaArg11, texel1, diffuse, current);
    vec4 a2 = resolveArg(uAlphaArg21, texel1, diffuse, current);
    current.a = applyAlphaOp(
        uAlphaOp1, a1.a, a2.a, current.a, diffuse.a, texel1.a);
  }

  // The DX9 skin shaders only carried diffuse/ambient lighting in vertex
  // colors even though TMSkinMesh supplies a Specular material.  Preserve all
  // authored inputs, but evaluate a restrained Blinn-Phong highlight per
  // fragment in Optimized.  Transparent effects and skinmesh5 vegetation keep
  // their exact additive/alpha behavior and do not receive this enhancement.
  if (uLinearColor != 0 && uSkinMeshVariant < 5) {
    vec3 viewDirection = normalize(vViewDirection);
    vec3 halfDirection = normalize(lightDirection + viewDirection);
    float authoredPower = uMaterialPower > 0.5 ? uMaterialPower : 28.0;
    float highlight = pow(max(dot(surfaceNormal, halfDirection), 0.0),
                          clamp(authoredPower, 4.0, 96.0));
    vec3 specularColor = srgbToLinear(clamp(uMaterialSpecular.rgb, 0.0, 1.0));
    // Keep the energy deliberately below the old fixed-function diffuse
    // contribution.  This is enough to reveal curved armor at 4K without the
    // plastic rim bands produced by an unmasked Fresnel term.
    current.rgb += specularColor * (highlight * 0.055);
  }

  current = clamp(current, 0.0, 1.0);
  if (uAlphaTestEnable != 0 &&
      !alphaTestPass(current.a, uAlphaRef, uAlphaFunc)) discard;
  if (uFogEnable != 0)
    current.rgb = mix(fogColor, current.rgb, clamp(vFogFactor, 0.0, 1.0));
  if (uLinearColor != 0) current.rgb = linearToSrgb(current.rgb);
  outColor = current;
}
)GLSL";

  GLuint vertex = glCreateShader(GL_VERTEX_SHADER);
  GLuint fragment = glCreateShader(GL_FRAGMENT_SHADER);
  const bool vertex_compiled = CompileShader(vertex, kVertex);
  const bool fragment_compiled = CompileShader(fragment, kFragment);
  if (!vertex_compiled || !fragment_compiled) {
    GLsizei length = 0;
    glGetShaderInfoLog(
        vertex_compiled ? fragment : vertex,
        sizeof(g_native_actor_error) - 1,
        &length,
        g_native_actor_error);
    if (vertex) glDeleteShader(vertex);
    if (fragment) glDeleteShader(fragment);
    g_native_actor_program.failed = true;
    return false;
  }

  GLuint program = glCreateProgram();
  glAttachShader(program, vertex);
  glAttachShader(program, fragment);
  glLinkProgram(program);
  glDeleteShader(vertex);
  glDeleteShader(fragment);
  GLint linked = GL_FALSE;
  glGetProgramiv(program, GL_LINK_STATUS, &linked);
  if (linked != GL_TRUE) {
    char log[2048]{};
    GLsizei length = 0;
    glGetProgramInfoLog(program, sizeof(log) - 1, &length, log);
    std::snprintf(g_native_actor_error, sizeof(g_native_actor_error), "%s", log);
    std::fprintf(stderr, "[WASM Native Actor] program link failed: %s\n", log);
    glDeleteProgram(program);
    g_native_actor_program.failed = true;
    return false;
  }

  GLuint bone_block = glGetUniformBlockIndex(program, "BoneBlock");
  if (bone_block == GL_INVALID_INDEX) {
    std::snprintf(
        g_native_actor_error,
        sizeof(g_native_actor_error),
        "BoneBlock was optimized out");
    std::fprintf(stderr, "[WASM Native Actor] BoneBlock was optimized out\n");
    glDeleteProgram(program);
    g_native_actor_program.failed = true;
    return false;
  }
  glUniformBlockBinding(program, bone_block, 0);
  glGenBuffers(1, &g_native_actor_program.bone_ubo);
  glBindBuffer(GL_UNIFORM_BUFFER, g_native_actor_program.bone_ubo);
  glBufferData(GL_UNIFORM_BUFFER, 240 * 4 * sizeof(float), nullptr, GL_DYNAMIC_DRAW);
  glBindBufferBase(GL_UNIFORM_BUFFER, 0, g_native_actor_program.bone_ubo);
  glBindBuffer(GL_UNIFORM_BUFFER, 0);

  g_native_actor_program.program = program;
#define NATIVE_ACTOR_UNIFORM(field, name) \
  g_native_actor_program.field = glGetUniformLocation(program, name)
  NATIVE_ACTOR_UNIFORM(uni_clip_rows, "uClipRows[0]");
  NATIVE_ACTOR_UNIFORM(uni_normal_rows, "uNormalRows[0]");
  NATIVE_ACTOR_UNIFORM(uni_c0, "uC0");
  NATIVE_ACTOR_UNIFORM(uni_light, "uLight");
  NATIVE_ACTOR_UNIFORM(uni_fog_params, "uFogParams");
  NATIVE_ACTOR_UNIFORM(uni_ambient, "uAmbient");
  NATIVE_ACTOR_UNIFORM(uni_diffuse, "uDiffuse");
  NATIVE_ACTOR_UNIFORM(uni_material_specular, "uMaterialSpecular");
  NATIVE_ACTOR_UNIFORM(uni_material_power, "uMaterialPower");
  NATIVE_ACTOR_UNIFORM(uni_viewport_inv, "uViewportInv");
  NATIVE_ACTOR_UNIFORM(uni_influence_count, "uInfluenceCount");
  NATIVE_ACTOR_UNIFORM(uni_palette_size, "uPaletteSize");
  NATIVE_ACTOR_UNIFORM(uni_index_swizzle, "uIndexSwizzle");
  NATIVE_ACTOR_UNIFORM(uni_skinmesh_variant, "uSkinMeshVariant");
  NATIVE_ACTOR_UNIFORM(uni_sampler0, "uSampler0");
  NATIVE_ACTOR_UNIFORM(uni_sampler1, "uSampler1");
  NATIVE_ACTOR_UNIFORM(uni_use_texture0, "uUseTexture0");
  NATIVE_ACTOR_UNIFORM(uni_use_texture1, "uUseTexture1");
  NATIVE_ACTOR_UNIFORM(uni_color_op0, "uColorOp0");
  NATIVE_ACTOR_UNIFORM(uni_color_arg10, "uColorArg10");
  NATIVE_ACTOR_UNIFORM(uni_color_arg20, "uColorArg20");
  NATIVE_ACTOR_UNIFORM(uni_alpha_op0, "uAlphaOp0");
  NATIVE_ACTOR_UNIFORM(uni_alpha_arg10, "uAlphaArg10");
  NATIVE_ACTOR_UNIFORM(uni_alpha_arg20, "uAlphaArg20");
  NATIVE_ACTOR_UNIFORM(uni_color_op1, "uColorOp1");
  NATIVE_ACTOR_UNIFORM(uni_color_arg11, "uColorArg11");
  NATIVE_ACTOR_UNIFORM(uni_color_arg21, "uColorArg21");
  NATIVE_ACTOR_UNIFORM(uni_alpha_op1, "uAlphaOp1");
  NATIVE_ACTOR_UNIFORM(uni_alpha_arg11, "uAlphaArg11");
  NATIVE_ACTOR_UNIFORM(uni_alpha_arg21, "uAlphaArg21");
  NATIVE_ACTOR_UNIFORM(uni_texture_factor, "uTextureFactor");
  NATIVE_ACTOR_UNIFORM(uni_alpha_test_enable, "uAlphaTestEnable");
  NATIVE_ACTOR_UNIFORM(uni_alpha_ref, "uAlphaRef");
  NATIVE_ACTOR_UNIFORM(uni_alpha_func, "uAlphaFunc");
  NATIVE_ACTOR_UNIFORM(uni_fog_color, "uFogColor");
  NATIVE_ACTOR_UNIFORM(uni_fog_enable, "uFogEnable");
  NATIVE_ACTOR_UNIFORM(uni_additive_bright, "uAdditiveBright");
  NATIVE_ACTOR_UNIFORM(uni_linear_color, "uLinearColor");
#undef NATIVE_ACTOR_UNIFORM
  g_native_actor_program.ready = true;
  return glGetError() == GL_NO_ERROR;
}

bool ConfigureNativeActorAttributes(
    const DummyDirect3DVertexDeclaration9& declaration,
    UINT stride,
    size_t base_offset,
    int* influence_count,
    int* index_swizzle) {
  if (!influence_count || !index_swizzle || stride == 0) return false;
  const D3DVERTEXELEMENT9* position =
      FindDeclarationElement(declaration, kDeclUsagePosition);
  const D3DVERTEXELEMENT9* weights =
      FindDeclarationElement(declaration, kDeclUsageBlendWeight);
  const D3DVERTEXELEMENT9* indices =
      FindDeclarationElement(declaration, kDeclUsageBlendIndices);
  const D3DVERTEXELEMENT9* normal =
      FindDeclarationElement(declaration, kDeclUsageNormal);
  const D3DVERTEXELEMENT9* uv0 =
      FindDeclarationElement(declaration, kDeclUsageTexCoord, 0);
  if (!position || position->Type != kDeclTypeFloat3 ||
      !indices || (indices->Type != kDeclTypeD3DColor &&
                   indices->Type != kDeclTypeUByte4) ||
      !normal || normal->Type != kDeclTypeFloat3 || !uv0 ||
      (uv0->Type != kDeclTypeFloat1 && uv0->Type != kDeclTypeFloat2)) {
    return false;
  }
  for (const D3DVERTEXELEMENT9* element : {position, indices, normal, uv0}) {
    if (static_cast<size_t>(element->Offset) + VertexDeclTypeSize(element->Type) >
        stride) {
      return false;
    }
  }
  if (weights &&
      (static_cast<size_t>(weights->Offset) + VertexDeclTypeSize(weights->Type) >
       stride)) {
    return false;
  }

  for (GLuint attribute = 0; attribute <= 6; ++attribute)
    glDisableVertexAttribArray(attribute);

  const auto pointer_offset = [base_offset](WORD offset) {
    return reinterpret_cast<const void*>(base_offset + static_cast<size_t>(offset));
  };
  glEnableVertexAttribArray(0);
  glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, stride, pointer_offset(position->Offset));

  *influence_count = static_cast<int>(BlendInfluenceCountFromDeclaration(declaration));
  if (weights) {
    GLint components = 0;
    if (weights->Type == kDeclTypeFloat1) components = 1;
    else if (weights->Type == kDeclTypeFloat2) components = 2;
    else if (weights->Type == kDeclTypeFloat3) components = 3;
    else if (weights->Type == kDeclTypeFloat4) components = 4;
    if (components == 0) return false;
    glEnableVertexAttribArray(1);
    glVertexAttribPointer(1, components, GL_FLOAT, GL_FALSE, stride,
                          pointer_offset(weights->Offset));
  } else {
    glVertexAttrib4f(1, 0.0f, 0.0f, 0.0f, 0.0f);
    *influence_count = 1;
  }

  glEnableVertexAttribArray(2);
  glVertexAttribIPointer(2, 4, GL_UNSIGNED_BYTE, stride,
                         pointer_offset(indices->Offset));
  *index_swizzle = indices->Type == kDeclTypeUByte4 ? 1 : 0;

  glEnableVertexAttribArray(3);
  glVertexAttribPointer(3, 3, GL_FLOAT, GL_FALSE, stride,
                        pointer_offset(normal->Offset));
  glEnableVertexAttribArray(4);
  glVertexAttribPointer(4, uv0->Type == kDeclTypeFloat1 ? 1 : 2, GL_FLOAT,
                        GL_FALSE, stride, pointer_offset(uv0->Offset));
  return glGetError() == GL_NO_ERROR;
}

bool TryDrawNativeActor(
    D3DPRIMITIVETYPE primitive_type,
    INT base_vertex_index,
    UINT start_index,
    UINT primitive_count,
    DummyDirect3DVertexBuffer9* vertex_buffer,
    DummyDirect3DIndexBuffer9* index_buffer,
    const DummyDirect3DVertexDeclaration9& declaration) {
  if (!OpenWydNativeRendererEnabled() || !IsNativeActorShader(g_active_vs_hash))
    return false;
  if (g_active_ps_hash != 0 || !vertex_buffer || !index_buffer) {
    g_native_actor_failure_reason = 1;
    return false;
  }
  if (!EnsureNativeActorProgram()) {
    g_native_actor_failure_reason = 2;
    return false;
  }
  if (!EnsureNativeVertexBufferResident(vertex_buffer) ||
      !EnsureNativeIndexBufferResident(index_buffer)) {
    g_native_actor_failure_reason = 3;
    return false;
  }

  const UINT stride = g_ffp_state.stream0_stride;
  const UINT index_count = PrimitiveToVertexCount(primitive_type, primitive_count);
  if (stride == 0 || index_count == 0) {
    g_native_actor_failure_reason = 4;
    return false;
  }
  const size_t index_size =
      index_buffer->format == D3DFMT_INDEX32 ? sizeof(uint32_t) : sizeof(uint16_t);
  const size_t index_offset = static_cast<size_t>(start_index) * index_size;
  if (index_offset + static_cast<size_t>(index_count) * index_size >
      index_buffer->data.size()) {
    g_native_actor_failure_reason = 5;
    return false;
  }
  const int64_t signed_vertex_offset =
      static_cast<int64_t>(g_ffp_state.stream0_offset) +
      static_cast<int64_t>(base_vertex_index) * static_cast<int64_t>(stride);
  if (signed_vertex_offset < 0 ||
      static_cast<uint64_t>(signed_vertex_offset) >= vertex_buffer->data.size()) {
    g_native_actor_failure_reason = 6;
    return false;
  }

  glUseProgram(g_native_actor_program.program);
  glBindBuffer(GL_ARRAY_BUFFER, vertex_buffer->native_gl_buffer);
  glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, index_buffer->native_gl_buffer);
  int influence_count = 1;
  int index_swizzle = 0;
  if (!ConfigureNativeActorAttributes(
          declaration, stride, static_cast<size_t>(signed_vertex_offset),
          &influence_count, &index_swizzle)) {
    g_native_actor_failure_reason = 7;
    g_ffp_program.program_bound = false;
    g_ffp_program.vertex_input_bound = false;
    g_ffp_program.index_buffer_bound = false;
    return false;
  }

  glBindBuffer(GL_UNIFORM_BUFFER, g_native_actor_program.bone_ubo);
  glBufferSubData(
      GL_UNIFORM_BUFFER, 0, 240 * 4 * sizeof(float),
      g_ffp_state.vertex_shader_constants.data() + 9 * 4);
  glBindBufferBase(GL_UNIFORM_BUFFER, 0, g_native_actor_program.bone_ubo);
  glBindBuffer(GL_UNIFORM_BUFFER, 0);

  glUniform4fv(g_native_actor_program.uni_clip_rows, 4,
               g_ffp_state.vertex_shader_constants.data() + 2 * 4);
  glUniform4fv(g_native_actor_program.uni_normal_rows, 3,
               g_ffp_state.vertex_shader_constants.data() + 92 * 4);
  glUniform4fv(g_native_actor_program.uni_c0, 1,
               g_ffp_state.vertex_shader_constants.data() + 0 * 4);
  glUniform4fv(g_native_actor_program.uni_light, 1,
               g_ffp_state.vertex_shader_constants.data() + 1 * 4);
  glUniform4fv(g_native_actor_program.uni_fog_params, 1,
               g_ffp_state.vertex_shader_constants.data() + 6 * 4);
  glUniform4fv(g_native_actor_program.uni_ambient, 1,
               g_ffp_state.vertex_shader_constants.data() + 7 * 4);
  glUniform4fv(g_native_actor_program.uni_diffuse, 1,
               g_ffp_state.vertex_shader_constants.data() + 8 * 4);
  glUniform4f(
      g_native_actor_program.uni_material_specular,
      g_wasm_d3d9_state.material.Specular.r,
      g_wasm_d3d9_state.material.Specular.g,
      g_wasm_d3d9_state.material.Specular.b,
      g_wasm_d3d9_state.material.Specular.a);
  glUniform1f(
      g_native_actor_program.uni_material_power,
      g_wasm_d3d9_state.material.Power);
  glUniform2f(
      g_native_actor_program.uni_viewport_inv,
      1.0f / static_cast<float>(std::max<DWORD>(1, g_wasm_d3d9_state.viewport.Width)),
      1.0f / static_cast<float>(std::max<DWORD>(1, g_wasm_d3d9_state.viewport.Height)));
  glUniform1i(g_native_actor_program.uni_influence_count, influence_count);
  glUniform1i(g_native_actor_program.uni_palette_size,
              static_cast<GLint>(EstimateSkinPaletteSizeFromConstants()));
  glUniform1i(g_native_actor_program.uni_index_swizzle, index_swizzle);
  int skinmesh_variant = 4;
  if (g_active_vs_hash == kNativeSkinMesh1Hash) skinmesh_variant = 1;
  else if (g_active_vs_hash == kNativeSkinMesh2Hash) skinmesh_variant = 2;
  else if (g_active_vs_hash == kNativeSkinMesh3Hash) skinmesh_variant = 3;
  else if (g_active_vs_hash == kNativeSkinMesh5Hash) skinmesh_variant = 5;
  else if (g_active_vs_hash == kNativeSkinMesh6Hash) skinmesh_variant = 6;
  else if (g_active_vs_hash == kNativeSkinMesh7Hash) skinmesh_variant = 7;
  else if (g_active_vs_hash == kNativeSkinMesh8Hash) skinmesh_variant = 8;
  glUniform1i(g_native_actor_program.uni_skinmesh_variant, skinmesh_variant);

  const bool has_texture0 = BindTextureStage(0);
  const bool has_texture1 = BindTextureStage(1);
  glUniform1i(g_native_actor_program.uni_sampler0, 0);
  glUniform1i(g_native_actor_program.uni_sampler1, 1);
  glUniform1i(g_native_actor_program.uni_use_texture0, has_texture0 ? 1 : 0);
  glUniform1i(g_native_actor_program.uni_use_texture1, has_texture1 ? 1 : 0);
#define SET_NATIVE_STAGE_UNIFORM(field, stage, type, fallback) \
  glUniform1i(g_native_actor_program.field, \
              static_cast<GLint>(StageStateValue(stage, type, fallback)))
  SET_NATIVE_STAGE_UNIFORM(uni_color_op0, 0, D3DTSS_COLOROP, D3DTOP_MODULATE);
  SET_NATIVE_STAGE_UNIFORM(uni_color_arg10, 0, D3DTSS_COLORARG1, D3DTA_TEXTURE);
  SET_NATIVE_STAGE_UNIFORM(uni_color_arg20, 0, D3DTSS_COLORARG2, D3DTA_DIFFUSE);
  SET_NATIVE_STAGE_UNIFORM(uni_alpha_op0, 0, D3DTSS_ALPHAOP, D3DTOP_SELECTARG1);
  SET_NATIVE_STAGE_UNIFORM(uni_alpha_arg10, 0, D3DTSS_ALPHAARG1, D3DTA_TEXTURE);
  SET_NATIVE_STAGE_UNIFORM(uni_alpha_arg20, 0, D3DTSS_ALPHAARG2, D3DTA_DIFFUSE);
  SET_NATIVE_STAGE_UNIFORM(uni_color_op1, 1, D3DTSS_COLOROP, D3DTOP_DISABLE);
  SET_NATIVE_STAGE_UNIFORM(uni_color_arg11, 1, D3DTSS_COLORARG1, D3DTA_TEXTURE);
  SET_NATIVE_STAGE_UNIFORM(uni_color_arg21, 1, D3DTSS_COLORARG2, D3DTA_CURRENT);
  SET_NATIVE_STAGE_UNIFORM(uni_alpha_op1, 1, D3DTSS_ALPHAOP, D3DTOP_DISABLE);
  SET_NATIVE_STAGE_UNIFORM(uni_alpha_arg11, 1, D3DTSS_ALPHAARG1, D3DTA_TEXTURE);
  SET_NATIVE_STAGE_UNIFORM(uni_alpha_arg21, 1, D3DTSS_ALPHAARG2, D3DTA_CURRENT);
#undef SET_NATIVE_STAGE_UNIFORM

  const D3DCOLORVALUE texture_factor =
      ColorValueFromARGB(g_wasm_d3d9_state.texture_factor);
  const D3DCOLORVALUE fog_color =
      ColorValueFromARGB(g_wasm_d3d9_state.fog_color);
  glUniform4f(g_native_actor_program.uni_texture_factor,
              texture_factor.r, texture_factor.g, texture_factor.b,
              texture_factor.a);
  glUniform4f(g_native_actor_program.uni_fog_color,
              fog_color.r, fog_color.g, fog_color.b, fog_color.a);
  const bool alpha_test_enabled =
      ((g_debug_ffp_flags & kDebugDisableAlphaTest) == 0u) &&
      g_wasm_d3d9_state.alpha_test_enable != 0u &&
      g_wasm_d3d9_state.alpha_func != D3DCMP_ALWAYS;
  glUniform1i(g_native_actor_program.uni_alpha_test_enable,
              alpha_test_enabled ? 1 : 0);
  glUniform1f(g_native_actor_program.uni_alpha_ref,
              static_cast<float>(g_wasm_d3d9_state.alpha_ref & 0xFFu) / 255.0f);
  glUniform1i(g_native_actor_program.uni_alpha_func,
              static_cast<GLint>(g_wasm_d3d9_state.alpha_func));
  glUniform1i(g_native_actor_program.uni_fog_enable,
              g_wasm_d3d9_state.fog_enable != 0u ? 1 : 0);
  const bool additive_bright =
      g_wasm_d3d9_state.blend_enabled &&
      g_wasm_d3d9_state.src_blend == D3DBLEND_SRCALPHA &&
      g_wasm_d3d9_state.dst_blend == D3DBLEND_ONE;
  glUniform1i(g_native_actor_program.uni_additive_bright,
              additive_bright ? 1 : 0);
  // Opaque actor materials are authored as sRGB albedo.  The optimized path
  // performs lighting and fog in linear space, then explicitly encodes the
  // result.  Blended glow/effect draws retain their original color math.
  glUniform1i(g_native_actor_program.uni_linear_color,
              g_wasm_d3d9_state.blend_enabled ? 0 : 1);

  const bool depth_test_enabled =
      g_wasm_d3d9_state.z_enable &&
      ((g_debug_ffp_flags & kDebugDisableDepthTest) == 0u);
  const bool depth_write_enabled =
      g_wasm_d3d9_state.z_write_enable &&
      ((g_debug_ffp_flags & kDebugDisableDepthWrite) == 0u);
  SetCapabilityCached(GL_DEPTH_TEST, depth_test_enabled);
  SetDepthFuncCached(DepthFuncFromD3D(g_wasm_d3d9_state.z_func));
  SetDepthMaskCached(depth_write_enabled ? GL_TRUE : GL_FALSE);
  const bool blend_enabled =
      g_wasm_d3d9_state.blend_enabled &&
      ((g_debug_ffp_flags & kDebugDisableBlend) == 0u);
  SetCapabilityCached(GL_BLEND, blend_enabled);
  if (blend_enabled) ApplyBlendState();
  D3DMATRIX world_view{};
  D3DXMatrixMultiply(
      reinterpret_cast<D3DXMATRIX*>(&world_view),
      reinterpret_cast<const D3DXMATRIX*>(&g_ffp_state.world[0]),
      reinterpret_cast<const D3DXMATRIX*>(&g_ffp_state.view));
  if ((g_debug_ffp_flags & kDebugDisableCull) != 0u)
    SetCapabilityCached(GL_CULL_FACE, false);
  else
    ApplyCullState(IsMirroredMatrix3x3(
        *reinterpret_cast<const D3DMATRIX*>(&world_view)));
  const bool alpha_to_coverage =
      g_optimized_world_target.active &&
      g_optimized_world_target.samples > 1 && alpha_test_enabled && !blend_enabled;
  SetCapabilityCached(GL_SAMPLE_ALPHA_TO_COVERAGE, alpha_to_coverage);

  glDrawElements(
      PrimitiveToGL(primitive_type), static_cast<GLsizei>(index_count),
      index_buffer->format == D3DFMT_INDEX32 ? GL_UNSIGNED_INT : GL_UNSIGNED_SHORT,
      reinterpret_cast<const void*>(index_offset));
  const GLenum draw_error = glGetError();
  g_native_actor_failure_reason = draw_error == GL_NO_ERROR ? 0u : 8u;

  // Both renderers share a context.  The native draw changed bindings behind
  // the bridge's cache, so its next draw must restore its own program/input.
  g_ffp_program.program_bound = false;
  g_ffp_program.vertex_input_bound = false;
  g_ffp_program.index_buffer_bound = false;
  return draw_error == GL_NO_ERROR;
}

bool EnsureNativeTerrainProgram() {
  if (g_native_terrain_program.ready) return true;
  if (g_native_terrain_program.failed || !g_wasm_d3d9_state.webgl2 ||
      !EnsureWasmContext()) {
    return false;
  }

  static const char* kVertex = R"GLSL(#version 300 es
precision highp float;

layout(location = 0) in vec3 aPosition;
layout(location = 1) in vec3 aNormal;
layout(location = 2) in vec4 aColorBGRA;
layout(location = 3) in vec2 aUV0;
layout(location = 4) in vec2 aUV1;

uniform mat4 uWorldView;
uniform mat4 uWorldViewNormal;
uniform mat4 uWvp;
uniform vec2 uViewportInv;

out highp vec3 vViewPosition;
out highp vec3 vViewNormal;
out highp vec2 vUV0;
out highp vec2 vUV1;
out highp vec4 vVertexColor;

void main() {
  vec4 local = vec4(aPosition, 1.0);
  vec4 clip = uWvp * local;
  clip.x += clip.w * uViewportInv.x;
  clip.y -= clip.w * uViewportInv.y;
  clip.z = 2.0 * clip.z - clip.w;
  gl_Position = clip;
  vViewPosition = (uWorldView * local).xyz;
  vViewNormal = normalize((uWorldViewNormal * vec4(aNormal, 0.0)).xyz);
  vUV0 = aUV0;
  vUV1 = aUV1;
  // D3DCOLOR is stored little-endian as BGRA in the raw vertex stream.
  vVertexColor = aColorBGRA.bgra;
}
)GLSL";

  static const char* kFragment = R"GLSL(#version 300 es
precision highp float;
precision highp int;

uniform sampler2D uSampler0;
uniform sampler2D uSampler1;
uniform int uUseTexture0;
uniform int uUseTexture1;
uniform int uColorOp0;
uniform int uColorOp1;
uniform int uLightingEnable;
uniform vec4 uGlobalAmbient;
uniform vec4 uMaterialDiffuse;
uniform vec4 uMaterialAmbient;
uniform vec4 uMaterialEmissive;
uniform int uDiffuseSource;
uniform int uAmbientSource;
uniform int uEmissiveSource;
uniform int uLightCount;
uniform int uLightType[8];
uniform vec3 uLightPosition[8];
uniform vec3 uLightDirection[8];
uniform vec4 uLightDiffuse[8];
uniform vec4 uLightAmbient[8];
uniform float uLightRange[8];
uniform vec3 uLightAttenuation[8];
uniform vec4 uLightSpot[8];
uniform int uFogEnable;
uniform int uFogMode;
uniform float uFogStart;
uniform float uFogEnd;
uniform float uFogDensity;
uniform int uRangeFogEnable;
uniform vec4 uFogColor;
uniform int uAlphaTestEnable;
uniform float uAlphaRef;
uniform int uAlphaFunc;
uniform int uLinearColor;

in highp vec3 vViewPosition;
in highp vec3 vViewNormal;
in highp vec2 vUV0;
in highp vec2 vUV1;
in highp vec4 vVertexColor;
layout(location = 0) out vec4 outColor;

vec4 materialSource(int source, vec4 materialValue) {
  return source == 0 ? materialValue : vVertexColor;
}

bool alphaTestPass(float alpha, float reference, int functionValue) {
  if (functionValue == 1) return false;
  if (functionValue == 2) return alpha < reference;
  if (functionValue == 3) return abs(alpha - reference) < (1.0 / 255.0);
  if (functionValue == 4) return alpha <= reference;
  if (functionValue == 5) return alpha > reference;
  if (functionValue == 6) return abs(alpha - reference) >= (1.0 / 255.0);
  if (functionValue == 7) return alpha >= reference;
  return true;
}

float fogFactor() {
  if (uFogEnable == 0 || uFogMode == 0) return 1.0;
  float distanceValue = uRangeFogEnable != 0
      ? length(vViewPosition) : abs(vViewPosition.z);
  if (uFogMode == 3) {
    float denominator = max(abs(uFogEnd - uFogStart), 1.0e-6);
    return clamp((uFogEnd - distanceValue) / denominator, 0.0, 1.0);
  }
  if (uFogMode == 1)
    return clamp(exp(-max(uFogDensity, 0.0) * distanceValue), 0.0, 1.0);
  float densityDistance = max(uFogDensity, 0.0) * distanceValue;
  return clamp(exp(-(densityDistance * densityDistance)), 0.0, 1.0);
}

vec3 srgbToLinear(vec3 value) {
  bvec3 lower = lessThanEqual(value, vec3(0.04045));
  return mix(pow((value + 0.055) / 1.055, vec3(2.4)), value / 12.92,
             vec3(lower));
}

vec3 linearToSrgb(vec3 value) {
  value = max(value, vec3(0.0));
  bvec3 lower = lessThanEqual(value, vec3(0.0031308));
  return mix(1.055 * pow(value, vec3(1.0 / 2.4)) - 0.055,
             value * 12.92, vec3(lower));
}

void main() {
  vec4 diffuseMaterial = materialSource(uDiffuseSource, uMaterialDiffuse);
  vec4 ambientMaterial = materialSource(uAmbientSource, uMaterialAmbient);
  vec4 emissiveMaterial = materialSource(uEmissiveSource, uMaterialEmissive);
  vec4 lit = vVertexColor;
  if (uLightingEnable != 0 && uLightCount > 0) {
    vec3 normalValue = normalize(vViewNormal);
    lit.rgb = emissiveMaterial.rgb +
        ambientMaterial.rgb * uGlobalAmbient.rgb;
    for (int index = 0; index < 8; ++index) {
      if (index >= uLightCount) break;
      vec3 toLight = uLightDirection[index];
      float attenuation = 1.0;
      if (uLightType[index] != 3) {
        toLight = uLightPosition[index] - vViewPosition;
        float distanceValue = length(toLight);
        if (uLightRange[index] > 0.0 && distanceValue > uLightRange[index])
          continue;
        toLight = distanceValue > 1.0e-6
            ? toLight / distanceValue : vec3(0.0, 0.0, 1.0);
        vec3 attenuationTerms = uLightAttenuation[index];
        float denominator = attenuationTerms.x +
            attenuationTerms.y * distanceValue +
            attenuationTerms.z * distanceValue * distanceValue;
        if (denominator > 1.0e-6) attenuation = 1.0 / denominator;
        if (uLightType[index] == 2) {
          float cosRho = dot(normalize(uLightDirection[index]), -toLight);
          float cosTheta = uLightSpot[index].x;
          float cosPhi = uLightSpot[index].y;
          float spotFactor = 1.0;
          if (cosRho < cosPhi) spotFactor = 0.0;
          else if (cosRho < cosTheta)
            spotFactor = pow(
                clamp((cosRho - cosPhi) /
                      max(cosTheta - cosPhi, 1.0e-6), 0.0, 1.0),
                uLightSpot[index].z);
          attenuation *= spotFactor;
        }
      }
      float ndotl = max(dot(normalValue, normalize(toLight)), 0.0);
      lit.rgb += ambientMaterial.rgb * uLightAmbient[index].rgb;
      lit.rgb += diffuseMaterial.rgb * uLightDiffuse[index].rgb *
          ndotl * attenuation;
    }
    lit.a = diffuseMaterial.a > 0.0 ? diffuseMaterial.a : vVertexColor.a;
  }

  vec4 texel0 = uUseTexture0 != 0
      ? texture(uSampler0, vUV0) : vec4(1.0);
  vec4 texel1 = uUseTexture1 != 0
      ? texture(uSampler1, vUV1) : vec4(1.0);
  vec3 fogColor = uFogColor.rgb;
  if (uLinearColor != 0) {
    lit.rgb = srgbToLinear(clamp(lit.rgb, 0.0, 1.0));
    texel0.rgb = srgbToLinear(texel0.rgb);
    texel1.rgb = srgbToLinear(texel1.rgb);
    fogColor = srgbToLinear(fogColor);
  }

  vec4 current = lit * texel0;
  if (uColorOp0 == 5) current.rgb = min(current.rgb * 2.0, vec3(1.0));
  if (uUseTexture1 != 0 && uColorOp1 != 1) {
    if (uColorOp1 == 2) current.rgb = texel1.rgb;
    else if (uColorOp1 == 5) current.rgb = min(current.rgb * texel1.rgb * 2.0, vec3(1.0));
    else if (uColorOp1 == 7) current.rgb = min(current.rgb + texel1.rgb, vec3(1.0));
    else if (uColorOp1 == 11) current.rgb = min(
        current.rgb + texel1.rgb * (vec3(1.0) - current.rgb), vec3(1.0));
    else current.rgb *= texel1.rgb;
  }
  current = clamp(current, 0.0, 1.0);
  if (uAlphaTestEnable != 0 &&
      !alphaTestPass(current.a, uAlphaRef, uAlphaFunc)) discard;
  if (uFogEnable != 0)
    current.rgb = mix(fogColor, current.rgb, fogFactor());
  if (uLinearColor != 0) current.rgb = linearToSrgb(current.rgb);
  outColor = current;
}
)GLSL";

  GLuint vertex = glCreateShader(GL_VERTEX_SHADER);
  GLuint fragment = glCreateShader(GL_FRAGMENT_SHADER);
  if (!CompileShader(vertex, kVertex) || !CompileShader(fragment, kFragment)) {
    if (vertex) glDeleteShader(vertex);
    if (fragment) glDeleteShader(fragment);
    g_native_terrain_program.failed = true;
    return false;
  }
  GLuint program = glCreateProgram();
  glAttachShader(program, vertex);
  glAttachShader(program, fragment);
  glLinkProgram(program);
  glDeleteShader(vertex);
  glDeleteShader(fragment);
  GLint linked = GL_FALSE;
  glGetProgramiv(program, GL_LINK_STATUS, &linked);
  if (linked != GL_TRUE) {
    char log[2048]{};
    GLsizei length = 0;
    glGetProgramInfoLog(program, sizeof(log) - 1, &length, log);
    std::fprintf(stderr, "[WASM Native Terrain] program link failed: %s\n", log);
    glDeleteProgram(program);
    g_native_terrain_program.failed = true;
    return false;
  }

  g_native_terrain_program.program = program;
  glGenBuffers(static_cast<GLsizei>(g_native_terrain_program.vbo.size()),
               g_native_terrain_program.vbo.data());
#define NATIVE_TERRAIN_UNIFORM(field, name) \
  g_native_terrain_program.field = glGetUniformLocation(program, name)
  NATIVE_TERRAIN_UNIFORM(uni_world_view, "uWorldView");
  NATIVE_TERRAIN_UNIFORM(uni_world_view_normal, "uWorldViewNormal");
  NATIVE_TERRAIN_UNIFORM(uni_wvp, "uWvp");
  NATIVE_TERRAIN_UNIFORM(uni_viewport_inv, "uViewportInv");
  NATIVE_TERRAIN_UNIFORM(uni_sampler0, "uSampler0");
  NATIVE_TERRAIN_UNIFORM(uni_sampler1, "uSampler1");
  NATIVE_TERRAIN_UNIFORM(uni_use_texture0, "uUseTexture0");
  NATIVE_TERRAIN_UNIFORM(uni_use_texture1, "uUseTexture1");
  NATIVE_TERRAIN_UNIFORM(uni_color_op0, "uColorOp0");
  NATIVE_TERRAIN_UNIFORM(uni_color_op1, "uColorOp1");
  NATIVE_TERRAIN_UNIFORM(uni_lighting_enable, "uLightingEnable");
  NATIVE_TERRAIN_UNIFORM(uni_global_ambient, "uGlobalAmbient");
  NATIVE_TERRAIN_UNIFORM(uni_material_diffuse, "uMaterialDiffuse");
  NATIVE_TERRAIN_UNIFORM(uni_material_ambient, "uMaterialAmbient");
  NATIVE_TERRAIN_UNIFORM(uni_material_emissive, "uMaterialEmissive");
  NATIVE_TERRAIN_UNIFORM(uni_diffuse_source, "uDiffuseSource");
  NATIVE_TERRAIN_UNIFORM(uni_ambient_source, "uAmbientSource");
  NATIVE_TERRAIN_UNIFORM(uni_emissive_source, "uEmissiveSource");
  NATIVE_TERRAIN_UNIFORM(uni_light_count, "uLightCount");
  NATIVE_TERRAIN_UNIFORM(uni_light_type, "uLightType[0]");
  NATIVE_TERRAIN_UNIFORM(uni_light_position, "uLightPosition[0]");
  NATIVE_TERRAIN_UNIFORM(uni_light_direction, "uLightDirection[0]");
  NATIVE_TERRAIN_UNIFORM(uni_light_diffuse, "uLightDiffuse[0]");
  NATIVE_TERRAIN_UNIFORM(uni_light_ambient, "uLightAmbient[0]");
  NATIVE_TERRAIN_UNIFORM(uni_light_range, "uLightRange[0]");
  NATIVE_TERRAIN_UNIFORM(uni_light_attenuation, "uLightAttenuation[0]");
  NATIVE_TERRAIN_UNIFORM(uni_light_spot, "uLightSpot[0]");
  NATIVE_TERRAIN_UNIFORM(uni_fog_enable, "uFogEnable");
  NATIVE_TERRAIN_UNIFORM(uni_fog_mode, "uFogMode");
  NATIVE_TERRAIN_UNIFORM(uni_fog_start, "uFogStart");
  NATIVE_TERRAIN_UNIFORM(uni_fog_end, "uFogEnd");
  NATIVE_TERRAIN_UNIFORM(uni_fog_density, "uFogDensity");
  NATIVE_TERRAIN_UNIFORM(uni_range_fog_enable, "uRangeFogEnable");
  NATIVE_TERRAIN_UNIFORM(uni_fog_color, "uFogColor");
  NATIVE_TERRAIN_UNIFORM(uni_alpha_test_enable, "uAlphaTestEnable");
  NATIVE_TERRAIN_UNIFORM(uni_alpha_ref, "uAlphaRef");
  NATIVE_TERRAIN_UNIFORM(uni_alpha_func, "uAlphaFunc");
  NATIVE_TERRAIN_UNIFORM(uni_linear_color, "uLinearColor");
#undef NATIVE_TERRAIN_UNIFORM
  g_native_terrain_program.ready = true;
  return glGetError() == GL_NO_ERROR;
}

bool TryDrawNativeTerrainUP(
    D3DPRIMITIVETYPE primitive_type,
    UINT vertex_count,
    const void* vertex_data,
    UINT stride,
    DWORD fvf) {
  if (!OpenWydNativeRendererEnabled() || primitive_type != D3DPT_TRIANGLESTRIP ||
      vertex_count != 4u || !vertex_data || stride != 44u || fvf != 594u ||
      g_active_vs_hash != 0 || g_active_ps_hash != 0 ||
      !EnsureNativeTerrainProgram()) {
    return false;
  }

  const DWORD color_op0 = StageStateValue(
      0, D3DTSS_COLOROP, D3DTOP_MODULATE);
  const DWORD color_arg10 = StageStateValue(
      0, D3DTSS_COLORARG1, D3DTA_TEXTURE);
  const DWORD color_arg20 = StageStateValue(
      0, D3DTSS_COLORARG2, D3DTA_DIFFUSE);
  const DWORD color_op1 = StageStateValue(
      1, D3DTSS_COLOROP, D3DTOP_DISABLE);
  const DWORD color_source10 = color_arg10 & 0xFu;
  const DWORD color_source20 = color_arg20 & 0xFu;
  const bool stage0_modulates_texture_and_diffuse =
      (color_source10 == D3DTA_TEXTURE &&
       (color_source20 == D3DTA_DIFFUSE || color_source20 == D3DTA_CURRENT)) ||
      (color_source20 == D3DTA_TEXTURE &&
       (color_source10 == D3DTA_DIFFUSE || color_source10 == D3DTA_CURRENT));
  if (color_op0 != D3DTOP_MODULATE ||
      !stage0_modulates_texture_and_diffuse ||
      (color_op1 != D3DTOP_DISABLE && color_op1 != D3DTOP_SELECTARG1 &&
       color_op1 != D3DTOP_MODULATE && color_op1 != D3DTOP_MODULATE2X &&
       color_op1 != D3DTOP_ADD)) {
    return false;
  }

  std::array<GLint, 8> light_types{};
  std::array<float, 8 * 3> light_positions{};
  std::array<float, 8 * 3> light_directions{};
  std::array<float, 8 * 4> light_diffuse{};
  std::array<float, 8 * 4> light_ambient{};
  std::array<float, 8> light_ranges{};
  std::array<float, 8 * 3> light_attenuation{};
  std::array<float, 8 * 4> light_spot{};
  int light_count = 0;
  UpdateDirectionalLightViewCache();
  for (size_t index = 0; index < g_wasm_d3d9_state.lights.size(); ++index) {
    if (!g_wasm_d3d9_state.light_enabled[index]) continue;
    const D3DLIGHT9& light = g_wasm_d3d9_state.lights[index];
    light_types[light_count] = static_cast<GLint>(light.Type);
    const D3DXVECTOR3 view_position = TransformPositionToView(light.Position);
    light_positions[light_count * 3 + 0] = view_position.x;
    light_positions[light_count * 3 + 1] = view_position.y;
    light_positions[light_count * 3 + 2] = view_position.z;
    const D3DXVECTOR3 direction = light.Type == D3DLIGHT_DIRECTIONAL
        ? g_directional_to_light_view[index]
        : Normalize3(TransformDirectionToView(light.Direction));
    light_directions[light_count * 3 + 0] = direction.x;
    light_directions[light_count * 3 + 1] = direction.y;
    light_directions[light_count * 3 + 2] = direction.z;
    const D3DCOLORVALUE colors[2]{light.Diffuse, light.Ambient};
    std::array<float, 8 * 4>* destinations[2]{
        &light_diffuse, &light_ambient};
    for (int kind = 0; kind < 2; ++kind) {
      (*destinations[kind])[light_count * 4 + 0] = colors[kind].r;
      (*destinations[kind])[light_count * 4 + 1] = colors[kind].g;
      (*destinations[kind])[light_count * 4 + 2] = colors[kind].b;
      (*destinations[kind])[light_count * 4 + 3] = colors[kind].a;
    }
    light_ranges[light_count] = light.Range;
    light_attenuation[light_count * 3 + 0] = light.Attenuation0;
    light_attenuation[light_count * 3 + 1] = light.Attenuation1;
    light_attenuation[light_count * 3 + 2] = light.Attenuation2;
    light_spot[light_count * 4 + 0] = std::cos(light.Theta * 0.5f);
    light_spot[light_count * 4 + 1] = std::cos(light.Phi * 0.5f);
    light_spot[light_count * 4 + 2] = light.Falloff;
    ++light_count;
  }

  D3DXMATRIX world_view{};
  D3DXMATRIX wvp{};
  D3DXMatrixMultiply(&world_view,
      reinterpret_cast<const D3DXMATRIX*>(&g_ffp_state.world[0]),
      reinterpret_cast<const D3DXMATRIX*>(&g_ffp_state.view));
  D3DXMatrixMultiply(&wvp, &world_view,
      reinterpret_cast<const D3DXMATRIX*>(&g_ffp_state.proj));
  const D3DXMATRIX world_view_normal = BuildInverseTranspose(world_view);

  WasmNativeTerrainProgram& terrain = g_native_terrain_program;
  glUseProgram(terrain.program);
  terrain.ring_index = (terrain.ring_index + 1u) % terrain.vbo.size();
  const GLuint vbo = terrain.vbo[terrain.ring_index];
  const GLsizeiptr byte_count =
      static_cast<GLsizeiptr>(vertex_count) * static_cast<GLsizeiptr>(stride);
  glBindBuffer(GL_ARRAY_BUFFER, vbo);
  if (terrain.capacities[terrain.ring_index] < byte_count) {
    glBufferData(GL_ARRAY_BUFFER, byte_count, nullptr, GL_STREAM_DRAW);
    terrain.capacities[terrain.ring_index] = byte_count;
  }
  glBufferSubData(GL_ARRAY_BUFFER, 0, byte_count, vertex_data);
  glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, 0);
  const auto offset = [](uintptr_t value) {
    return reinterpret_cast<const void*>(value);
  };
  glEnableVertexAttribArray(0);
  glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, stride, offset(0));
  glEnableVertexAttribArray(1);
  glVertexAttribPointer(1, 3, GL_FLOAT, GL_FALSE, stride, offset(12));
  glEnableVertexAttribArray(2);
  glVertexAttribPointer(2, 4, GL_UNSIGNED_BYTE, GL_TRUE, stride, offset(24));
  glEnableVertexAttribArray(3);
  glVertexAttribPointer(3, 2, GL_FLOAT, GL_FALSE, stride, offset(28));
  glEnableVertexAttribArray(4);
  glVertexAttribPointer(4, 2, GL_FLOAT, GL_FALSE, stride, offset(36));

  glUniformMatrix4fv(terrain.uni_world_view, 1, GL_FALSE, &world_view._11);
  glUniformMatrix4fv(
      terrain.uni_world_view_normal, 1, GL_FALSE, &world_view_normal._11);
  glUniformMatrix4fv(terrain.uni_wvp, 1, GL_FALSE, &wvp._11);
  glUniform2f(terrain.uni_viewport_inv,
      1.0f / static_cast<float>(std::max<DWORD>(1, g_wasm_d3d9_state.viewport.Width)),
      1.0f / static_cast<float>(std::max<DWORD>(1, g_wasm_d3d9_state.viewport.Height)));

  const bool has_texture0 = BindTextureStage(0);
  const bool has_texture1 = BindTextureStage(1);
  glUniform1i(terrain.uni_sampler0, 0);
  glUniform1i(terrain.uni_sampler1, 1);
  glUniform1i(terrain.uni_use_texture0, has_texture0 ? 1 : 0);
  glUniform1i(terrain.uni_use_texture1, has_texture1 ? 1 : 0);
  glUniform1i(terrain.uni_color_op1, static_cast<GLint>(color_op1));
  glUniform1i(terrain.uni_lighting_enable,
              g_wasm_d3d9_state.lighting_enable != 0u ? 1 : 0);

  const D3DCOLORVALUE global_ambient =
      ColorValueFromARGB(g_wasm_d3d9_state.ambient);
  const D3DMATERIAL9& material = g_wasm_d3d9_state.material;
  const auto set_color = [](GLint location, const D3DCOLORVALUE& value) {
    glUniform4f(location, value.r, value.g, value.b, value.a);
  };
  set_color(terrain.uni_global_ambient, global_ambient);
  set_color(terrain.uni_material_diffuse, material.Diffuse);
  set_color(terrain.uni_material_ambient, material.Ambient);
  set_color(terrain.uni_material_emissive, material.Emissive);
  glUniform1i(terrain.uni_diffuse_source,
              static_cast<GLint>(g_wasm_d3d9_state.diffuse_material_source));
  glUniform1i(terrain.uni_ambient_source,
              static_cast<GLint>(g_wasm_d3d9_state.ambient_material_source));
  glUniform1i(terrain.uni_emissive_source,
              static_cast<GLint>(g_wasm_d3d9_state.emissive_material_source));
  glUniform1i(terrain.uni_light_count, light_count);
  if (light_count > 0) {
    glUniform1iv(terrain.uni_light_type, light_count, light_types.data());
    glUniform3fv(terrain.uni_light_position, light_count,
                 light_positions.data());
    glUniform3fv(terrain.uni_light_direction, light_count,
                 light_directions.data());
    glUniform4fv(terrain.uni_light_diffuse, light_count,
                 light_diffuse.data());
    glUniform4fv(terrain.uni_light_ambient, light_count,
                 light_ambient.data());
    glUniform1fv(terrain.uni_light_range, light_count, light_ranges.data());
    glUniform3fv(terrain.uni_light_attenuation, light_count,
                 light_attenuation.data());
    glUniform4fv(terrain.uni_light_spot, light_count, light_spot.data());
  }

  const bool fog_enabled =
      ((g_debug_ffp_flags & kDebugDisableFog) == 0u) &&
      g_wasm_d3d9_state.fog_enable != 0u &&
      g_wasm_d3d9_state.fog_vertex_mode != D3DFOG_NONE;
  const D3DCOLORVALUE fog_color =
      ColorValueFromARGB(g_wasm_d3d9_state.fog_color);
  glUniform1i(terrain.uni_fog_enable, fog_enabled ? 1 : 0);
  glUniform1i(terrain.uni_fog_mode,
              static_cast<GLint>(g_wasm_d3d9_state.fog_vertex_mode));
  glUniform1f(terrain.uni_fog_start, g_wasm_d3d9_state.fog_start);
  glUniform1f(terrain.uni_fog_end, g_wasm_d3d9_state.fog_end);
  glUniform1f(terrain.uni_fog_density, g_wasm_d3d9_state.fog_density);
  glUniform1i(terrain.uni_range_fog_enable,
              g_wasm_d3d9_state.range_fog_enable != 0u ? 1 : 0);
  set_color(terrain.uni_fog_color, fog_color);
  const bool alpha_test_enabled =
      ((g_debug_ffp_flags & kDebugDisableAlphaTest) == 0u) &&
      g_wasm_d3d9_state.alpha_test_enable != 0u &&
      g_wasm_d3d9_state.alpha_func != D3DCMP_ALWAYS;
  glUniform1i(terrain.uni_alpha_test_enable,
              alpha_test_enabled ? 1 : 0);
  glUniform1f(terrain.uni_alpha_ref,
              static_cast<float>(g_wasm_d3d9_state.alpha_ref & 0xFFu) / 255.0f);
  glUniform1i(terrain.uni_alpha_func,
              static_cast<GLint>(g_wasm_d3d9_state.alpha_func));
  glUniform1i(terrain.uni_linear_color,
              g_wasm_d3d9_state.blend_enabled ? 0 : 1);

  const bool depth_test_enabled =
      g_wasm_d3d9_state.z_enable &&
      ((g_debug_ffp_flags & kDebugDisableDepthTest) == 0u);
  const bool depth_write_enabled =
      g_wasm_d3d9_state.z_write_enable &&
      ((g_debug_ffp_flags & kDebugDisableDepthWrite) == 0u);
  SetCapabilityCached(GL_DEPTH_TEST, depth_test_enabled);
  SetDepthFuncCached(DepthFuncFromD3D(g_wasm_d3d9_state.z_func));
  SetDepthMaskCached(depth_write_enabled ? GL_TRUE : GL_FALSE);
  const bool blend_enabled =
      g_wasm_d3d9_state.blend_enabled &&
      ((g_debug_ffp_flags & kDebugDisableBlend) == 0u);
  SetCapabilityCached(GL_BLEND, blend_enabled);
  if (blend_enabled) ApplyBlendState();
  if ((g_debug_ffp_flags & kDebugDisableCull) != 0u)
    SetCapabilityCached(GL_CULL_FACE, false);
  else
    ApplyCullState(IsMirroredMatrix3x3(
        *reinterpret_cast<const D3DMATRIX*>(&world_view)));
  SetCapabilityCached(GL_SAMPLE_ALPHA_TO_COVERAGE, false);

  glDrawArrays(GL_TRIANGLE_STRIP, 0, static_cast<GLsizei>(vertex_count));
  const GLenum draw_error = glGetError();
  g_ffp_program.program_bound = false;
  g_ffp_program.vertex_input_bound = false;
  g_ffp_program.index_buffer_bound = false;
  return draw_error == GL_NO_ERROR;
}

bool ConfigureNativeFixedObjectState(
    D3DXMATRIX* world_view_out,
    bool allow_second_texture_stage) {
  const DWORD color_op0 = StageStateValue(
      0, D3DTSS_COLOROP, D3DTOP_MODULATE);
  const DWORD color_arg10 = StageStateValue(
      0, D3DTSS_COLORARG1, D3DTA_TEXTURE);
  const DWORD color_arg20 = StageStateValue(
      0, D3DTSS_COLORARG2, D3DTA_DIFFUSE);
  const DWORD color_op1 = StageStateValue(
      1, D3DTSS_COLOROP, D3DTOP_DISABLE);
  const DWORD color_source10 = color_arg10 & 0xFu;
  const DWORD color_source20 = color_arg20 & 0xFu;
  const bool stage0_modulates_texture_and_diffuse =
      (color_source10 == D3DTA_TEXTURE &&
       (color_source20 == D3DTA_DIFFUSE || color_source20 == D3DTA_CURRENT)) ||
      (color_source20 == D3DTA_TEXTURE &&
       (color_source10 == D3DTA_DIFFUSE || color_source10 == D3DTA_CURRENT));
  const bool supported_second_stage =
      color_op1 == D3DTOP_DISABLE || color_op1 == D3DTOP_SELECTARG1 ||
      color_op1 == D3DTOP_MODULATE || color_op1 == D3DTOP_MODULATE2X ||
      color_op1 == D3DTOP_ADD || color_op1 == D3DTOP_ADDSMOOTH;
  if ((color_op0 != D3DTOP_MODULATE &&
       color_op0 != D3DTOP_MODULATE2X) ||
      !stage0_modulates_texture_and_diffuse ||
      (allow_second_texture_stage
           ? !supported_second_stage
           : color_op1 != D3DTOP_DISABLE)) {
    return false;
  }

  std::array<GLint, 8> light_types{};
  std::array<float, 8 * 3> light_positions{};
  std::array<float, 8 * 3> light_directions{};
  std::array<float, 8 * 4> light_diffuse{};
  std::array<float, 8 * 4> light_ambient{};
  std::array<float, 8> light_ranges{};
  std::array<float, 8 * 3> light_attenuation{};
  std::array<float, 8 * 4> light_spot{};
  int light_count = 0;
  UpdateDirectionalLightViewCache();
  for (size_t index = 0; index < g_wasm_d3d9_state.lights.size(); ++index) {
    if (!g_wasm_d3d9_state.light_enabled[index]) continue;
    const D3DLIGHT9& light = g_wasm_d3d9_state.lights[index];
    light_types[light_count] = static_cast<GLint>(light.Type);
    const D3DXVECTOR3 view_position = TransformPositionToView(light.Position);
    light_positions[light_count * 3 + 0] = view_position.x;
    light_positions[light_count * 3 + 1] = view_position.y;
    light_positions[light_count * 3 + 2] = view_position.z;
    const D3DXVECTOR3 direction = light.Type == D3DLIGHT_DIRECTIONAL
        ? g_directional_to_light_view[index]
        : Normalize3(TransformDirectionToView(light.Direction));
    light_directions[light_count * 3 + 0] = direction.x;
    light_directions[light_count * 3 + 1] = direction.y;
    light_directions[light_count * 3 + 2] = direction.z;
    const D3DCOLORVALUE colors[2]{light.Diffuse, light.Ambient};
    std::array<float, 8 * 4>* destinations[2]{
        &light_diffuse, &light_ambient};
    for (int kind = 0; kind < 2; ++kind) {
      (*destinations[kind])[light_count * 4 + 0] = colors[kind].r;
      (*destinations[kind])[light_count * 4 + 1] = colors[kind].g;
      (*destinations[kind])[light_count * 4 + 2] = colors[kind].b;
      (*destinations[kind])[light_count * 4 + 3] = colors[kind].a;
    }
    light_ranges[light_count] = light.Range;
    light_attenuation[light_count * 3 + 0] = light.Attenuation0;
    light_attenuation[light_count * 3 + 1] = light.Attenuation1;
    light_attenuation[light_count * 3 + 2] = light.Attenuation2;
    light_spot[light_count * 4 + 0] = std::cos(light.Theta * 0.5f);
    light_spot[light_count * 4 + 1] = std::cos(light.Phi * 0.5f);
    light_spot[light_count * 4 + 2] = light.Falloff;
    ++light_count;
  }

  D3DXMATRIX world_view{};
  D3DXMATRIX wvp{};
  D3DXMatrixMultiply(&world_view,
      reinterpret_cast<const D3DXMATRIX*>(&g_ffp_state.world[0]),
      reinterpret_cast<const D3DXMATRIX*>(&g_ffp_state.view));
  D3DXMatrixMultiply(&wvp, &world_view,
      reinterpret_cast<const D3DXMATRIX*>(&g_ffp_state.proj));
  const D3DXMATRIX world_view_normal = BuildInverseTranspose(world_view);
  if (world_view_out) *world_view_out = world_view;

  WasmNativeTerrainProgram& fixed = g_native_terrain_program;
  glUseProgram(fixed.program);
  glUniformMatrix4fv(fixed.uni_world_view, 1, GL_FALSE, &world_view._11);
  glUniformMatrix4fv(
      fixed.uni_world_view_normal, 1, GL_FALSE, &world_view_normal._11);
  glUniformMatrix4fv(fixed.uni_wvp, 1, GL_FALSE, &wvp._11);
  glUniform2f(fixed.uni_viewport_inv,
      1.0f / static_cast<float>(std::max<DWORD>(1, g_wasm_d3d9_state.viewport.Width)),
      1.0f / static_cast<float>(std::max<DWORD>(1, g_wasm_d3d9_state.viewport.Height)));

  const bool has_texture0 = BindTextureStage(0);
  const bool has_texture1 =
      allow_second_texture_stage && BindTextureStage(1);
  if (!allow_second_texture_stage) {
    glActiveTexture(GL_TEXTURE1);
    glBindTexture(GL_TEXTURE_2D, 0);
  }
  glUniform1i(fixed.uni_sampler0, 0);
  glUniform1i(fixed.uni_sampler1, 1);
  glUniform1i(fixed.uni_use_texture0, has_texture0 ? 1 : 0);
  glUniform1i(fixed.uni_use_texture1, has_texture1 ? 1 : 0);
  glUniform1i(fixed.uni_color_op0, static_cast<GLint>(color_op0));
  glUniform1i(fixed.uni_color_op1, static_cast<GLint>(
      allow_second_texture_stage ? color_op1 : D3DTOP_DISABLE));
  glUniform1i(fixed.uni_lighting_enable,
              g_wasm_d3d9_state.lighting_enable != 0u ? 1 : 0);

  const D3DCOLORVALUE global_ambient =
      ColorValueFromARGB(g_wasm_d3d9_state.ambient);
  const D3DMATERIAL9& material = g_wasm_d3d9_state.material;
  const auto set_color = [](GLint location, const D3DCOLORVALUE& value) {
    glUniform4f(location, value.r, value.g, value.b, value.a);
  };
  set_color(fixed.uni_global_ambient, global_ambient);
  set_color(fixed.uni_material_diffuse, material.Diffuse);
  set_color(fixed.uni_material_ambient, material.Ambient);
  set_color(fixed.uni_material_emissive, material.Emissive);
  glUniform1i(fixed.uni_diffuse_source,
              static_cast<GLint>(g_wasm_d3d9_state.diffuse_material_source));
  glUniform1i(fixed.uni_ambient_source,
              static_cast<GLint>(g_wasm_d3d9_state.ambient_material_source));
  glUniform1i(fixed.uni_emissive_source,
              static_cast<GLint>(g_wasm_d3d9_state.emissive_material_source));
  glUniform1i(fixed.uni_light_count, light_count);
  if (light_count > 0) {
    glUniform1iv(fixed.uni_light_type, light_count, light_types.data());
    glUniform3fv(fixed.uni_light_position, light_count, light_positions.data());
    glUniform3fv(fixed.uni_light_direction, light_count, light_directions.data());
    glUniform4fv(fixed.uni_light_diffuse, light_count, light_diffuse.data());
    glUniform4fv(fixed.uni_light_ambient, light_count, light_ambient.data());
    glUniform1fv(fixed.uni_light_range, light_count, light_ranges.data());
    glUniform3fv(
        fixed.uni_light_attenuation, light_count, light_attenuation.data());
    glUniform4fv(fixed.uni_light_spot, light_count, light_spot.data());
  }

  const bool fog_enabled =
      ((g_debug_ffp_flags & kDebugDisableFog) == 0u) &&
      g_wasm_d3d9_state.fog_enable != 0u &&
      g_wasm_d3d9_state.fog_vertex_mode != D3DFOG_NONE;
  const D3DCOLORVALUE fog_color =
      ColorValueFromARGB(g_wasm_d3d9_state.fog_color);
  glUniform1i(fixed.uni_fog_enable, fog_enabled ? 1 : 0);
  glUniform1i(fixed.uni_fog_mode,
              static_cast<GLint>(g_wasm_d3d9_state.fog_vertex_mode));
  glUniform1f(fixed.uni_fog_start, g_wasm_d3d9_state.fog_start);
  glUniform1f(fixed.uni_fog_end, g_wasm_d3d9_state.fog_end);
  glUniform1f(fixed.uni_fog_density, g_wasm_d3d9_state.fog_density);
  glUniform1i(fixed.uni_range_fog_enable,
              g_wasm_d3d9_state.range_fog_enable != 0u ? 1 : 0);
  set_color(fixed.uni_fog_color, fog_color);
  const bool alpha_test_enabled =
      ((g_debug_ffp_flags & kDebugDisableAlphaTest) == 0u) &&
      g_wasm_d3d9_state.alpha_test_enable != 0u &&
      g_wasm_d3d9_state.alpha_func != D3DCMP_ALWAYS;
  glUniform1i(fixed.uni_alpha_test_enable, alpha_test_enabled ? 1 : 0);
  glUniform1f(fixed.uni_alpha_ref,
              static_cast<float>(g_wasm_d3d9_state.alpha_ref & 0xFFu) / 255.0f);
  glUniform1i(fixed.uni_alpha_func,
              static_cast<GLint>(g_wasm_d3d9_state.alpha_func));
  glUniform1i(fixed.uni_linear_color,
              g_wasm_d3d9_state.blend_enabled ? 0 : 1);

  const bool depth_test_enabled =
      g_wasm_d3d9_state.z_enable &&
      ((g_debug_ffp_flags & kDebugDisableDepthTest) == 0u);
  const bool depth_write_enabled =
      g_wasm_d3d9_state.z_write_enable &&
      ((g_debug_ffp_flags & kDebugDisableDepthWrite) == 0u);
  SetCapabilityCached(GL_DEPTH_TEST, depth_test_enabled);
  SetDepthFuncCached(DepthFuncFromD3D(g_wasm_d3d9_state.z_func));
  SetDepthMaskCached(depth_write_enabled ? GL_TRUE : GL_FALSE);
  const bool blend_enabled =
      g_wasm_d3d9_state.blend_enabled &&
      ((g_debug_ffp_flags & kDebugDisableBlend) == 0u);
  SetCapabilityCached(GL_BLEND, blend_enabled);
  if (blend_enabled) ApplyBlendState();
  if ((g_debug_ffp_flags & kDebugDisableCull) != 0u)
    SetCapabilityCached(GL_CULL_FACE, false);
  else
    ApplyCullState(IsMirroredMatrix3x3(
        *reinterpret_cast<const D3DMATRIX*>(&world_view)));
  SetCapabilityCached(GL_SAMPLE_ALPHA_TO_COVERAGE,
      g_optimized_world_target.active &&
      g_optimized_world_target.samples > 1 && alpha_test_enabled && !blend_enabled);
  return true;
}

bool NativeColorOpSupported(DWORD op) {
  switch (op) {
    case D3DTOP_DISABLE:
    case D3DTOP_SELECTARG1:
    case D3DTOP_SELECTARG2:
    case D3DTOP_MODULATE:
    case D3DTOP_MODULATE2X:
    case D3DTOP_MODULATE4X:
    case D3DTOP_ADD:
    case D3DTOP_ADDSIGNED:
    case D3DTOP_ADDSIGNED2X:
    case D3DTOP_SUBTRACT:
    case D3DTOP_ADDSMOOTH:
    case D3DTOP_BLENDDIFFUSEALPHA:
    case D3DTOP_BLENDTEXTUREALPHA:
    case D3DTOP_BLENDFACTORALPHA:
    case D3DTOP_BLENDTEXTUREALPHAPM:
    case D3DTOP_BLENDCURRENTALPHA:
    case D3DTOP_MODULATEALPHA_ADDCOLOR:
    case D3DTOP_MODULATECOLOR_ADDALPHA:
    case D3DTOP_MODULATEINVALPHA_ADDCOLOR:
    case D3DTOP_MODULATEINVCOLOR_ADDALPHA:
    case D3DTOP_DOTPRODUCT3:
      return true;
    default:
      return false;
  }
}

bool EnsureNativeColorProgram() {
  WasmNativeColorProgram& color = g_native_color_program;
  if (color.ready) return true;
  if (color.failed || !g_wasm_d3d9_state.webgl2 || !EnsureWasmContext())
    return false;

  static const char* kVertex = R"GLSL(#version 300 es
precision highp float;

layout(location = 0) in vec3 aPosition;
layout(location = 1) in vec4 aColorBGRA;
layout(location = 2) in vec2 aUV;

uniform mat4 uWvp;
uniform mat4 uWorldView;
uniform vec2 uViewportInv;
uniform vec2 uViewportOrigin;
uniform int uScreenSpace;

out highp vec4 vDiffuse;
out highp vec2 vUV;
out highp vec3 vViewPosition;

void main() {
  vec4 local = vec4(aPosition.xyz, 1.0);
  if (uScreenSpace != 0) {
    float ndcX = (aPosition.x - uViewportOrigin.x) *
        uViewportInv.x * 2.0 - 1.0 + uViewportInv.x;
    float ndcY = 1.0 - (aPosition.y - uViewportOrigin.y) *
        uViewportInv.y * 2.0 - uViewportInv.y;
    gl_Position = vec4(ndcX, ndcY, aPosition.z * 2.0 - 1.0, 1.0);
  } else {
    vec4 clip = uWvp * local;
    clip.x += clip.w * uViewportInv.x;
    clip.y -= clip.w * uViewportInv.y;
    clip.z = 2.0 * clip.z - clip.w;
    gl_Position = clip;
  }
  vDiffuse = aColorBGRA.bgra;
  vUV = aUV;
  vViewPosition = (uWorldView * local).xyz;
}
)GLSL";

  static const char* kFragment = R"GLSL(#version 300 es
precision highp float;
precision highp int;

uniform sampler2D uSampler0;
uniform int uUseTexture0;
uniform int uColorOp0;
uniform int uColorArg10;
uniform int uColorArg20;
uniform int uAlphaOp0;
uniform int uAlphaArg10;
uniform int uAlphaArg20;
uniform vec4 uTextureFactor;
uniform int uFogEnable;
uniform int uFogMode;
uniform float uFogStart;
uniform float uFogEnd;
uniform float uFogDensity;
uniform int uRangeFogEnable;
uniform vec4 uFogColor;
uniform int uAlphaTestEnable;
uniform float uAlphaRef;
uniform int uAlphaFunc;

in highp vec4 vDiffuse;
in highp vec2 vUV;
in highp vec3 vViewPosition;
layout(location = 0) out vec4 outColor;

vec4 resolveArg(int arg, vec4 texel, vec4 currentColor) {
  int source = arg & 15;
  vec4 value = vDiffuse;
  if (source == 1) value = currentColor;
  else if (source == 2) value = texel;
  else if (source == 3) value = uTextureFactor;
  if ((arg & 16) != 0) value = vec4(1.0) - value;
  if ((arg & 32) != 0) value = value.aaaa;
  return value;
}

vec4 applyColorOp(int op, vec4 a1, vec4 a2, vec4 currentColor, vec4 texel) {
  if (op == 1) return currentColor;
  if (op == 2) return a1;
  if (op == 3) return a2;
  if (op == 4) return a1 * a2;
  if (op == 5) return min(a1 * a2 * 2.0, vec4(1.0));
  if (op == 6) return min(a1 * a2 * 4.0, vec4(1.0));
  if (op == 7) return min(a1 + a2, vec4(1.0));
  if (op == 8) return clamp(a1 + a2 - vec4(0.5), 0.0, 1.0);
  if (op == 9) return clamp((a1 + a2 - vec4(0.5)) * 2.0, 0.0, 1.0);
  if (op == 10) return clamp(a1 - a2, 0.0, 1.0);
  if (op == 11) return min(a1 + a2 * (vec4(1.0) - a1), vec4(1.0));
  if (op == 12) return a1 * vDiffuse.a + a2 * (1.0 - vDiffuse.a);
  if (op == 13) return a1 * texel.a + a2 * (1.0 - texel.a);
  if (op == 14) return a1 * uTextureFactor.a + a2 * (1.0 - uTextureFactor.a);
  if (op == 15) return min(a1 + a2 * (1.0 - texel.a), vec4(1.0));
  if (op == 16) return a1 * currentColor.a + a2 * (1.0 - currentColor.a);
  if (op == 18) return vec4(min(a1.rgb * a1.a + a2.rgb, vec3(1.0)), currentColor.a);
  if (op == 19) return vec4(min(a1.rgb + a2.rgb * a1.a, vec3(1.0)), currentColor.a);
  if (op == 20) return vec4(min((vec3(1.0) - a1.aaa) * a2.rgb + a1.rgb, vec3(1.0)), currentColor.a);
  if (op == 21) return vec4(min((vec3(1.0) - a1.rgb) * a2.rgb + a1.aaa, vec3(1.0)), currentColor.a);
  if (op == 24) {
    float value = clamp(dot((a1.rgb - vec3(0.5)) * 2.0,
                            (a2.rgb - vec3(0.5)) * 2.0), 0.0, 1.0);
    return vec4(value, value, value, currentColor.a);
  }
  return currentColor;
}

float applyAlphaOp(int op, float a1, float a2, float currentA,
                   float diffuseA, float textureA) {
  if (op == 1) return currentA;
  if (op == 2) return a1;
  if (op == 3) return a2;
  if (op == 4) return a1 * a2;
  if (op == 5) return min(a1 * a2 * 2.0, 1.0);
  if (op == 6) return min(a1 * a2 * 4.0, 1.0);
  if (op == 7) return min(a1 + a2, 1.0);
  if (op == 8) return clamp(a1 + a2 - 0.5, 0.0, 1.0);
  if (op == 9) return clamp((a1 + a2 - 0.5) * 2.0, 0.0, 1.0);
  if (op == 10) return clamp(a1 - a2, 0.0, 1.0);
  if (op == 11) return min(a1 + a2 * (1.0 - a1), 1.0);
  if (op == 12) return a1 * diffuseA + a2 * (1.0 - diffuseA);
  if (op == 13) return a1 * textureA + a2 * (1.0 - textureA);
  if (op == 14) return a1 * uTextureFactor.a + a2 * (1.0 - uTextureFactor.a);
  if (op == 15) return min(a1 + a2 * (1.0 - textureA), 1.0);
  if (op == 16) return a1 * currentA + a2 * (1.0 - currentA);
  return currentA;
}

bool alphaTestPass(float alpha) {
  if (uAlphaFunc == 1) return false;
  if (uAlphaFunc == 2) return alpha < uAlphaRef;
  if (uAlphaFunc == 3) return abs(alpha - uAlphaRef) < (1.0 / 255.0);
  if (uAlphaFunc == 4) return alpha <= uAlphaRef;
  if (uAlphaFunc == 5) return alpha > uAlphaRef;
  if (uAlphaFunc == 6) return abs(alpha - uAlphaRef) >= (1.0 / 255.0);
  if (uAlphaFunc == 7) return alpha >= uAlphaRef;
  return true;
}

float fogFactor() {
  if (uFogEnable == 0 || uFogMode == 0) return 1.0;
  float distanceValue = uRangeFogEnable != 0
      ? length(vViewPosition) : abs(vViewPosition.z);
  if (uFogMode == 3)
    return clamp((uFogEnd - distanceValue) /
                 max(abs(uFogEnd - uFogStart), 1.0e-6), 0.0, 1.0);
  if (uFogMode == 1)
    return clamp(exp(-max(uFogDensity, 0.0) * distanceValue), 0.0, 1.0);
  float densityDistance = max(uFogDensity, 0.0) * distanceValue;
  return clamp(exp(-(densityDistance * densityDistance)), 0.0, 1.0);
}

void main() {
  vec4 texel = uUseTexture0 != 0
      ? texture(uSampler0, vUV) : vec4(0.0, 0.0, 0.0, 1.0);
  vec4 current = vDiffuse;
  vec4 colorArg1 = resolveArg(uColorArg10, texel, current);
  vec4 colorArg2 = resolveArg(uColorArg20, texel, current);
  current.rgb = applyColorOp(
      uColorOp0, colorArg1, colorArg2, current, texel).rgb;
  vec4 alphaArg1 = resolveArg(uAlphaArg10, texel, current);
  vec4 alphaArg2 = resolveArg(uAlphaArg20, texel, current);
  current.a = applyAlphaOp(
      uAlphaOp0, alphaArg1.a, alphaArg2.a, current.a,
      vDiffuse.a, texel.a);
  current = clamp(current, 0.0, 1.0);
  if (uAlphaTestEnable != 0 && !alphaTestPass(current.a)) discard;
  current.rgb = mix(uFogColor.rgb, current.rgb, fogFactor());
  outColor = current;
}
)GLSL";

  GLuint vertex = glCreateShader(GL_VERTEX_SHADER);
  GLuint fragment = glCreateShader(GL_FRAGMENT_SHADER);
  if (!CompileShader(vertex, kVertex) || !CompileShader(fragment, kFragment)) {
    if (vertex) glDeleteShader(vertex);
    if (fragment) glDeleteShader(fragment);
    color.failed = true;
    return false;
  }
  color.program = glCreateProgram();
  glAttachShader(color.program, vertex);
  glAttachShader(color.program, fragment);
  glLinkProgram(color.program);
  glDeleteShader(vertex);
  glDeleteShader(fragment);
  GLint linked = GL_FALSE;
  glGetProgramiv(color.program, GL_LINK_STATUS, &linked);
  if (linked != GL_TRUE) {
    char log[2048]{};
    GLsizei length = 0;
    glGetProgramInfoLog(color.program, sizeof(log) - 1, &length, log);
    std::fprintf(stderr, "[WASM Native Color] program link failed: %s\n", log);
    glDeleteProgram(color.program);
    color.program = 0;
    color.failed = true;
    return false;
  }
  glGenBuffers(static_cast<GLsizei>(color.vbo.size()), color.vbo.data());
#define NATIVE_COLOR_UNIFORM(field, name) \
  color.field = glGetUniformLocation(color.program, name)
  NATIVE_COLOR_UNIFORM(uni_wvp, "uWvp");
  NATIVE_COLOR_UNIFORM(uni_world_view, "uWorldView");
  NATIVE_COLOR_UNIFORM(uni_viewport_inv, "uViewportInv");
  NATIVE_COLOR_UNIFORM(uni_viewport_origin, "uViewportOrigin");
  NATIVE_COLOR_UNIFORM(uni_screen_space, "uScreenSpace");
  NATIVE_COLOR_UNIFORM(uni_sampler0, "uSampler0");
  NATIVE_COLOR_UNIFORM(uni_use_texture0, "uUseTexture0");
  NATIVE_COLOR_UNIFORM(uni_color_op0, "uColorOp0");
  NATIVE_COLOR_UNIFORM(uni_color_arg10, "uColorArg10");
  NATIVE_COLOR_UNIFORM(uni_color_arg20, "uColorArg20");
  NATIVE_COLOR_UNIFORM(uni_alpha_op0, "uAlphaOp0");
  NATIVE_COLOR_UNIFORM(uni_alpha_arg10, "uAlphaArg10");
  NATIVE_COLOR_UNIFORM(uni_alpha_arg20, "uAlphaArg20");
  NATIVE_COLOR_UNIFORM(uni_texture_factor, "uTextureFactor");
  NATIVE_COLOR_UNIFORM(uni_fog_enable, "uFogEnable");
  NATIVE_COLOR_UNIFORM(uni_fog_mode, "uFogMode");
  NATIVE_COLOR_UNIFORM(uni_fog_start, "uFogStart");
  NATIVE_COLOR_UNIFORM(uni_fog_end, "uFogEnd");
  NATIVE_COLOR_UNIFORM(uni_fog_density, "uFogDensity");
  NATIVE_COLOR_UNIFORM(uni_range_fog_enable, "uRangeFogEnable");
  NATIVE_COLOR_UNIFORM(uni_fog_color, "uFogColor");
  NATIVE_COLOR_UNIFORM(uni_alpha_test_enable, "uAlphaTestEnable");
  NATIVE_COLOR_UNIFORM(uni_alpha_ref, "uAlphaRef");
  NATIVE_COLOR_UNIFORM(uni_alpha_func, "uAlphaFunc");
#undef NATIVE_COLOR_UNIFORM
  color.ready = true;
  return glGetError() == GL_NO_ERROR;
}

bool TryDrawNativeColorVertexUP(
    D3DPRIMITIVETYPE primitive_type,
    UINT vertex_count,
    const void* vertex_data,
    UINT stride,
    DWORD fvf) {
  const WydRenderPass pass = ResolveNativeRenderPass();
  const bool screen_space = fvf == 324u && stride == 28u;
  const bool supported_layout =
      (fvf == 322u && stride == 24u) || screen_space;
  const bool supported_world_pass =
      pass == WydRenderPass::Vegetation || pass == WydRenderPass::Water ||
      pass == WydRenderPass::Transparent || pass == WydRenderPass::WorldText;
  const bool supported_screen_pass =
      pass == WydRenderPass::Ui || pass == WydRenderPass::Text ||
      pass == WydRenderPass::Transparent;
  const bool supported_pass = screen_space
      ? supported_screen_pass
      : supported_world_pass;
  const DummyDirect3DTexture9* texture0 =
      AsTexture(g_ffp_state.textures[0]);
  const bool texture0_ready = texture0 && !texture0->pixels.empty();
  const ResolvedTextureStageState preflight_stage0 =
      ResolveTextureStageState(0, texture0_ready);
  const DWORD color_op1 = StageStateValue(
      1, D3DTSS_COLOROP, D3DTOP_DISABLE);
  if (!OpenWydNativeRendererEnabled() || !supported_pass ||
      vertex_count == 0u || !vertex_data || !supported_layout ||
      g_active_vs_hash != 0 || g_active_ps_hash != 0 ||
      color_op1 != D3DTOP_DISABLE ||
      !NativeColorOpSupported(preflight_stage0.color_op) ||
      !NativeColorOpSupported(preflight_stage0.alpha_op) ||
      !EnsureNativeColorProgram()) {
    return false;
  }

  D3DXMATRIX world_view{};
  D3DXMATRIX wvp{};
  D3DXMatrixMultiply(&world_view,
      reinterpret_cast<const D3DXMATRIX*>(&g_ffp_state.world[0]),
      reinterpret_cast<const D3DXMATRIX*>(&g_ffp_state.view));
  D3DXMatrixMultiply(&wvp, &world_view,
      reinterpret_cast<const D3DXMATRIX*>(&g_ffp_state.proj));

  WasmNativeColorProgram& color = g_native_color_program;
  glUseProgram(color.program);
  color.ring_index = (color.ring_index + 1u) % color.vbo.size();
  const GLuint vbo = color.vbo[color.ring_index];
  const GLsizeiptr byte_count =
      static_cast<GLsizeiptr>(vertex_count) * static_cast<GLsizeiptr>(stride);
  glBindBuffer(GL_ARRAY_BUFFER, vbo);
  if (color.capacities[color.ring_index] < byte_count) {
    glBufferData(GL_ARRAY_BUFFER, byte_count, nullptr, GL_STREAM_DRAW);
    color.capacities[color.ring_index] = byte_count;
  }
  glBufferSubData(GL_ARRAY_BUFFER, 0, byte_count, vertex_data);
  glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, 0);
  for (GLuint attribute = 0; attribute <= 6; ++attribute)
    glDisableVertexAttribArray(attribute);
  const auto offset = [](uintptr_t value) {
    return reinterpret_cast<const void*>(value);
  };
  glEnableVertexAttribArray(0);
  glVertexAttribPointer(
      0, screen_space ? 4 : 3, GL_FLOAT, GL_FALSE, stride, offset(0));
  glEnableVertexAttribArray(1);
  glVertexAttribPointer(
      1, 4, GL_UNSIGNED_BYTE, GL_TRUE, stride,
      offset(screen_space ? 16 : 12));
  glEnableVertexAttribArray(2);
  glVertexAttribPointer(
      2, 2, GL_FLOAT, GL_FALSE, stride,
      offset(screen_space ? 20 : 16));

  glUniformMatrix4fv(color.uni_wvp, 1, GL_FALSE, &wvp._11);
  glUniformMatrix4fv(color.uni_world_view, 1, GL_FALSE, &world_view._11);
  glUniform2f(color.uni_viewport_inv,
      1.0f / static_cast<float>(std::max<DWORD>(1, g_wasm_d3d9_state.viewport.Width)),
      1.0f / static_cast<float>(std::max<DWORD>(1, g_wasm_d3d9_state.viewport.Height)));
  glUniform2f(color.uni_viewport_origin,
      static_cast<float>(g_wasm_d3d9_state.viewport.X),
      static_cast<float>(g_wasm_d3d9_state.viewport.Y));
  glUniform1i(color.uni_screen_space, screen_space ? 1 : 0);
  const bool has_texture0 = BindTextureStage(0);
  const ResolvedTextureStageState stage0 =
      ResolveTextureStageState(0, has_texture0);
  glUniform1i(color.uni_sampler0, 0);
  glUniform1i(color.uni_use_texture0, has_texture0 ? 1 : 0);
  glUniform1i(color.uni_color_op0, static_cast<GLint>(stage0.color_op));
  glUniform1i(color.uni_color_arg10, static_cast<GLint>(stage0.color_arg1));
  glUniform1i(color.uni_color_arg20, static_cast<GLint>(stage0.color_arg2));
  glUniform1i(color.uni_alpha_op0, static_cast<GLint>(stage0.alpha_op));
  glUniform1i(color.uni_alpha_arg10, static_cast<GLint>(stage0.alpha_arg1));
  glUniform1i(color.uni_alpha_arg20, static_cast<GLint>(stage0.alpha_arg2));
  const D3DCOLORVALUE texture_factor =
      ColorValueFromARGB(g_wasm_d3d9_state.texture_factor);
  glUniform4f(color.uni_texture_factor,
      texture_factor.r, texture_factor.g, texture_factor.b, texture_factor.a);

  const bool fog_enabled =
      ((g_debug_ffp_flags & kDebugDisableFog) == 0u) &&
      g_wasm_d3d9_state.fog_enable != 0u &&
      g_wasm_d3d9_state.fog_vertex_mode != D3DFOG_NONE;
  const D3DCOLORVALUE fog_color =
      ColorValueFromARGB(g_wasm_d3d9_state.fog_color);
  glUniform1i(color.uni_fog_enable, fog_enabled ? 1 : 0);
  glUniform1i(color.uni_fog_mode,
      static_cast<GLint>(g_wasm_d3d9_state.fog_vertex_mode));
  glUniform1f(color.uni_fog_start, g_wasm_d3d9_state.fog_start);
  glUniform1f(color.uni_fog_end, g_wasm_d3d9_state.fog_end);
  glUniform1f(color.uni_fog_density, g_wasm_d3d9_state.fog_density);
  glUniform1i(color.uni_range_fog_enable,
      g_wasm_d3d9_state.range_fog_enable != 0u ? 1 : 0);
  glUniform4f(color.uni_fog_color,
      fog_color.r, fog_color.g, fog_color.b, fog_color.a);
  const bool alpha_test_enabled =
      ((g_debug_ffp_flags & kDebugDisableAlphaTest) == 0u) &&
      g_wasm_d3d9_state.alpha_test_enable != 0u &&
      g_wasm_d3d9_state.alpha_func != D3DCMP_ALWAYS;
  glUniform1i(color.uni_alpha_test_enable, alpha_test_enabled ? 1 : 0);
  glUniform1f(color.uni_alpha_ref,
      static_cast<float>(g_wasm_d3d9_state.alpha_ref & 0xFFu) / 255.0f);
  glUniform1i(color.uni_alpha_func,
      static_cast<GLint>(g_wasm_d3d9_state.alpha_func));

  const bool depth_test_enabled =
      g_wasm_d3d9_state.z_enable &&
      ((g_debug_ffp_flags & kDebugDisableDepthTest) == 0u);
  const bool depth_write_enabled =
      g_wasm_d3d9_state.z_write_enable &&
      ((g_debug_ffp_flags & kDebugDisableDepthWrite) == 0u);
  const bool blend_enabled =
      g_wasm_d3d9_state.blend_enabled &&
      ((g_debug_ffp_flags & kDebugDisableBlend) == 0u);
  SetCapabilityCached(GL_DEPTH_TEST, depth_test_enabled);
  SetDepthFuncCached(DepthFuncFromD3D(g_wasm_d3d9_state.z_func));
  SetDepthMaskCached(depth_write_enabled ? GL_TRUE : GL_FALSE);
  SetCapabilityCached(GL_BLEND, blend_enabled);
  if (blend_enabled) ApplyBlendState();
  if ((g_debug_ffp_flags & kDebugDisableCull) != 0u)
    SetCapabilityCached(GL_CULL_FACE, false);
  else
    ApplyCullState(IsMirroredMatrix3x3(
        *reinterpret_cast<const D3DMATRIX*>(&world_view)));
  SetCapabilityCached(GL_SAMPLE_ALPHA_TO_COVERAGE, false);

  glDrawArrays(
      PrimitiveToGL(primitive_type), 0, static_cast<GLsizei>(vertex_count));
  const GLenum draw_error = glGetError();
  g_ffp_program.program_bound = false;
  g_ffp_program.vertex_input_bound = false;
  g_ffp_program.index_buffer_bound = false;
  return draw_error == GL_NO_ERROR;
}

bool TryDrawNativeColorIndexedUP(
    D3DPRIMITIVETYPE primitive_type,
    UINT min_vertex_index,
    UINT num_vertices,
    UINT primitive_count,
    const void* index_data,
    D3DFORMAT index_data_format,
    const void* vertex_data,
    UINT stride,
    DWORD fvf) {
  if (fvf != 322u || stride != 24u || !index_data || !vertex_data ||
      num_vertices == 0u) {
    return false;
  }
  const UINT index_count = PrimitiveToVertexCount(primitive_type, primitive_count);
  if (index_count == 0u ||
      (index_data_format != D3DFMT_INDEX16 &&
       index_data_format != D3DFMT_INDEX32)) {
    return false;
  }

  std::vector<uint8_t>& expanded = g_draw_scratch.raw_color_vertices;
  expanded.resize(static_cast<size_t>(index_count) * stride);
  const auto* source = static_cast<const uint8_t*>(vertex_data) +
      static_cast<size_t>(min_vertex_index) * stride;
  for (UINT index = 0; index < index_count; ++index) {
    const uint32_t source_index = index_data_format == D3DFMT_INDEX16
        ? static_cast<const uint16_t*>(index_data)[index]
        : static_cast<const uint32_t*>(index_data)[index];
    if (source_index < min_vertex_index ||
        source_index - min_vertex_index >= num_vertices) {
      return false;
    }
    std::memcpy(
        expanded.data() + static_cast<size_t>(index) * stride,
        source + static_cast<size_t>(source_index - min_vertex_index) * stride,
        stride);
  }
  return TryDrawNativeColorVertexUP(
      primitive_type, index_count, expanded.data(), stride, fvf);
}

bool TryDrawNativeColorObject(
    D3DPRIMITIVETYPE primitive_type,
    INT base_vertex_index,
    UINT start_index,
    UINT primitive_count,
    DummyDirect3DVertexBuffer9* vertex_buffer,
    DummyDirect3DIndexBuffer9* index_buffer,
    DWORD fvf,
    UINT stride) {
  const WydRenderPass pass = ResolveNativeRenderPass();
  const bool supported_pass =
      pass == WydRenderPass::Sky || pass == WydRenderPass::OpaqueWorld ||
      pass == WydRenderPass::Vegetation || pass == WydRenderPass::Water ||
      pass == WydRenderPass::Transparent || pass == WydRenderPass::WorldText;
  const DWORD color_op0 = StageStateValue(
      0, D3DTSS_COLOROP, D3DTOP_MODULATE);
  const DWORD alpha_op0 = StageStateValue(
      0, D3DTSS_ALPHAOP, D3DTOP_SELECTARG1);
  const DWORD color_op1 = StageStateValue(
      1, D3DTSS_COLOROP, D3DTOP_DISABLE);
  if (!OpenWydNativeRendererEnabled() || !supported_pass ||
      primitive_type != D3DPT_TRIANGLELIST || fvf != 322u || stride != 24u ||
      g_active_vs_hash != 0 || g_active_ps_hash != 0 ||
      color_op1 != D3DTOP_DISABLE || !NativeColorOpSupported(color_op0) ||
      !NativeColorOpSupported(alpha_op0) || !vertex_buffer || !index_buffer ||
      !EnsureNativeColorProgram() ||
      !EnsureNativeVertexBufferResident(vertex_buffer) ||
      !EnsureNativeIndexBufferResident(index_buffer)) {
    return false;
  }

  const UINT index_count = PrimitiveToVertexCount(primitive_type, primitive_count);
  const size_t index_size =
      index_buffer->format == D3DFMT_INDEX32 ? sizeof(uint32_t) : sizeof(uint16_t);
  const size_t index_offset = static_cast<size_t>(start_index) * index_size;
  const int64_t signed_vertex_offset =
      static_cast<int64_t>(g_ffp_state.stream0_offset) +
      static_cast<int64_t>(base_vertex_index) * static_cast<int64_t>(stride);
  if (index_count == 0u ||
      index_offset + static_cast<size_t>(index_count) * index_size >
          index_buffer->data.size() ||
      signed_vertex_offset < 0 ||
      static_cast<uint64_t>(signed_vertex_offset) + stride >
          vertex_buffer->data.size()) {
    return false;
  }

  D3DXMATRIX world_view{};
  D3DXMATRIX wvp{};
  D3DXMatrixMultiply(&world_view,
      reinterpret_cast<const D3DXMATRIX*>(&g_ffp_state.world[0]),
      reinterpret_cast<const D3DXMATRIX*>(&g_ffp_state.view));
  D3DXMatrixMultiply(&wvp, &world_view,
      reinterpret_cast<const D3DXMATRIX*>(&g_ffp_state.proj));

  WasmNativeColorProgram& color = g_native_color_program;
  glUseProgram(color.program);
  glBindBuffer(GL_ARRAY_BUFFER, vertex_buffer->native_gl_buffer);
  glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, index_buffer->native_gl_buffer);
  for (GLuint attribute = 0; attribute <= 6; ++attribute)
    glDisableVertexAttribArray(attribute);
  const auto offset = [signed_vertex_offset](uintptr_t value) {
    return reinterpret_cast<const void*>(
        static_cast<uintptr_t>(signed_vertex_offset) + value);
  };
  glEnableVertexAttribArray(0);
  glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, stride, offset(0));
  glEnableVertexAttribArray(1);
  glVertexAttribPointer(1, 4, GL_UNSIGNED_BYTE, GL_TRUE, stride, offset(12));
  glEnableVertexAttribArray(2);
  glVertexAttribPointer(2, 2, GL_FLOAT, GL_FALSE, stride, offset(16));

  glUniformMatrix4fv(color.uni_wvp, 1, GL_FALSE, &wvp._11);
  glUniformMatrix4fv(color.uni_world_view, 1, GL_FALSE, &world_view._11);
  glUniform2f(color.uni_viewport_inv,
      1.0f / static_cast<float>(std::max<DWORD>(1, g_wasm_d3d9_state.viewport.Width)),
      1.0f / static_cast<float>(std::max<DWORD>(1, g_wasm_d3d9_state.viewport.Height)));
  glUniform2f(color.uni_viewport_origin,
      static_cast<float>(g_wasm_d3d9_state.viewport.X),
      static_cast<float>(g_wasm_d3d9_state.viewport.Y));
  glUniform1i(color.uni_screen_space, 0);
  const bool has_texture0 = BindTextureStage(0);
  glUniform1i(color.uni_sampler0, 0);
  glUniform1i(color.uni_use_texture0, has_texture0 ? 1 : 0);
  glUniform1i(color.uni_color_op0, static_cast<GLint>(color_op0));
  glUniform1i(color.uni_color_arg10, static_cast<GLint>(StageStateValue(
      0, D3DTSS_COLORARG1, D3DTA_TEXTURE)));
  glUniform1i(color.uni_color_arg20, static_cast<GLint>(StageStateValue(
      0, D3DTSS_COLORARG2, D3DTA_DIFFUSE)));
  glUniform1i(color.uni_alpha_op0, static_cast<GLint>(alpha_op0));
  glUniform1i(color.uni_alpha_arg10, static_cast<GLint>(StageStateValue(
      0, D3DTSS_ALPHAARG1, D3DTA_TEXTURE)));
  glUniform1i(color.uni_alpha_arg20, static_cast<GLint>(StageStateValue(
      0, D3DTSS_ALPHAARG2, D3DTA_DIFFUSE)));
  const D3DCOLORVALUE texture_factor =
      ColorValueFromARGB(g_wasm_d3d9_state.texture_factor);
  glUniform4f(color.uni_texture_factor,
      texture_factor.r, texture_factor.g, texture_factor.b, texture_factor.a);

  const bool fog_enabled =
      ((g_debug_ffp_flags & kDebugDisableFog) == 0u) &&
      g_wasm_d3d9_state.fog_enable != 0u &&
      g_wasm_d3d9_state.fog_vertex_mode != D3DFOG_NONE;
  const D3DCOLORVALUE fog_color =
      ColorValueFromARGB(g_wasm_d3d9_state.fog_color);
  glUniform1i(color.uni_fog_enable, fog_enabled ? 1 : 0);
  glUniform1i(color.uni_fog_mode,
      static_cast<GLint>(g_wasm_d3d9_state.fog_vertex_mode));
  glUniform1f(color.uni_fog_start, g_wasm_d3d9_state.fog_start);
  glUniform1f(color.uni_fog_end, g_wasm_d3d9_state.fog_end);
  glUniform1f(color.uni_fog_density, g_wasm_d3d9_state.fog_density);
  glUniform1i(color.uni_range_fog_enable,
      g_wasm_d3d9_state.range_fog_enable != 0u ? 1 : 0);
  glUniform4f(color.uni_fog_color,
      fog_color.r, fog_color.g, fog_color.b, fog_color.a);
  const bool alpha_test_enabled =
      ((g_debug_ffp_flags & kDebugDisableAlphaTest) == 0u) &&
      g_wasm_d3d9_state.alpha_test_enable != 0u &&
      g_wasm_d3d9_state.alpha_func != D3DCMP_ALWAYS;
  glUniform1i(color.uni_alpha_test_enable, alpha_test_enabled ? 1 : 0);
  glUniform1f(color.uni_alpha_ref,
      static_cast<float>(g_wasm_d3d9_state.alpha_ref & 0xFFu) / 255.0f);
  glUniform1i(color.uni_alpha_func,
      static_cast<GLint>(g_wasm_d3d9_state.alpha_func));

  const bool depth_test_enabled =
      g_wasm_d3d9_state.z_enable &&
      ((g_debug_ffp_flags & kDebugDisableDepthTest) == 0u);
  const bool depth_write_enabled =
      g_wasm_d3d9_state.z_write_enable &&
      ((g_debug_ffp_flags & kDebugDisableDepthWrite) == 0u);
  const bool blend_enabled =
      g_wasm_d3d9_state.blend_enabled &&
      ((g_debug_ffp_flags & kDebugDisableBlend) == 0u);
  SetCapabilityCached(GL_DEPTH_TEST, depth_test_enabled);
  SetDepthFuncCached(DepthFuncFromD3D(g_wasm_d3d9_state.z_func));
  SetDepthMaskCached(depth_write_enabled ? GL_TRUE : GL_FALSE);
  SetCapabilityCached(GL_BLEND, blend_enabled);
  if (blend_enabled) ApplyBlendState();
  if ((g_debug_ffp_flags & kDebugDisableCull) != 0u)
    SetCapabilityCached(GL_CULL_FACE, false);
  else
    ApplyCullState(IsMirroredMatrix3x3(
        *reinterpret_cast<const D3DMATRIX*>(&world_view)));
  SetCapabilityCached(GL_SAMPLE_ALPHA_TO_COVERAGE, false);

  glDrawElements(
      GL_TRIANGLES, static_cast<GLsizei>(index_count),
      index_buffer->format == D3DFMT_INDEX32 ? GL_UNSIGNED_INT : GL_UNSIGNED_SHORT,
      reinterpret_cast<const void*>(index_offset));
  const GLenum draw_error = glGetError();
  g_ffp_program.program_bound = false;
  g_ffp_program.vertex_input_bound = false;
  g_ffp_program.index_buffer_bound = false;
  return draw_error == GL_NO_ERROR;
}

bool TryDrawNativeStaticObject(
    D3DPRIMITIVETYPE primitive_type,
    INT base_vertex_index,
    UINT start_index,
    UINT primitive_count,
    DummyDirect3DVertexBuffer9* vertex_buffer,
    DummyDirect3DIndexBuffer9* index_buffer,
    DWORD fvf,
    UINT stride) {
  const bool static_mesh = fvf == 530u && stride == 40u;
  const bool sea_mesh =
      fvf == 578u && stride == 32u &&
      ResolveNativeRenderPass() == WydRenderPass::Water;
  if (!OpenWydNativeRendererEnabled() || primitive_type != D3DPT_TRIANGLELIST ||
      g_active_vs_hash != 0 || g_active_ps_hash != 0 ||
      (!static_mesh && !sea_mesh) || !vertex_buffer || !index_buffer ||
      !EnsureNativeTerrainProgram() ||
      !EnsureNativeVertexBufferResident(vertex_buffer) ||
      !EnsureNativeIndexBufferResident(index_buffer)) {
    return false;
  }

  const UINT index_count = PrimitiveToVertexCount(primitive_type, primitive_count);
  const size_t index_size =
      index_buffer->format == D3DFMT_INDEX32 ? sizeof(uint32_t) : sizeof(uint16_t);
  const size_t index_offset = static_cast<size_t>(start_index) * index_size;
  const int64_t signed_vertex_offset =
      static_cast<int64_t>(g_ffp_state.stream0_offset) +
      static_cast<int64_t>(base_vertex_index) * static_cast<int64_t>(stride);
  if (index_count == 0 ||
      index_offset + static_cast<size_t>(index_count) * index_size >
          index_buffer->data.size() ||
      signed_vertex_offset < 0 ||
      static_cast<uint64_t>(signed_vertex_offset) + stride >
          vertex_buffer->data.size()) {
    return false;
  }

  D3DXMATRIX world_view{};
  if (!ConfigureNativeFixedObjectState(&world_view, true)) return false;
  glBindBuffer(GL_ARRAY_BUFFER, vertex_buffer->native_gl_buffer);
  glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, index_buffer->native_gl_buffer);
  for (GLuint attribute = 0; attribute <= 6; ++attribute)
    glDisableVertexAttribArray(attribute);
  const auto offset = [signed_vertex_offset](uintptr_t value) {
    return reinterpret_cast<const void*>(
        static_cast<uintptr_t>(signed_vertex_offset) + value);
  };
  glEnableVertexAttribArray(0);
  glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, stride, offset(0));
  if (static_mesh) {
    glEnableVertexAttribArray(1);
    glVertexAttribPointer(1, 3, GL_FLOAT, GL_FALSE, stride, offset(12));
    glVertexAttrib4f(2, 1.0f, 1.0f, 1.0f, 1.0f);
    glEnableVertexAttribArray(3);
    glVertexAttribPointer(3, 2, GL_FLOAT, GL_FALSE, stride, offset(24));
    glEnableVertexAttribArray(4);
    glVertexAttribPointer(4, 2, GL_FLOAT, GL_FALSE, stride, offset(32));
  } else {
    // TMSea's RDLVERTEX2 is XYZ + D3DCOLOR + two UV sets.  Its plane normal
    // is fixed upward; keeping it constant avoids manufacturing per-vertex
    // data and preserves the original 32-byte stream unchanged on the GPU.
    glVertexAttrib3f(1, 0.0f, 1.0f, 0.0f);
    glEnableVertexAttribArray(2);
    glVertexAttribPointer(2, 4, GL_UNSIGNED_BYTE, GL_TRUE, stride, offset(12));
    glEnableVertexAttribArray(3);
    glVertexAttribPointer(3, 2, GL_FLOAT, GL_FALSE, stride, offset(16));
    glEnableVertexAttribArray(4);
    glVertexAttribPointer(4, 2, GL_FLOAT, GL_FALSE, stride, offset(24));
  }

  glDrawElements(
      GL_TRIANGLES, static_cast<GLsizei>(index_count),
      index_buffer->format == D3DFMT_INDEX32 ? GL_UNSIGNED_INT : GL_UNSIGNED_SHORT,
      reinterpret_cast<const void*>(index_offset));
  const GLenum draw_error = glGetError();
  g_ffp_program.program_bound = false;
  g_ffp_program.vertex_input_bound = false;
  g_ffp_program.index_buffer_bound = false;
  return draw_error == GL_NO_ERROR;
}

void ReleaseBoundResources() {
  if (g_ffp_state.vertex_decl) {
    g_ffp_state.vertex_decl->Release();
    g_ffp_state.vertex_decl = nullptr;
  }
  if (g_ffp_state.vertex_shader) {
    g_ffp_state.vertex_shader->Release();
    g_ffp_state.vertex_shader = nullptr;
  }
  if (g_ffp_state.pixel_shader) {
    g_ffp_state.pixel_shader->Release();
    g_ffp_state.pixel_shader = nullptr;
  }
  if (g_ffp_state.stream0) {
    g_ffp_state.stream0->Release();
    g_ffp_state.stream0 = nullptr;
  }
  if (g_ffp_state.indices) {
    g_ffp_state.indices->Release();
    g_ffp_state.indices = nullptr;
  }
  for (auto& tex : g_ffp_state.textures) {
    if (tex) {
      tex->Release();
      tex = nullptr;
    }
  }
}

HRESULT EnsureDefaultRenderSurfaces() {
  EnsureFFPStateInitialized();
  const UINT width = std::max<UINT>(1, g_wasm_d3d9_state.viewport.Width);
  const UINT height = std::max<UINT>(1, g_wasm_d3d9_state.viewport.Height);

  if (!g_default_color_surface ||
      g_default_color_surface->width != width ||
      g_default_color_surface->height != height) {
    if (g_default_color_surface) g_default_color_surface->Release();
    g_default_color_surface = new DummyDirect3DSurface9();
    if (!g_default_color_surface) return E_OUTOFMEMORY;
    g_default_color_surface->width = width;
    g_default_color_surface->height = height;
    g_default_color_surface->format = D3DFMT_X8R8G8B8;
    g_default_color_surface->pitch = width * 4;
    g_default_color_surface->is_backbuffer = true;
    g_default_color_surface->stand_alone_data.resize(static_cast<size_t>(g_default_color_surface->pitch) * height, 0);
  }

  if (!g_default_depth_surface ||
      g_default_depth_surface->width != width ||
      g_default_depth_surface->height != height) {
    if (g_default_depth_surface) g_default_depth_surface->Release();
    g_default_depth_surface = new DummyDirect3DSurface9();
    if (!g_default_depth_surface) return E_OUTOFMEMORY;
    g_default_depth_surface->width = width;
    g_default_depth_surface->height = height;
    g_default_depth_surface->format = D3DFMT_D16;
    g_default_depth_surface->pitch = width * 2;
    g_default_depth_surface->stand_alone_data.resize(static_cast<size_t>(g_default_depth_surface->pitch) * height, 0);
  }

  return S_OK;
}

}  // namespace

HRESULT WydD3D9Surface_GetDesc(IDirect3DSurface9* surface, D3DSURFACE_DESC* desc) {
  if (!surface || !desc) return E_POINTER;
  auto* s = AsSurface(surface);
  if (!s) return D3DERR_INVALIDCALL;
  std::memset(desc, 0, sizeof(*desc));
  desc->Format = s->format;
  desc->Type = D3DRTYPE_SURFACE;
  desc->Usage = 0;
  desc->Pool = D3DPOOL_MANAGED;
  desc->MultiSampleType = D3DMULTISAMPLE_NONE;
  desc->MultiSampleQuality = 0;
  desc->Width = s->width;
  desc->Height = s->height;
  return S_OK;
}

HRESULT WydD3D9Surface_LockRect(IDirect3DSurface9* surface, D3DLOCKED_RECT* locked_rect, const RECT* rect, DWORD) {
  if (!surface || !locked_rect) return E_POINTER;
  auto* s = AsSurface(surface);
  if (!s) return D3DERR_INVALIDCALL;

  uint8_t* bits = nullptr;
  UINT pitch = s->pitch;

  if (s->owner) {
    bits = s->owner->pixels.data();
    pitch = s->owner->pitch;
  } else if (!s->stand_alone_data.empty()) {
    bits = s->stand_alone_data.data();
  }
  if (!bits) return D3DERR_INVALIDCALL;

  if (rect) {
    const int x = std::max(0, static_cast<int>(rect->left));
    const int y = std::max(0, static_cast<int>(rect->top));
    const int bpp = BytesPerPixelForFormat(s->format);
    bits += static_cast<size_t>(y) * pitch + static_cast<size_t>(x) * static_cast<size_t>(bpp);
  }

  locked_rect->Pitch = static_cast<INT>(pitch);
  locked_rect->pBits = bits;
  s->locked = true;
  return S_OK;
}

HRESULT WydD3D9Surface_UnlockRect(IDirect3DSurface9* surface) {
  if (!surface) return E_POINTER;
  auto* s = AsSurface(surface);
  if (!s) return D3DERR_INVALIDCALL;
  s->locked = false;
  if (s->owner) {
    s->owner->embedded_mips.clear();
    s->owner->optimized_hd_mips.clear();
    s->owner->optimized_hd_valid = false;
    s->owner->optimized_hd_checked = true;
    s->owner->gl_dirty = true;
  }
  return S_OK;
}

HRESULT WydD3D9Texture_GetLevelDesc(IDirect3DBaseTexture9* texture, UINT level, D3DSURFACE_DESC* desc) {
  if (!texture || !desc) return E_POINTER;
  if (level != 0) return D3DERR_INVALIDCALL;
  auto* tex = AsTexture(texture);
  if (!tex) return D3DERR_INVALIDCALL;
  std::memset(desc, 0, sizeof(*desc));
  desc->Format = tex->format;
  desc->Type = D3DRTYPE_SURFACE;
  desc->Usage = 0;
  desc->Pool = tex->pool;
  desc->MultiSampleType = D3DMULTISAMPLE_NONE;
  desc->MultiSampleQuality = 0;
  desc->Width = tex->width;
  desc->Height = tex->height;
  return S_OK;
}

HRESULT WydD3D9Texture_GetSurfaceLevel(IDirect3DTexture9* texture, UINT level, IDirect3DSurface9** pp_surface_level) {
  if (!texture || !pp_surface_level) return E_POINTER;
  *pp_surface_level = nullptr;
  if (level != 0) return D3DERR_INVALIDCALL;
  auto* tex = AsTexture(texture);
  if (!tex) return D3DERR_INVALIDCALL;

  auto* surface = new DummyDirect3DSurface9();
  if (!surface) return E_OUTOFMEMORY;
  surface->owner = tex;
  tex->AddRef();
  surface->width = tex->width;
  surface->height = tex->height;
  surface->format = tex->format;
  surface->pitch = tex->pitch;
  *pp_surface_level = surface;
  return S_OK;
}

HRESULT WydD3D9Texture_LockRect(
    IDirect3DTexture9* texture,
    UINT level,
    D3DLOCKED_RECT* locked_rect,
    const RECT* rect,
    DWORD) {
  if (!texture || !locked_rect) return E_POINTER;
  if (level != 0) return D3DERR_INVALIDCALL;
  auto* tex = AsTexture(texture);
  if (!tex) return D3DERR_INVALIDCALL;

  uint8_t* bits = tex->pixels.data();
  if (!bits) return D3DERR_INVALIDCALL;

  if (rect) {
    const int x = std::max(0, static_cast<int>(rect->left));
    const int y = std::max(0, static_cast<int>(rect->top));
    bits += static_cast<size_t>(y) * tex->pitch + static_cast<size_t>(x) * static_cast<size_t>(tex->bytes_per_pixel);
  }

  locked_rect->Pitch = static_cast<INT>(tex->pitch);
  locked_rect->pBits = bits;
  tex->locked = true;
  return S_OK;
}

HRESULT WydD3D9Texture_UnlockRect(IDirect3DTexture9* texture, UINT level) {
  if (!texture) return E_POINTER;
  if (level != 0) return D3DERR_INVALIDCALL;
  auto* tex = AsTexture(texture);
  if (!tex) return D3DERR_INVALIDCALL;
  tex->locked = false;
  tex->embedded_mips.clear();
  tex->optimized_hd_mips.clear();
  tex->optimized_hd_valid = false;
  tex->optimized_hd_checked = true;
  tex->gl_dirty = true;
  return S_OK;
}

HRESULT WydD3D9VertexBuffer_GetDesc(IDirect3DVertexBuffer9* vb, D3DVERTEXBUFFER_DESC* desc) {
  if (!vb || !desc) return E_POINTER;
  auto* buffer = AsVertexBuffer(vb);
  if (!buffer) return D3DERR_INVALIDCALL;
  std::memset(desc, 0, sizeof(*desc));
  desc->Format = D3DFMT_UNKNOWN;
  desc->Type = D3DRTYPE_SURFACE;
  desc->Usage = buffer->usage;
  desc->Pool = buffer->pool;
  desc->Size = static_cast<UINT>(buffer->data.size());
  desc->FVF = buffer->fvf;
  return S_OK;
}

HRESULT WydD3D9VertexBuffer_Lock(
    IDirect3DVertexBuffer9* vb,
    UINT offset_to_lock,
    UINT size_to_lock,
    void** ppb_data,
    DWORD) {
  if (!vb || !ppb_data) return E_POINTER;
  auto* buffer = AsVertexBuffer(vb);
  if (!buffer) return D3DERR_INVALIDCALL;
  *ppb_data = nullptr;
  if (offset_to_lock > buffer->data.size()) return D3DERR_INVALIDCALL;
  if (size_to_lock == 0) size_to_lock = static_cast<UINT>(buffer->data.size() - offset_to_lock);
  if (offset_to_lock + size_to_lock > buffer->data.size()) return D3DERR_INVALIDCALL;
  *ppb_data = buffer->data.data() + offset_to_lock;
  buffer->locked = true;
  return S_OK;
}

HRESULT WydD3D9VertexBuffer_Unlock(IDirect3DVertexBuffer9* vb) {
  if (!vb) return E_POINTER;
  auto* buffer = AsVertexBuffer(vb);
  if (!buffer) return D3DERR_INVALIDCALL;
  buffer->locked = false;
  ++buffer->native_generation;
  EnsureNativeVertexBufferResident(buffer);
  return S_OK;
}

HRESULT WydD3D9IndexBuffer_GetDesc(IDirect3DIndexBuffer9* ib, D3DINDEXBUFFER_DESC* desc) {
  if (!ib || !desc) return E_POINTER;
  auto* buffer = AsIndexBuffer(ib);
  if (!buffer) return D3DERR_INVALIDCALL;
  std::memset(desc, 0, sizeof(*desc));
  desc->Format = buffer->format;
  desc->Type = D3DRTYPE_SURFACE;
  desc->Usage = buffer->usage;
  desc->Pool = buffer->pool;
  desc->Size = static_cast<UINT>(buffer->data.size());
  return S_OK;
}

HRESULT WydD3D9IndexBuffer_Lock(
    IDirect3DIndexBuffer9* ib,
    UINT offset_to_lock,
    UINT size_to_lock,
    void** ppb_data,
    DWORD) {
  if (!ib || !ppb_data) return E_POINTER;
  auto* buffer = AsIndexBuffer(ib);
  if (!buffer) return D3DERR_INVALIDCALL;
  *ppb_data = nullptr;
  if (offset_to_lock > buffer->data.size()) return D3DERR_INVALIDCALL;
  if (size_to_lock == 0) size_to_lock = static_cast<UINT>(buffer->data.size() - offset_to_lock);
  if (offset_to_lock + size_to_lock > buffer->data.size()) return D3DERR_INVALIDCALL;
  *ppb_data = buffer->data.data() + offset_to_lock;
  buffer->locked = true;
  return S_OK;
}

HRESULT WydD3D9IndexBuffer_Unlock(IDirect3DIndexBuffer9* ib) {
  if (!ib) return E_POINTER;
  auto* buffer = AsIndexBuffer(ib);
  if (!buffer) return D3DERR_INVALIDCALL;
  buffer->locked = false;
  ++buffer->native_generation;
  EnsureNativeIndexBufferResident(buffer);
  return S_OK;
}

extern "C" uint32_t wyd_native_renderer_buffer_uploads() {
  return static_cast<uint32_t>(g_native_buffer_uploads);
}

extern "C" uint32_t wyd_native_renderer_buffer_upload_bytes_low() {
  return static_cast<uint32_t>(g_native_buffer_upload_bytes);
}

extern "C" uint32_t wyd_native_renderer_resident_draws() {
  return static_cast<uint32_t>(g_native_resident_draws);
}

extern "C" uint32_t wyd_native_renderer_actor_failure_reason() {
  return g_native_actor_failure_reason;
}

extern "C" const char* wyd_native_renderer_actor_error() {
  return g_native_actor_error;
}

extern "C" void wyd_compare_latch_3d_state() {
  EnsureFFPStateInitialized();
  if (!g_compare_3d_state.armed) return;

  g_compare_3d_state.matrices[0] = g_ffp_state.world[0];
  g_compare_3d_state.matrices[1] = g_ffp_state.view;
  g_compare_3d_state.matrices[2] = g_ffp_state.proj;
  g_compare_3d_state.draw_serial = static_cast<uint32_t>(
      g_ffp_state.draw_calls - g_compare_3d_state.begin_draw_calls);
  g_compare_3d_state.sequence += 1;
  g_compare_3d_state.valid = true;
  g_compare_3d_state.armed = false;
}

extern "C" uint32_t wyd_compare_3d_state_sequence() {
  return g_compare_3d_state.sequence;
}

extern "C" uint32_t wyd_compare_3d_state_valid() {
  return g_compare_3d_state.valid ? 1u : 0u;
}

extern "C" uint32_t wyd_compare_3d_state_frame_serial() {
  return g_compare_3d_state.frame_serial;
}

extern "C" uint32_t wyd_compare_3d_state_draw_serial() {
  return g_compare_3d_state.draw_serial;
}

extern "C" const float* wyd_compare_3d_state_matrices() {
  static_assert(
      sizeof(D3DMATRIX) == sizeof(float) * 16u,
      "D3DMATRIX must contain exactly sixteen contiguous floats");
  return &g_compare_3d_state.matrices[0]._11;
}

extern "C" float wyd_compare_3d_state_matrix_value(uint32_t index) {
  if (index >= 48u) return 0.0f;
  const float* values = &g_compare_3d_state.matrices[0]._11;
  return values[index];
}

HRESULT WydD3D9Device_SetTransform(IDirect3DDevice9*, D3DTRANSFORMSTATETYPE state, const D3DMATRIX* mat) {
  EnsureFFPStateInitialized();
  if (!mat) return E_POINTER;

  if (state == D3DTS_VIEW) {
    g_ffp_state.view = *mat;
    g_directional_light_view_dirty = true;
    return S_OK;
  }
  if (state == D3DTS_PROJECTION) {
    g_ffp_state.proj = *mat;
    return S_OK;
  }
  if (state >= D3DTS_TEXTURE0 && state <= D3DTS_TEXTURE7) {
    const int tex_index = static_cast<int>(state - D3DTS_TEXTURE0);
    if (tex_index >= 0 && tex_index < kMaxTextureStages) {
      g_ffp_state.tex[tex_index] = *mat;
      return S_OK;
    }
  }
  if (state >= D3DTS_WORLD) {
    const int index = static_cast<int>(state - D3DTS_WORLD);
    if (index >= 0 && index < kMaxWorldMatrices) {
      g_ffp_state.world[index] = *mat;
      return S_OK;
    }
  }

  return S_OK;
}

HRESULT WydD3D9Device_SetTexture(IDirect3DDevice9*, DWORD stage, IDirect3DBaseTexture9* texture) {
  EnsureFFPStateInitialized();
  if (stage >= kMaxTextureStages) return D3DERR_INVALIDCALL;
  if (TextureHasCategory(texture, kTexCatSky)) {
    if (stage == 0) g_set_texture_stage0_sky_calls += 1;
    if (stage == 1) g_set_texture_stage1_sky_calls += 1;
  }
  auto& slot = g_ffp_state.textures[stage];
  if (slot == texture) return S_OK;
  if (slot) slot->Release();
  slot = texture;
  if (slot) slot->AddRef();
  return S_OK;
}

HRESULT WydD3D9Device_SetTextureStageState(
    IDirect3DDevice9*,
    DWORD stage,
    D3DTEXTURESTAGESTATETYPE type,
    DWORD value) {
  EnsureFFPStateInitialized();
  if (stage >= kMaxTextureStages) return D3DERR_INVALIDCALL;
  if (stage == 0 && type == D3DTSS_COLOROP) {
    g_set_stage0_colorop_last_value = value;
    if (value == D3DTOP_ADDSIGNED) g_set_stage0_colorop8_calls += 1;
    if (value == D3DTOP_MODULATE) g_set_stage0_colorop4_calls += 1;
  }
  const int idx = static_cast<int>(type);
  if (idx >= 0 && idx < static_cast<int>(g_ffp_state.tex_stage[stage].size())) {
    g_ffp_state.tex_stage[stage][idx] = value;
  }
  return S_OK;
}

HRESULT WydD3D9Device_SetSamplerState(IDirect3DDevice9*, DWORD sampler, D3DSAMPLERSTATETYPE type, DWORD value) {
  EnsureFFPStateInitialized();
  if (sampler >= kMaxTextureStages) return D3DERR_INVALIDCALL;
  const int idx = static_cast<int>(type);
  if (idx >= 0 && idx < static_cast<int>(g_ffp_state.sampler[sampler].size())) {
    g_ffp_state.sampler[sampler][idx] = value;
  }
  return S_OK;
}

HRESULT WydD3D9Device_SetFVF(IDirect3DDevice9*, DWORD fvf) {
  EnsureFFPStateInitialized();
  if (g_ffp_state.vertex_decl) {
    g_ffp_state.vertex_decl->Release();
    g_ffp_state.vertex_decl = nullptr;
  }
  if (g_ffp_state.vertex_shader) {
    g_ffp_state.vertex_shader->Release();
    g_ffp_state.vertex_shader = nullptr;
    g_active_vs_hash = 0;
  }
  g_ffp_state.current_fvf = fvf;
  return S_OK;
}

HRESULT WydD3D9Device_SetStreamSource(
    IDirect3DDevice9*,
    UINT stream,
    IDirect3DVertexBuffer9* vb,
    UINT offset,
    UINT stride) {
  EnsureFFPStateInitialized();
  if (stream != 0) return S_OK;
  if (g_ffp_state.stream0 == vb && g_ffp_state.stream0_offset == offset && g_ffp_state.stream0_stride == stride) return S_OK;
  if (g_ffp_state.stream0) g_ffp_state.stream0->Release();
  g_ffp_state.stream0 = vb;
  if (g_ffp_state.stream0) g_ffp_state.stream0->AddRef();
  g_ffp_state.stream0_offset = offset;
  g_ffp_state.stream0_stride = stride;
  return S_OK;
}

HRESULT WydD3D9Device_SetIndices(IDirect3DDevice9*, IDirect3DIndexBuffer9* ib) {
  EnsureFFPStateInitialized();
  if (g_ffp_state.indices == ib) return S_OK;
  if (g_ffp_state.indices) g_ffp_state.indices->Release();
  g_ffp_state.indices = ib;
  if (g_ffp_state.indices) g_ffp_state.indices->AddRef();
  return S_OK;
}

HRESULT WydD3D9Device_CreateVertexDeclaration(
    IDirect3DDevice9*,
    const D3DVERTEXELEMENT9* declaration,
    IDirect3DVertexDeclaration9** pp_decl) {
  if (!pp_decl) return E_POINTER;
  *pp_decl = new DummyDirect3DVertexDeclaration9(declaration);
  return (*pp_decl) ? S_OK : E_OUTOFMEMORY;
}

HRESULT WydD3D9Device_SetVertexDeclaration(IDirect3DDevice9*, IDirect3DVertexDeclaration9* decl) {
  EnsureFFPStateInitialized();
  if (g_ffp_state.vertex_decl == decl) return S_OK;
  if (g_ffp_state.vertex_decl) g_ffp_state.vertex_decl->Release();
  g_ffp_state.vertex_decl = decl;
  if (g_ffp_state.vertex_decl) g_ffp_state.vertex_decl->AddRef();
  return S_OK;
}

HRESULT WydD3D9Device_CreateVertexShader(
    IDirect3DDevice9*,
    const DWORD* function_code,
    IDirect3DVertexShader9** pp_shader) {
  if (!pp_shader) return E_POINTER;
  auto* shader = new DummyDirect3DVertexShader9(function_code);
  *pp_shader = shader;
  if (!shader) return E_OUTOFMEMORY;
  TrackShaderCreate(&g_vs_telemetry, shader->hash, shader->dword_count, shader->version_token);
  return S_OK;
}

HRESULT WydD3D9Device_SetVertexShader(IDirect3DDevice9*, IDirect3DVertexShader9* shader) {
  EnsureFFPStateInitialized();
  if (g_ffp_state.vertex_shader == shader) return S_OK;
  if (g_ffp_state.vertex_shader) g_ffp_state.vertex_shader->Release();
  g_ffp_state.vertex_shader = shader;
  if (g_ffp_state.vertex_shader) g_ffp_state.vertex_shader->AddRef();
  if (auto* vs = AsVertexShader(shader)) {
    g_active_vs_hash = vs->hash;
    g_vs_bind_calls += 1;
    TrackShaderBind(&g_vs_telemetry, vs->hash);
  } else {
    g_active_vs_hash = 0;
  }
  return S_OK;
}

HRESULT WydD3D9Device_SetVertexShaderConstantF(
    IDirect3DDevice9*,
    UINT start_register,
    const float* constants,
    UINT vector4f_count) {
  EnsureFFPStateInitialized();
  if (!constants && vector4f_count > 0) return E_POINTER;
  const size_t begin = static_cast<size_t>(start_register) * 4u;
  const size_t count = static_cast<size_t>(vector4f_count) * 4u;
  if (begin >= g_ffp_state.vertex_shader_constants.size()) return S_OK;
  const size_t writable = std::min(count, g_ffp_state.vertex_shader_constants.size() - begin);
  if (writable > 0 && constants) {
    std::memcpy(
        g_ffp_state.vertex_shader_constants.data() + begin,
        constants,
        writable * sizeof(float));
  }
  return S_OK;
}

HRESULT WydD3D9Device_CreatePixelShader(
    IDirect3DDevice9*,
    const DWORD* function_code,
    IDirect3DPixelShader9** pp_shader) {
  if (!pp_shader) return E_POINTER;
  auto* shader = new DummyDirect3DPixelShader9(function_code);
  *pp_shader = shader;
  if (!shader) return E_OUTOFMEMORY;
  TrackShaderCreate(&g_ps_telemetry, shader->hash, shader->dword_count, shader->version_token);
  return S_OK;
}

HRESULT WydD3D9Device_SetPixelShader(IDirect3DDevice9*, IDirect3DPixelShader9* shader) {
  EnsureFFPStateInitialized();
  if (g_ffp_state.pixel_shader == shader) return S_OK;
  if (g_ffp_state.pixel_shader) g_ffp_state.pixel_shader->Release();
  g_ffp_state.pixel_shader = shader;
  if (g_ffp_state.pixel_shader) g_ffp_state.pixel_shader->AddRef();
  if (auto* ps = AsPixelShader(shader)) {
    g_active_ps_hash = ps->hash;
    g_ps_bind_calls += 1;
    TrackShaderBind(&g_ps_telemetry, ps->hash);
  } else {
    g_active_ps_hash = 0;
  }
  return S_OK;
}

HRESULT WydD3D9Device_DrawPrimitiveUP(
    IDirect3DDevice9*,
    D3DPRIMITIVETYPE primitive_type,
    UINT primitive_count,
    const void* vertex_stream_zero_data,
    UINT vertex_stream_zero_stride) {
  if (!EnsureWasmContext()) return E_FAIL;
  EnsureFFPStateInitialized();
  const UINT native_vertex_count =
      PrimitiveToVertexCount(primitive_type, primitive_count);
  RecordNativeRenderCommand(
      nullptr,
      nullptr,
      vertex_stream_zero_stride,
      0,
      native_vertex_count);
  if (CurrentDrawUsesTextureCategory(kTexCatSky)) {
    g_draw_attempts_with_sky_texture += 1;
    g_draw_attempts_with_sky_texture_up += 1;
    g_draw_attempts_with_sky_last_fvf = g_ffp_state.current_fvf;
  }

  if (g_ffp_state.vertex_shader || g_ffp_state.pixel_shader) {
    // UP draws do not carry enough declaration metadata to replay arbitrary
    // programmable VS bytecode yet. Indexed VB draws below can CPU-replay the
    // skinning shader path when a D3DVERTEXELEMENT9 declaration is active.
    if (g_active_vs_hash != 0) {
      g_draws_with_vs += 1;
      TrackShaderDrawSkipped(&g_vs_telemetry, g_active_vs_hash);
    }
    if (g_active_ps_hash != 0) {
      g_draws_with_ps += 1;
      TrackShaderDrawSkipped(&g_ps_telemetry, g_active_ps_hash);
    }
    g_ffp_state.shader_draw_skipped += 1;
    g_ffp_state.primitive_count += primitive_count;
    ResetUPStreamState(false);
    return S_OK;
  }

  const UINT vertex_count = PrimitiveToVertexCount(primitive_type, primitive_count);
  if (vertex_count == 0 || !vertex_stream_zero_data || vertex_stream_zero_stride == 0) return D3DERR_INVALIDCALL;

  const DWORD fvf = g_ffp_state.current_fvf;
  if (CollectDetailedTelemetry()) {
    TrackDrawFVF(fvf);
    TrackFVF322Path(fvf, 0);
  }
  if (ShouldSkipFVFDraw(fvf)) return S_OK;
  const UINT stride = EffectiveStride(fvf, vertex_stream_zero_stride);
  if (stride == 0) return D3DERR_INVALIDCALL;

  if (TryDrawNativeTerrainUP(
          primitive_type,
          vertex_count,
          vertex_stream_zero_data,
          stride,
          fvf)) {
    OpenWydNativeRendererPromoteLastCommand();
    g_ffp_state.draw_calls += 1;
    g_ffp_state.primitive_count += primitive_count;
    ResetUPStreamState(false);
    return S_OK;
  }
  if (TryDrawNativeColorVertexUP(
          primitive_type,
          vertex_count,
          vertex_stream_zero_data,
          stride,
          fvf)) {
    OpenWydNativeRendererPromoteLastCommand();
    g_ffp_state.draw_calls += 1;
    g_ffp_state.primitive_count += primitive_count;
    ResetUPStreamState(false);
    return S_OK;
  }

  std::vector<FFPVertex>& vertices = g_draw_scratch.decoded_vertices;
  vertices.clear();
  HRESULT hr = BuildVerticesFromLinearStream(
      static_cast<const uint8_t*>(vertex_stream_zero_data),
      vertex_count,
      stride,
      fvf,
      &vertices);
  if (FAILED(hr)) {
    ResetUPStreamState(false);
    return hr;
  }

  if (!UploadAndDraw(PrimitiveToGL(primitive_type), vertices, nullptr)) {
    ResetUPStreamState(false);
    return E_FAIL;
  }
  g_ffp_state.draw_calls += 1;
  g_ffp_state.primitive_count += primitive_count;
  ResetUPStreamState(false);
  return S_OK;
}

HRESULT WydD3D9Device_DrawIndexedPrimitiveUP(
    IDirect3DDevice9*,
    D3DPRIMITIVETYPE primitive_type,
    UINT min_vertex_index,
    UINT num_vertices,
    UINT primitive_count,
    const void* index_data,
    D3DFORMAT index_data_format,
    const void* vertex_stream_zero_data,
    UINT vertex_stream_zero_stride) {
  if (!EnsureWasmContext()) return E_FAIL;
  EnsureFFPStateInitialized();
  const UINT native_index_count =
      PrimitiveToVertexCount(primitive_type, primitive_count);
  RecordNativeRenderCommand(
      nullptr,
      nullptr,
      vertex_stream_zero_stride,
      0,
      native_index_count);
  if (CurrentDrawUsesTextureCategory(kTexCatSky)) {
    g_draw_attempts_with_sky_texture += 1;
    g_draw_attempts_with_sky_texture_up += 1;
    g_draw_attempts_with_sky_last_fvf = g_ffp_state.current_fvf;
  }
  if (g_ffp_state.vertex_shader || g_ffp_state.pixel_shader) {
    // See DrawPrimitiveUP: declaration-less UP shader draws stay skipped until
    // the bytecode translator path is connected.
    if (g_active_vs_hash != 0) {
      g_draws_with_vs += 1;
      TrackShaderDrawSkipped(&g_vs_telemetry, g_active_vs_hash);
    }
    if (g_active_ps_hash != 0) {
      g_draws_with_ps += 1;
      TrackShaderDrawSkipped(&g_ps_telemetry, g_active_ps_hash);
    }
    g_ffp_state.shader_draw_skipped += 1;
    g_ffp_state.primitive_count += primitive_count;
    ResetUPStreamState(true);
    return S_OK;
  }
  if (!index_data || !vertex_stream_zero_data || num_vertices == 0) return D3DERR_INVALIDCALL;

  const DWORD fvf = g_ffp_state.current_fvf;
  if (CollectDetailedTelemetry()) {
    TrackDrawFVF(fvf);
    TrackFVF322Path(fvf, 1);
  }
  if (ShouldSkipFVFDraw(fvf)) return S_OK;
  const UINT stride = EffectiveStride(fvf, vertex_stream_zero_stride);
  if (stride == 0) return D3DERR_INVALIDCALL;

  if (TryDrawNativeColorIndexedUP(
          primitive_type,
          min_vertex_index,
          num_vertices,
          primitive_count,
          index_data,
          index_data_format,
          vertex_stream_zero_data,
          stride,
          fvf)) {
    OpenWydNativeRendererPromoteLastCommand();
    g_ffp_state.draw_calls += 1;
    g_ffp_state.primitive_count += primitive_count;
    ResetUPStreamState(true);
    return S_OK;
  }

  std::vector<FFPVertex>& vertices = g_draw_scratch.decoded_vertices;
  vertices.clear();
  HRESULT hr = BuildVerticesFromLinearStream(
      static_cast<const uint8_t*>(vertex_stream_zero_data) + static_cast<size_t>(min_vertex_index) * stride,
      num_vertices,
      stride,
      fvf,
      &vertices);
  if (FAILED(hr)) {
    ResetUPStreamState(true);
    return hr;
  }

  const UINT index_count = PrimitiveToVertexCount(primitive_type, primitive_count);
  if (index_count == 0) return D3DERR_INVALIDCALL;
  std::vector<uint32_t>& indices = g_draw_scratch.decoded_indices;
  indices.clear();
  indices.reserve(index_count);

  if (index_data_format == D3DFMT_INDEX16) {
    auto* idx16 = static_cast<const uint16_t*>(index_data);
    bool invalid_index = false;
    for (UINT i = 0; i < index_count; ++i) {
      int32_t v = static_cast<int32_t>(idx16[i]) - static_cast<int32_t>(min_vertex_index);
      if (v < 0 || static_cast<UINT>(v) >= num_vertices) {
        invalid_index = true;
        g_invalid_indices_total += 1;
        continue;
      }
      indices.push_back(static_cast<uint32_t>(v));
    }
    if (invalid_index) {
      g_invalid_indexed_draws += 1;
      ResetUPStreamState(true);
      return S_OK;
    }
  } else if (index_data_format == D3DFMT_INDEX32) {
    auto* idx32 = static_cast<const uint32_t*>(index_data);
    bool invalid_index = false;
    for (UINT i = 0; i < index_count; ++i) {
      int64_t v = static_cast<int64_t>(idx32[i]) - static_cast<int64_t>(min_vertex_index);
      if (v < 0 || static_cast<UINT>(v) >= num_vertices) {
        invalid_index = true;
        g_invalid_indices_total += 1;
        continue;
      }
      indices.push_back(static_cast<uint32_t>(v));
    }
    if (invalid_index) {
      g_invalid_indexed_draws += 1;
      ResetUPStreamState(true);
      return S_OK;
    }
  } else {
    return D3DERR_INVALIDCALL;
  }

  if (!UploadAndDraw(PrimitiveToGL(primitive_type), vertices, &indices)) {
    ResetUPStreamState(true);
    return E_FAIL;
  }
  g_ffp_state.draw_calls += 1;
  g_ffp_state.primitive_count += primitive_count;
  ResetUPStreamState(true);
  return S_OK;
}

HRESULT WydD3D9Device_DrawIndexedPrimitive(
    IDirect3DDevice9*,
    D3DPRIMITIVETYPE primitive_type,
    INT base_vertex_index,
    UINT min_vertex_index,
    UINT num_vertices,
    UINT start_index,
    UINT primitive_count) {
  if (!EnsureWasmContext()) return E_FAIL;
  EnsureFFPStateInitialized();
  const UINT native_index_count =
      PrimitiveToVertexCount(primitive_type, primitive_count);
  RecordNativeRenderCommand(
      AsVertexBuffer(g_ffp_state.stream0),
      AsIndexBuffer(g_ffp_state.indices),
      g_ffp_state.stream0_stride,
      start_index,
      native_index_count);
  if (CurrentDrawUsesTextureCategory(kTexCatSky)) {
    g_draw_attempts_with_sky_texture += 1;
    g_draw_attempts_with_sky_texture_indexed += 1;
    g_draw_attempts_with_sky_last_fvf = g_ffp_state.current_fvf;
  }

  if (g_ffp_state.pixel_shader || (g_ffp_state.vertex_shader && !AsVertexDeclaration(g_ffp_state.vertex_decl))) {
    if (g_active_vs_hash != 0) {
      g_draws_with_vs += 1;
      TrackShaderDrawSkipped(&g_vs_telemetry, g_active_vs_hash);
    }
    if (g_active_ps_hash != 0) {
      g_draws_with_ps += 1;
      TrackShaderDrawSkipped(&g_ps_telemetry, g_active_ps_hash);
    }
    g_ffp_state.shader_draw_skipped += 1;
    g_ffp_state.primitive_count += primitive_count;
    return S_OK;
  }

  auto* vb = AsVertexBuffer(g_ffp_state.stream0);
  auto* ib = AsIndexBuffer(g_ffp_state.indices);
  if (!vb || !ib) return D3DERR_INVALIDCALL;

  if (auto* decl = AsVertexDeclaration(g_ffp_state.vertex_decl)) {
    const UINT stride = g_ffp_state.stream0_stride;
    if (stride == 0) return D3DERR_INVALIDCALL;
    if (g_ffp_state.stream0_offset >= vb->data.size()) return D3DERR_INVALIDCALL;

    const uint8_t* vb_data = vb->data.data() + g_ffp_state.stream0_offset;
    const size_t vb_bytes = vb->data.size() - g_ffp_state.stream0_offset;
    const UINT vertex_total = static_cast<UINT>(vb_bytes / stride);
    if (vertex_total == 0) return D3DERR_INVALIDCALL;

    const UINT index_count = PrimitiveToVertexCount(primitive_type, primitive_count);
    if (index_count == 0) return D3DERR_INVALIDCALL;
    std::vector<uint32_t>& indices = g_draw_scratch.decoded_indices;
    indices.clear();
    uint32_t min_index_used = 0;
    uint32_t max_index_used = 0;
    bool invalid_index = false;
    HRESULT hr = BuildIndexedDrawIndices(
        ib,
        start_index,
        index_count,
        base_vertex_index,
        vertex_total,
        &indices,
        &min_index_used,
        &max_index_used,
        &invalid_index);
    if (FAILED(hr)) return hr;
    if (invalid_index) return S_OK;

    if (TryDrawNativeActor(
            primitive_type,
            base_vertex_index,
            start_index,
            primitive_count,
            vb,
            ib,
            *decl)) {
      OpenWydNativeRendererPromoteLastCommand();
      if (g_active_vs_hash != 0) {
        g_draws_with_vs += 1;
        TrackShaderDrawUsed(&g_vs_telemetry, g_active_vs_hash);
      }
      g_ffp_state.draw_calls += 1;
      g_ffp_state.primitive_count += primitive_count;
      return S_OK;
    }

    std::vector<FFPVertex>& vertices = g_draw_scratch.decoded_vertices;
    vertices.clear();
    UINT compact_vertex_count = 0;
    if (ShouldUseIndexedCompactRange(
            indices,
            vertex_total,
            min_index_used,
            max_index_used,
            &compact_vertex_count)) {
      hr = BuildVerticesFromDeclarationStream(
          vb_data + static_cast<size_t>(min_index_used) * stride,
          compact_vertex_count,
          stride,
          *decl,
          &vertices,
          vb_data,
          vertex_total);
      if (FAILED(hr)) return hr;
      RemapIndicesToCompactRange(&indices, min_index_used);
      g_decl_indexed_compact_draws += 1;
      g_decl_indexed_compact_source_vertices += vertex_total;
      g_decl_indexed_compact_vertices_decoded += compact_vertex_count;
      if (vertex_total > compact_vertex_count) {
        g_decl_indexed_compact_vertices_saved += vertex_total - compact_vertex_count;
      }
    } else {
      hr = BuildVerticesFromDeclarationStream(vb_data, vertex_total, stride, *decl, &vertices);
      if (FAILED(hr)) return hr;
    }

    const DWORD saved_current_fvf = g_ffp_state.current_fvf;
    g_ffp_state.current_fvf = vb->fvf;
    const bool uploaded = UploadAndDraw(PrimitiveToGL(primitive_type), vertices, &indices);
    g_ffp_state.current_fvf = saved_current_fvf;
    if (!uploaded) return E_FAIL;
    if (g_active_vs_hash != 0) {
      g_draws_with_vs += 1;
      TrackShaderDrawUsed(&g_vs_telemetry, g_active_vs_hash);
    }
    if (g_active_ps_hash != 0) {
      g_draws_with_ps += 1;
      TrackShaderDrawUsed(&g_ps_telemetry, g_active_ps_hash);
    }
    g_ffp_state.draw_calls += 1;
    g_ffp_state.primitive_count += primitive_count;
    return S_OK;
  }

  const DWORD fvf = g_ffp_state.current_fvf ? g_ffp_state.current_fvf : vb->fvf;
  if (CollectDetailedTelemetry()) {
    TrackDrawFVF(fvf);
    TrackFVF322Path(fvf, 2);
  }
  if (ShouldSkipFVFDraw(fvf)) return S_OK;
  const UINT stride = EffectiveStride(fvf, g_ffp_state.stream0_stride);
  if (stride == 0) return D3DERR_INVALIDCALL;
  if (g_ffp_state.stream0_offset >= vb->data.size()) return D3DERR_INVALIDCALL;
  const uint8_t* vb_data = vb->data.data() + g_ffp_state.stream0_offset;
  const size_t vb_bytes = vb->data.size() - g_ffp_state.stream0_offset;
  const UINT vertex_total = static_cast<UINT>(vb_bytes / stride);
  if (vertex_total == 0) return D3DERR_INVALIDCALL;

  const UINT index_count = PrimitiveToVertexCount(primitive_type, primitive_count);
  if (index_count == 0) return D3DERR_INVALIDCALL;
  std::vector<uint32_t>& indices = g_draw_scratch.decoded_indices;
  indices.clear();
  uint32_t min_index_used = 0;
  uint32_t max_index_used = 0;
  bool invalid_index = false;
  HRESULT hr = BuildIndexedDrawIndices(
      ib,
      start_index,
      index_count,
      base_vertex_index,
      vertex_total,
      &indices,
      &min_index_used,
      &max_index_used,
      &invalid_index);
  if (FAILED(hr)) return hr;
  if (invalid_index) return S_OK;

  if (TryDrawNativeColorObject(
          primitive_type,
          base_vertex_index,
          start_index,
          primitive_count,
          vb,
          ib,
          fvf,
          stride)) {
    OpenWydNativeRendererPromoteLastCommand();
    g_ffp_state.draw_calls += 1;
    g_ffp_state.primitive_count += primitive_count;
    return S_OK;
  }

  if (TryDrawNativeStaticObject(
          primitive_type,
          base_vertex_index,
          start_index,
          primitive_count,
          vb,
          ib,
          fvf,
          stride)) {
    OpenWydNativeRendererPromoteLastCommand();
    g_ffp_state.draw_calls += 1;
    g_ffp_state.primitive_count += primitive_count;
    return S_OK;
  }

  std::vector<FFPVertex>& vertices = g_draw_scratch.decoded_vertices;
  vertices.clear();
  UINT compact_vertex_count = 0;
  if (ShouldUseIndexedCompactRange(
          indices,
          vertex_total,
          min_index_used,
          max_index_used,
          &compact_vertex_count)) {
    hr = BuildVerticesFromLinearStream(
        vb_data + static_cast<size_t>(min_index_used) * stride,
        compact_vertex_count,
        stride,
        fvf,
        &vertices);
    if (FAILED(hr)) return hr;
    RemapIndicesToCompactRange(&indices, min_index_used);
    g_indexed_compact_draws += 1;
    g_indexed_compact_source_vertices += vertex_total;
    g_indexed_compact_vertices_decoded += compact_vertex_count;
    if (vertex_total > compact_vertex_count) {
      g_indexed_compact_vertices_saved += vertex_total - compact_vertex_count;
    }
    if (fvf == 530u) {
      g_fvf530_indexed_compact_draws += 1;
      g_fvf530_indexed_compact_source_vertices += vertex_total;
      g_fvf530_indexed_compact_vertices_decoded += compact_vertex_count;
      if (vertex_total > compact_vertex_count) {
        g_fvf530_indexed_compact_vertices_saved += vertex_total - compact_vertex_count;
      }
    }
  } else {
    hr = BuildVerticesFromLinearStream(vb_data, vertex_total, stride, fvf, &vertices);
    if (FAILED(hr)) return hr;
  }

  if (!UploadAndDraw(PrimitiveToGL(primitive_type), vertices, &indices)) return E_FAIL;
  if (g_active_vs_hash != 0) {
    g_draws_with_vs += 1;
    TrackShaderDrawUsed(&g_vs_telemetry, g_active_vs_hash);
  }
  if (g_active_ps_hash != 0) {
    g_draws_with_ps += 1;
    TrackShaderDrawUsed(&g_ps_telemetry, g_active_ps_hash);
  }
  g_ffp_state.draw_calls += 1;
  g_ffp_state.primitive_count += primitive_count;
  return S_OK;
}

HRESULT WydD3D9Device_CreateVertexBuffer(
    IDirect3DDevice9*,
    UINT length,
    DWORD usage,
    DWORD fvf,
    D3DPOOL pool,
    IDirect3DVertexBuffer9** pp_vb,
    void*) {
  if (!pp_vb) return E_POINTER;
  *pp_vb = nullptr;
  auto* vb = new DummyDirect3DVertexBuffer9(length, usage, fvf, pool);
  if (!vb) return E_OUTOFMEMORY;
  *pp_vb = vb;
  return S_OK;
}

HRESULT WydD3D9Device_CreateIndexBuffer(
    IDirect3DDevice9*,
    UINT length,
    DWORD usage,
    D3DFORMAT format,
    D3DPOOL pool,
    IDirect3DIndexBuffer9** pp_ib,
    void*) {
  if (!pp_ib) return E_POINTER;
  *pp_ib = nullptr;
  auto* ib = new DummyDirect3DIndexBuffer9(length, usage, format, pool);
  if (!ib) return E_OUTOFMEMORY;
  *pp_ib = ib;
  return S_OK;
}

HRESULT WydD3D9Device_GetRenderTarget(IDirect3DDevice9*, DWORD render_target_index, IDirect3DSurface9** pp_surface) {
  if (!pp_surface) return E_POINTER;
  *pp_surface = nullptr;
  if (render_target_index != 0) return D3DERR_INVALIDCALL;
  HRESULT hr = EnsureDefaultRenderSurfaces();
  if (FAILED(hr)) return hr;
  g_default_color_surface->AddRef();
  *pp_surface = g_default_color_surface;
  return S_OK;
}

HRESULT WydD3D9Device_GetBackBuffer(
    IDirect3DDevice9*,
    UINT swap_chain,
    UINT back_buffer,
    D3DBACKBUFFER_TYPE type,
    IDirect3DSurface9** pp_back_buffer) {
  if (!pp_back_buffer) return E_POINTER;
  *pp_back_buffer = nullptr;
  if (swap_chain != 0 || back_buffer != 0 || type != D3DBACKBUFFER_TYPE_MONO) return D3DERR_INVALIDCALL;
  HRESULT hr = EnsureDefaultRenderSurfaces();
  if (FAILED(hr)) return hr;
  g_default_color_surface->AddRef();
  *pp_back_buffer = g_default_color_surface;
  return S_OK;
}

HRESULT WydD3D9Device_GetDepthStencilSurface(IDirect3DDevice9*, IDirect3DSurface9** pp_z_stencil_surface) {
  if (!pp_z_stencil_surface) return E_POINTER;
  *pp_z_stencil_surface = nullptr;
  HRESULT hr = EnsureDefaultRenderSurfaces();
  if (FAILED(hr)) return hr;
  g_default_depth_surface->AddRef();
  *pp_z_stencil_surface = g_default_depth_surface;
  return S_OK;
}

HRESULT WydD3D9Device_CreateRenderTarget(
    IDirect3DDevice9*,
    UINT width,
    UINT height,
    D3DFORMAT format,
    D3DMULTISAMPLE_TYPE,
    DWORD,
    BOOL,
    IDirect3DSurface9** pp_surface,
    void*) {
  if (!pp_surface) return E_POINTER;
  *pp_surface = nullptr;

  auto* surface = new DummyDirect3DSurface9();
  if (!surface) return E_OUTOFMEMORY;
  surface->width = std::max<UINT>(1, width);
  surface->height = std::max<UINT>(1, height);
  surface->format = format == D3DFMT_UNKNOWN ? D3DFMT_X8R8G8B8 : format;
  surface->pitch = surface->width * static_cast<UINT>(BytesPerPixelForFormat(surface->format));
  surface->stand_alone_data.resize(static_cast<size_t>(surface->pitch) * surface->height, 0);
  *pp_surface = surface;
  return S_OK;
}

HRESULT WydD3D9Device_ColorFill(IDirect3DDevice9*, IDirect3DSurface9* surface, const RECT* rect, D3DCOLOR color) {
  auto* s = AsSurface(surface);
  if (!s) return D3DERR_INVALIDCALL;

  uint8_t* dst = nullptr;
  UINT pitch = s->pitch;
  UINT width = s->width;
  UINT height = s->height;
  int bpp = BytesPerPixelForFormat(s->format);

  if (s->owner) {
    dst = s->owner->pixels.data();
    pitch = s->owner->pitch;
    width = s->owner->width;
    height = s->owner->height;
    bpp = s->owner->bytes_per_pixel;
  } else if (!s->stand_alone_data.empty()) {
    dst = s->stand_alone_data.data();
  }
  if (!dst) return D3DERR_INVALIDCALL;

  int x0 = 0;
  int y0 = 0;
  int x1 = static_cast<int>(width);
  int y1 = static_cast<int>(height);
  if (rect) {
    x0 = std::max(0, static_cast<int>(rect->left));
    y0 = std::max(0, static_cast<int>(rect->top));
    x1 = std::min(static_cast<int>(width), static_cast<int>(rect->right));
    y1 = std::min(static_cast<int>(height), static_cast<int>(rect->bottom));
  }
  if (x0 >= x1 || y0 >= y1) return S_OK;

  const uint8_t a = static_cast<uint8_t>((color >> 24) & 0xFFu);
  const uint8_t r = static_cast<uint8_t>((color >> 16) & 0xFFu);
  const uint8_t g = static_cast<uint8_t>((color >> 8) & 0xFFu);
  const uint8_t b = static_cast<uint8_t>(color & 0xFFu);

  for (int y = y0; y < y1; ++y) {
    uint8_t* row = dst + static_cast<size_t>(y) * pitch;
    for (int x = x0; x < x1; ++x) {
      uint8_t* px = row + static_cast<size_t>(x) * static_cast<size_t>(bpp);
      if (bpp == 2) {
        uint16_t v = static_cast<uint16_t>(((r >> 3) << 11) | ((g >> 2) << 5) | (b >> 3));
        std::memcpy(px, &v, sizeof(v));
      } else {
        px[0] = b;
        px[1] = g;
        px[2] = r;
        px[3] = a;
      }
    }
  }

  if (s->owner) s->owner->gl_dirty = true;

  return S_OK;
}

HRESULT WydD3D9Device_Reset(IDirect3DDevice9*, D3DPRESENT_PARAMETERS* params) {
  const HRESULT hr = EnsureWasmContext() ? S_OK : E_FAIL;
  if (FAILED(hr)) return hr;

  if (params) {
    if (params->BackBufferWidth > 0) g_wasm_d3d9_state.viewport.Width = params->BackBufferWidth;
    if (params->BackBufferHeight > 0) g_wasm_d3d9_state.viewport.Height = params->BackBufferHeight;
    ApplyViewport();
  }

  EnsureDefaultRenderSurfaces();
  return S_OK;
}

extern "C" void wyd_d3d9_set_draw_scope(const char* label) {
  g_draw_trace_scope = label ? label : "";
}

extern "C" void wyd_d3d9_clear_draw_scope() {
  g_draw_trace_scope.clear();
}

extern "C" void wyd_d3d9_set_draw_label(const char* label) {
  g_draw_trace_label = label ? label : "";
}

extern "C" void wyd_d3d9_trace_set_enabled(uint32_t enabled) {
  g_draw_trace_enabled = enabled != 0u;
}

extern "C" uint32_t wyd_d3d9_trace_get_enabled() {
  return DrawTraceIsEnabled() ? 1u : 0u;
}

extern "C" void wyd_d3d9_trace_reset() {
  ResetDrawTraceResults(false);
}

extern "C" void wyd_d3d9_trace_clear_probes() {
  ResetDrawTraceResults(true);
}

extern "C" void wyd_d3d9_trace_set_probe(uint32_t index, float x, float y) {
  if (index >= g_draw_trace_probes.size()) return;
  auto& probe = g_draw_trace_probes[index];
  probe.enabled = true;
  probe.x = x;
  probe.y = y;
  probe.depth_valid = false;
  probe.depth = 1.0f;
  probe.draw_serial = 0;
  probe.result.clear();
  probe.hit_count = 0;
  probe.first_hit_draw_serial = 0;
  probe.nearest_hit_draw_serial = 0;
  probe.nearest_zwrite_draw_serial = 0;
  probe.nearest_hit_depth = 1.0f;
  probe.nearest_zwrite_depth = 1.0f;
  probe.first_hit_result.clear();
  probe.nearest_hit_result.clear();
  probe.nearest_zwrite_result.clear();
}

extern "C" uint32_t wyd_d3d9_trace_probe_capacity() {
  return static_cast<uint32_t>(g_draw_trace_probes.size());
}

extern "C" uint32_t wyd_d3d9_trace_probe_enabled(uint32_t index) {
  if (index >= g_draw_trace_probes.size()) return 0u;
  return g_draw_trace_probes[index].enabled ? 1u : 0u;
}

extern "C" uint32_t wyd_d3d9_trace_probe_draw(uint32_t index) {
  if (index >= g_draw_trace_probes.size()) return 0u;
  return static_cast<uint32_t>(g_draw_trace_probes[index].draw_serial);
}

extern "C" const char* wyd_d3d9_trace_probe_result(uint32_t index) {
  if (index >= g_draw_trace_probes.size()) return "";
  return g_draw_trace_probes[index].result.c_str();
}

extern "C" uint32_t wyd_d3d9_trace_probe_hit_count(uint32_t index) {
  if (index >= g_draw_trace_probes.size()) return 0u;
  return static_cast<uint32_t>(g_draw_trace_probes[index].hit_count);
}

extern "C" uint32_t wyd_d3d9_trace_probe_first_hit_draw(uint32_t index) {
  if (index >= g_draw_trace_probes.size()) return 0u;
  return static_cast<uint32_t>(g_draw_trace_probes[index].first_hit_draw_serial);
}

extern "C" const char* wyd_d3d9_trace_probe_first_hit_result(uint32_t index) {
  if (index >= g_draw_trace_probes.size()) return "";
  return g_draw_trace_probes[index].first_hit_result.c_str();
}

extern "C" uint32_t wyd_d3d9_trace_probe_nearest_hit_draw(uint32_t index) {
  if (index >= g_draw_trace_probes.size()) return 0u;
  return static_cast<uint32_t>(g_draw_trace_probes[index].nearest_hit_draw_serial);
}

extern "C" const char* wyd_d3d9_trace_probe_nearest_hit_result(uint32_t index) {
  if (index >= g_draw_trace_probes.size()) return "";
  return g_draw_trace_probes[index].nearest_hit_result.c_str();
}

extern "C" uint32_t wyd_d3d9_trace_probe_nearest_zwrite_draw(uint32_t index) {
  if (index >= g_draw_trace_probes.size()) return 0u;
  return static_cast<uint32_t>(g_draw_trace_probes[index].nearest_zwrite_draw_serial);
}

extern "C" const char* wyd_d3d9_trace_probe_nearest_zwrite_result(uint32_t index) {
  if (index >= g_draw_trace_probes.size()) return "";
  return g_draw_trace_probes[index].nearest_zwrite_result.c_str();
}

extern "C" uint32_t wyd_d3d9_trace_top_count() {
  BuildDrawTraceTopExportCache();
  return static_cast<uint32_t>(g_draw_trace_top_export_cache.size());
}

extern "C" const char* wyd_d3d9_trace_top_sample(uint32_t index) {
  BuildDrawTraceTopExportCache();
  if (index >= g_draw_trace_top_export_cache.size()) return "";
  return g_draw_trace_top_export_cache[index].c_str();
}

extern "C" uint32_t wyd_d3d9_draw_calls() {
  return static_cast<uint32_t>(g_ffp_state.draw_calls);
}

extern "C" uint32_t wyd_d3d9_primitives() {
  return static_cast<uint32_t>(g_ffp_state.primitive_count);
}

extern "C" uint32_t wyd_d3d9_tex_decode_success() {
  return static_cast<uint32_t>(g_tex_decode_success);
}

extern "C" uint32_t wyd_d3d9_tex_decode_fail() {
  return static_cast<uint32_t>(g_tex_decode_fail);
}

extern "C" uint32_t wyd_d3d9_tex_uploads() {
  return static_cast<uint32_t>(g_tex_upload_count);
}

extern "C" uint32_t wyd_d3d9_textured_draws() {
  return static_cast<uint32_t>(g_tex_draw_count);
}

extern "C" uint32_t wyd_d3d9_tex_alpha_promoted_opaque() {
  return static_cast<uint32_t>(g_tex_alpha_promoted_opaque);
}

extern "C" uint32_t wyd_d3d9_shader_draws_skipped() {
  return static_cast<uint32_t>(g_ffp_state.shader_draw_skipped);
}

extern "C" uint32_t wyd_d3d9_vs_unique_shaders() {
  return static_cast<uint32_t>(g_vs_telemetry.size());
}

extern "C" uint32_t wyd_d3d9_ps_unique_shaders() {
  return static_cast<uint32_t>(g_ps_telemetry.size());
}

extern "C" uint32_t wyd_d3d9_vs_bind_calls() {
  return static_cast<uint32_t>(g_vs_bind_calls);
}

extern "C" uint32_t wyd_d3d9_ps_bind_calls() {
  return static_cast<uint32_t>(g_ps_bind_calls);
}

extern "C" uint32_t wyd_d3d9_draws_with_vs() {
  return static_cast<uint32_t>(g_draws_with_vs);
}

extern "C" uint32_t wyd_d3d9_draws_with_ps() {
  return static_cast<uint32_t>(g_draws_with_ps);
}

extern "C" uint32_t wyd_d3d9_active_vs_hash_lo() {
  return static_cast<uint32_t>(g_active_vs_hash & 0xFFFFFFFFull);
}

extern "C" uint32_t wyd_d3d9_active_vs_hash_hi() {
  return static_cast<uint32_t>((g_active_vs_hash >> 32) & 0xFFFFFFFFull);
}

extern "C" uint32_t wyd_d3d9_active_ps_hash_lo() {
  return static_cast<uint32_t>(g_active_ps_hash & 0xFFFFFFFFull);
}

extern "C" uint32_t wyd_d3d9_active_ps_hash_hi() {
  return static_cast<uint32_t>((g_active_ps_hash >> 32) & 0xFFFFFFFFull);
}

extern "C" uint32_t wyd_d3d9_vs_top_hash_lo(uint32_t rank) {
  return static_cast<uint32_t>(TopShaderTelemetryEntry(g_vs_telemetry, static_cast<size_t>(rank)).first & 0xFFFFFFFFull);
}

extern "C" uint32_t wyd_d3d9_vs_top_hash_hi(uint32_t rank) {
  return static_cast<uint32_t>((TopShaderTelemetryEntry(g_vs_telemetry, static_cast<size_t>(rank)).first >> 32) & 0xFFFFFFFFull);
}

extern "C" uint32_t wyd_d3d9_vs_top_binds(uint32_t rank) {
  return static_cast<uint32_t>(TopShaderTelemetryEntry(g_vs_telemetry, static_cast<size_t>(rank)).second.binds);
}

extern "C" uint32_t wyd_d3d9_vs_top_uses(uint32_t rank) {
  return static_cast<uint32_t>(TopShaderTelemetryEntry(g_vs_telemetry, static_cast<size_t>(rank)).second.draws_used);
}

extern "C" uint32_t wyd_d3d9_vs_top_skips(uint32_t rank) {
  return static_cast<uint32_t>(TopShaderTelemetryEntry(g_vs_telemetry, static_cast<size_t>(rank)).second.draws_skipped);
}

extern "C" uint32_t wyd_d3d9_vs_top_version(uint32_t rank) {
  return TopShaderTelemetryEntry(g_vs_telemetry, static_cast<size_t>(rank)).second.version_token;
}

extern "C" uint32_t wyd_d3d9_ps_top_hash_lo(uint32_t rank) {
  return static_cast<uint32_t>(TopShaderTelemetryEntry(g_ps_telemetry, static_cast<size_t>(rank)).first & 0xFFFFFFFFull);
}

extern "C" uint32_t wyd_d3d9_ps_top_hash_hi(uint32_t rank) {
  return static_cast<uint32_t>((TopShaderTelemetryEntry(g_ps_telemetry, static_cast<size_t>(rank)).first >> 32) & 0xFFFFFFFFull);
}

extern "C" uint32_t wyd_d3d9_ps_top_binds(uint32_t rank) {
  return static_cast<uint32_t>(TopShaderTelemetryEntry(g_ps_telemetry, static_cast<size_t>(rank)).second.binds);
}

extern "C" uint32_t wyd_d3d9_ps_top_uses(uint32_t rank) {
  return static_cast<uint32_t>(TopShaderTelemetryEntry(g_ps_telemetry, static_cast<size_t>(rank)).second.draws_used);
}

extern "C" uint32_t wyd_d3d9_ps_top_skips(uint32_t rank) {
  return static_cast<uint32_t>(TopShaderTelemetryEntry(g_ps_telemetry, static_cast<size_t>(rank)).second.draws_skipped);
}

extern "C" uint32_t wyd_d3d9_ps_top_version(uint32_t rank) {
  return TopShaderTelemetryEntry(g_ps_telemetry, static_cast<size_t>(rank)).second.version_token;
}


extern "C" uint32_t wyd_d3d9_fvf_xyzrhw_draws() {
  return static_cast<uint32_t>(g_draw_fvf_xyzrhw);
}

extern "C" uint32_t wyd_d3d9_fvf_weighted_draws() {
  return static_cast<uint32_t>(g_draw_fvf_weighted);
}

extern "C" uint32_t wyd_d3d9_fvf_tex2plus_draws() {
  return static_cast<uint32_t>(g_draw_fvf_tex2plus);
}

extern "C" uint32_t wyd_d3d9_decl_draw_calls() {
  return static_cast<uint32_t>(g_decl_draw_calls);
}

extern "C" uint32_t wyd_d3d9_decl_skinned_draw_calls() {
  return static_cast<uint32_t>(g_decl_skinned_draw_calls);
}

extern "C" uint32_t wyd_d3d9_decl_vertices_total() {
  return static_cast<uint32_t>(g_decl_vertices_total);
}

extern "C" uint32_t wyd_d3d9_decl_vertices_in_clip() {
  return static_cast<uint32_t>(g_decl_vertices_in_clip);
}

extern "C" uint32_t wyd_d3d9_decl_rgba_index_order_draws() {
  return static_cast<uint32_t>(g_decl_rgba_index_order_draws);
}

extern "C" uint32_t wyd_d3d9_decl_bgra_index_order_draws() {
  return static_cast<uint32_t>(g_decl_bgra_index_order_draws);
}

extern "C" uint32_t wyd_d3d9_decl_indexed_compact_draws() {
  return static_cast<uint32_t>(g_decl_indexed_compact_draws);
}

extern "C" uint32_t wyd_d3d9_decl_indexed_compact_source_vertices() {
  return static_cast<uint32_t>(g_decl_indexed_compact_source_vertices);
}

extern "C" uint32_t wyd_d3d9_decl_indexed_compact_vertices_decoded() {
  return static_cast<uint32_t>(g_decl_indexed_compact_vertices_decoded);
}

extern "C" uint32_t wyd_d3d9_decl_indexed_compact_vertices_saved() {
  return static_cast<uint32_t>(g_decl_indexed_compact_vertices_saved);
}

extern "C" uint32_t wyd_d3d9_invalid_indexed_draws() {
  return static_cast<uint32_t>(g_invalid_indexed_draws);
}

extern "C" uint32_t wyd_d3d9_invalid_indices_total() {
  return static_cast<uint32_t>(g_invalid_indices_total);
}

extern "C" uint32_t wyd_d3d9_clip_w_reject_draws() {
  return static_cast<uint32_t>(g_clip_w_reject_draws);
}

extern "C" uint32_t wyd_d3d9_clip_w_reject_triangles() {
  return static_cast<uint32_t>(g_clip_w_reject_triangles);
}

extern "C" uint32_t wyd_d3d9_clip_w_keep_triangles() {
  return static_cast<uint32_t>(g_clip_w_keep_triangles);
}

extern "C" uint32_t wyd_d3d9_clipw_empty_signature_count() {
  BuildClipWEmptySignatureExportCache();
  return static_cast<uint32_t>(g_clipw_empty_signature_export_cache.size());
}

extern "C" const char* wyd_d3d9_clipw_empty_signature_sample(uint32_t index) {
  BuildClipWEmptySignatureExportCache();
  if (index >= g_clipw_empty_signature_export_cache.size()) return "";
  return g_clipw_empty_signature_export_cache[index].c_str();
}

extern "C" uint32_t wyd_d3d9_fvf_3d_vertices_total() {
  return static_cast<uint32_t>(g_fvf_3d_vertices_total);
}

extern "C" uint32_t wyd_d3d9_fvf_3d_vertices_in_clip() {
  return static_cast<uint32_t>(g_fvf_3d_vertices_in_clip);
}

extern "C" uint32_t wyd_d3d9_indexed_compact_draws() {
  return static_cast<uint32_t>(g_indexed_compact_draws);
}

extern "C" uint32_t wyd_d3d9_indexed_compact_source_vertices() {
  return static_cast<uint32_t>(g_indexed_compact_source_vertices);
}

extern "C" uint32_t wyd_d3d9_indexed_compact_vertices_decoded() {
  return static_cast<uint32_t>(g_indexed_compact_vertices_decoded);
}

extern "C" uint32_t wyd_d3d9_indexed_compact_vertices_saved() {
  return static_cast<uint32_t>(g_indexed_compact_vertices_saved);
}

extern "C" uint32_t wyd_d3d9_stage1_generated_tci_draws() {
  return static_cast<uint32_t>(g_stage1_generated_tci_draws);
}

extern "C" uint32_t wyd_d3d9_stage1_textransform_draws() {
  return static_cast<uint32_t>(g_stage1_textransform_draws);
}

extern "C" uint32_t wyd_d3d9_stage1_tci0_draws() {
  return static_cast<uint32_t>(g_stage1_tci0_draws);
}

extern "C" uint32_t wyd_d3d9_stage1_tci1_draws() {
  return static_cast<uint32_t>(g_stage1_tci1_draws);
}

extern "C" uint32_t wyd_d3d9_stage1_tci_other_draws() {
  return static_cast<uint32_t>(g_stage1_tci_other_draws);
}

extern "C" uint32_t wyd_d3d9_alpha_test_enabled_draws() {
  return static_cast<uint32_t>(g_draw_alpha_test_enabled);
}

extern "C" uint32_t wyd_d3d9_alpha_test_disabled_draws() {
  return static_cast<uint32_t>(g_draw_alpha_test_disabled);
}

extern "C" uint32_t wyd_d3d9_blend_enabled_draws() {
  return static_cast<uint32_t>(g_draw_blend_enabled);
}

extern "C" uint32_t wyd_d3d9_vegetation_alpha_mask_draws() {
  return static_cast<uint32_t>(g_draw_vegetation_alpha_mask);
}

extern "C" uint32_t wyd_d3d9_vegetation_alpha_blend_draws() {
  return static_cast<uint32_t>(g_draw_vegetation_alpha_blend);
}

extern "C" uint32_t wyd_d3d9_vegetation_draws() {
  return static_cast<uint32_t>(g_draw_vegetation_total);
}

extern "C" uint32_t wyd_d3d9_depth_test_disabled_draws() {
  return static_cast<uint32_t>(g_draw_depth_test_disabled);
}

extern "C" uint32_t wyd_d3d9_depth_write_disabled_draws() {
  return static_cast<uint32_t>(g_draw_depth_write_disabled);
}

extern "C" uint32_t wyd_d3d9_depth_write_guard_forced_draws() {
  return static_cast<uint32_t>(g_depth_write_guard_forced_draws);
}

extern "C" uint32_t wyd_d3d9_draw_order_first_sky() {
  return static_cast<uint32_t>(g_draw_order_first_sky);
}

extern "C" uint32_t wyd_d3d9_draw_order_first_skin() {
  return static_cast<uint32_t>(g_draw_order_first_skin);
}

extern "C" uint32_t wyd_d3d9_draw_order_first_terrain594() {
  return static_cast<uint32_t>(g_draw_order_first_terrain594);
}

extern "C" uint32_t wyd_d3d9_draw_order_first_water578() {
  return static_cast<uint32_t>(g_draw_order_first_water578);
}

extern "C" uint32_t wyd_d3d9_draw_order_first_fvf530() {
  return static_cast<uint32_t>(g_draw_order_first_fvf530);
}

extern "C" uint32_t wyd_d3d9_draw_order_first_fvf322() {
  return static_cast<uint32_t>(g_draw_order_first_fvf322);
}

extern "C" uint32_t wyd_d3d9_draw_order_count_sky() {
  return static_cast<uint32_t>(g_draw_order_count_sky);
}

extern "C" uint32_t wyd_d3d9_draw_order_count_skin() {
  return static_cast<uint32_t>(g_draw_order_count_skin);
}

extern "C" uint32_t wyd_d3d9_draw_order_count_terrain594() {
  return static_cast<uint32_t>(g_draw_order_count_terrain594);
}

extern "C" uint32_t wyd_d3d9_draw_order_count_water578() {
  return static_cast<uint32_t>(g_draw_order_count_water578);
}

extern "C" uint32_t wyd_d3d9_draw_order_count_fvf530() {
  return static_cast<uint32_t>(g_draw_order_count_fvf530);
}

extern "C" uint32_t wyd_d3d9_draw_order_count_fvf322() {
  return static_cast<uint32_t>(g_draw_order_count_fvf322);
}

extern "C" uint32_t wyd_d3d9_draw_order_frame_first_sky() {
  return static_cast<uint32_t>(g_draw_order_frame_first_sky);
}

extern "C" uint32_t wyd_d3d9_draw_order_frame_first_skin() {
  return static_cast<uint32_t>(g_draw_order_frame_first_skin);
}

extern "C" uint32_t wyd_d3d9_draw_order_frame_first_terrain594() {
  return static_cast<uint32_t>(g_draw_order_frame_first_terrain594);
}

extern "C" uint32_t wyd_d3d9_draw_order_frame_first_water578() {
  return static_cast<uint32_t>(g_draw_order_frame_first_water578);
}

extern "C" uint32_t wyd_d3d9_draw_order_frame_first_fvf530() {
  return static_cast<uint32_t>(g_draw_order_frame_first_fvf530);
}

extern "C" uint32_t wyd_d3d9_draw_order_frame_first_fvf322() {
  return static_cast<uint32_t>(g_draw_order_frame_first_fvf322);
}

extern "C" uint32_t wyd_d3d9_draw_order_frame_count_sky() {
  return static_cast<uint32_t>(g_draw_order_frame_count_sky);
}

extern "C" uint32_t wyd_d3d9_draw_order_frame_count_skin() {
  return static_cast<uint32_t>(g_draw_order_frame_count_skin);
}

extern "C" uint32_t wyd_d3d9_draw_order_frame_count_terrain594() {
  return static_cast<uint32_t>(g_draw_order_frame_count_terrain594);
}

extern "C" uint32_t wyd_d3d9_draw_order_frame_count_water578() {
  return static_cast<uint32_t>(g_draw_order_frame_count_water578);
}

extern "C" uint32_t wyd_d3d9_draw_order_frame_count_fvf530() {
  return static_cast<uint32_t>(g_draw_order_frame_count_fvf530);
}

extern "C" uint32_t wyd_d3d9_draw_order_frame_count_fvf322() {
  return static_cast<uint32_t>(g_draw_order_frame_count_fvf322);
}

extern "C" uint32_t wyd_d3d9_lighting_enabled_draws() {
  return static_cast<uint32_t>(g_draw_lighting_enabled);
}

extern "C" uint32_t wyd_d3d9_fog_enabled_draws() {
  return static_cast<uint32_t>(g_draw_fog_enabled);
}

extern "C" uint32_t wyd_d3d9_fog_enabled() {
  return g_wasm_d3d9_state.fog_enable ? 1u : 0u;
}

extern "C" float wyd_d3d9_fog_start() {
  return g_wasm_d3d9_state.fog_start;
}

extern "C" float wyd_d3d9_fog_end() {
  return g_wasm_d3d9_state.fog_end;
}

extern "C" uint32_t wyd_d3d9_fog_color() {
  return static_cast<uint32_t>(g_wasm_d3d9_state.fog_color);
}

extern "C" uint32_t wyd_d3d9_last_present_fog() {
  return g_debug_last_present_fog;
}

extern "C" uint32_t wyd_d3d9_fog_skin_draws() {
  return static_cast<uint32_t>(g_fog_skin_draws);
}

extern "C" uint32_t wyd_d3d9_wireframe_draws() {
  return static_cast<uint32_t>(g_draw_wireframe);
}

extern "C" uint32_t wyd_d3d9_material_set_calls() {
  return static_cast<uint32_t>(g_material_set_calls);
}

extern "C" uint32_t wyd_d3d9_light_set_calls() {
  return static_cast<uint32_t>(g_light_set_calls);
}

extern "C" uint32_t wyd_d3d9_light_enable_calls() {
  return static_cast<uint32_t>(g_light_enable_calls);
}

extern "C" uint32_t wyd_d3d9_lighted_vertices() {
  return static_cast<uint32_t>(g_lighted_vertices);
}

extern "C" uint32_t wyd_d3d9_directional_lighted_vertices() {
  return static_cast<uint32_t>(g_directional_lighted_vertices);
}

extern "C" uint32_t wyd_d3d9_point_lighted_vertices() {
  return static_cast<uint32_t>(g_point_lighted_vertices);
}

extern "C" uint32_t wyd_d3d9_spot_lighted_vertices() {
  return static_cast<uint32_t>(g_spot_lighted_vertices);
}

extern "C" uint32_t wyd_d3d9_specular_lighted_vertices() {
  return static_cast<uint32_t>(g_specular_lighted_vertices);
}

extern "C" uint32_t wyd_d3d9_stage0_color_selectarg1_draws() {
  return static_cast<uint32_t>(g_draw_stage0_color_selectarg1);
}

extern "C" uint32_t wyd_d3d9_stage0_color_modulate_draws() {
  return static_cast<uint32_t>(g_draw_stage0_color_modulate);
}

extern "C" uint32_t wyd_d3d9_stage0_alpha_selectarg1_draws() {
  return static_cast<uint32_t>(g_draw_stage0_alpha_selectarg1);
}

extern "C" uint32_t wyd_d3d9_stage0_alpha_modulate_draws() {
  return static_cast<uint32_t>(g_draw_stage0_alpha_modulate);
}

extern "C" uint32_t wyd_d3d9_cull_none_draws() {
  return static_cast<uint32_t>(g_draw_cull_none);
}

extern "C" uint32_t wyd_d3d9_cull_cw_draws() {
  return static_cast<uint32_t>(g_draw_cull_cw);
}

extern "C" uint32_t wyd_d3d9_cull_ccw_draws() {
  return static_cast<uint32_t>(g_draw_cull_ccw);
}

extern "C" uint32_t wyd_d3d9_cull_mirror_worldview_draws() {
  return static_cast<uint32_t>(g_cull_mirror_worldview_draws);
}

extern "C" uint32_t wyd_d3d9_cull_frontface_flipped_draws() {
  return static_cast<uint32_t>(g_cull_frontface_flipped_draws);
}

extern "C" uint32_t wyd_d3d9_gl_error_total() {
  return static_cast<uint32_t>(g_gl_error_total);
}

extern "C" uint32_t wyd_d3d9_gl_error_draw_calls() {
  return static_cast<uint32_t>(g_gl_error_draw_calls);
}

extern "C" uint32_t wyd_d3d9_gl_error_last() {
  return g_gl_error_last;
}

extern "C" uint32_t wyd_d3d9_fvf_top_code(uint32_t rank) {
  return TopFVFEntry(static_cast<size_t>(rank)).first;
}

extern "C" uint32_t wyd_d3d9_fvf_top_count(uint32_t rank) {
  return static_cast<uint32_t>(TopFVFEntry(static_cast<size_t>(rank)).second);
}

extern "C" uint32_t wyd_d3d9_fvf_depth_write_enabled_top_code(uint32_t rank) {
  return TopHistogramEntry(g_fvf_depth_write_enabled_histogram, static_cast<size_t>(rank)).first;
}

extern "C" uint32_t wyd_d3d9_fvf_depth_write_enabled_top_count(uint32_t rank) {
  return static_cast<uint32_t>(TopHistogramEntry(g_fvf_depth_write_enabled_histogram, static_cast<size_t>(rank)).second);
}

extern "C" uint32_t wyd_d3d9_fvf_depth_write_disabled_top_code(uint32_t rank) {
  return TopHistogramEntry(g_fvf_depth_write_disabled_histogram, static_cast<size_t>(rank)).first;
}

extern "C" uint32_t wyd_d3d9_fvf_depth_write_disabled_top_count(uint32_t rank) {
  return static_cast<uint32_t>(TopHistogramEntry(g_fvf_depth_write_disabled_histogram, static_cast<size_t>(rank)).second);
}

extern "C" uint32_t wyd_d3d9_debug_skip_fvf_draws() {
  return static_cast<uint32_t>(g_debug_skip_fvf_draws);
}

extern "C" uint32_t wyd_d3d9_fvf322_draw_primitive_up() {
  return static_cast<uint32_t>(g_fvf322_draw_primitive_up);
}

extern "C" uint32_t wyd_d3d9_fvf322_draw_indexed_primitive_up() {
  return static_cast<uint32_t>(g_fvf322_draw_indexed_primitive_up);
}

extern "C" uint32_t wyd_d3d9_fvf322_draw_indexed_primitive() {
  return static_cast<uint32_t>(g_fvf322_draw_indexed_primitive);
}

extern "C" uint32_t wyd_d3d9_fvf322_with_stage0_texture() {
  return static_cast<uint32_t>(g_fvf322_with_stage0_texture);
}

extern "C" uint32_t wyd_d3d9_fvf322_without_stage0_texture() {
  return static_cast<uint32_t>(g_fvf322_without_stage0_texture);
}

extern "C" uint32_t wyd_d3d9_fvf322_screenlike_vertices() {
  return static_cast<uint32_t>(g_fvf322_screenlike_vertices);
}

extern "C" uint32_t wyd_d3d9_fvf322_screenlike_draws() {
  return static_cast<uint32_t>(g_fvf322_screenlike_draws);
}

extern "C" uint32_t wyd_d3d9_fvf322_screenlike_replay_draws() {
  return static_cast<uint32_t>(g_fvf322_screenlike_replay_draws);
}

extern "C" uint32_t wyd_d3d9_fvf322_screenlike_replay_suppressed() {
  return static_cast<uint32_t>(g_fvf322_screenlike_replay_suppressed);
}

extern "C" uint32_t wyd_d3d9_fvf322_requested_depth_write_enabled() {
  return static_cast<uint32_t>(g_fvf322_requested_depth_write_enabled);
}

extern "C" uint32_t wyd_d3d9_fvf322_requested_depth_write_disabled() {
  return static_cast<uint32_t>(g_fvf322_requested_depth_write_disabled);
}

extern "C" uint32_t wyd_d3d9_fvf322_forced_depth_write_disabled() {
  return static_cast<uint32_t>(g_fvf322_forced_depth_write_disabled);
}

extern "C" uint32_t wyd_d3d9_fvf322_requested_depth_write_enabled_class(uint32_t class_id) {
  if (class_id >= g_fvf322_requested_depth_write_enabled_by_class.size()) return 0u;
  return static_cast<uint32_t>(g_fvf322_requested_depth_write_enabled_by_class[class_id]);
}

extern "C" uint32_t wyd_d3d9_fvf322_requested_depth_write_disabled_class(uint32_t class_id) {
  if (class_id >= g_fvf322_requested_depth_write_disabled_by_class.size()) return 0u;
  return static_cast<uint32_t>(g_fvf322_requested_depth_write_disabled_by_class[class_id]);
}

extern "C" uint32_t wyd_d3d9_texture_draws_sky() {
  return static_cast<uint32_t>(g_texture_draws_sky);
}

extern "C" uint32_t wyd_d3d9_texture_draws_water() {
  return static_cast<uint32_t>(g_texture_draws_water);
}

extern "C" uint32_t wyd_d3d9_water_stage1_disable_draws() {
  return static_cast<uint32_t>(g_draw_water_stage1_disable);
}

extern "C" uint32_t wyd_d3d9_water_stage1_modulate_draws() {
  return static_cast<uint32_t>(g_draw_water_stage1_modulate);
}

extern "C" uint32_t wyd_d3d9_water_stage1_modulate2x_draws() {
  return static_cast<uint32_t>(g_draw_water_stage1_modulate2x);
}

extern "C" uint32_t wyd_d3d9_water_stage1_add_draws() {
  return static_cast<uint32_t>(g_draw_water_stage1_add);
}

extern "C" uint32_t wyd_d3d9_water_blend_enabled_draws() {
  return static_cast<uint32_t>(g_draw_water_blend_enabled);
}

extern "C" uint32_t wyd_d3d9_water_blend_disabled_draws() {
  return static_cast<uint32_t>(g_draw_water_blend_disabled);
}

extern "C" uint32_t wyd_d3d9_water_depth_write_disabled_draws() {
  return static_cast<uint32_t>(g_draw_water_depth_write_disabled);
}

extern "C" uint32_t wyd_d3d9_water_fog_disabled_draws() {
  return static_cast<uint32_t>(g_draw_water_fog_disabled);
}

extern "C" uint32_t wyd_d3d9_texture_draws_bright() {
  return static_cast<uint32_t>(g_texture_draws_bright);
}

extern "C" uint32_t wyd_d3d9_fvf322_bright_draws() {
  return static_cast<uint32_t>(g_fvf322_bright_draws);
}

extern "C" uint32_t wyd_d3d9_effect_draws() {
  return static_cast<uint32_t>(g_effect_draws);
}

extern "C" uint32_t wyd_d3d9_fvf322_effect_draws() {
  return static_cast<uint32_t>(g_fvf322_effect_draws);
}

extern "C" uint32_t wyd_field_static_object_draws() {
  return static_cast<uint32_t>(g_static_object_draws);
}

extern "C" uint32_t wyd_d3d9_fvf322_class_count(uint32_t class_id) {
  if (class_id >= g_fvf322_class_draws.size()) return 0u;
  return static_cast<uint32_t>(g_fvf322_class_draws[class_id]);
}

extern "C" uint32_t wyd_d3d9_fvf322_class_max() {
  return static_cast<uint32_t>(g_fvf322_class_draws.size());
}

extern "C" const char* wyd_d3d9_fvf322_class_name(uint32_t class_id) {
  return Fvf322ClassName(class_id);
}

extern "C" uint32_t wyd_d3d9_skin_suspicious_texture_draws() {
  return static_cast<uint32_t>(g_skin_suspicious_texture_draws);
}

extern "C" uint32_t wyd_d3d9_skin_suspicious_texture_sample_count() {
  return static_cast<uint32_t>(g_skin_suspicious_texture_samples.size());
}

extern "C" const char* wyd_d3d9_skin_suspicious_texture_sample(uint32_t index) {
  if (index >= g_skin_suspicious_texture_samples.size()) return "";
  return g_skin_suspicious_texture_samples[index].c_str();
}

extern "C" uint32_t wyd_d3d9_stage0_colorop8_draws() {
  return static_cast<uint32_t>(g_stage0_colorop8_draws);
}

extern "C" uint32_t wyd_d3d9_stage0_colorop8_with_texture() {
  return static_cast<uint32_t>(g_stage0_colorop8_with_texture);
}

extern "C" uint32_t wyd_d3d9_stage0_colorop8_without_texture() {
  return static_cast<uint32_t>(g_stage0_colorop8_without_texture);
}

extern "C" uint32_t wyd_d3d9_stage0_colorop8_pathless_texture() {
  return static_cast<uint32_t>(g_stage0_colorop8_pathless_texture);
}

extern "C" uint32_t wyd_d3d9_stage0_colorop8_last_fvf() {
  return g_stage0_colorop8_last_fvf;
}

extern "C" uint32_t wyd_d3d9_stage0_colorop8_last_width() {
  return g_stage0_colorop8_last_width;
}

extern "C" uint32_t wyd_d3d9_stage0_colorop8_last_height() {
  return g_stage0_colorop8_last_height;
}

extern "C" uint32_t wyd_d3d9_stage0_colorop8_last_path_len() {
  return g_stage0_colorop8_last_path_len;
}

extern "C" uint32_t wyd_d3d9_set_stage0_colorop8_calls() {
  return static_cast<uint32_t>(g_set_stage0_colorop8_calls);
}

extern "C" uint32_t wyd_d3d9_set_stage0_colorop4_calls() {
  return static_cast<uint32_t>(g_set_stage0_colorop4_calls);
}

extern "C" uint32_t wyd_d3d9_terrain_stage1_modulate_draws() {
  return static_cast<uint32_t>(g_terrain_stage1_modulate_draws);
}

extern "C" uint32_t wyd_d3d9_terrain_stage1_modulate2x_draws() {
  return static_cast<uint32_t>(g_terrain_stage1_modulate2x_draws);
}

extern "C" uint32_t wyd_d3d9_terrain_stage1_disable_draws() {
  return static_cast<uint32_t>(g_terrain_stage1_disable_draws);
}

extern "C" uint32_t wyd_d3d9_fvf322_lightmap_heuristic_draws() {
  return static_cast<uint32_t>(g_fvf322_lightmap_heuristic_draws);
}

extern "C" uint32_t wyd_d3d9_set_stage0_colorop_last_value() {
  return g_set_stage0_colorop_last_value;
}

extern "C" uint32_t wyd_d3d9_set_texture_stage0_sky_calls() {
  return static_cast<uint32_t>(g_set_texture_stage0_sky_calls);
}

extern "C" uint32_t wyd_d3d9_set_texture_stage1_sky_calls() {
  return static_cast<uint32_t>(g_set_texture_stage1_sky_calls);
}

extern "C" uint32_t wyd_d3d9_draw_attempts_with_sky_texture() {
  return static_cast<uint32_t>(g_draw_attempts_with_sky_texture);
}

extern "C" uint32_t wyd_d3d9_draw_attempts_with_sky_texture_indexed() {
  return static_cast<uint32_t>(g_draw_attempts_with_sky_texture_indexed);
}

extern "C" uint32_t wyd_d3d9_draw_attempts_with_sky_texture_up() {
  return static_cast<uint32_t>(g_draw_attempts_with_sky_texture_up);
}

extern "C" uint32_t wyd_d3d9_draw_attempts_with_sky_last_fvf() {
  return g_draw_attempts_with_sky_last_fvf;
}

extern "C" uint32_t wyd_d3d9_sky_clip_draws() {
  return static_cast<uint32_t>(g_sky_clip_draws);
}

extern "C" uint32_t wyd_d3d9_sky_clip_last_vertex_count() {
  return g_sky_clip_last_vertex_count;
}

extern "C" uint32_t wyd_d3d9_sky_clip_last_index_count() {
  return g_sky_clip_last_index_count;
}

extern "C" uint32_t wyd_d3d9_sky_clip_last_stable_w_vertices() {
  return g_sky_clip_last_stable_w_vertices;
}

extern "C" uint32_t wyd_d3d9_sky_clip_last_negative_w_vertices() {
  return g_sky_clip_last_negative_w_vertices;
}

extern "C" uint32_t wyd_d3d9_sky_clip_last_near_w_vertices() {
  return g_sky_clip_last_near_w_vertices;
}

extern "C" uint32_t wyd_d3d9_sky_clip_last_inside_vertices() {
  return g_sky_clip_last_inside_vertices;
}

extern "C" uint32_t wyd_d3d9_sky_clip_last_large_ndc_vertices() {
  return g_sky_clip_last_large_ndc_vertices;
}

extern "C" uint32_t wyd_d3d9_sky_clip_last_triangle_count() {
  return g_sky_clip_last_triangle_count;
}

extern "C" uint32_t wyd_d3d9_sky_clip_last_triangles_all_stable_w() {
  return g_sky_clip_last_triangles_all_stable_w;
}

extern "C" uint32_t wyd_d3d9_sky_clip_last_triangles_any_unstable_w() {
  return g_sky_clip_last_triangles_any_unstable_w;
}

extern "C" uint32_t wyd_d3d9_sky_clip_last_triangles_any_outside() {
  return g_sky_clip_last_triangles_any_outside;
}

extern "C" float wyd_d3d9_sky_clip_last_min_w() {
  return g_sky_clip_last_min_w;
}

extern "C" float wyd_d3d9_sky_clip_last_max_w() {
  return g_sky_clip_last_max_w;
}

extern "C" float wyd_d3d9_sky_clip_last_min_ndc_x() {
  return g_sky_clip_last_min_ndc_x;
}

extern "C" float wyd_d3d9_sky_clip_last_max_ndc_x() {
  return g_sky_clip_last_max_ndc_x;
}

extern "C" float wyd_d3d9_sky_clip_last_min_ndc_y() {
  return g_sky_clip_last_min_ndc_y;
}

extern "C" float wyd_d3d9_sky_clip_last_max_ndc_y() {
  return g_sky_clip_last_max_ndc_y;
}

extern "C" float wyd_d3d9_sky_clip_last_min_ndc_z() {
  return g_sky_clip_last_min_ndc_z;
}

extern "C" float wyd_d3d9_sky_clip_last_max_ndc_z() {
  return g_sky_clip_last_max_ndc_z;
}

extern "C" void wyd_d3d9_mark_next_draw_sky() {
  g_mark_next_draw_sky = true;
}

extern "C" uint32_t wyd_d3d9_fvf322_auto_clipw_draws() {
  return static_cast<uint32_t>(g_fvf322_auto_clipw_draws);
}

extern "C" uint32_t wyd_d3d9_fvf322_auto_clipw_reject_draws() {
  return static_cast<uint32_t>(g_fvf322_auto_clipw_reject_draws);
}

extern "C" uint32_t wyd_d3d9_fvf530_auto_clipw_draws() {
  return static_cast<uint32_t>(g_fvf530_auto_clipw_draws);
}

extern "C" uint32_t wyd_d3d9_fvf530_auto_clipw_reject_draws() {
  return static_cast<uint32_t>(g_fvf530_auto_clipw_reject_draws);
}

extern "C" uint32_t wyd_d3d9_fvf530_draws() {
  return static_cast<uint32_t>(g_fvf530_draws);
}

extern "C" uint32_t wyd_d3d9_fvf530_large_bounds_draws() {
  return static_cast<uint32_t>(g_fvf530_large_bounds_draws);
}

extern "C" uint32_t wyd_d3d9_fvf530_large_bounds_skip_draws() {
  return static_cast<uint32_t>(g_fvf530_large_bounds_skip_draws);
}

extern "C" uint32_t wyd_d3d9_fvf530_large_bound_sample_count() {
  return static_cast<uint32_t>(g_fvf530_large_bound_samples.size());
}

extern "C" const char* wyd_d3d9_fvf530_large_bound_sample(uint32_t index) {
  if (index >= g_fvf530_large_bound_samples.size()) return "";
  return g_fvf530_large_bound_samples[index].c_str();
}

extern "C" uint32_t wyd_d3d9_fvf530_unstable_w_draws() {
  return static_cast<uint32_t>(g_fvf530_unstable_w_draws);
}

extern "C" uint32_t wyd_d3d9_fvf530_vertices() {
  return static_cast<uint32_t>(g_fvf530_vertices);
}

extern "C" uint32_t wyd_d3d9_fvf530_inside_vertices() {
  return static_cast<uint32_t>(g_fvf530_inside_vertices);
}

extern "C" uint32_t wyd_d3d9_fvf530_indexed_compact_draws() {
  return static_cast<uint32_t>(g_fvf530_indexed_compact_draws);
}

extern "C" uint32_t wyd_d3d9_fvf530_indexed_compact_source_vertices() {
  return static_cast<uint32_t>(g_fvf530_indexed_compact_source_vertices);
}

extern "C" uint32_t wyd_d3d9_fvf530_indexed_compact_vertices_decoded() {
  return static_cast<uint32_t>(g_fvf530_indexed_compact_vertices_decoded);
}

extern "C" uint32_t wyd_d3d9_fvf530_indexed_compact_vertices_saved() {
  return static_cast<uint32_t>(g_fvf530_indexed_compact_vertices_saved);
}

extern "C" uint32_t wyd_d3d9_fvf530_last_vertex_count() {
  return g_fvf530_last_vertex_count;
}

extern "C" uint32_t wyd_d3d9_fvf530_last_index_count() {
  return g_fvf530_last_index_count;
}

extern "C" uint32_t wyd_d3d9_fvf530_last_stable_w_vertices() {
  return g_fvf530_last_stable_w_vertices;
}

extern "C" uint32_t wyd_d3d9_fvf530_last_inside_vertices() {
  return g_fvf530_last_inside_vertices;
}

extern "C" uint32_t wyd_d3d9_fvf530_last_large_ndc_vertices() {
  return g_fvf530_last_large_ndc_vertices;
}

extern "C" float wyd_d3d9_fvf530_last_min_ndc_x() {
  return g_fvf530_last_min_ndc_x;
}

extern "C" float wyd_d3d9_fvf530_last_max_ndc_x() {
  return g_fvf530_last_max_ndc_x;
}

extern "C" float wyd_d3d9_fvf530_last_min_ndc_y() {
  return g_fvf530_last_min_ndc_y;
}

extern "C" float wyd_d3d9_fvf530_last_max_ndc_y() {
  return g_fvf530_last_max_ndc_y;
}

extern "C" float wyd_d3d9_fvf530_last_min_ndc_z() {
  return g_fvf530_last_min_ndc_z;
}

extern "C" float wyd_d3d9_fvf530_last_max_ndc_z() {
  return g_fvf530_last_max_ndc_z;
}

extern "C" uint32_t wyd_d3d9_fvf594_auto_clipw_draws() {
  return static_cast<uint32_t>(g_fvf594_auto_clipw_draws);
}

extern "C" uint32_t wyd_d3d9_fvf594_auto_clipw_reject_draws() {
  return static_cast<uint32_t>(g_fvf594_auto_clipw_reject_draws);
}

extern "C" uint32_t wyd_d3d9_up_reset_stream0_calls() {
  return static_cast<uint32_t>(g_up_reset_stream0_calls);
}

extern "C" uint32_t wyd_d3d9_up_reset_indices_calls() {
  return static_cast<uint32_t>(g_up_reset_indices_calls);
}

extern "C" void wyd_d3d9_set_debug_flags(uint32_t flags) {
  g_debug_ffp_flags = flags;
}

extern "C" uint32_t wyd_d3d9_get_debug_flags() {
  return g_debug_ffp_flags;
}

extern "C" void wyd_d3d9_set_detailed_telemetry(int enabled) {
  g_debug_collect_detailed_telemetry = enabled != 0;
}

extern "C" int wyd_d3d9_get_detailed_telemetry() {
  return g_debug_collect_detailed_telemetry ? 1 : 0;
}

extern "C" void wyd_d3d9_set_debug_skip_fvf(uint32_t fvf) {
  g_debug_skip_fvf = fvf;
}

extern "C" uint32_t wyd_d3d9_get_debug_skip_fvf() {
  return g_debug_skip_fvf;
}

extern "C" uint32_t wyd_d3d9_clear_calls() {
  return static_cast<uint32_t>(g_debug_clear_calls);
}

extern "C" uint32_t wyd_d3d9_present_calls() {
  return static_cast<uint32_t>(g_debug_present_calls);
}

extern "C" uint32_t wyd_d3d9_begin_scene_calls() {
  return static_cast<uint32_t>(g_debug_begin_scene_calls);
}

extern "C" uint32_t wyd_d3d9_end_scene_calls() {
  return static_cast<uint32_t>(g_debug_end_scene_calls);
}

extern "C" uint32_t wyd_d3d9_last_clear_color() {
  return g_debug_last_clear_color;
}

extern "C" uint32_t wyd_d3d9_last_clear_flags() {
  return g_debug_last_clear_flags;
}

extern "C" float wyd_d3d9_last_clear_z() {
  return g_debug_last_clear_z;
}

extern "C" uint32_t wyd_d3d9_last_clear_time_ms() {
  return g_debug_last_clear_time_ms;
}

extern "C" uint32_t wyd_d3d9_last_present_time_ms() {
  return g_debug_last_present_time_ms;
}

extern "C" uint32_t wyd_d3d9_last_present_blend_enabled() {
  return g_debug_last_present_blend_enabled;
}

extern "C" uint32_t wyd_d3d9_last_present_depth_enabled() {
  return g_debug_last_present_depth_enabled;
}

extern "C" uint32_t wyd_d3d9_last_present_depth_write() {
  return g_debug_last_present_depth_write;
}

extern "C" uint32_t wyd_d3d9_current_z_func() {
  return g_wasm_d3d9_state.z_func;
}

extern "C" uint32_t wyd_d3d9_last_present_alpha_test() {
  return g_debug_last_present_alpha_test;
}

extern "C" uint32_t wyd_d3d9_last_present_src_blend() {
  return g_debug_last_present_src_blend;
}

extern "C" uint32_t wyd_d3d9_last_present_dst_blend() {
  return g_debug_last_present_dst_blend;
}

extern "C" uint32_t wyd_field_visual_total_draws() {
  return static_cast<uint32_t>(g_field_visual_frame_total);
}

extern "C" uint32_t wyd_field_visual_terrain_draws() {
  return static_cast<uint32_t>(g_field_visual_frame_terrain);
}

extern "C" uint32_t wyd_field_visual_ground_draws() {
  return static_cast<uint32_t>(g_field_visual_frame_ground);
}

extern "C" uint32_t wyd_field_visual_water_draws() {
  return static_cast<uint32_t>(g_field_visual_frame_water);
}

extern "C" uint32_t wyd_field_visual_sky_draws() {
  return static_cast<uint32_t>(g_field_visual_frame_sky);
}

extern "C" uint32_t wyd_field_visual_human_draws() {
  return static_cast<uint32_t>(g_field_visual_frame_human);
}

extern "C" uint32_t wyd_field_visual_object_draws() {
  return static_cast<uint32_t>(g_field_visual_frame_object);
}

extern "C" uint32_t wyd_field_visual_effect_draws() {
  return static_cast<uint32_t>(g_field_visual_frame_effect);
}

extern "C" uint32_t wyd_field_visual_hud_draws() {
  return static_cast<uint32_t>(g_field_visual_frame_hud);
}

extern "C" uint32_t wyd_field_visual_hud_art_draws() {
  return static_cast<uint32_t>(g_field_visual_frame_hud_art);
}

extern "C" void wyd_field_visual_reset() {
  ResetFieldVisualFrame();
}

extern "C" uint32_t wyd_field_visual_tex_bucket_env() {
  return static_cast<uint32_t>(g_field_visual_tex_bucket_env);
}

extern "C" uint32_t wyd_field_visual_tex_bucket_effect() {
  return static_cast<uint32_t>(g_field_visual_tex_bucket_effect);
}

extern "C" uint32_t wyd_field_visual_tex_bucket_ui() {
  return static_cast<uint32_t>(g_field_visual_tex_bucket_ui);
}

extern "C" uint32_t wyd_field_visual_tex_bucket_char() {
  return static_cast<uint32_t>(g_field_visual_tex_bucket_char);
}

extern "C" uint32_t wyd_field_visual_tex_bucket_sky() {
  return static_cast<uint32_t>(g_field_visual_tex_bucket_sky);
}

extern "C" uint32_t wyd_field_visual_tex_bucket_water() {
  return static_cast<uint32_t>(g_field_visual_tex_bucket_water);
}

extern "C" uint32_t wyd_field_visual_tex_bucket_other() {
  return static_cast<uint32_t>(g_field_visual_tex_bucket_other);
}

extern "C" uint32_t wyd_field_visual_fvf_bucket_code(uint32_t rank) {
  if (g_field_visual_fvf_cache_dirty) {
    g_field_visual_fvf_export_cache.clear();
    for (const auto& kv : g_field_visual_fvf_histogram) {
      g_field_visual_fvf_export_cache.emplace_back(kv.first, kv.second);
    }
    std::sort(
        g_field_visual_fvf_export_cache.begin(),
        g_field_visual_fvf_export_cache.end(),
        [](const std::pair<uint32_t, uint64_t>& a, const std::pair<uint32_t, uint64_t>& b) {
          if (a.second != b.second) return a.second > b.second;
          return a.first < b.first;
        });
    g_field_visual_fvf_cache_dirty = false;
  }
  if (rank >= g_field_visual_fvf_export_cache.size()) return 0;
  return g_field_visual_fvf_export_cache[rank].first;
}

extern "C" uint32_t wyd_field_visual_fvf_bucket_count(uint32_t rank) {
  if (g_field_visual_fvf_cache_dirty) {
    g_field_visual_fvf_export_cache.clear();
    for (const auto& kv : g_field_visual_fvf_histogram) {
      g_field_visual_fvf_export_cache.emplace_back(kv.first, kv.second);
    }
    std::sort(
        g_field_visual_fvf_export_cache.begin(),
        g_field_visual_fvf_export_cache.end(),
        [](const std::pair<uint32_t, uint64_t>& a, const std::pair<uint32_t, uint64_t>& b) {
          if (a.second != b.second) return a.second > b.second;
          return a.first < b.first;
        });
    g_field_visual_fvf_cache_dirty = false;
  }
  if (rank >= g_field_visual_fvf_export_cache.size()) return 0;
  return static_cast<uint32_t>(g_field_visual_fvf_export_cache[rank].second);
}

extern "C" uint32_t wyd_field_visual_fvf_bucket_size() {
  if (g_field_visual_fvf_cache_dirty) {
    g_field_visual_fvf_export_cache.clear();
    for (const auto& kv : g_field_visual_fvf_histogram) {
      g_field_visual_fvf_export_cache.emplace_back(kv.first, kv.second);
    }
    std::sort(
        g_field_visual_fvf_export_cache.begin(),
        g_field_visual_fvf_export_cache.end(),
        [](const std::pair<uint32_t, uint64_t>& a, const std::pair<uint32_t, uint64_t>& b) {
          if (a.second != b.second) return a.second > b.second;
          return a.first < b.first;
        });
    g_field_visual_fvf_cache_dirty = false;
  }
  return static_cast<uint32_t>(g_field_visual_fvf_export_cache.size());
}



extern "C" void wyd_d3d9_reset_debug_counters() {
  g_tex_decode_success = 0;
  g_tex_decode_fail = 0;
  g_tex_upload_count = 0;
  g_tex_draw_count = 0;
  g_tex_alpha_promoted_opaque = 0;
  g_draw_fvf_xyzrhw = 0;
  g_draw_fvf_weighted = 0;
  g_draw_fvf_tex2plus = 0;
  g_stage1_generated_tci_draws = 0;
  g_stage1_textransform_draws = 0;
  g_stage1_tci0_draws = 0;
  g_stage1_tci1_draws = 0;
  g_stage1_tci_other_draws = 0;
  g_decl_draw_calls = 0;
  g_decl_skinned_draw_calls = 0;
  g_decl_vertices_total = 0;
  g_decl_vertices_in_clip = 0;
  g_decl_rgba_index_order_draws = 0;
  g_decl_bgra_index_order_draws = 0;
  g_decl_indexed_compact_draws = 0;
  g_decl_indexed_compact_source_vertices = 0;
  g_decl_indexed_compact_vertices_decoded = 0;
  g_decl_indexed_compact_vertices_saved = 0;
  g_invalid_indexed_draws = 0;
  g_invalid_indices_total = 0;
  g_clip_w_reject_draws = 0;
  g_clip_w_reject_triangles = 0;
  g_clip_w_keep_triangles = 0;
  g_fvf_3d_vertices_total = 0;
  g_fvf_3d_vertices_in_clip = 0;
  g_indexed_compact_draws = 0;
  g_indexed_compact_source_vertices = 0;
  g_indexed_compact_vertices_decoded = 0;
  g_indexed_compact_vertices_saved = 0;
  g_draw_alpha_test_enabled = 0;
  g_draw_alpha_test_disabled = 0;
  g_draw_blend_enabled = 0;
  g_draw_vegetation_alpha_mask = 0;
  g_draw_vegetation_alpha_blend = 0;
  g_draw_vegetation_total = 0;
  g_draw_depth_test_disabled = 0;
  g_draw_depth_write_disabled = 0;
  g_depth_write_guard_forced_draws = 0;
  g_draw_order_serial = 0;
  g_draw_order_first_sky = 0;
  g_draw_order_first_skin = 0;
  g_draw_order_first_terrain594 = 0;
  g_draw_order_first_water578 = 0;
  g_draw_order_first_fvf530 = 0;
  g_draw_order_first_fvf322 = 0;
  g_draw_order_count_sky = 0;
  g_draw_order_count_skin = 0;
  g_draw_order_count_terrain594 = 0;
  g_draw_order_count_water578 = 0;
  g_draw_order_count_fvf530 = 0;
  g_draw_order_count_fvf322 = 0;
  ResetDrawOrderFrame();
  g_draw_lighting_enabled = 0;
  g_draw_stage0_color_selectarg1 = 0;
  g_draw_stage0_color_modulate = 0;
  g_draw_stage0_alpha_selectarg1 = 0;
  g_draw_stage0_alpha_modulate = 0;
  g_draw_cull_none = 0;
  g_draw_cull_cw = 0;
  g_draw_cull_ccw = 0;
  g_cull_mirror_worldview_draws = 0;
  g_cull_frontface_flipped_draws = 0;
  g_material_set_calls = 0;
  g_light_set_calls = 0;
  g_light_enable_calls = 0;
  g_lighted_vertices = 0;
  g_directional_lighted_vertices = 0;
  g_point_lighted_vertices = 0;
  g_spot_lighted_vertices = 0;
  g_specular_lighted_vertices = 0;
  g_draw_fog_enabled = 0;
  g_fog_skin_draws = 0;
  g_draw_wireframe = 0;
  g_debug_skip_fvf_draws = 0;
  g_fvf322_draw_primitive_up = 0;
  g_fvf322_draw_indexed_primitive_up = 0;
  g_fvf322_draw_indexed_primitive = 0;
  g_fvf322_with_stage0_texture = 0;
  g_fvf322_without_stage0_texture = 0;
  g_fvf322_screenlike_vertices = 0;
  g_fvf322_screenlike_draws = 0;
  g_fvf322_screenlike_replay_draws = 0;
  g_fvf322_screenlike_replay_suppressed = 0;
  g_fvf322_requested_depth_write_enabled = 0;
  g_fvf322_requested_depth_write_disabled = 0;
  g_fvf322_forced_depth_write_disabled = 0;
  g_fvf322_requested_depth_write_enabled_by_class.fill(0);
  g_fvf322_requested_depth_write_disabled_by_class.fill(0);
  g_fvf322_auto_clipw_draws = 0;
  g_fvf322_auto_clipw_reject_draws = 0;
  g_fvf530_auto_clipw_draws = 0;
  g_fvf530_auto_clipw_reject_draws = 0;
  g_fvf530_draws = 0;
  g_fvf530_large_bounds_draws = 0;
  g_fvf530_large_bounds_skip_draws = 0;
  g_fvf530_unstable_w_draws = 0;
  g_fvf530_inside_vertices = 0;
  g_fvf530_vertices = 0;
  g_fvf530_indexed_compact_draws = 0;
  g_fvf530_indexed_compact_source_vertices = 0;
  g_fvf530_indexed_compact_vertices_decoded = 0;
  g_fvf530_indexed_compact_vertices_saved = 0;
  g_fvf530_large_bound_samples.clear();
  g_fvf530_large_bound_seen.clear();
  g_fvf530_last_vertex_count = 0;
  g_fvf530_last_index_count = 0;
  g_fvf530_last_stable_w_vertices = 0;
  g_fvf530_last_inside_vertices = 0;
  g_fvf530_last_large_ndc_vertices = 0;
  g_fvf530_last_min_ndc_x = 0.0f;
  g_fvf530_last_max_ndc_x = 0.0f;
  g_fvf530_last_min_ndc_y = 0.0f;
  g_fvf530_last_max_ndc_y = 0.0f;
  g_fvf530_last_min_ndc_z = 0.0f;
  g_fvf530_last_max_ndc_z = 0.0f;
  g_fvf594_auto_clipw_draws = 0;
  g_fvf594_auto_clipw_reject_draws = 0;
  g_up_reset_stream0_calls = 0;
  g_up_reset_indices_calls = 0;
  g_vs_telemetry.clear();
  g_ps_telemetry.clear();
  g_vs_bind_calls = 0;
  g_ps_bind_calls = 0;
  g_draws_with_vs = 0;
  g_draws_with_ps = 0;
  g_active_vs_hash = 0;
  g_active_ps_hash = 0;
  wyd_compat::ResetAssetFileTelemetry();
  g_gl_error_total = 0;
  g_gl_error_draw_calls = 0;
  g_gl_error_last = 0;
  g_debug_clear_calls = 0;
  g_debug_present_calls = 0;
  g_debug_begin_scene_calls = 0;
  g_debug_end_scene_calls = 0;
  g_debug_last_clear_color = 0;
  g_debug_last_clear_flags = 0;
  g_debug_last_clear_z = 1.0f;
  g_debug_last_clear_time_ms = 0;
  g_debug_last_present_time_ms = 0;
  g_debug_last_present_blend_enabled = 0;
  g_debug_last_present_depth_enabled = 0;
  g_debug_last_present_depth_write = 0;
  g_debug_last_present_alpha_test = 0;
  g_debug_last_present_fog = 0;
  g_debug_last_present_src_blend = 0;
  g_debug_last_present_dst_blend = 0;
  g_texture_draws_sky = 0;
  g_texture_draws_water = 0;
  g_texture_draws_bright = 0;
  g_draw_water_stage1_disable = 0;
  g_draw_water_stage1_modulate = 0;
  g_draw_water_stage1_modulate2x = 0;
  g_draw_water_stage1_add = 0;
  g_draw_water_blend_enabled = 0;
  g_draw_water_blend_disabled = 0;
  g_draw_water_depth_write_disabled = 0;
  g_draw_water_fog_disabled = 0;
  g_fvf322_bright_draws = 0;
  g_effect_draws = 0;
  g_fvf322_effect_draws = 0;
  g_static_object_draws = 0;
  g_fvf322_class_draws.fill(0);
  g_stage0_colorop8_draws = 0;
  g_stage0_colorop8_with_texture = 0;
  g_stage0_colorop8_without_texture = 0;
  g_stage0_colorop8_pathless_texture = 0;
  g_stage0_colorop8_last_fvf = 0;
  g_stage0_colorop8_last_width = 0;
  g_stage0_colorop8_last_height = 0;
  g_stage0_colorop8_last_path_len = 0;
  g_set_stage0_colorop8_calls = 0;
  g_set_stage0_colorop4_calls = 0;
  g_set_stage0_colorop_last_value = 0;
  g_terrain_stage1_modulate_draws = 0;
  g_terrain_stage1_modulate2x_draws = 0;
  g_terrain_stage1_disable_draws = 0;
  g_fvf322_lightmap_heuristic_draws = 0;
  g_set_texture_stage0_sky_calls = 0;
  g_set_texture_stage1_sky_calls = 0;
  g_draw_attempts_with_sky_texture = 0;
  g_draw_attempts_with_sky_texture_indexed = 0;
  g_draw_attempts_with_sky_texture_up = 0;
  g_draw_attempts_with_sky_last_fvf = 0;
  g_sky_clip_draws = 0;
  g_sky_clip_last_vertex_count = 0;
  g_sky_clip_last_index_count = 0;
  g_sky_clip_last_stable_w_vertices = 0;
  g_sky_clip_last_negative_w_vertices = 0;
  g_sky_clip_last_near_w_vertices = 0;
  g_sky_clip_last_inside_vertices = 0;
  g_sky_clip_last_large_ndc_vertices = 0;
  g_sky_clip_last_triangle_count = 0;
  g_sky_clip_last_triangles_all_stable_w = 0;
  g_sky_clip_last_triangles_any_unstable_w = 0;
  g_sky_clip_last_triangles_any_outside = 0;
  g_sky_clip_last_min_w = 0.0f;
  g_sky_clip_last_max_w = 0.0f;
  g_sky_clip_last_min_ndc_x = 0.0f;
  g_sky_clip_last_max_ndc_x = 0.0f;
  g_sky_clip_last_min_ndc_y = 0.0f;
  g_sky_clip_last_max_ndc_y = 0.0f;
  g_sky_clip_last_min_ndc_z = 0.0f;
  g_sky_clip_last_max_ndc_z = 0.0f;
  g_mark_next_draw_sky = false;
  g_clipw_empty_signature_histogram.clear();
  g_clipw_empty_signature_export_cache.clear();
  g_skin_suspicious_texture_draws = 0;
  g_skin_suspicious_texture_samples.clear();
  g_skin_suspicious_texture_seen.clear();
  g_fvf_histogram.clear();
  g_fvf_depth_write_enabled_histogram.clear();
  g_fvf_depth_write_disabled_histogram.clear();
  ResetDrawTraceResults(false);
  ResetFieldVisualFrame();
  g_ffp_state.draw_calls = 0;
  g_ffp_state.primitive_count = 0;
  g_ffp_state.shader_draw_skipped = 0;
}
