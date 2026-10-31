///////////////////////////////////////////////////////////////////////
// Of course, before any of this, create a new project for your game!
// - Copy "Templates\VisualStudio\Luma-Template.zip" into "%USERPROFILE%\Documents\Visual Studio [current version]\Templates\ProjectTemplates" (and restart Visual Studio).
// - Right click "Games" in the solution explorer, Add -> New Project... -> Template (Luma Template Project for new games)
// - Make sure the location is "Source\Games"!
///////////////////////////////////////////////////////////////////////

// Specify a define with the name of the game here (GAME_*).
// This is optional but can be used to hardcode custom (per game) behaviours in the core library,
// or other reasons. We can't automate it through the project define system (based on the project name) because
// we need these defines to be upper case and space free.
#define GAME_TEMPLATE 1

//// Define all the global "core" defines before including its files: ////

// Enable support for Geometry Shaders (GS), rather rare.
#define GEOMETRY_SHADER_SUPPORT 0

// Enable to stop "You can now attach the debugger" popup.
#define DISABLE_AUTO_DEBUGGER 0

// DLSS/FSR are toggled via the "Luma Properties" page in the project properties (UseLumaNGX/UseLumaFSR).

// We take over the TAA pass by calling the original draw ourselves and then running DLSS
// on its output. That requires the framework to hand us the original draw lambda, which
// is only wired up when this is enabled (DEVELOPMENT enables it implicitly, so a release
// build silently gets a null callback and never runs DLSS at all).
#define ENABLE_POST_DRAW_DISPATCH_CALLBACK 1

// Instead of "manually" including the "core" library, we simply include its main code file (which is a header).
// The library in itself is standalone, as in, it compiles fine and could directly be used as a template addon etc if built as dll but,
// there's a major limitation in how libraries dependencies work by nature, and that is that you can only make
// one version of them for all other projects to use. For performance and tidiness reasons, we are interested in
// having global defines that can be turned on and off per game, as opposed to runtime (static) parameters.
// Hence why we specify the global defines before including the core Luma file (where near all of the generic Luma implementation is).
// If we wanted to use a library, we'd also need to add a core "main" definition in a cpp file, to link it properly.
// All externs that are currently defined in core would also need to be manually defined in each game's implementation (e.g. see "RESHADE_EXTERNS" above).
// The only disadvantage of not actually including the core as a library, is that we'll have to add the same include/library dependencies in our
// game project (e.g. add ReShade, DLSS, etc), and manually add all cpp files too.
//
// To compile in different modes (e.g. "DEVELOPMENT", "TEST" etc see "global_defines.h").
#include "..\..\Core\core.hpp"

// ---------------------------------------------------------------------------
// DIAG instrumentation: one append-only log we can read after each game launch.
// Compiled out of release builds (it costs GPU readbacks and file IO per frame).
// ---------------------------------------------------------------------------
#include <cstdarg>
#include <intrin.h>
#include <mutex>
#include <set>

#if DEVELOPMENT
static void DiagLogF(const char* fmt, ...)
{
   static std::mutex s_mutex;
   std::lock_guard<std::mutex> lock(s_mutex);
   FILE* f = nullptr;
   if (fopen_s(&f, "C:\\Users\\da7\\dev\\luma-fw\\Binaries\\dllmain_trace.txt", "a") == 0 && f != nullptr)
   {
      va_list args;
      va_start(args, fmt);
      vfprintf(f, fmt, args);
      va_end(args);
      fputc('\n', f);
      fclose(f);
   }
}

static const char* DiagFmtName(DXGI_FORMAT fmt)
{
   switch (fmt)
   {
   case DXGI_FORMAT_R11G11B10_FLOAT: return "R11G11B10F";
   case DXGI_FORMAT_R16G16B16A16_FLOAT: return "RGBA16F";
   case DXGI_FORMAT_R16G16_FLOAT: return "RG16F";
   case DXGI_FORMAT_R32_FLOAT: return "R32F";
   case DXGI_FORMAT_R32_TYPELESS: return "R32_TYPELESS";
   case DXGI_FORMAT_R8G8_UINT: return "R8G8_UINT";
   case DXGI_FORMAT_R8G8B8A8_UNORM: return "RGBA8";
   case DXGI_FORMAT_R8G8B8A8_UNORM_SRGB: return "RGBA8_SRGB";
   case DXGI_FORMAT_R16G16B16A16_UNORM: return "RGBA16_UNORM";
   case DXGI_FORMAT_R16G16B16A16_TYPELESS: return "RGBA16_TYPELESS";
   case DXGI_FORMAT_R32G32B32A32_FLOAT: return "RGBA32F";
   default: break;
   }
   static thread_local char format_buffer[32];
   sprintf_s(format_buffer, "fmt#%d", (int)fmt);
   return format_buffer;
}

#endif // DEVELOPMENT (log only helpers above; the cbuffer reader below is needed at runtime)


#if DEVELOPMENT
// Forces the swapchain to the window's client size. The engine derives its internal
// render size from "resolution_type" but also creates the swapchain at that (smaller)
// size, which makes DWM stretch the image to the window. Without this, DLSS has nowhere
// to write a full resolution frame.
static bool ProbeCreateSwapchain(reshade::api::device_api api, reshade::api::swapchain_desc& desc, void* hwnd)
{
   // Optional override, read from Binaries/swapforce.txt ("WxH"): lets us test whether the
   // engine survives a swapchain that is bigger than its own internal resolution.
   unsigned int width = 0;
   unsigned int height = 0;
   FILE* file = nullptr;
   if (fopen_s(&file, "C:\Users\da7\dev\luma-fw\Binaries\swapforce.txt", "r") == 0 && file != nullptr)
   {
      if (fscanf_s(file, "%ux%u", &width, &height) != 2)
         width = height = 0;
      fclose(file);
   }
   if (width > 0 && height > 0 && desc.back_buffer.type == reshade::api::resource_type::texture_2d)
   {
      DiagLogF("SWAPCHAIN: requested %ux%u -> forcing %ux%u", desc.back_buffer.texture.width, desc.back_buffer.texture.height, width, height);
      desc.back_buffer.texture.width = width;
      desc.back_buffer.texture.height = height;
   }
   (void)hwnd;
   return true;
}
#endif

#if !DEVELOPMENT
// The stage 2 hook below is shared by release and development; release just loses the log.
static inline void DiagLogF(const char*, ...) {}
#endif

// Size the frame graph is actually built at. Stage 2 renders the whole pass graph below
// the swapchain size (hooked at 0x14029B970), so device_data.render_resolution no longer
// describes it and both the jitter injection and the upscale need this instead.
static volatile LONG g_graph_width = 0;
static volatile LONG g_graph_height = 0;

#if DEVELOPMENT
// Logs the creation stack of every distinct render target size, so we can find the
// engine function that decides the internal render resolution (stage 2).
// The handler must not touch the log or allocate: doing that inside the callback
// killed the game. It only records sizes and return addresses, OnPresent flushes them.
static int g_probe_mode = 0; // 0 = off, 1 = record sizes, 2 = also capture stacks
static volatile LONG g_probe_entry_count = 0;

struct ProbeEntry
{
   uint32_t width;
   uint32_t height;
   uint32_t levels;
   void* frames[10];
};

static ProbeEntry g_probe_entries[96];

static bool ProbeCreateResource(reshade::api::device* device, reshade::api::resource_desc& desc, reshade::api::subresource_data* initial_data, reshade::api::resource_usage initial_state)
{
   if (desc.type != reshade::api::resource_type::texture_2d)
      return true;
   if (((uint32_t)desc.usage & (uint32_t)reshade::api::resource_usage::render_target) == 0)
      return true;

   const LONG index = InterlockedIncrement(&g_probe_entry_count) - 1;
   if (index < 0 || index >= (LONG)(sizeof(g_probe_entries) / sizeof(g_probe_entries[0])))
      return true;

   ProbeEntry& entry = g_probe_entries[index];
   entry.width = desc.texture.width;
   entry.height = desc.texture.height;
   entry.levels = desc.texture.levels;
   if (g_probe_mode >= 2)
      CaptureStackBackTrace(0, 10, entry.frames, nullptr);
   return true;
}

// init_resource is a void event fired after creation: no desc mutation involved, so it
// should not trip whatever makes create_resource fatal for this game.
static void ProbeInitResource(reshade::api::device* device, const reshade::api::resource_desc& desc, const reshade::api::subresource_data* initial_data, reshade::api::resource_usage initial_state, reshade::api::resource resource)
{
   if (desc.type != reshade::api::resource_type::texture_2d)
      return;
   if ((uint32_t(desc.usage) & uint32_t(reshade::api::resource_usage::render_target)) == 0)
      return;

   const LONG index = InterlockedIncrement(&g_probe_entry_count) - 1;
   if (index < 0 || index >= (LONG)(sizeof(g_probe_entries) / sizeof(g_probe_entries[0])))
      return;

   ProbeEntry& entry = g_probe_entries[index];
   entry.width = desc.texture.width;
   entry.height = desc.texture.height;
   entry.levels = desc.texture.levels;
   if (g_probe_mode >= 2)
      CaptureStackBackTrace(0, 10, entry.frames, nullptr);
}

static void ProbeOnPresent(reshade::api::command_queue* queue, reshade::api::swapchain* swapchain, const reshade::api::rect* source_rect, const reshade::api::rect* dest_rect, uint32_t dirty_rect_count, const reshade::api::rect* dirty_rects)
{
   InterlockedIncrement(&g_probe_entry_count);
}

static void ProbeFlushEntries()
{
   static LONG s_flushed = 0;
   const LONG total = g_probe_entry_count;
   if (total <= s_flushed)
      return;

   HMODULE exe = GetModuleHandleW(nullptr);
   const LONG limit = (total < (LONG)(sizeof(g_probe_entries) / sizeof(g_probe_entries[0]))) ? total : (LONG)(sizeof(g_probe_entries) / sizeof(g_probe_entries[0]));
   for (LONG i = s_flushed; i < limit; ++i)
   {
      const ProbeEntry& entry = g_probe_entries[i];
      char line[512];
      int pos = sprintf_s(line, sizeof(line), "RTX: %ux%u mips=%u stack:", entry.width, entry.height, entry.levels);
      if (g_probe_mode >= 2)
      {
         int engine_frames = 0;
         for (int f = 0; f < 10 && entry.frames[f] != nullptr; ++f)
         {
            if (pos < 0 || pos >= (int)sizeof(line) - 24)
               break;
            HMODULE module = nullptr;
            GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, (LPCWSTR)entry.frames[f], &module);
            if (module != exe)
               continue;
            pos += sprintf_s(line + pos, sizeof(line) - pos, " +%llX", (unsigned long long)((char*)entry.frames[f] - (char*)exe));
            if (++engine_frames >= 10)
               break;
         }
      }
      DiagLogF("%s", line);
   }
   s_flushed = limit;
}
#endif // DEVELOPMENT


// ---------------------------------------------------------------------------
// Stage 2: view size override.
//
// Reverse engineered chain for the frame render graph (2026-10-28):
//   0x14028E3A0  scene renderer entry, rdx = &{ u32 w, u32 h, u8 flag }
//   0x1404279C0  copies that struct, creates the 3840x2160 shared targets
//   0x14029B970  builds the whole pass graph (dispatch table slot 20)
//   0x1404518C0  per pass: forwards { w, h } plus the aspect factors taken from
//                ctx[0x19850]+0x14/0x18 (those are letterbox ratios, NOT rates)
//   0x14029A69E  reads [rdx] / [rdx+4] and allocates the entire RT pool
//   -> 0x1403546B0 -> resource manager 0x1402B2B80 -> CreateTexture2D
//
// NOTE: this stays enabled in release, it is the whole stage 2 feature.
//
// No frame in that chain does any arithmetic on the size: every one of them just
// forwards the same pointer, and the value ultimately comes from the window
// (properties "App.Window.W" / "App.Window.H" read at 0x140D34CC0).
// There is no "screen size * rate = view size" function in the engine, so the
// decoupling has to be injected here: the single point every pass size comes from.
// ---------------------------------------------------------------------------
#include "../../External/reshade/deps/minhook/include/MinHook.h"

struct ViewSizeArg
{
   uint32_t width;
   uint32_t height;
   uint32_t flag;
   uint32_t pad;
};

typedef void* (__fastcall* ViewSizeFn)(void* self, const ViewSizeArg* size);

static ViewSizeFn s_view_size_original = nullptr;
static float s_view_scale = 1.0f;
static volatile LONG s_view_hits = 0;
static volatile LONG s_view_src_w = 0;
static volatile LONG s_view_src_h = 0;

// Runs on the render thread inside the engine: no logging, no allocation.
static void* __fastcall ViewSizeDetour(void* self, const ViewSizeArg* size)
{
   if (size == nullptr || s_view_size_original == nullptr)
      return nullptr;

   const uint32_t src_w = size->width;
   const uint32_t src_h = size->height;
   InterlockedIncrement(&s_view_hits);
   InterlockedExchange(&s_view_src_w, (LONG)src_w);
   InterlockedExchange(&s_view_src_h, (LONG)src_h);

   if (s_view_scale > 0.05f && s_view_scale < 0.999f && src_w > 16 && src_h > 16)
   {
      ViewSizeArg scaled;
      scaled.width = (uint32_t)((float)src_w * s_view_scale + 0.5f);
      scaled.height = (uint32_t)((float)src_h * s_view_scale + 0.5f);
      scaled.flag = size->flag;
      scaled.pad = 0;
      InterlockedExchange(&g_graph_width, (LONG)scaled.width);
      InterlockedExchange(&g_graph_height, (LONG)scaled.height);
      return s_view_size_original(self, &scaled);
   }

   InterlockedExchange(&g_graph_width, (LONG)src_w);
   InterlockedExchange(&g_graph_height, (LONG)src_h);
   return s_view_size_original(self, size);
}

static void InstallViewSizeHook()
{
   // "sr_rate.txt" next to the game exe is the shipped switch; the developer copy is the
   // fallback so the dev build keeps working without touching the game folder.
   const char* candidates[] = { "sr_rate.txt", "C:\\Users\\da7\\dev\\luma-fw\\Binaries\\sr_rate.txt" };
   for (const char* candidate : candidates)
   {
      FILE* file = nullptr;
      if (fopen_s(&file, candidate, "r") != 0 || file == nullptr)
         continue;
      float value = 1.0f;
      if (fscanf_s(file, "%f", &value) == 1 && value > 0.05f && value <= 1.0f)
      {
         s_view_scale = value;
         fclose(file);
         break;
      }
      fclose(file);
   }

   const MH_STATUS initialized = MH_Initialize();
   if (initialized != MH_OK && initialized != MH_ERROR_ALREADY_INITIALIZED)
   {
      DiagLogF("VIEW: MinHook init failed (%d)", (int)initialized);
      return;
   }

   HMODULE exe = GetModuleHandleW(nullptr);
   void* target = (char*)exe + (__int64)(0x14029B970ull - 0x140000000ull);
   if (MH_CreateHook(target, (void*)&ViewSizeDetour, (void**)&s_view_size_original) != MH_OK ||
       MH_EnableHook(target) != MH_OK)
   {
      DiagLogF("VIEW: hook at %p failed, leaving the engine untouched", target);
      s_view_size_original = nullptr;
      return;
   }

   DiagLogF("VIEW: hook at %p installed, scale %.4f", target, (double)s_view_scale);

   // Release builds have no diag trace, so the one line that proves the feature is live
   // has to go to ReShade.log instead.
   char buffer[256];
   sprintf_s(buffer, "[Luma] SR: view size hook at %p, render scale %.4f", target, (double)s_view_scale);
   reshade::log::message(reshade::log::level::info, buffer);
}

#if DEVELOPMENT
// Called from OnPresent so the detour itself stays allocation free.
static void FlushViewSizeStats()
{
   static LONG s_reported = 0;
   const LONG hits = s_view_hits;
   if (hits == s_reported)
      return;
   s_reported = hits;
   DiagLogF("VIEW: graph build #%ld %ux%u -> %ux%u (scale %.4f)", hits,
      (unsigned)s_view_src_w, (unsigned)s_view_src_h,
      (unsigned)g_graph_width, (unsigned)g_graph_height, (double)s_view_scale);
}
#endif // DEVELOPMENT

#if DEVELOPMENT
// ---------------------------------------------------------------------------
// Plan A probe 1: per pass view size.
//
// 0x1404518C0 is the only place in the graph build chain that hands a { w, h }
// to an individual pass. "Keep post processing and UI at the output resolution"
// only works if that size can differ per pass, so the decisive experiment is to
// log every call it receives over one whole frame:
//   - every call gets the same size -> per pass sizing happens elsewhere (most
//     likely the RT pool's mip levels, which is exactly how the half resolution
//     chain shows up as 853x480), so plan A has to touch the pool instead
//   - sizes differ per call -> the tail of the chain can simply be asked for the
//     full size and the plan works as written
//
// The detour runs on the render thread inside the engine, so it only appends to
// a fixed array: no allocation, no logging, no locks.
// ---------------------------------------------------------------------------
constexpr LONG kPassSizeRecs = 512;

struct PassSizeRec
{
   void* self;
   void* arg2;
   void* arg3;
   void* caller;
   LONG frame;
   uint32_t width;
   uint32_t height;
   int raw[4];
};

static PassSizeRec g_pass_size_recs[kPassSizeRecs];
static volatile LONG g_pass_size_count = 0;
static volatile LONG g_pass_frame_id = 0;
static volatile LONG g_pass_size_shape = 0;    // 0 = unprobed, 1 = arg2 really is { w, h }
static volatile LONG g_pass_size_rejected = 0;
static volatile LONG g_pass_size_base = 0;

typedef void* (__fastcall* PassSizeFn)(void* self, const void* arg2, const void* arg3, void* arg4);
static PassSizeFn s_pass_size_original = nullptr;

static void* __fastcall PassSizeDetour(void* self, const void* arg2, const void* arg3, void* arg4)
{
   const LONG index = InterlockedIncrement(&g_pass_size_count) - 1;
   PassSizeRec& rec = g_pass_size_recs[index % kPassSizeRecs];
   rec.self = self;
   rec.arg2 = (void*)arg2;
   rec.arg3 = (void*)arg3;
   rec.caller = _ReturnAddress();
   rec.frame = g_pass_frame_id;
   rec.width = 0;
   rec.height = 0;
   rec.raw[0] = rec.raw[1] = rec.raw[2] = rec.raw[3] = 0;

   if (arg2 != nullptr)
   {
      bool readable = g_pass_size_shape != 0;
      if (!readable)
      {
         MEMORY_BASIC_INFORMATION info = {};
         if (VirtualQuery(arg2, &info, sizeof(info)) == sizeof(info) &&
             info.State == MEM_COMMIT &&
             (info.Protect & (PAGE_READONLY | PAGE_READWRITE | PAGE_EXECUTE_READ | PAGE_EXECUTE_READWRITE | PAGE_WRITECOPY | PAGE_EXECUTE_WRITECOPY)) != 0 &&
             (const uint8_t*)arg2 + 16 <= (const uint8_t*)info.BaseAddress + info.RegionSize)
            readable = true;
      }
      if (readable)
      {
         memcpy(rec.raw, arg2, sizeof(rec.raw));
         if (g_pass_size_shape == 0)
         {
            // Plausible width/height in the first two dwords: treat the layout as confirmed
            // and stop paying for VirtualQuery on every call.
            if (rec.raw[0] >= 16 && rec.raw[0] <= 16384 && rec.raw[1] >= 16 && rec.raw[1] <= 16384)
               InterlockedExchange(&g_pass_size_shape, 1);
            else
               InterlockedIncrement(&g_pass_size_rejected);
         }
         if (g_pass_size_shape != 0)
         {
            rec.width = (uint32_t)rec.raw[0];
            rec.height = (uint32_t)rec.raw[1];
         }
      }
   }

   return s_pass_size_original(self, arg2, arg3, arg4);
}

static void InstallPassSizeHook()
{
   HMODULE exe = GetModuleHandleW(nullptr);
   void* target = (char*)exe + (__int64)(0x1404518C0ull - 0x140000000ull);
   const MH_STATUS created = MH_CreateHook(target, (void*)&PassSizeDetour, (void**)&s_pass_size_original);
   if (created != MH_OK || MH_EnableHook(target) != MH_OK)
   {
      DiagLogF("PASS: size hook at %p failed (%d)", target, (int)created);
      s_pass_size_original = nullptr;
      return;
   }
   DiagLogF("PASS: size hook at %p installed", target);
}

// ---------------------------------------------------------------------------
// Plan A probe 2: the whole pass list of one frame.
//
// Written every kPassDumpInterval presents, so no manual trigger is needed: the
// file always holds the most recent frame, i.e. whatever is on screen while the
// game is being played. Apart from the draw order it records the mip slice and
// mip count of every target, which is what tells apart "the pass renders into a
// mip of a graph sized pool texture" from "there is a real per size allocation".
// ---------------------------------------------------------------------------
constexpr LONG kPassDumpInterval = 600;

static FILE* g_pass_dump_file = nullptr;
static volatile LONG g_frame_draw_index = 0;

static void PassDumpView(FILE* file, const char* tag, ID3D11View* view, bool depth)
{
   fprintf(file, " %s=", tag);
   if (view == nullptr)
   {
      fprintf(file, "none");
      return;
   }

   com_ptr<ID3D11Resource> resource;
   view->GetResource(&resource);
   com_ptr<ID3D11Texture2D> texture;
   if (resource.get() == nullptr || FAILED(resource->QueryInterface(&texture)))
   {
      fprintf(file, "?");
      return;
   }

   D3D11_TEXTURE2D_DESC desc = {};
   texture->GetDesc(&desc);

   UINT mip_slice = 0;
   if (depth)
   {
      com_ptr<ID3D11DepthStencilView> dsv;
      if (SUCCEEDED(view->QueryInterface(&dsv)) && dsv.get() != nullptr)
      {
         D3D11_DEPTH_STENCIL_VIEW_DESC vd = {};
         dsv->GetDesc(&vd);
         if (vd.ViewDimension == D3D11_DSV_DIMENSION_TEXTURE2D)
            mip_slice = vd.Texture2D.MipSlice;
      }
   }
   else
   {
      com_ptr<ID3D11RenderTargetView> rtv;
      if (SUCCEEDED(view->QueryInterface(&rtv)) && rtv.get() != nullptr)
      {
         D3D11_RENDER_TARGET_VIEW_DESC vd = {};
         rtv->GetDesc(&vd);
         if (vd.ViewDimension == D3D11_RTV_DIMENSION_TEXTURE2D)
            mip_slice = vd.Texture2D.MipSlice;
      }
   }

   fprintf(file, "%ux%u/%s/mip%u-of-%u", desc.Width, desc.Height,
      DiagFmtName(desc.Format), mip_slice, desc.MipLevels);
}

static void PassDumpBegin()
{
   if (fopen_s(&g_pass_dump_file, "C:\\Users\\da7\\dev\\luma-fw\\Binaries\\passdump_out.txt", "w") != 0)
      g_pass_dump_file = nullptr;
   g_pass_size_base = g_pass_size_count;
   if (g_pass_dump_file == nullptr)
      return;
   fprintf(g_pass_dump_file, "FRAME graph=%ux%u scale=%.4f draws=%ld pass_size_calls=%ld shape=%ld\n",
      (unsigned)g_graph_width, (unsigned)g_graph_height, (double)s_view_scale,
      (long)g_frame_draw_index, (long)g_pass_size_count, (long)g_pass_size_shape);
}

static void PassDumpEnd()
{
   if (g_pass_dump_file == nullptr)
      return;

   LONG total = g_pass_size_count;
   LONG base = g_pass_size_base;
   // The graph is built once and cached, so most frames see no new calls at all: fall
   // back to showing the most recent ones instead of an empty list.
   const bool carried_over = (total == base);
   if (carried_over)
      base = (total > 8) ? (total - 8) : 0;
   if (total - base > kPassSizeRecs)
      base = total - kPassSizeRecs;

   fprintf(g_pass_dump_file, "PASS-SIZE new=%ld window=%ld..%ld%s shape=%ld rejected=%ld\n",
      (long)(total - g_pass_size_base), (long)base, (long)total,
      carried_over ? " (nothing new this frame)" : "",
      (long)g_pass_size_shape, (long)g_pass_size_rejected);

   HMODULE exe = GetModuleHandleW(nullptr);
   for (LONG i = base; i < total; ++i)
   {
      const PassSizeRec& rec = g_pass_size_recs[i % kPassSizeRecs];
      fprintf(g_pass_dump_file, "  P %3ld frame=%ld self=%p %ux%u raw=%d,%d,%d,%d arg3=%p from=+%llX\n",
         (long)(i - base), (long)rec.frame, rec.self, rec.width, rec.height,
         rec.raw[0], rec.raw[1], rec.raw[2], rec.raw[3], rec.arg3,
         (unsigned long long)((char*)rec.caller - (char*)exe));
   }

   fclose(g_pass_dump_file);
   g_pass_dump_file = nullptr;
}

// ---------------------------------------------------------------------------
// Cost split probe.
//
// 15.6 ms of frame time that only drops 27% when pixel count drops 2.56x means a
// large part of the frame is not pixel bound. Measure the split before optimising
// anything:
//   submit = first draw entry -> last draw entry on the render thread, i.e. the
//            part that scales with draw count (engine + driver), not resolution
//   hook   = time spent inside our own OnDrawOrDispatch (must stay near zero,
//            otherwise the instrument is measuring itself)
//   frame  = present to present, already reported by PERF
// Two QueryPerformanceCounter calls per draw add ~0.2 ms per 5000 draw frame,
// which is visible in the numbers and has to be subtracted when reading them.
// ---------------------------------------------------------------------------
static LARGE_INTEGER g_cost_freq = {};
static LONGLONG g_cost_first_qpc = 0;
static LONGLONG g_cost_last_qpc = 0;
static LONGLONG g_cost_hook_qpc = 0;
static long g_cost_draws = 0;

struct DiagDrawTimer
{
   LARGE_INTEGER start;

   DiagDrawTimer()
   {
      if (g_cost_freq.QuadPart == 0)
         QueryPerformanceFrequency(&g_cost_freq);
      QueryPerformanceCounter(&start);
      if (g_cost_draws == 0)
         g_cost_first_qpc = start.QuadPart;
      g_cost_last_qpc = start.QuadPart;
      ++g_cost_draws;
   }

   ~DiagDrawTimer()
   {
      LARGE_INTEGER end = {};
      QueryPerformanceCounter(&end);
      g_cost_hook_qpc += end.QuadPart - start.QuadPart;
   }
};

// ---------------------------------------------------------------------------
// Buffer upload probe.
//
// The TAA replacement shader needs last frame's camera, which today is fetched with a
// blocking GPU -> CPU copy (4 ms per frame). If the engine pushes that constant buffer
// through an UpdateSubresource style call, ReShade hands us the CPU side bytes directly
// and the readback can disappear entirely; if it uses Map(DISCARD) instead, this route is
// closed. Count both and check whether the TAA pass' own buffer ever shows up.
// ---------------------------------------------------------------------------
static volatile LONG64 g_cam_cb_native = 0; // native ID3D11Buffer* of the TAA pass' slot 0
static volatile LONG g_cb_update_calls = 0;
static volatile LONG g_cb_update_hits = 0;
static volatile LONG g_cb_update_bytes = 0;
static volatile LONG g_cb_map_calls = 0;
static volatile LONG g_cb_map_hits = 0;

static bool ProbeUpdateBufferRegion(reshade::api::device* device, const void* data, reshade::api::resource dest, uint64_t dest_offset, uint64_t size)
{
   InterlockedIncrement(&g_cb_update_calls);
   const LONG64 target = g_cam_cb_native;
   if (target != 0 && (LONG64)dest.handle == target)
   {
      InterlockedIncrement(&g_cb_update_hits);
      InterlockedExchangeAdd(&g_cb_update_bytes, (LONG)((size > 0x10000ull) ? 0x10000 : (LONG)size));
   }
   return false; // never skip the engine's own update
}

static void ProbeMapBufferRegion(reshade::api::device* device, reshade::api::resource resource, uint64_t offset, uint64_t size, reshade::api::map_access access, void** data)
{
   InterlockedIncrement(&g_cb_map_calls);
   const LONG64 target = g_cam_cb_native;
   if (target != 0 && (LONG64)resource.handle == target)
      InterlockedIncrement(&g_cb_map_hits);
}
#endif // DEVELOPMENT


#if DEVELOPMENT
// ---------------------------------------------------------------------------
// Stage 2 probe: internal render resolution.
//
// The engine keeps its per pass view resolution scaling in a small dev settings
// system (module "Effect Composer"). The entries are plain floats and can be
// written at runtime from inside the process, which is far cheaper than trying
// to reverse D3D texture creation or the ViewResolution objects.
//
//   group    : 0x1403FCE90() -> 0x1403FCF70(root) -> 0x140CA18D0(mgr, "Effect Composer")
//   inner    : *(void**)(group + 8)                                  (0x1403FD420)
//   find     : 0x1403FFE00(inner, name) -> entry
//   set float: 0x1403FFCB0(inner, name, value)  (writes entry + 0x14 when type == 3)
//   entry    : int type @0x00, float value @0x14, name std::string @0x60 (size @0x70, cap @0x78)
//   entries  : vector<void*> at inner + 0xC0 .. inner + 0xC8
// ---------------------------------------------------------------------------
namespace EngineSettings
{
   static const unsigned __int64 kImageBase = 0x140000000ull;

   static void* EngineFn(unsigned __int64 va)
   {
      HMODULE exe = GetModuleHandleW(nullptr);
      return (char*)exe + (ptrdiff_t)(va - kImageBase);
   }

   static void* GetRoot()
   {
      using FnRoot = void* (*)();
      return ((FnRoot)EngineFn(0x1403FCE90))();
   }

   static void* GetGroup(void* manager)
   {
      using FnGroup = void* (*)(void*, const char*);
      return ((FnGroup)EngineFn(0x140CA18D0))(manager, "Effect Composer");
   }

   static void* GetInner(void* group)
   {
      return group != nullptr ? *(void**)((char*)group + 8) : nullptr;
   }

   static const char* EntryName(void* entry)
   {
      const size_t capacity = *(const size_t*)((char*)entry + 0x78);
      return capacity > 0xf ? *(const char**)((char*)entry + 0x60) : (const char*)entry + 0x60;
   }

   static float EntryValue(void* entry)
   {
      return *(float*)((char*)entry + 0x14);
   }

   static void* FindEntry(void* inner, const char* name)
   {
      using FnFind = void* (*)(void*, const char*);
      return ((FnFind)EngineFn(0x1403FFE00))(inner, name);
   }

   static void SetEntryFloat(void* inner, const char* name, float value)
   {
      using FnSet = void (*)(void*, const char*, float);
      ((FnSet)EngineFn(0x1403FFCB0))(inner, name, value);
   }

   // Logs every setting whose name smells like resolution/scaling, so we can see
   // what else is on offer (PostBlur Resolution Rate, Dynamic Resolution, ...).
   static void DumpRelatedEntries(void* inner)
   {
      char** begin = *(char***)((char*)inner + 0xc0);
      char** end = *(char***)((char*)inner + 0xc8);
      if (begin == nullptr || end == nullptr || end <= begin)
      {
         DiagLogF("SET: could not read the entry vector");
         return;
      }
      int total = 0, shown = 0;
      for (char** it = begin; it < end && total < 8192; ++it, ++total)
      {
         void* entry = *it;
         if (entry == nullptr)
            continue;
         const char* name = EntryName(entry);
         if (name == nullptr || name[0] == '\0')
            continue;
         if (strstr(name, "Resolution") == nullptr && strstr(name, "Rate") == nullptr && strstr(name, "Scale") == nullptr)
            continue;
         DiagLogF("SET: %-44s type=%d f=%.4f", name, *(int*)entry, EntryValue(entry));
         ++shown;
      }
      DiagLogF("SET: %d entries in the group, %d matched the resolution filter", total, shown);
   }

   // Reads Binaries/sr_rate.txt; when it holds a positive value, forces
   // "Resolution Rate Width/Height" to it. Keeping the value in the file means
   // the same build can be A/B tested just by editing that file.
   static void Tick(float output_w, float output_h)
   {
      float wanted = 0.f;
      FILE* file = nullptr;
      if (fopen_s(&file, "C:\\Users\\da7\\dev\\luma-fw\\Binaries\\sr_rate.txt", "r") != 0 || file == nullptr)
         return;
      const int scanned = fscanf_s(file, "%f", &wanted);
      fclose(file);
      if (scanned != 1 || wanted <= 0.f || wanted > 8.f)
         return;

      static bool s_dumped = false;
      static int s_attempts = 0;
      static void* s_inner = nullptr;
      static float s_last_written = -1.f;

      // The registry only exists once the graphics modules have initialised, so keep
      // retrying instead of latching a failure on the first few frames.
      if (s_inner == nullptr)
      {
         ++s_attempts;
         void* root = GetRoot();
         void* manager = root != nullptr ? *(void**)root : nullptr;
         void* group = manager != nullptr ? GetGroup(manager) : nullptr;
         s_inner = GetInner(group);
         if (s_inner == nullptr)
         {
            if ((s_attempts % 40) == 1)
               DiagLogF("SET: retry %d, root %p manager %p group %p (output %.0fx%.0f)", s_attempts, root, manager, group, output_w, output_h);
            return;
         }
         DiagLogF("SET: resolved after %d attempts, root %p manager %p group %p inner %p", s_attempts, root, manager, group, s_inner);
         if (!s_dumped)
         {
            s_dumped = true;
            DumpRelatedEntries(s_inner);
         }
      }

      void* entry = FindEntry(s_inner, "Resolution Rate Width");
      if (entry == nullptr)
      {
         static bool s_entry_missing_logged = false;
         if (!s_entry_missing_logged)
         {
            s_entry_missing_logged = true;
            DiagLogF("SET: entry \"Resolution Rate Width\" not found");
         }
         return;
      }

      const int type = *(int*)entry;
      const float current = EntryValue(entry);
      if (type != 3)
      {
         if (s_last_written < 0.f)
         {
            s_last_written = 0.f;
            DiagLogF("SET: entry type is %d (expected 3 = float), not writing", type);
         }
         return;
      }

      if (s_last_written != wanted)
      {
         SetEntryFloat(s_inner, "Resolution Rate Width", wanted);
         SetEntryFloat(s_inner, "Resolution Rate Height", wanted);
         s_last_written = wanted;
         DiagLogF("SET: \"Resolution Rate Width/Height\" %.4f -> %.4f (read back %.4f)", current, wanted, EntryValue(entry));
      }
   }
}
#endif // DEVELOPMENT


// Reads PS slot 0 respecting D3D11.1 constant buffer offsetting (the engine binds a
// huge shared pool and offsets into it, so PSGetConstantBuffers alone gives zeros).
static bool DiagReadPSConstantBuffer(ID3D11DeviceContext* ctx, std::vector<float>& out, UINT& first_out, UINT& num_out)
{
   out.clear();
   first_out = num_out = 0;

   com_ptr<ID3D11Buffer> cb;
   com_ptr<ID3D11DeviceContext1> ctx1;
   ctx->QueryInterface(&ctx1);
   if (ctx1.get() != nullptr)
      ctx1->PSGetConstantBuffers1(0, 1, &cb, &first_out, &num_out);
   else
      ctx->PSGetConstantBuffers(0, 1, &cb);

   if (cb.get() == nullptr)
      return false;

   D3D11_BUFFER_DESC desc = {};
   cb->GetDesc(&desc);

   UINT byte_offset = first_out * 16;
   UINT byte_width = 0;
   if (num_out == 0 || num_out == 0xFFFFFFFFu)
   {
      first_out = 0;
      num_out = desc.ByteWidth / 16;
      byte_offset = 0;
      byte_width = desc.ByteWidth;
   }
   else
   {
      byte_width = num_out * 16;
      if (byte_offset + byte_width > desc.ByteWidth)
         byte_width = desc.ByteWidth - byte_offset;
   }
   if (byte_width < 16 || byte_width > 65536)
      return false;

   D3D11_BUFFER_DESC staging_desc = desc;
   staging_desc.Usage = D3D11_USAGE_STAGING;
   staging_desc.BindFlags = 0;
   staging_desc.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
   staging_desc.MiscFlags = 0;
   staging_desc.StructureByteStride = 0;
   staging_desc.ByteWidth = byte_width;

   com_ptr<ID3D11Device> device;
   ctx->GetDevice(&device);
   com_ptr<ID3D11Buffer> staging;
   if (FAILED(device->CreateBuffer(&staging_desc, nullptr, &staging)))
      return false;

   D3D11_BOX box = { byte_offset, 0, 0, byte_offset + byte_width, 1, 1 };
   ctx->CopySubresourceRegion(staging.get(), 0, 0, 0, 0, cb.get(), 0, &box);

   D3D11_MAPPED_SUBRESOURCE mapped = {};
   if (FAILED(ctx->Map(staging.get(), 0, D3D11_MAP_READ, 0, &mapped)))
      return false;

   out.resize(byte_width / 4);
   memcpy(out.data(), mapped.pData, byte_width);
   ctx->Unmap(staging.get(), 0);
   return true;
}

#if DEVELOPMENT
static DXGI_FORMAT DiagViewFormat(ID3D11View* view, unsigned int* width = nullptr, unsigned int* height = nullptr)
{
   if (width) *width = 0;
   if (height) *height = 0;
   if (view == nullptr)
      return DXGI_FORMAT_UNKNOWN;
   com_ptr<ID3D11Resource> resource;
   view->GetResource(&resource);
   if (resource.get() == nullptr)
      return DXGI_FORMAT_UNKNOWN;
   D3D11_RESOURCE_DIMENSION dim = D3D11_RESOURCE_DIMENSION_UNKNOWN;
   resource->GetType(&dim);
   if (dim != D3D11_RESOURCE_DIMENSION_TEXTURE2D)
      return DXGI_FORMAT_UNKNOWN;
   D3D11_TEXTURE2D_DESC desc = {};
   ((ID3D11Texture2D*)resource.get())->GetDesc(&desc);
   if (width) *width = desc.Width;
   if (height) *height = desc.Height;
   return desc.Format;
}

// Sub-pixel jitter injection.
//
// The engine's own TAA does NOT jitter (measured: wCameraProjJitter is exactly 0.0 on
// every frame, moving camera or not). DLSS is worthless without jitter, so we inject it
// ourselves by shifting the rasterizer viewport by a fraction of a pixel. That is
// mathematically equivalent to jittering the projection matrix, but needs no knowledge
// of the engine's matrix layout or constant buffer offsets.
//
// Only draws that write/tests depth at the scene resolution are offset: fullscreen post
// passes must NOT be shifted, otherwise every chained pass would add another jitter on
// top and the image would drift by several pixels.
#endif // DEVELOPMENT

// Off by default: injecting jitter breaks character shading (see the doc), so it is
// opt-in through Binaries/jitter_on.txt only.
static bool g_inject_jitter = false;

// Camera cbuffer readback: a GPU -> CPU copy followed by a blocking Map, which drains the
// pipeline once per frame. The switch exists to measure what that actually costs (the COST
// probe blames it for ~7 ms of the frame) without rebuilding.
static bool g_cam_readback = false;
// The verbose per-TAA-hit cbuffer dump also stalls the pipeline. Off by default so it does
// not pollute the timings.
static bool g_taa_dump = false;

static bool g_enable_sr = true;
// Debug: jitter_on.txt mode 0 = off, 1 = real sub-pixel offset, 2 = go through the same
// viewport writes but with a zero offset (isolates "the offset value" from "touching the viewport").
static bool g_jitter_force_zero = false;

constexpr float HaltonSeq(uint32_t index, uint32_t base)
{
   float result = 0.0f;
   float fraction = 1.0f / (float)base;
   while (index > 0)
   {
      result += (float)(index % base) * fraction;
      index /= base;
      fraction /= (float)base;
   }
   return result;
}

// Always-on logging into ReShade.log (development builds additionally write their own
// trace file, but release builds need at least the failure reasons to be visible).
static void SrLog(int id, const char* fmt, ...)
{
   static bool logged[8] = {};
   if (id < 0 || id >= 8 || logged[id])
      return;
   logged[id] = true;

   char buffer[512];
   va_list args;
   va_start(args, fmt);
   vsnprintf_s(buffer, sizeof(buffer), _TRUNCATE, fmt, args);
   va_end(args);
   reshade::log::message(reshade::log::level::info, buffer);
}

// Adopts a reference we already own (Get* returns +1) without adding another one.
template <typename T>
static com_ptr<T> AdoptComPtr(T* object)
{
   return com_ptr<T>(object, true);
}

struct TemplateGameDeviceData final : public GameDeviceData
{
   bool has_drawn_tonemap = false;

   // Super resolution state
   com_ptr<ID3D11ShaderResourceView> depth_srv;  // R32_FLOAT view over the TAA depth output
   ID3D11Resource* depth_srv_owner = nullptr;
   bool sr_failure_logged = false;

   // Stage 2 "upscale at the end" state: the TAA pass is the last place that knows the
   // depth and motion vectors, so they are mirrored here and consumed by the final
   // 1600x900 -> 2560x1440 composite pass.
   struct UpscaleState
   {
      com_ptr<ID3D11Texture2D> depth_copy;
      com_ptr<ID3D11Texture2D> mv_copy;
      com_ptr<ID3D11Texture2D> upscale_out;
      com_ptr<ID3D11ShaderResourceView> upscale_srv;
      ID3D11Resource* upscale_srv_owner = nullptr;

      // Camera history kept entirely on the GPU: the TAA pass' constant buffer segment is
      // copied into this buffer right after its draw, and next frame's shader reads it as
      // the previous camera. Replaces a blocking GPU -> CPU readback that cost ~4 ms.
      com_ptr<ID3D11Buffer> cam_persist;
      com_ptr<ID3D11ShaderResourceView> cam_persist_srv;
      bool cam_ready = false;
      UINT scene_w = 0;
      UINT scene_h = 0;
      bool captured = false;
      bool logged = false;
   };
   UpscaleState upscale;

   // Camera state, needed to build camera motion vectors
   struct CameraState
   {
      float right[4] = {};
      float up[4] = {};
      float front[4] = {};
      float pos[4] = {};
      bool valid = false;
   };
   CameraState cam_current;
   CameraState cam_previous;

   // Jitter injection state
   bool vp_offset_applied = false;
   bool jitter_used_this_frame = false;
   D3D11_VIEWPORT vp_original = {};
   D3D11_VIEWPORT vp_jittered = {};
   float jitter_px[2] = { 0.f, 0.f };
   uint32_t jitter_frame = 0;
};

class TemplateGame final : public Game // Go view "Source/Core/includes/game.h" for all the overridable virtual functions
{
   // Optional helper to hide ugly casts
   static TemplateGameDeviceData& GetGameDeviceData(DeviceData& device_data)
   {
      return *static_cast<TemplateGameDeviceData*>(device_data.game);
   }

public:
   // You can define any data to initialize once here
   void OnInit(bool async) override
   {
      // You can add shader defines that will end up in the advanced settings for users to modify here.
      // These will be defined in the shaders, so they can be used to do static branches in them.
      // Ideally they should also be defined in the game's Settings.hlsl file.
      std::vector<ShaderDefineData> game_shader_defines_data = {
         {"TONEMAP_TYPE", /*default value*/ '1', true, false, /*tooltip*/ "0 - Vanilla SDR\n1 - Luma HDR (Vanilla+)", /*max value*/ 1},
      };
      shader_defines_data.append_range(game_shader_defines_data);
      assert(shader_defines_data.size() < MAX_SHADER_DEFINES); // Make sure there's room for at least one extra custom define to add for development (this isn't really relevant outside of development)

      // Define these according to the game's original technical details and the mod's implementation (see their declarations for more).
      GetShaderDefineData(POST_PROCESS_SPACE_TYPE_HASH).SetDefaultValue('0'); // What space are the colors in? Was the swapchain linear (sRGB texture format)? Did we change post processing to store in linear space?
      GetShaderDefineData(EARLY_DISPLAY_ENCODING_HASH).SetDefaultValue('0'); // Whether we do gamma correction and paper white scaling during post processing or we delay them until the final display composition pass
      GetShaderDefineData(VANILLA_ENCODING_TYPE_HASH).SetDefaultValue('0'); // What SDR transfer curve was the game using? Most modern games used sRGB in SDR
      GetShaderDefineData(GAMMA_CORRECTION_TYPE_HASH).SetDefaultValue('1'); // What SDR transfer curve to we want to emulate? This is relevant even if we work in linear space, as there can be a gamma mismatch on it
      GetShaderDefineData(UI_DRAW_TYPE_HASH).SetDefaultValue('0'); // How does the UI draw in?

      // Customize the cbuffers indexes here. They should be between 0 and 13 ("D3D11_COMMONSHADER_CONSTANT_BUFFER_API_SLOT_COUNT - 1"),
      // set them to invalid values (e.g. -1) to not set them (they won't be uploaded to the GPU, and thus not usable in shaders). All their values need to be different if they are valid.
      // These will be automatically sent to the GPU for every shader pass the mod overrides.
      luma_settings_cbuffer_index = 13;
      luma_data_cbuffer_index = 12; // Needed for debugging textures and having custom per pass data (including handling the final pass properly).
      luma_ui_cbuffer_index = -1; // Optional, see "UI_DRAW_TYPE" (this is for type 1)

      // Init the game settings here, you could also load them from ini in "LoadConfigs()".
      // These can be defined in a header shared between shaders and c++, and are sent to the GPU every time they change.
      //
      // It should be in "Shaders/Game/Includes/GameCBuffers.hlsl".
      //
      // To include it, the easiest way is adding as Forced Include within the Project Properties.
      // C/C++ -> All Options -> Forced Include File --> "../../../Shaders/$(ProjectName)/Includes/GameCBuffers.hlsl;" (w/o quotation marks)
      //
      // Otherwise, manually add it to the project files and include that at the top (before anything else, as the game cb settings struct needs to be defined),
      // or make a copy of it in c++ (making sure it's mirrored to hlsl), and define "LUMA_GAME_CB_STRUCTS" to avoid it being re-defined.
      //
      // Set "device_data.cb_luma_global_settings_dirty" to true if you changed values and need a re-upload to the GPU before OnPresent() (i.e. during OnDrawOrDispatch()).
      default_luma_global_game_settings.GameSetting01 = cb_luma_global_settings.GameSettings.GameSetting01 = 0.5f;
      default_luma_global_game_settings.GameSetting02 = cb_luma_global_settings.GameSettings.GameSetting02 = 33;

#if DEVELOPMENT
      // NOTE: registering addon_event::create_resource and walking its stack crashes this
      // game (it dies right after device init), so the resource probe was dropped. The
      // internal render size is driven by "resolution_type" in graphic_setting_data.ini.
      // Forcing the swapchain to the desktop size while the engine renders at the
      // resolution_type size results in a black screen (the engine's present path breaks),
      // so this stays off. Kept for reference only.
      // reshade::register_event<reshade::addon_event::create_swapchain>(&ProbeCreateSwapchain);

      {
         FILE* mode_file = nullptr;
         if (fopen_s(&mode_file, "C:\\Users\\da7\\dev\\luma-fw\\Binaries\\probe_mode.txt", "r") == 0 && mode_file != nullptr)
         {
            if (fscanf_s(mode_file, "%d", &g_probe_mode) != 1)
               g_probe_mode = 0;
            fclose(mode_file);
         }
         // create_swapchain is safe to register here (unlike create_resource); it lets us
         // test whether the engine tolerates a swapchain bigger than its internal resolution.
         reshade::register_event<reshade::addon_event::create_swapchain>(&ProbeCreateSwapchain);

      }
#endif
   }

   // Called right after the addon is registered with ReShade and before the core
   // registers its own events, which is the only safe moment to add one of our own
   // (registering during device creation or present dispatch crashes this game).
   void OnLoad(std::filesystem::path& file_path, bool failed) override
   {
      // Stage 2: intercept the frame graph build so the passes can render below the
      // swapchain size. Installed here because this is the only safe registration
      // point for this game (see the notes above OnLoad's callers). Needed in release too.
      InstallViewSizeHook();
#if DEVELOPMENT
      // Plan A probe: log the per pass view size and drive the frame pass dump.
      InstallPassSizeHook();
      reshade::register_event<reshade::addon_event::update_buffer_region>(&ProbeUpdateBufferRegion);
      reshade::register_event<reshade::addon_event::map_buffer_region>(&ProbeMapBufferRegion);
      DiagLogF("CBUPD: buffer upload probes registered");
      FILE* mode_file = nullptr;
      if (fopen_s(&mode_file, "C:\\Users\\da7\\dev\\luma-fw\\Binaries\\probe_mode.txt", "r") == 0 && mode_file != nullptr)
      {
         if (fscanf_s(mode_file, "%d", &g_probe_mode) != 1)
            g_probe_mode = 0;
         fclose(mode_file);
      }
      if (g_probe_mode == 3)
      {
         reshade::register_event<reshade::addon_event::present>(&ProbeOnPresent);
         DiagLogF("PROBE: present handler registered in OnLoad (registration smoke test)");
      }
      else if (g_probe_mode == 4)
      {
         reshade::register_event<reshade::addon_event::init_resource>(&ProbeInitResource);
         DiagLogF("PROBE: init_resource handler registered in OnLoad");
      }
      else if (g_probe_mode > 0)
      {
         reshade::register_event<reshade::addon_event::create_resource>(&ProbeCreateResource);
         DiagLogF("PROBE: create_resource handler registered in OnLoad (mode %d)", g_probe_mode);
      }
#endif
   }

   // This needs to be overridden with your own "GameDeviceData" sub-class (destruction is automatically handled)
   void OnCreateDevice(ID3D11Device* native_device, DeviceData& device_data) override
   {
      device_data.game = new TemplateGameDeviceData;
   }

   // Sends the previous frame's camera to the TAA replacement shader through Luma's
   // per pass cbuffer (the shader reads "current" from the engine's own b0).
   void UpdateLumaInstanceDataCB(CB::LumaInstanceDataPadded& data, CommandListData& cmd_list_data, DeviceData& device_data) override
   {
      auto& game_device_data = GetGameDeviceData(device_data);
      const auto& cam = game_device_data.cam_previous;

      data.GameData.PrevCamRight = { cam.right[0], cam.right[1], cam.right[2], cam.right[3] };
      data.GameData.PrevCamUp = { cam.up[0], cam.up[1], cam.up[2], cam.up[3] };
      data.GameData.PrevCamFront = { cam.front[0], cam.front[1], cam.front[2], cam.front[3] };
      data.GameData.PrevCamPos = { cam.pos[0], cam.pos[1], cam.pos[2], cam.pos[3] };
      data.GameData.OutputSize = { device_data.output_resolution.x, device_data.output_resolution.y };
      data.GameData.PrevCamValid = cam.valid ? 1.f : 0.f;
      // Pad0 doubles as "the GPU side camera history holds a usable previous frame", which
      // is the readback free path the shader prefers.
      data.GameData.Pad0 = game_device_data.upscale.cam_ready ? 1.f : 0.f;
   }

#if ENABLE_SR
   // Takes over the engine TAA pass with DLSS/FSR.
   // -------------------------------------------------------------------------
   // Stage 2: render below the swapchain size, upscale at the very end.
   //
   // 0x14029B970 (hooked in InstallViewSizeHook) makes the whole pass graph render at
   // 1707x960 while the window and the final composite stay at 2560x1440. The TAA pass is
   // the last one that knows the real depth and motion vectors, so they are mirrored here;
   // the composite pass (ps 0xC0858664, "1707x960 in -> 2560x1440 out") is then rewritten
   // so DLSS produces the full size picture and the engine's own blit just copies it 1:1.
   // -------------------------------------------------------------------------
   static bool EnsureTexture(ID3D11Device* device, com_ptr<ID3D11Texture2D>& texture,
                             DXGI_FORMAT format, UINT width, UINT height, UINT bind_flags)
   {
      if (texture.get() != nullptr)
      {
         D3D11_TEXTURE2D_DESC existing = {};
         texture->GetDesc(&existing);
         if (existing.Width == width && existing.Height == height && existing.Format == format &&
             (existing.BindFlags & bind_flags) == bind_flags)
            return true;
      }

      D3D11_TEXTURE2D_DESC desc = {};
      desc.Width = width;
      desc.Height = height;
      desc.MipLevels = 1;
      desc.ArraySize = 1;
      desc.Format = format;
      desc.SampleDesc.Count = 1;
      desc.Usage = D3D11_USAGE_DEFAULT;
      desc.BindFlags = bind_flags;
      texture.reset();
      return SUCCEEDED(device->CreateTexture2D(&desc, nullptr, &texture));
   }

   // Runs the engine's TAA pass (our replacement shader writes colour + MVs + depth) and
   // mirrors the two auxiliary targets, because the render target pool reuses them for the
   // ~150 passes that follow.
   // Copies the TAA pass' constant buffer segment into the persistent camera buffer, on the
   // GPU. No readback, no stall: the shader consumes it next frame through t2.
   static void CaptureCameraHistory(ID3D11Device* native_device, ID3D11DeviceContext* native_device_context, TemplateGameDeviceData::UpscaleState& state)
   {
      const UINT kCameraBytes = 4096;

      if (state.cam_persist.get() == nullptr)
      {
         D3D11_BUFFER_DESC buffer_desc = {};
         buffer_desc.ByteWidth = kCameraBytes;
         buffer_desc.Usage = D3D11_USAGE_DEFAULT;
         buffer_desc.BindFlags = D3D11_BIND_SHADER_RESOURCE;
         if (FAILED(native_device->CreateBuffer(&buffer_desc, nullptr, &state.cam_persist)))
         {
#if DEVELOPMENT
            DiagLogF("CAMHIST: persistent camera buffer creation failed");
#endif
            return;
         }

         D3D11_SHADER_RESOURCE_VIEW_DESC srv_desc = {};
         srv_desc.Format = DXGI_FORMAT_R32G32B32A32_FLOAT;
         srv_desc.ViewDimension = D3D11_SRV_DIMENSION_BUFFER;
         srv_desc.Buffer.FirstElement = 0;
         srv_desc.Buffer.NumElements = kCameraBytes / 16;
         if (FAILED(native_device->CreateShaderResourceView(state.cam_persist.get(), &srv_desc, &state.cam_persist_srv)))
         {
            state.cam_persist.reset();
            return;
         }
      }

      com_ptr<ID3D11Buffer> cam_cb;
      UINT first = 0;
      UINT num = 0;
      com_ptr<ID3D11DeviceContext1> ctx1;
      native_device_context->QueryInterface(&ctx1);
      if (ctx1.get() != nullptr)
         ctx1->PSGetConstantBuffers1(0, 1, &cam_cb, &first, &num);
      else
         native_device_context->PSGetConstantBuffers(0, 1, &cam_cb);
      if (cam_cb.get() == nullptr)
         return;

      UINT bytes = 0;
      if (num == 0 || num == 0xFFFFFFFFu)
      {
         D3D11_BUFFER_DESC cb_desc = {};
         cam_cb->GetDesc(&cb_desc);
         first = 0;
         bytes = cb_desc.ByteWidth;
      }
      else
      {
         bytes = num * 16;
      }
      if (bytes > kCameraBytes)
         bytes = kCameraBytes;
      if (bytes < 128)
         return;

      D3D11_BOX box = { first * 16, 0, 0, first * 16 + bytes, 1, 1 };
      native_device_context->CopySubresourceRegion(state.cam_persist.get(), 0, 0, 0, 0, cam_cb.get(), 0, &box);
      state.cam_ready = true;
   }

   bool CaptureUpscaleInputs(ID3D11Device* native_device, ID3D11DeviceContext* native_device_context,
                             TemplateGameDeviceData& game_device_data, std::function<void()>* original_draw_dispatch_func)
   {
      com_ptr<ID3D11RenderTargetView> rtvs[3];
      native_device_context->OMGetRenderTargets(3, &rtvs[0], nullptr);

      com_ptr<ID3D11Resource> mv_resource;
      com_ptr<ID3D11Resource> depth_resource;
      if (rtvs[1].get() != nullptr) rtvs[1]->GetResource(&mv_resource);
      if (rtvs[2].get() != nullptr) rtvs[2]->GetResource(&depth_resource);

      auto& state = game_device_data.upscale;

      // Camera history, GPU side: hand last frame's copy to the replacement shader (t2) so
      // it can reproject against the previous camera without any CPU readback.
      com_ptr<ID3D11ShaderResourceView> saved_prev_cam_srv;
      {
         ID3D11ShaderResourceView* raw_prev = nullptr;
         native_device_context->PSGetShaderResources(2, 1, &raw_prev);
         saved_prev_cam_srv = AdoptComPtr(raw_prev);
      }
      if (state.cam_ready && state.cam_persist_srv.get() != nullptr)
      {
         ID3D11ShaderResourceView* bind = state.cam_persist_srv.get();
         native_device_context->PSSetShaderResources(2, 1, &bind);
      }

      if (original_draw_dispatch_func != nullptr)
         (*original_draw_dispatch_func)();

      // Mirror this frame's camera cbuffer segment on the GPU; it is consumed next frame.
      // The SRV has to come off the slot first so the copy is not a read/write hazard.
      {
         ID3D11ShaderResourceView* unbind = nullptr;
         native_device_context->PSSetShaderResources(2, 1, &unbind);
         CaptureCameraHistory(native_device, native_device_context, state);
      }
      {
         ID3D11ShaderResourceView* restore_prev = saved_prev_cam_srv.get();
         native_device_context->PSSetShaderResources(2, 1, &restore_prev);
      }

      if (mv_resource.get() == nullptr || depth_resource.get() == nullptr)
         return false;

      com_ptr<ID3D11Texture2D> mv_texture;
      com_ptr<ID3D11Texture2D> depth_texture;
      if (FAILED(mv_resource->QueryInterface(&mv_texture)) || FAILED(depth_resource->QueryInterface(&depth_texture)))
         return false;

      D3D11_TEXTURE2D_DESC mv_desc = {};
      D3D11_TEXTURE2D_DESC depth_desc = {};
      mv_texture->GetDesc(&mv_desc);
      depth_texture->GetDesc(&depth_desc);
      if (mv_desc.Width < 32 || mv_desc.Height < 32)
         return false;

      if (!EnsureTexture(native_device, state.mv_copy, DXGI_FORMAT_R16G16B16A16_FLOAT, mv_desc.Width, mv_desc.Height, D3D11_BIND_SHADER_RESOURCE) ||
          !EnsureTexture(native_device, state.depth_copy, DXGI_FORMAT_R32_FLOAT, depth_desc.Width, depth_desc.Height, D3D11_BIND_SHADER_RESOURCE))
         return false;

      native_device_context->CopyResource(state.mv_copy.get(), mv_resource.get());
      native_device_context->CopyResource(state.depth_copy.get(), depth_resource.get());

      state.scene_w = mv_desc.Width;
      state.scene_h = mv_desc.Height;
      state.captured = true;
      return true;
   }

   bool RunFinalUpscale(ID3D11Device* native_device, ID3D11DeviceContext* native_device_context,
                        DeviceData& device_data, TemplateGameDeviceData& game_device_data,
                        std::function<void()>* original_draw_dispatch_func)
   {
      auto& state = game_device_data.upscale;
      if (!g_enable_sr || device_data.sr_type == SR::Type::None || !state.captured || original_draw_dispatch_func == nullptr)
         return false;

      com_ptr<ID3D11RenderTargetView> rtv;
      native_device_context->OMGetRenderTargets(1, &rtv, nullptr);
      if (rtv.get() == nullptr)
         return false;

      com_ptr<ID3D11Resource> out_resource;
      rtv->GetResource(&out_resource);
      com_ptr<ID3D11Texture2D> out_texture;
      if (out_resource.get() == nullptr || FAILED(out_resource->QueryInterface(&out_texture)))
         return false;

      D3D11_TEXTURE2D_DESC out_desc = {};
      out_texture->GetDesc(&out_desc);
      if (out_desc.Width <= state.scene_w || out_desc.Height <= state.scene_h)
         return false;

      ID3D11ShaderResourceView* raw_source_srv = nullptr;
      native_device_context->PSGetShaderResources(0, 1, &raw_source_srv);
      com_ptr<ID3D11ShaderResourceView> source_srv = AdoptComPtr(raw_source_srv);
      if (source_srv.get() == nullptr)
         return false;

      com_ptr<ID3D11Resource> source_resource;
      source_srv->GetResource(&source_resource);
      if (source_resource.get() == nullptr)
         return false;

      const UINT out_w = out_desc.Width;
      const UINT out_h = out_desc.Height;
      if (!EnsureTexture(native_device, state.upscale_out, DXGI_FORMAT_R16G16B16A16_FLOAT, out_w, out_h,
                         D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_UNORDERED_ACCESS))
         return false;

      if (state.upscale_srv.get() == nullptr || state.upscale_srv_owner != state.upscale_out.get())
      {
         state.upscale_srv.reset();
         D3D11_SHADER_RESOURCE_VIEW_DESC srv_desc = {};
         srv_desc.Format = DXGI_FORMAT_R16G16B16A16_FLOAT;
         srv_desc.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2D;
         srv_desc.Texture2D.MipLevels = 1;
         if (FAILED(native_device->CreateShaderResourceView(state.upscale_out.get(), &srv_desc, &state.upscale_srv)))
            return false;
         state.upscale_srv_owner = state.upscale_out.get();
      }

      auto sr_it = sr_implementations.find(device_data.sr_type);
      if (sr_it == sr_implementations.end() || sr_it->second.get() == nullptr)
         return false;
      SR::InstanceData* instance_data = device_data.GetSRInstanceData();
      if (instance_data == nullptr || !sr_it->second->HasInit(instance_data))
         return false;

      SR::SettingsData settings_data;
      settings_data.output_width = out_w;
      settings_data.output_height = out_h;
      settings_data.render_width = state.scene_w;
      settings_data.render_height = state.scene_h;
      settings_data.dynamic_resolution = false;
      settings_data.hdr = false;           // the composite input is already tonemapped
      settings_data.inverted_depth = true; // the replacement shader writes 1 = near
      settings_data.mvs_jittered = false;
      settings_data.mvs_x_scale = 1.f;
      settings_data.mvs_y_scale = 1.f;
      settings_data.auto_exposure = false;
      settings_data.render_preset = dlss_render_preset;

      if (!sr_it->second->UpdateSettings(instance_data, native_device_context, settings_data))
         return false;

      ID3D11RenderTargetView* no_rtvs[D3D11_SIMULTANEOUS_RENDER_TARGET_COUNT] = {};
      native_device_context->OMSetRenderTargets(D3D11_SIMULTANEOUS_RENDER_TARGET_COUNT, no_rtvs, nullptr);

      SR::SuperResolutionImpl::DrawData draw_data;
      draw_data.source_color = source_resource.get();
      draw_data.output_color = state.upscale_out.get();
      draw_data.motion_vectors = state.mv_copy.get();
      draw_data.depth_buffer = state.depth_copy.get();
      draw_data.render_width = state.scene_w;
      draw_data.render_height = state.scene_h;
      draw_data.jitter_x = game_device_data.jitter_px[0];
      draw_data.jitter_y = game_device_data.jitter_px[1];

      const bool drawn = sr_it->second->Draw(instance_data, native_device_context, draw_data);

      ID3D11RenderTargetView* restore_rtv = rtv.get();
      native_device_context->OMSetRenderTargets(1, &restore_rtv, nullptr);
      if (!drawn)
      {
#if DEVELOPMENT
         if (!state.logged)
         {
            state.logged = true;
            DiagLogF("UPSCALE: DLSS Draw() failed (%ux%u -> %ux%u)", state.scene_w, state.scene_h, out_w, out_h);
         }
#endif
         return false;
      }

      // Hand the full size result to the engine: its composite now reads a 2560x1440
      // texture and writes it 1:1, so its "upscale" degenerates into a plain copy.
      ID3D11ShaderResourceView* replacement_srv = state.upscale_srv.get();
      native_device_context->PSSetShaderResources(0, 1, &replacement_srv);
      (*original_draw_dispatch_func)();
      ID3D11ShaderResourceView* restore_srv = source_srv.get();
      native_device_context->PSSetShaderResources(0, 1, &restore_srv);

      state.captured = false;

      char sr_buffer[256];
      sprintf_s(sr_buffer, "SR: DLSS upscaling the final composite (%ux%u -> %ux%u)", state.scene_w, state.scene_h, out_w, out_h);
      SrLog(6, "%s", sr_buffer);
#if DEVELOPMENT
      if (!state.logged)
      {
         state.logged = true;
         DiagLogF("UPSCALE: DLSS running (%ux%u -> %ux%u) on the final composite pass", state.scene_w, state.scene_h, out_w, out_h);
      }
#endif
      return true;
   }

   // The replaced TAA shader has already been written to leave normalised depth in SV_Target2,
   // so all this needs to do is run the original draw and then hand the result to NGX.
   // Returns true when everything ran, in which case the caller must not let the draw happen again.
   bool RunSuperResolution(ID3D11Device* native_device, ID3D11DeviceContext* native_device_context,
                           DeviceData& device_data, TemplateGameDeviceData& game_device_data,
                           std::function<void()>* original_draw_dispatch_func)
   {
      if (!g_enable_sr || device_data.sr_type == SR::Type::None)
         return false;

      if (original_draw_dispatch_func == nullptr)
      {
         SrLog(0, "SR: takeover aborted, the framework handed us no original draw callback (ENABLE_POST_DRAW_DISPATCH_CALLBACK)");
         return false;
      }

      auto sr_it = sr_implementations.find(device_data.sr_type);
      if (sr_it == sr_implementations.end() || sr_it->second.get() == nullptr)
      {
         SrLog(1, "SR: no implementation registered for sr_type %d", (int)device_data.sr_type);
         return false;
      }

      SR::InstanceData* instance_data = device_data.GetSRInstanceData();
      if (instance_data == nullptr || !sr_it->second->HasInit(instance_data))
      {
         SrLog(2, "SR: the DLSS instance never initialised (sr_type %d)", (int)device_data.sr_type);
         return false;
      }

      const UINT scene_w = (UINT)device_data.render_resolution.x;
      const UINT scene_h = (UINT)device_data.render_resolution.y;
      if (scene_w == 0 || scene_h == 0)
         return false;

      // Snapshot the pass state (Get* hands us a reference each, AdoptComPtr avoids double counting).
      ID3D11ShaderResourceView* raw_srvs[5] = {};
      native_device_context->PSGetShaderResources(0, 5, raw_srvs);
      com_ptr<ID3D11ShaderResourceView> srvs[5];
      for (int i = 0; i < 5; ++i)
         srvs[i] = AdoptComPtr(raw_srvs[i]);

      ID3D11RenderTargetView* raw_rtvs[D3D11_SIMULTANEOUS_RENDER_TARGET_COUNT] = {};
      ID3D11DepthStencilView* raw_dsv = nullptr;
      native_device_context->OMGetRenderTargets(D3D11_SIMULTANEOUS_RENDER_TARGET_COUNT, raw_rtvs, &raw_dsv);
      com_ptr<ID3D11RenderTargetView> rtvs[D3D11_SIMULTANEOUS_RENDER_TARGET_COUNT];
      for (UINT i = 0; i < D3D11_SIMULTANEOUS_RENDER_TARGET_COUNT; ++i)
         rtvs[i] = AdoptComPtr(raw_rtvs[i]);
      com_ptr<ID3D11DepthStencilView> dsv = AdoptComPtr(raw_dsv);

      com_ptr<ID3D11Resource> source_color;
      com_ptr<ID3D11Resource> output_color;
      com_ptr<ID3D11Resource> depth_target;
      com_ptr<ID3D11Resource> mvs_target;
      if (srvs[0].get() != nullptr) srvs[0]->GetResource(&source_color);
      if (rtvs[0].get() != nullptr) rtvs[0]->GetResource(&output_color);
      if (rtvs[1].get() != nullptr) rtvs[1]->GetResource(&mvs_target);
      if (rtvs[2].get() != nullptr) rtvs[2]->GetResource(&depth_target);
      if (source_color.get() == nullptr || output_color.get() == nullptr ||
          mvs_target.get() == nullptr || depth_target.get() == nullptr)
         return false;

      // A plain R32_FLOAT view over the (typeless) depth history target.
      if (game_device_data.depth_srv.get() == nullptr || game_device_data.depth_srv_owner != depth_target.get())
      {
         game_device_data.depth_srv.reset();
         D3D11_SHADER_RESOURCE_VIEW_DESC depth_srv_desc = {};
         depth_srv_desc.Format = DXGI_FORMAT_R32_FLOAT;
         depth_srv_desc.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2D;
         depth_srv_desc.Texture2D.MipLevels = 1;
         if (FAILED(native_device->CreateShaderResourceView(depth_target.get(), &depth_srv_desc, &game_device_data.depth_srv)))
         {
            if (!game_device_data.sr_failure_logged)
            {
               game_device_data.sr_failure_logged = true;
#if DEVELOPMENT
               DiagLogF("SR: failed to create the depth SRV");
#endif
            }
            return false;
         }
         game_device_data.depth_srv_owner = depth_target.get();
      }

      // The replacement shader writes motion vectors into SV_Target1 (the old TAA history
      // colour target), so that resource is reused as the DLSS motion vector input.

      // Stage 2: the engine renders the scene at "resolution_type" (1600x900 for the
      // Quality-like preset) and presents into a 2560x1440 window, so DLSS has to
      // upscale from the scene size to the output size.
      const UINT out_w = (UINT)device_data.output_resolution.x;
      const UINT out_h = (UINT)device_data.output_resolution.y;

      SR::SettingsData settings_data;
      settings_data.output_width = (out_w != 0) ? out_w : scene_w;
      settings_data.output_height = (out_h != 0) ? out_h : scene_h;
      settings_data.render_width = scene_w;
      settings_data.render_height = scene_h;
      settings_data.dynamic_resolution = false;
      settings_data.hdr = true;
      settings_data.inverted_depth = true;    // the replacement shader outputs 1 = near
      settings_data.mvs_jittered = false;
      settings_data.mvs_x_scale = 1.f;        // MVs are already in pixels
      settings_data.mvs_y_scale = 1.f;
      settings_data.auto_exposure = false;
      // Must be forwarded explicitly: leaving it at 0 means "Default", which on a DLSS 4
      // runtime library resolves to preset K and silently ignores the user's panel choice.
      settings_data.render_preset = dlss_render_preset;

      if (!sr_it->second->UpdateSettings(instance_data, native_device_context, settings_data))
      {
         if (!game_device_data.sr_failure_logged)
         {
            game_device_data.sr_failure_logged = true;
#if DEVELOPMENT
            DiagLogF("SR: UpdateSettings failed (sr_type=%d)", (int)device_data.sr_type);
#endif
            SrLog(3, "SR: UpdateSettings failed (sr_type %d)", (int)device_data.sr_type);
         }
         return false;
      }

      // Run the engine's draw with our replacement shader: it writes the passthrough colour,
      // the untouched history and the normalised depth.
      (*original_draw_dispatch_func)();

      // The output can't be bound while NGX writes to it.
      ID3D11RenderTargetView* no_rtvs[D3D11_SIMULTANEOUS_RENDER_TARGET_COUNT] = {};
      native_device_context->OMSetRenderTargets(D3D11_SIMULTANEOUS_RENDER_TARGET_COUNT, no_rtvs, nullptr);

      SR::SuperResolutionImpl::DrawData draw_data;
      draw_data.source_color = source_color.get();
      draw_data.output_color = output_color.get();
      draw_data.motion_vectors = mvs_target.get();
      draw_data.depth_buffer = depth_target.get();
      draw_data.render_width = scene_w;
      draw_data.render_height = scene_h;
      draw_data.jitter_x = game_device_data.jitter_px[0];
      draw_data.jitter_y = game_device_data.jitter_px[1];

      {
         static unsigned int s_logged_preset = ~0u;
         if (s_logged_preset != settings_data.render_preset)
         {
            s_logged_preset = settings_data.render_preset;
            char preset_buffer[256];
            sprintf_s(preset_buffer, "SR: DLSS render preset = %u (0 = Default, 5 = E, 6 = F, 10 = J, 11 = K, 12 = L, 13 = M)",
               settings_data.render_preset);
            reshade::log::message(reshade::log::level::info, preset_buffer);
         }
      }

      const bool drawn = sr_it->second->Draw(instance_data, native_device_context, draw_data);
      if (drawn)
         SrLog(4, "SR: DLSS is running (%ux%u -> %ux%u, inverted depth, camera motion vectors)", scene_w, scene_h, settings_data.output_width, settings_data.output_height);
      else
         SrLog(5, "SR: DLSS Draw() failed, is the output texture UAV capable?");

      ID3D11RenderTargetView* restore_rtvs[D3D11_SIMULTANEOUS_RENDER_TARGET_COUNT] = {};
      for (UINT i = 0; i < D3D11_SIMULTANEOUS_RENDER_TARGET_COUNT; ++i)
         restore_rtvs[i] = rtvs[i].get();
      native_device_context->OMSetRenderTargets(3, restore_rtvs, dsv.get());

      ID3D11ShaderResourceView* restore_srvs[5] = {};
      for (int i = 0; i < 5; ++i)
         restore_srvs[i] = srvs[i].get();
      native_device_context->PSSetShaderResources(0, 5, restore_srvs);

#if DEVELOPMENT
      static int s_sr_log_countdown = 0;
      if (!drawn || --s_sr_log_countdown <= 0)
      {
         (void)drawn;
         s_sr_log_countdown = 120;
         const auto& prev_cam = game_device_data.cam_previous;
         DiagLogF("SR: Draw %s (out %ux%u, jitter %.3f %.3f, prevValid %d, prevPos %.2f %.2f %.2f)",
            drawn ? "ok" : "FAILED", scene_w, scene_h, draw_data.jitter_x, draw_data.jitter_y,
            (int)prev_cam.valid, prev_cam.pos[0], prev_cam.pos[1], prev_cam.pos[2]);
      }
#else
      (void)drawn;
#endif

      // The original draw has already ran, so the pass is consumed even if NGX failed:
      // returning false here would make the framework draw it a second time.
      return true;
   }
#endif // ENABLE_SR

   DrawOrDispatchOverrideType OnDrawOrDispatch(ID3D11Device* native_device, ID3D11DeviceContext* native_device_context, CommandListData& cmd_list_data, DeviceData& device_data, reshade::api::shader_stage stages, const ShaderHashesList<OneShaderPerPipeline>& original_shader_hashes, bool is_custom_pass, bool& updated_cbuffers, std::function<void()>* original_draw_dispatch_func) override
   {
      auto& game_device_data = GetGameDeviceData(device_data);

#if DEVELOPMENT
      // Cost split probe: measures the submit span and our own overhead per draw.
      DiagDrawTimer diag_draw_timer;
#endif

      // ---------------------------------------------------------------------
      // Sub-pixel jitter injection (see the comment above HaltonSeq).
      // D3D11 is a state machine, so the viewport we offset for the previous draw has
      // to be restored before anything else happens.
      // ---------------------------------------------------------------------
      if (game_device_data.vp_offset_applied)
      {
         // Only undo our own offset. The engine may well have set a different viewport
         // in between (character passes use their own), and restoring a stale one would
         // clobber it and break that pass.
         UINT current_count = 1;
         D3D11_VIEWPORT current_vp = {};
         native_device_context->RSGetViewports(&current_count, &current_vp);
         if (current_count == 1 &&
             current_vp.TopLeftX == game_device_data.vp_jittered.TopLeftX &&
             current_vp.TopLeftY == game_device_data.vp_jittered.TopLeftY &&
             current_vp.Width == game_device_data.vp_jittered.Width &&
             current_vp.Height == game_device_data.vp_jittered.Height)
         {
            native_device_context->RSSetViewports(1, &game_device_data.vp_original);
         }
         game_device_data.vp_offset_applied = false;
      }

      const bool is_graphics_draw = original_shader_hashes.HasAny(reshade::api::shader_stage::pixel) || original_shader_hashes.HasAny(reshade::api::shader_stage::vertex);
      // Stage 2: the graph renders below the swapchain size, so every pass that runs at the
      // graph size has to get the same sub-pixel offset (not just the first one), otherwise
      // the buffers stop lining up and DLSS receives jitter it can't undo.
      // NOTE: no depth stencil check on purpose. Every pass that writes at the graph size has
      // to move by the same sub pixel offset, otherwise geometry shifts but the fullscreen
      // post passes that sample it do not, which reads as flicker/misalignment. A uniform
      // shift of the whole frame is exactly what DLSS' jitter compensation undoes.
      if (g_inject_jitter && is_graphics_draw && !is_custom_pass)
      {
         {
            UINT vp_count = D3D11_VIEWPORT_AND_SCISSORRECT_OBJECT_COUNT_PER_PIPELINE;
            D3D11_VIEWPORT viewports[D3D11_VIEWPORT_AND_SCISSORRECT_OBJECT_COUNT_PER_PIPELINE];
            native_device_context->RSGetViewports(&vp_count, viewports);

            const unsigned int scene_w = (g_graph_width > 0) ? (unsigned int)g_graph_width : (unsigned int)device_data.render_resolution.x;
            const unsigned int scene_h = (g_graph_height > 0) ? (unsigned int)g_graph_height : (unsigned int)device_data.render_resolution.y;

            if (vp_count == 1 &&
                (unsigned int)viewports[0].Width == scene_w &&
                (unsigned int)viewports[0].Height == scene_h)
            {
               game_device_data.vp_original = viewports[0];
               D3D11_VIEWPORT jittered = viewports[0];
               jittered.TopLeftX += game_device_data.jitter_px[0];
               jittered.TopLeftY += game_device_data.jitter_px[1];
               native_device_context->RSSetViewports(1, &jittered);
               game_device_data.vp_jittered = jittered;
               game_device_data.vp_offset_applied = true;
               game_device_data.jitter_used_this_frame = true;
            }
         }
      }

      // Random pixel shader hash as an example
      static uint32_t pixel_shader_hash_tonemap = Shader::Hash_StrToNum("8B2321A2");

      // Here you can track and customize shader passes by hash, you can do whatever you want in it
      if (!game_device_data.has_drawn_tonemap && original_shader_hashes.Contains(pixel_shader_hash_tonemap, reshade::api::shader_stage::pixel))
      {
         game_device_data.has_drawn_tonemap = true;

         device_data.has_drawn_main_post_processing = true;
      }

      // ---------------------------------------------------------------------
      // DIAG: prove the draw hook runs and dump the TAA pass' real state.
      // ---------------------------------------------------------------------
      static const uint32_t taa_ps_hash = 0xC80536B1;
      static std::atomic<int> s_draw_count = 0;
      static std::mutex s_diag_mutex;
      static std::set<uint32_t> s_seen_ps;
      static int s_taa_hits = 0;

      const int draw_index = s_draw_count.fetch_add(1);
      const bool diag_has_ps = original_shader_hashes.HasAny(reshade::api::shader_stage::pixel);

#if DEVELOPMENT
      // Plan A probe: append this draw to the frame dump while one is open. Queried
      // state is cheap here (only runs for the one frame out of kPassDumpInterval).
      {
         const LONG frame_draw_index = InterlockedIncrement(&g_frame_draw_index) - 1;
         if (g_pass_dump_file != nullptr)
         {
            com_ptr<ID3D11RenderTargetView> dump_rtvs[3];
            com_ptr<ID3D11DepthStencilView> dump_dsv;
            native_device_context->OMGetRenderTargets(3, &dump_rtvs[0], &dump_dsv);

            com_ptr<ID3D11ShaderResourceView> dump_s0;
            native_device_context->PSGetShaderResources(0, 1, &dump_s0);

            UINT vp_count = 1;
            D3D11_VIEWPORT vp = {};
            native_device_context->RSGetViewports(&vp_count, &vp);

            fprintf(g_pass_dump_file, "D %3ld ps=%08X vs=%08X p=%d",
               (long)frame_draw_index,
               diag_has_ps ? original_shader_hashes.pixel_shaders[0] : 0u,
               original_shader_hashes.HasAny(reshade::api::shader_stage::vertex) ? original_shader_hashes.vertex_shaders[0] : 0u,
               (int)cmd_list_data.is_primary);
            PassDumpView(g_pass_dump_file, "rt0", dump_rtvs[0].get(), false);
            PassDumpView(g_pass_dump_file, "rt1", dump_rtvs[1].get(), false);
            PassDumpView(g_pass_dump_file, "rt2", dump_rtvs[2].get(), false);
            PassDumpView(g_pass_dump_file, "ds", dump_dsv.get(), true);
            PassDumpView(g_pass_dump_file, "s0", dump_s0.get(), false);
            if (vp_count == 1)
               fprintf(g_pass_dump_file, " vp=%.0fx%.0f+%.0f+%.0f", vp.Width, vp.Height, vp.TopLeftX, vp.TopLeftY);
            fprintf(g_pass_dump_file, "%s\n", is_custom_pass ? " CUSTOM" : "");
         }
      }
#endif

#if DEVELOPMENT
      if (draw_index == 0)
      {
         DiagLogF("DIAG hook alive. primary=%d custom=%d render=%.0fx%.0f output=%.0fx%.0f",
            (int)cmd_list_data.is_primary, (int)is_custom_pass,
            device_data.render_resolution.x, device_data.render_resolution.y,
            device_data.output_resolution.x, device_data.output_resolution.y);
      }

      if (diag_has_ps)
      {
         const uint32_t ps_hash = original_shader_hashes.pixel_shaders[0];
         std::lock_guard<std::mutex> lock(s_diag_mutex);
         if (s_seen_ps.size() < 300 && s_seen_ps.insert(ps_hash).second)
         {
            DiagLogF("DIAG new ps %08X at draw %d", ps_hash, draw_index);

            // Stage 2: every pass that writes more pixels than the scene is rendering at is a
            // candidate for the engine's internal upscale (where DLSS has to run).
            com_ptr<ID3D11RenderTargetView> probe_rtv;
            native_device_context->OMGetRenderTargets(1, &probe_rtv, nullptr);
            if (probe_rtv.get() != nullptr)
            {
               com_ptr<ID3D11Resource> rtv_resource;
               probe_rtv->GetResource(&rtv_resource);
               com_ptr<ID3D11Texture2D> rtv_texture;
               if (rtv_resource.get() != nullptr && SUCCEEDED(rtv_resource->QueryInterface(&rtv_texture)))
               {
                  D3D11_TEXTURE2D_DESC rtv_desc = {};
                  rtv_texture->GetDesc(&rtv_desc);
                  {
                     char probes[256];
                     probes[0] = 0;
                     ID3D11ShaderResourceView* raw_probe_srvs[4] = {};
                     native_device_context->PSGetShaderResources(0, 4, raw_probe_srvs);
                     for (int slot = 0; slot < 4; ++slot)
                     {
                        com_ptr<ID3D11ShaderResourceView> srv = AdoptComPtr(raw_probe_srvs[slot]);
                        if (srv.get() == nullptr)
                           continue;
                        com_ptr<ID3D11Resource> srv_resource;
                        srv->GetResource(&srv_resource);
                        com_ptr<ID3D11Texture2D> srv_texture;
                        if (srv_resource.get() == nullptr || FAILED(srv_resource->QueryInterface(&srv_texture)))
                           continue;
                        D3D11_TEXTURE2D_DESC srv_desc = {};
                        srv_texture->GetDesc(&srv_desc);
                        char temp[64];
                        sprintf_s(temp, " s%d=%ux%u", slot, srv_desc.Width, srv_desc.Height);
                        strcat_s(probes, temp);
                     }
                     DiagLogF("DIAG pass ps %08X rtv %ux%u%s", ps_hash, rtv_desc.Width, rtv_desc.Height, probes);
                  }
               }
            }
         }
      }

      if (diag_has_ps && original_shader_hashes.Contains(taa_ps_hash, reshade::api::shader_stage::pixel))
      {
         const int hit = ++s_taa_hits;
         if (g_taa_dump && hit <= 3)
         {
            com_ptr<ID3D11RenderTargetView> rtvs[D3D11_SIMULTANEOUS_RENDER_TARGET_COUNT];
            com_ptr<ID3D11DepthStencilView> dsv;
            native_device_context->OMGetRenderTargets(D3D11_SIMULTANEOUS_RENDER_TARGET_COUNT, &rtvs[0], &dsv);

            unsigned int w = 0, h = 0;
            const DXGI_FORMAT fmt0 = DiagViewFormat(rtvs[0].get(), &w, &h);
            DiagLogF("DIAG TAA hit %d draw %d primary %d | rtv0 %s %ux%u | rtv1 %s | rtv2 %s | jitterPx %.3f %.3f applied %d",
               hit, draw_index, (int)cmd_list_data.is_primary,
               DiagFmtName(fmt0), w, h,
               DiagFmtName(DiagViewFormat(rtvs[1].get())),
               DiagFmtName(DiagViewFormat(rtvs[2].get())),
               game_device_data.jitter_px[0], game_device_data.jitter_px[1],
               (int)game_device_data.jitter_used_this_frame);

            com_ptr<ID3D11ShaderResourceView> srvs[8];
            native_device_context->PSGetShaderResources(0, 8, &srvs[0]);
            for (int i = 0; i < 4; ++i)
            {
               if (srvs[i].get() == nullptr)
                  continue;
               unsigned int sw = 0, sh = 0;
               const DXGI_FORMAT sfmt = DiagViewFormat(srvs[i].get(), &sw, &sh);
               DiagLogF("DIAG   srv%d %s %ux%u", i, DiagFmtName(sfmt), sw, sh);
            }

            std::vector<float> cb_data;
            UINT cb_first = 0, cb_num = 0;
            if (DiagReadPSConstantBuffer(native_device_context, cb_data, cb_first, cb_num))
            {
               DiagLogF("DIAG   cb0 first=%u num=%u floats=%d", cb_first, cb_num, (int)cb_data.size());
               if (cb_data.size() >= 24)
               {
                  DiagLogF("DIAG   jitter = %.9e %.9e | camPos %.3f %.3f %.3f | front %.3f %.3f %.3f",
                     cb_data[20], cb_data[21], cb_data[4], cb_data[5], cb_data[6],
                     cb_data[16], cb_data[17], cb_data[18]);
               }
               if (cb_data.size() >= 96)
               {
                  DiagLogF("DIAG   prevviewproj[60..63] = %.5f %.5f %.5f %.5f",
                     cb_data[60], cb_data[61], cb_data[62], cb_data[63]);
                  DiagLogF("DIAG   viewproj[92..95] = %.5f %.5f %.5f %.5f",
                     cb_data[92], cb_data[93], cb_data[94], cb_data[95]);
               }
               // Full dump for the first few hits: the doc's cbuffer layout was decoded by
               // eye from RenderDoc, this confirms it byte by byte (and finds the jitter).
               if (hit <= 1)
               {
                  for (size_t i = 0; i + 3 < cb_data.size(); i += 4)
                  {
                     DiagLogF("DIAG   cb[%3d] % .6e % .6e % .6e % .6e", (int)i,
                        cb_data[i], cb_data[i + 1], cb_data[i + 2], cb_data[i + 3]);
                  }
               }
            }
            else
            {
               DiagLogF("DIAG   cb0 read FAILED first=%u num=%u", cb_first, cb_num);
            }
         }
      }

#endif // DEVELOPMENT

      // Cache this frame's camera basis. The shader reads the "current" camera straight
      // from the engine's own cbuffer, but the previous frame can't be recovered from the
      // GPU, so it is carried over to the next frame through Luma's instance cbuffer.
#if DEVELOPMENT
      // Remember which buffer the TAA pass reads slot 0 from, so the upload probe can
      // recognise it (the draw happens after the upload, so it is learned one frame late).
      if (diag_has_ps && original_shader_hashes.Contains(taa_ps_hash, reshade::api::shader_stage::pixel))
      {
         com_ptr<ID3D11Buffer> probe_cb;
         com_ptr<ID3D11DeviceContext1> probe_ctx1;
         native_device_context->QueryInterface(&probe_ctx1);
         UINT probe_first = 0, probe_num = 0;
         if (probe_ctx1.get() != nullptr)
            probe_ctx1->PSGetConstantBuffers1(0, 1, &probe_cb, &probe_first, &probe_num);
         else
            native_device_context->PSGetConstantBuffers(0, 1, &probe_cb);
         g_cam_cb_native = (LONG64)(uintptr_t)probe_cb.get();
      }
#endif

      if (g_cam_readback && diag_has_ps && original_shader_hashes.Contains(taa_ps_hash, reshade::api::shader_stage::pixel))
      {
         std::vector<float> cam_data;
         UINT cam_first = 0, cam_num = 0;
         if (DiagReadPSConstantBuffer(native_device_context, cam_data, cam_first, cam_num) && cam_data.size() >= 20)
         {
            memcpy(game_device_data.cam_current.pos, &cam_data[4], sizeof(float) * 4);
            memcpy(game_device_data.cam_current.right, &cam_data[8], sizeof(float) * 4);
            memcpy(game_device_data.cam_current.up, &cam_data[12], sizeof(float) * 4);
            memcpy(game_device_data.cam_current.front, &cam_data[16], sizeof(float) * 4);
            game_device_data.cam_current.valid = true;
         }
      }

      // ---------------------------------------------------------------------
      // Stage 2: the TAA pass now only feeds the final upscale.
      // ---------------------------------------------------------------------
      if (diag_has_ps && original_shader_hashes.Contains(taa_ps_hash, reshade::api::shader_stage::pixel))
      {
         // Runs the engine's draw with the replacement shader (colour + MVs + depth) and
         // mirrors the two auxiliary targets before the render target pool recycles them.
         if (CaptureUpscaleInputs(native_device, native_device_context, game_device_data, original_draw_dispatch_func))
            return DrawOrDispatchOverrideType::Replaced;
      }

      // The engine's own "graph size -> swapchain size" blit, hijacked to run DLSS instead.
      static const uint32_t final_composite_ps_hash = 0xC0858664;
      if (diag_has_ps && original_shader_hashes.Contains(final_composite_ps_hash, reshade::api::shader_stage::pixel))
      {
         if (RunFinalUpscale(native_device, native_device_context, device_data, game_device_data, original_draw_dispatch_func))
            return DrawOrDispatchOverrideType::Replaced;
      }

      return DrawOrDispatchOverrideType::None; // Don't cancel the original draw call
   }
   void OnPresent(ID3D11Device* native_device, DeviceData& device_data) override
   {
      auto& game_device_data = GetGameDeviceData(device_data);

#if DEVELOPMENT
      // Frame time average, so the stage 2 resolution drop can be measured from the log.
      {
         static LARGE_INTEGER s_frequency = {};
         static LARGE_INTEGER s_previous = {};
         static double s_total_seconds = 0.0;
         static int s_frames = 0;
         if (s_frequency.QuadPart == 0)
            QueryPerformanceFrequency(&s_frequency);
         LARGE_INTEGER now = {};
         QueryPerformanceCounter(&now);
         if (s_previous.QuadPart != 0)
         {
            s_total_seconds += (double)(now.QuadPart - s_previous.QuadPart) / (double)s_frequency.QuadPart;
            ++s_frames;
            if (s_frames >= 120)
            {
               DiagLogF("PERF: %.2f ms avg over %d frames (%.1f fps), render %ux%u out %ux%u", s_total_seconds * 1000.0 / s_frames, s_frames,
                  (double)s_frames / s_total_seconds, (unsigned)device_data.render_resolution.x, (unsigned)device_data.render_resolution.y,
                  (unsigned)device_data.output_resolution.x, (unsigned)device_data.output_resolution.y);
               s_total_seconds = 0.0;
               s_frames = 0;
            }
         }
         s_previous = now;
      }
#endif

#if DEVELOPMENT
      // Cost split probe: fold this frame into a 120 frame average so it reports on the
      // same cadence as PERF.
      {
         if (g_cost_freq.QuadPart == 0)
            QueryPerformanceFrequency(&g_cost_freq);
         const double freq = (double)g_cost_freq.QuadPart;
         static double s_submit_sum = 0.0;
         static double s_hook_sum = 0.0;
         static long s_draw_sum = 0;
         static int s_cost_frames = 0;

         if (g_cost_draws > 0)
         {
            s_submit_sum += (double)(g_cost_last_qpc - g_cost_first_qpc) * 1000.0 / freq;
            s_hook_sum += (double)g_cost_hook_qpc * 1000.0 / freq;
            s_draw_sum += g_cost_draws;
            ++s_cost_frames;
         }
         g_cost_draws = 0;
         g_cost_hook_qpc = 0;
         g_cost_first_qpc = 0;
         g_cost_last_qpc = 0;

         if (s_cost_frames >= 120)
         {
            DiagLogF("COST: %.0f draws/frame, submit %.2f ms, our hook %.2f ms over %d frames",
               (double)s_draw_sum / (double)s_cost_frames, s_submit_sum / (double)s_cost_frames,
               s_hook_sum / (double)s_cost_frames, s_cost_frames);
            DiagLogF("CBUPD: update=%ld (hits %ld, %ld KB) map=%ld (hits %ld) taa_cb=%p",
               (long)g_cb_update_calls, (long)g_cb_update_hits, (long)g_cb_update_bytes,
               (long)g_cb_map_calls, (long)g_cb_map_hits, (void*)g_cam_cb_native);
            s_submit_sum = 0.0;
            s_hook_sum = 0.0;
            s_draw_sum = 0;
            s_cost_frames = 0;
         }
      }
#endif

#if DEVELOPMENT
      if (g_probe_mode > 0)
      ProbeFlushEntries();
      FlushViewSizeStats();
#endif

#if DEVELOPMENT
      // Plan A probe: frame boundary for the pass dump. Opened here so the draws that
      // follow land in the file (the engine builds and draws the whole graph between two
      // presents) and closed at the next present.
      if (g_pass_dump_file != nullptr)
         PassDumpEnd();
      else if ((g_pass_frame_id % kPassDumpInterval) == 0)
         PassDumpBegin();
      g_frame_draw_index = 0;
      ++g_pass_frame_id;
#endif

      game_device_data.has_drawn_tonemap = false;
      device_data.has_drawn_main_post_processing = true;

      // Advance the jitter phase once per frame. Quantised to 1/16 px because the D3D11
      // rasterizer snaps the viewport origin to a fixed-point sub-pixel grid, so anything
      // finer would be silently rounded and would no longer match what we tell DLSS.
      ++game_device_data.jitter_frame;
      const float jx = HaltonSeq(game_device_data.jitter_frame, 2) - 0.5f;
      const float jy = HaltonSeq(game_device_data.jitter_frame, 3) - 0.5f;
      // Whatever we hand DLSS must match what was actually applied to the rasterizer,
      // so both go to zero together.
      const bool use_jitter = g_inject_jitter && !g_jitter_force_zero;
      game_device_data.jitter_px[0] = use_jitter ? roundf(jx * 16.f) / 16.f : 0.f;
      game_device_data.jitter_px[1] = use_jitter ? roundf(jy * 16.f) / 16.f : 0.f;
      game_device_data.jitter_used_this_frame = false;

      // The camera we just rendered with becomes the reprojection source next frame.
      game_device_data.cam_previous = game_device_data.cam_current;

      // Debug toggle driven by a file, because injected keyboard input never reaches the
      // game (it uses DirectInput8 and filters SendInput). Lets us A/B without touching
      // the ImGui panel by hand.
      static int s_toggle_tick = 0;
      if ((++s_toggle_tick % 20) == 0)
      {
         FILE* toggle = nullptr;
         if (fopen_s(&toggle, "C:\\Users\\da7\\dev\\luma-fw\\Binaries\\jitter_on.txt", "r") == 0 && toggle != nullptr)
         {
            int value = 1;
            if (fscanf_s(toggle, "%d", &value) == 1)
            {
               g_inject_jitter = (value != 0);
               g_jitter_force_zero = (value == 2);
            }
            fclose(toggle);
         }

         FILE* sr_toggle = nullptr;
         if (fopen_s(&sr_toggle, "C:\\Users\\da7\\dev\\luma-fw\\Binaries\\sr_on.txt", "r") == 0 && sr_toggle != nullptr)
         {
            int value = 1;
            if (fscanf_s(sr_toggle, "%d", &value) == 1)
               g_enable_sr = (value != 0);
            fclose(sr_toggle);
         }

#if DEVELOPMENT
         EngineSettings::Tick(device_data.output_resolution.x, device_data.output_resolution.y);
#endif
         // Cost probe switches (see g_cam_readback / g_taa_dump).
         {
            FILE* cam_file = nullptr;
            if (fopen_s(&cam_file, "C:\\Users\\da7\\dev\\luma-fw\\Binaries\\camread.txt", "r") == 0 && cam_file != nullptr)
            {
               int value = 1;
               if (fscanf_s(cam_file, "%d", &value) == 1)
                  g_cam_readback = (value != 0);
               fclose(cam_file);
            }

            FILE* taa_file = nullptr;
            if (fopen_s(&taa_file, "C:\\Users\\da7\\dev\\luma-fw\\Binaries\\taadump.txt", "r") == 0 && taa_file != nullptr)
            {
               int value = 0;
               if (fscanf_s(taa_file, "%d", &value) == 1)
                  g_taa_dump = (value != 0);
               fclose(taa_file);
            }
         }
      }
   }

   void LoadConfigs() override
   {
      reshade::api::effect_runtime* runtime = nullptr;

      // ReShade.ini is ready here, so load its values.
      reshade::get_config_value(runtime, NAME, "GameSetting01", cb_luma_global_settings.GameSettings.GameSetting01);
      reshade::get_config_value(runtime, NAME, "GameSetting02", cb_luma_global_settings.GameSettings.GameSetting02);
   }

   void DrawImGuiSettings(DeviceData& device_data) override
   {
      reshade::api::effect_runtime* runtime = nullptr;
      
      // Draw whatever ImGui to let users modify settings.
      ImGui::Checkbox("Inject sub-pixel jitter (needed by DLSS)", &g_inject_jitter);

      if (ImGui::SliderFloat("Game Setting #01", &cb_luma_global_settings.GameSettings.GameSetting01, 0.f, 1.f, "%.3f"))
         reshade::set_config_value(runtime, NAME, "GameSetting01", cb_luma_global_settings.GameSettings.GameSetting01);
      if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
         ImGui::SetTooltip("Hi! This changes Game Setting #01.");
      DrawResetButton(cb_luma_global_settings.GameSettings.GameSetting01, default_luma_global_game_settings.GameSetting01, "GameSetting01", runtime);

      uint GameSetting02_min = 0;
      uint GameSetting02_max = 50;
      if (ImGui::SliderScalar("Game Setting #02", ImGuiDataType_U32, &cb_luma_global_settings.GameSettings.GameSetting02,  &GameSetting02_min, &GameSetting02_max, "%u"))
         reshade::set_config_value(runtime, NAME, "GameSetting02", cb_luma_global_settings.GameSettings.GameSetting02);
      if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
         ImGui::SetTooltip("Hi! This changes Game Setting #02.");
      DrawResetButton(cb_luma_global_settings.GameSettings.GameSetting02, default_luma_global_game_settings.GameSetting02, "GameSetting02", runtime);
   }

   void PrintImGuiAbout() override
   {
      // Remember to credit Luma developers, the game mod creators, and all third party code that is used (plus, optionally, testers too)
      ImGui::Text("Template Luma mod - about and credits section", "");
   }
};

// DIAG: temporary instrumentation (startup only, compiled out of release builds)
#if DEVELOPMENT
static void DiagLog(const char* step)
{
   FILE* f = nullptr;
   if (fopen_s(&f, "C:\\Users\\da7\\dev\\luma-fw\\Binaries\\dllmain_trace.txt", "a") == 0 && f != nullptr)
   {
      fprintf(f, "%s\n", step);
      fclose(f);
   }
}

static void DiagLogPtr(const char* tag, const void* ptr)
{
   FILE* f = nullptr;
   if (fopen_s(&f, "C:\\Users\\da7\\dev\\luma-fw\\Binaries\\dllmain_trace.txt", "a") == 0 && f != nullptr)
   {
      fprintf(f, "%s ptr=%p\n", tag, ptr);
      fclose(f);
   }
}

static void DiagLogInt(const char* tag, int v)
{
   FILE* f = nullptr;
   if (fopen_s(&f, "C:\\Users\\da7\\dev\\luma-fw\\Binaries\\dllmain_trace.txt", "a") == 0 && f != nullptr)
   {
      fprintf(f, "%s val=%d\n", tag, v);
      fclose(f);
   }
}
#else
#define DiagLog(x) ((void)0)
#define DiagLogPtr(x, y) ((void)0)
#define DiagLogInt(x, y) ((void)0)
#endif // DEVELOPMENT

// This is where everything starts from, the very first call to the dll.
BOOL APIENTRY DllMain(HMODULE hModule, DWORD ul_reason_for_call, LPVOID lpReserved)
{
   if (ul_reason_for_call != DLL_PROCESS_ATTACH)
   {
      return CoreMain(hModule, ul_reason_for_call, lpReserved);
   }

   DiagLog("1 attach");
   {
      DiagLogPtr("1i project_name", (const void*)PROJECT_NAME);
      const char* project_name = PROJECT_NAME;
      DiagLogInt("1j first char", (int)project_name[0]);
      const char* cleared_project_name = (project_name[0] == '_') ? (project_name + 1) : project_name; // Remove the potential "_" at the beginning. This can include spaces!

      uint32_t mod_version = 1; // Increase this to reset the game settings and shader binaries after making large changes to your mod
      Globals::SetGlobals(cleared_project_name, "Template Luma mod", "" /*E.g. Nexus link*/, mod_version);
      DiagLog("1a setglobals ok");

      // The following can be toggled in the dev settings (it generally only fully applies after changing the game's resolution).
      // Default these to "false" for the mod to not do "anything" that might cause issues with the game by default.
      swapchain_format_upgrade_type = TextureFormatUpgradesType::AllowedEnabled;
      swapchain_upgrade_type = SwapchainUpgradeType::scRGB;
      texture_format_upgrades_type = TextureFormatUpgradesType::AllowedEnabled;
      // Texture upgrades (8 bit unorm and 11 bit float etc to 16 bit float)
      texture_upgrade_formats = {
            reshade::api::format::r8g8b8a8_unorm,
            reshade::api::format::r8g8b8a8_unorm_srgb,
            reshade::api::format::r8g8b8a8_typeless,
            reshade::api::format::r8g8b8x8_unorm,
            reshade::api::format::r8g8b8x8_unorm_srgb,
            reshade::api::format::b8g8r8a8_unorm,
            reshade::api::format::b8g8r8a8_unorm_srgb,
            reshade::api::format::b8g8r8a8_typeless,
            reshade::api::format::b8g8r8x8_unorm,
            reshade::api::format::b8g8r8x8_unorm_srgb,
            reshade::api::format::b8g8r8x8_typeless,

            reshade::api::format::r10g10b10a2_unorm,
            reshade::api::format::r10g10b10a2_typeless,

            //reshade::api::format::r16g16b16a16_unorm,

            reshade::api::format::r11g11b10_float,
      };
      // Set this to the size and type of the main color grading LUT you might want to upgrade (optional)
      DiagLog("1b upgrade settings start");
      texture_format_upgrades_lut_size = 32;
      texture_format_upgrades_lut_dimensions = LUTDimensions::_2D;
		// In case the textures failed to upgrade, tweak the filtering conditions to be more lenient (e.g. aspect ratio checks etc).
      texture_format_upgrades_2d_size_filters = 0 | (uint32_t)TextureFormatUpgrades2DSizeFilters::SwapchainResolution | (uint32_t)TextureFormatUpgrades2DSizeFilters::SwapchainAspectRatio;

      // Update samples to override the bias, based on the rendering resolution etc
      enable_samplers_upgrade = false;

#if DEVELOPMENT // If you want to track any shader names over time, you can hardcode them here by hash (they can be a useful reference in the pipeline)
      DiagLog("1c before forced_shader_names");
      forced_shader_names.emplace(std::stoul("FD2925B4", nullptr, 16), "Tracked Shader Name");
      DiagLog("1d after forced_shader_names");
#endif

#if !DEVELOPMENT // Put shaders that a previous version of the mod used but has ever since been deleted here, so that users updating the mod from an older version won't accidentally load them
      old_shader_file_names.emplace("Bloom_0xDC9373A8.ps_5_0.hlsl");
#endif

      // Create your game sub-class instance (it will be automatically destroyed on exit).
      // You do not need to do this if you have no custom data to store.
      DiagLog("1e before new TemplateGame");
      game = new TemplateGame();
      DiagLog("2 pre-coremain");
   }

   BOOL r = CoreMain(hModule, ul_reason_for_call, lpReserved);
   DiagLog(r ? "3 coremain TRUE" : "3 coremain FALSE");

   return TRUE;
}
