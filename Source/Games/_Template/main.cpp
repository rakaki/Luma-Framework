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

// The in place camera patch is a delivery, not a probe, so the release build compiles it too
// (A8: mode 24 is the first path that both moves the picture and survives). Everything it
// costs at runtime is gated behind g_matjit_mode != 0, and DiagLogF is a stub without
// DEVELOPMENT, so the price of shipping it is a bigger binary and nothing else.
// Defined before every guard below, including the log helpers it comes with.
#define ENABLE_MATJIT_PATCH 1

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
#endif // DEVELOPMENT (the log itself never ships)

// The format name helper is harmless (pure, no IO) and the probe code that ships behind
// ENABLE_MATJIT_PATCH still references it, so it is compiled in both builds even though the
// release build never reaches it.
#if DEVELOPMENT || ENABLE_MATJIT_PATCH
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

// A3: pixel offset injected into the camera matrix itself (Binaries/matjit.txt). Declared
// up here because both the unmap probe and the file toggle below use it.
static volatile LONG g_matjit_mode = 0;
static float g_matjit_px[2] = { 1.0f, 0.0f };
// Mode 26/27: restrict the patch to one VS constant slot. A9 patched slot 0 because A4 found
// the camera there; measuring all four slots (mode 25) shows slot 1 carrying it for most scene
// draws, so the two slots have to be told apart before anything is written again.
static int g_matjit_slot_filter = -1;   // -1 = every slot
constexpr int kSlotProbeMax = 14;       // every VS constant slot D3D11 allows
// The TAA pass' own camera matrix (read back from its PS cb0), i.e. the camera the visible
// frame is definitely built from. Mode 29 compares every camera looking block against it
// instead of guessing which pass a block belongs to.
static float g_taa_cam[16] = {};
static volatile LONG g_taa_cam_valid = 0;
// The whole TAA constant buffer, not just the camera basis at floats 4..19: the scene's
// view projection lives somewhere else in the same buffer (A1 measured it at c15), so a block
// can only be identified by asking "which of these 4x4 windows is it".
constexpr int kTaaCbMax = 256;
static float g_taa_cb[kTaaCbMax] = {};
static volatile LONG g_taa_cb_len = 0;
static volatile LONG g_match_best_micro = 1000000000;
static volatile LONG g_match_best_slot = -1;
static volatile LONG g_match_best_first = 0;
static volatile LONG g_match_best_k = 0;

// One pixel in clip space: the viewport maps [-1,1] onto w pixels. Shared by every path that
// writes a shift into a constant buffer (pool patch, in place scan, bound slot patch).
static bool ComputeMatJitDelta(float* dx, float* dy)
{
   const unsigned int w = (g_graph_width > 0) ? (unsigned int)g_graph_width : 0;
   const unsigned int h = (g_graph_height > 0) ? (unsigned int)g_graph_height : 0;
   if (w == 0 || h == 0)
      return false;
   *dx = 2.0f * g_matjit_px[0] / (float)w;
   *dy = 2.0f * g_matjit_px[1] / (float)h;
   return true;
}

#if DEVELOPMENT || ENABLE_MATJIT_PATCH
// ---------------------------------------------------------------------------
// Crash breadcrumbs for mode 24.
//
// The A7 exits leave no WER entry, no TDR and no final log line: the process simply stops
// between two draws, so every past attempt at blaming a call was a guess. Three cheap probes
// replace the guessing:
//   * a vectored exception handler, which turns an access violation into a log line naming the
//     faulting address, the faulting thread and the phase we were in;
//   * phase fields, updated on the hot paths (learning, patching), so the handler reports the
//     call that was running instead of only the module that faulted;
//   * hook thread counters: every table in the A4 path is plain memory without a lock, so if
//     the engine records through deferred contexts the draw and unmap hooks run on worker
//     threads and a half written binding table is a use after free waiting to happen.
// ---------------------------------------------------------------------------
struct DiagPhase
{
   volatile LONG stage;      // 0 idle, 1 learning a draw's b0, 2 patching a block
   volatile LONG frame;
   volatile LONG draw;
   volatile LONG first;
   volatile LONG handle_lo;
};
static DiagPhase g_diag_phase;

struct DiagThreads
{
   volatile LONG count;
   volatile LONG ids[4];
};
static DiagThreads g_diag_draw_threads;
static DiagThreads g_diag_unmap_threads;

static void NoteDiagThread(DiagThreads& seen)
{
   const LONG tid = (LONG)GetCurrentThreadId();
   const LONG count = seen.count;
   for (LONG i = 0; i < count && i < 4; ++i)
      if (seen.ids[i] == tid)
         return;
   if (count < 4)
   {
      seen.ids[count] = tid;
      InterlockedIncrement(&seen.count);
   }
}

static void FormatDiagThreads(char* out, size_t size, const DiagThreads& seen)
{
   const LONG count = seen.count;
   size_t used = 0;
   out[0] = '\0';
   for (LONG i = 0; i < count && i < 4 && used + 12 < size; ++i)
      used += (size_t)_snprintf_s(out + used, size - used, _TRUNCATE, (i == 0) ? "%ld" : ",%ld", (long)seen.ids[i]);
   if (count == 0)
      strcpy_s(out, size, "none");
}

// One shared budget for the per binding logs. Mode 24 rebuilds the table every frame, so every
// "this block is new" message fires again on every frame: ~2600 fopen/fprintf/fclose pairs in
// three seconds, on the render thread. Diagnostics keep the first few hundred lines, the rest
// of the run stays silent.
static volatile LONG g_bind_log_left = 400;
static bool DiagBindLogWanted()
{
   return InterlockedDecrement(&g_bind_log_left) >= 0;
}

static volatile LONG g_diag_in_handler = 0;
static LONG WINAPI DiagExceptionLogger(EXCEPTION_POINTERS* info)
{
   const DWORD code = info->ExceptionRecord->ExceptionCode;
   const bool fatal = (code == EXCEPTION_ACCESS_VIOLATION || code == EXCEPTION_IN_PAGE_ERROR ||
      code == EXCEPTION_ILLEGAL_INSTRUCTION || code == EXCEPTION_PRIV_INSTRUCTION ||
      code == EXCEPTION_INT_DIVIDE_BY_ZERO || code == EXCEPTION_STACK_OVERFLOW ||
      code == 0xC0000409 /* fail fast / abort */ || code == 0x80000003 /* breakpoint */);
   if (!fatal || InterlockedExchange(&g_diag_in_handler, 1) != 0)
      return EXCEPTION_CONTINUE_SEARCH;

   char draw_tids[64];
   char unmap_tids[64];
   FormatDiagThreads(draw_tids, sizeof(draw_tids), g_diag_draw_threads);
   FormatDiagThreads(unmap_tids, sizeof(unmap_tids), g_diag_unmap_threads);

   FILE* f = nullptr;
   if (fopen_s(&f, "C:\\Users\\da7\\dev\\luma-fw\\Binaries\\dllmain_trace.txt", "a") == 0 && f != nullptr)
   {
      fprintf(f, "MATJIT EXCEPTION code=%08lX addr=%p info0=%p info1=%p rip=%p tid=%ld\n",
         (unsigned long)code, (void*)info->ExceptionRecord->ExceptionAddress,
         (void*)info->ExceptionRecord->ExceptionInformation[0],
         (void*)info->ExceptionRecord->ExceptionInformation[1],
         (void*)info->ContextRecord->Rip, (long)GetCurrentThreadId());
      fprintf(f, "MATJIT EXCEPTION phase stage=%ld frame=%ld draw=%ld first=%ld handle=%08lX mode=%ld\n",
         (long)g_diag_phase.stage, (long)g_diag_phase.frame, (long)g_diag_phase.draw,
         (long)g_diag_phase.first, (unsigned long)g_diag_phase.handle_lo, (long)g_matjit_mode);
      // Which module the fault is in, so that a crash inside this addon is not mistaken for one
      // in the driver: the allocation base plus the offset is the address a disassembly of the
      // built addon can be searched for.
      MEMORY_BASIC_INFORMATION mbi = {};
      char module[MAX_PATH] = "?";
      unsigned long long offset = 0;
      if (VirtualQuery(info->ExceptionRecord->ExceptionAddress, &mbi, sizeof(mbi)) != 0 &&
         mbi.AllocationBase != nullptr)
      {
         if (GetModuleFileNameA((HMODULE)mbi.AllocationBase, module, MAX_PATH) == 0)
            strcpy_s(module, MAX_PATH, "?");
         offset = (unsigned long long)((uintptr_t)info->ExceptionRecord->ExceptionAddress -
            (uintptr_t)mbi.AllocationBase);
      }
      fprintf(f, "MATJIT EXCEPTION module=%s offset=%llX\n", module, offset);
      fprintf(f, "MATJIT EXCEPTION threads draw=[%s] unmap=[%s]\n", draw_tids, unmap_tids);
#if DEVELOPMENT
      const CONTEXT* c = info->ContextRecord;
      fprintf(f, "FAULT regs rax=%p rbx=%p rcx=%p rdx=%p rsi=%p rdi=%p rbp=%p rsp=%p r8=%p r9=%p r10=%p r11=%p\n",
         (void*)c->Rax, (void*)c->Rbx, (void*)c->Rcx, (void*)c->Rdx, (void*)c->Rsi, (void*)c->Rdi,
         (void*)c->Rbp, (void*)c->Rsp, (void*)c->R8, (void*)c->R9, (void*)c->R10, (void*)c->R11);
      {
         const uintptr_t* stack = (const uintptr_t*)c->Rsp;
         fprintf(f, "FAULT stack:");
         for (int i = 0; i < 24; ++i)
         {
            __try { fprintf(f, " %p", (void*)stack[i]); }
            __except (EXCEPTION_EXECUTE_HANDLER) { break; }
         }
         fprintf(f, "\n");
      }
#endif
      fclose(f);
   }
   return EXCEPTION_CONTINUE_SEARCH;
}

static void InstallDiagExceptionLogger()
{
   AddVectoredExceptionHandler(1, &DiagExceptionLogger);
   DiagLogF("DIAG: crash breadcrumbs installed (phase at %p)", (void*)&g_diag_phase);
}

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

// Panel -> file. sr_rate.txt next to the game exe is what a fresh start reads (the copy under
// Binaries is the dev fallback), so this is the only way the slider can outlive the session.
static bool s_scale_pending = false;
// ---------------------------------------------------------------------------
// Live scale change (28-静态分析-实时挡位.md). The hooked function is
// NDSEffectPassResource::vfunc+0xA0: a self contained "rebuild every post chain
// resource for this size" that replaces each member (new -> swap -> release old).
// The engine itself re-runs it (twice per session, two different sizes), so the
// panel can replay it at a frame boundary instead of requiring a restart.
static void* volatile s_view_self = nullptr;  // the resource 'this' of the last engine call
static volatile LONG s_view_flag = 0;         // its flag field, replayed unchanged
static volatile LONG s_view_thread_id = 0;    // engine thread that last touched the graph
static volatile LONG s_apply_change_tick = 0; // GetTickCount() of the last slider change
static volatile LONG s_apply_pending = 0;     // slider changed, waiting for the debounce
static volatile LONG s_sr_reset_pending = 0;  // one frame of SR history reset after a rebuild
static volatile LONG s_sr_cooldown_frames = 0; // SR stays off this many frames after a rebuild
static volatile LONG s_post_replay_frames = 0; // DEV: present frames left to trace after a replay
static bool s_panel_slider_off = false;       // DEV: "panel_off.txt" mutes the quality slider
static volatile LONG s_sr_recreate_pending = 0; // re-create the SR backend after a graph rebuild
static float s_applied_scale = 0.0f;          // scale the graph was last built with
// Whether the live (in place) rebuild is allowed. On by default now that the replay
// goes through the engine's own "apply view resolution" (0x14028B110): it publishes a
// new view and wires its +0x120 camera mirror itself, and the SR backend is re-created
// for the new render size (see RecreateSrInstance). "live_apply.txt" holding 0 turns
// it back into the old restart-only behaviour.
static bool s_live_apply_enabled = true;

static void WriteSrRateFile(float scale)
{
   const char* candidates[] = { "sr_rate.txt", "C:\\Users\\da7\\dev\\luma-fw\\Binaries\\sr_rate.txt" };
   char buffer[32];
   sprintf_s(buffer, "%.4f", (double)scale);
   for (const char* candidate : candidates)
   {
      FILE* file = nullptr;
      if (fopen_s(&file, candidate, "w") == 0 && file != nullptr)
      {
         fputs(buffer, file);
         fclose(file);
         return;
      }
   }
}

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
   // Keep what a live rebuild needs later: the resource object itself, its flag
   // field (replayed unchanged) and which thread the engine calls it on.
   InterlockedExchangePointer(&s_view_self, self);
   InterlockedExchange(&s_view_flag, (LONG)size->flag);
   InterlockedExchange(&s_view_thread_id, (LONG)GetCurrentThreadId());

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

// Frame boundary replay of the graph build. OnPresent only, never from a draw
// hook: tearing engine resources down while draws are being recorded is what
// crashed in A6. The original (unhooked) function is called directly so the
// detour does not scale the size a second time.
static void ApplyPendingViewScale()
{
   if (!s_live_apply_enabled)
      return;
   if (InterlockedCompareExchange(&s_apply_pending, 0, 0) == 0)
      return;
   // Debounce: the slider reports every tick while dragged; rebuild once the
   // value has been stable for a moment instead of once per tick.
   const LONG change_tick = InterlockedCompareExchange(&s_apply_change_tick, 0, 0);
   if (change_tick != 0 && (LONG)GetTickCount() - change_tick < 350)
      return;

   void* self = s_view_self;
   const float scale = s_view_scale;
   const LONG src_w = InterlockedCompareExchange(&s_view_src_w, 0, 0);
   const LONG src_h = InterlockedCompareExchange(&s_view_src_h, 0, 0);
   if (self == nullptr || s_view_size_original == nullptr || src_w <= 16 || src_h <= 16)
   {
      InterlockedExchange(&s_apply_pending, 0);
      return;
   }
   if (fabsf(scale - s_applied_scale) < 0.0005f)
   {
      InterlockedExchange(&s_apply_pending, 0); // the graph already matches the slider
      return;
   }

   // The apply wants the *window* size: the engine calls the view size function
   // (0x14029B970, hooked) on its way in, and that hook applies the scale. Handing
   // it an already scaled size scaled twice (1503x845 -> 882x496 with scale 0.587)
   // and left the published view size and the rebuilt resources disagreeing.
   ViewSizeArg want;
   want.width = (uint32_t)src_w;
   want.height = (uint32_t)src_h;
   want.flag = (uint32_t)InterlockedCompareExchange(&s_view_flag, 0, 0);
   want.pad = 0;
   const uint32_t want_graph_w = (uint32_t)((float)src_w * scale + 0.5f);
   const uint32_t want_graph_h = (uint32_t)((float)src_h * scale + 0.5f);
   // Replay the engine's own "apply view resolution" entry point (0x14028B110), the
   // one the window size layer calls at startup (both boot applies came from
   // exe+28B26E, inside it). Calling the composer apply (vtable+0x60) directly is
   // not enough: that function only rebuilds the composer, while 0x14028B110 also
   // clears the dirty bit at [composer+0x58], writes the size into the TLS context
   // ([[TLS+0x2C0]+0x19850]+4/+8 plus the letterbox ratio at +0x14/+0x18), re-creates
   // the two 0xA0 objects at [resource+0x80]+0x698/+0x6A0 and the 0x150 one behind
   // them, and then drives the window/swapchain resize. Skipping that bookkeeping
   // made the engine quit silently one frame after the rebuild, with no access
   // violation and no WER event.
   typedef void* (__fastcall* ApplyViewResFn)(const ViewSizeArg* size);
   ApplyViewResFn apply_view_res = (ApplyViewResFn)((char*)GetModuleHandleW(nullptr) +
      (__int64)(0x14028B110ull - 0x140000000ull));
   InterlockedExchange(&g_graph_width, (LONG)want_graph_w);
   InterlockedExchange(&g_graph_height, (LONG)want_graph_h);
   // Snapshot the live view for the log. 0x14028B110 publishes a *new* view into
   // [G+0x50] and wires its +0x120 to a freshly allocated 0x750 mirror itself, so
   // nothing has to be restored here. An earlier build copied the *old* view's
   // +0x120 over instead - the engine then freed that mirror along with the old
   // view and the next user of the slot jumped through a recycled vtable
   // (fault at exe+0x17851E0, from the view destructor at exe+0x33359F).
   void* G = *(void**)((char*)GetModuleHandleW(nullptr) + (__int64)(0x141ECFE40ull - 0x140000000ull));
   void* old_view = (G != nullptr) ? *(void**)((char*)G + 0x50) : nullptr;
   void* old_v120 = (old_view != nullptr) ? *(void**)((char*)old_view + 0x120) : nullptr;
   void* old_v128 = (old_view != nullptr) ? *(void**)((char*)old_view + 0x128) : nullptr;
   apply_view_res(&want); // the engine's own "apply view resolution", start to finish
   // Record what the engine published: a view object in [G+0x50] and, if the
   // replay behaved like startup, a new 0x750 mirror in view+0x120 (the per frame
   // camera mirror the render worker fills).
   if (G != nullptr)
   {
      void* g18 = *(void**)((char*)G + 0x18);
      void* view = *(void**)((char*)G + 0x50);
      void* mirror = (g18 != nullptr) ? *(void**)((char*)g18 + 0x10) : nullptr;
      void* new_v120 = (view != nullptr) ? *(void**)((char*)view + 0x120) : nullptr;
      void* new_v128 = (view != nullptr) ? *(void**)((char*)view + 0x128) : nullptr;
      void* wire = (old_v120 != nullptr) ? old_v120 : mirror;
      DiagLogF("WIRED: old_view=%p old_v120=%p old_v128=%p -> view=%p new_v120=%p new_v128=%p g18=%p mirror=%p (leaving the engine's own wiring alone)",
         old_view, old_v120, old_v128, view, new_v120, new_v128, g18, mirror);
      (void)wire; // kept for the log only: see below
   }
   s_applied_scale = scale;
   InterlockedExchange(&s_apply_pending, 0);
   InterlockedExchange(&s_post_replay_frames, 60);
   InterlockedExchange(&s_sr_reset_pending, 1); // stale SR history would smear a frame
   InterlockedExchange(&s_sr_recreate_pending, 1); // DLSS/FSR state is tied to the old size
   // Run a few frames of pure engine rendering while everything settles: the engine
   // side has just swapped every post chain resource, and our SR paths would see the
   // new sizes mid-transition (DLSS/FSR would also re-create their feature in the
   // middle of a frame). Suspending SR isolates engine side crashes from ours.
   InterlockedExchange(&s_sr_cooldown_frames, 4);

   char apply_buffer[192];
   sprintf_s(apply_buffer, "[Luma] SR: graph rebuilt in place: %ux%u (asked %ux%u, scale %.4f, engine thread %ld, present thread %ld, SR off for 4 frames)",
      (unsigned)want_graph_w, (unsigned)want_graph_h, (unsigned)want.width, (unsigned)want.height, (double)scale,
      (long)InterlockedCompareExchange(&s_view_thread_id, 0, 0), (long)GetCurrentThreadId());
   reshade::log::message(reshade::log::level::info, apply_buffer);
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
         s_applied_scale = value; // the graph on disk matches this at boot
         fclose(file);
         break;
      }
      fclose(file);
   }
   // Opt-in switch for the experimental in place rebuild (see the comment at
   // s_live_apply_enabled). Absent or zero keeps the shipped restart-only semantics.
   {
      FILE* file = nullptr;
      if (fopen_s(&file, "live_apply.txt", "r") == 0 && file != nullptr)
      {
         int value = 0;
         if (fscanf_s(file, "%d", &value) == 1)
            s_live_apply_enabled = (value != 0);
         fclose(file);
      }
   }

   {
      // DEV: the slider kept re-applying on its own (a held RDP mouse button drags
      // it while the value is re-seeded), which turns a bisection into an
      // oscillation. "panel_off.txt" mutes it; "live_target.txt" drives instead.
      FILE* file = nullptr;
      if (fopen_s(&file, "panel_off.txt", "r") == 0 && file != nullptr)
      {
         s_panel_slider_off = true;
         fclose(file);
      }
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
// ---------------------------------------------------------------------------
// 30 task 3.1: who drives the composer's "apply view resolution" (0x14028E3A0)
// at startup? The live replay rebuilds every resource but leaves the per frame
// view state slot ([0x141ECFE40]+0x50 -> +0x120) unwired, and a worker thread
// null dereferences it one frame later. The wiring presumably lives in the
// startup caller's continuation, so record the first few return addresses
// (the engine calls this twice at boot, two different sizes). Also goes to
// ReShade.log so a release run could answer the same question if ever needed.
// ---------------------------------------------------------------------------
typedef void* (__fastcall* ComposerApplyFn)(void* self, const ViewSizeArg* size);
static ComposerApplyFn s_composer_apply_original = nullptr;
static volatile LONG s_composer_apply_calls = 0;

static void* __fastcall ComposerApplyDetour(void* self, const ViewSizeArg* size)
{
   const LONG index = InterlockedIncrement(&s_composer_apply_calls);
   if (index <= 4)
   {
      const uintptr_t caller = (uintptr_t)_ReturnAddress();
      const uintptr_t base = (uintptr_t)GetModuleHandleW(nullptr);
      const unsigned w = size ? (unsigned)size->width : 0u;
      const unsigned h = size ? (unsigned)size->height : 0u;
      char buffer[160];
      sprintf_s(buffer, "[Luma] SR: composer apply #%ld self=%p size=%ux%u caller=exe+%llX",
         (long)index, self, w, h, (unsigned long long)(caller - base));
      DiagLogF("APPLY: #%ld self=%p size=%ux%u caller=exe+%llX", (long)index, self, w, h,
         (unsigned long long)(caller - base));
      reshade::log::message(reshade::log::level::info, buffer);
   }
   return s_composer_apply_original(self, size);
}

static void InstallComposerApplyHook()
{
   HMODULE exe = GetModuleHandleW(nullptr);
   void* target = (char*)exe + (__int64)(0x14028E3A0ull - 0x140000000ull);
   const MH_STATUS created = MH_CreateHook(target, (void*)&ComposerApplyDetour, (void**)&s_composer_apply_original);
   if (created != MH_OK || MH_EnableHook(target) != MH_OK)
   {
      DiagLogF("APPLY: hook at %p failed (%d), leaving the engine untouched", target, (int)created);
      s_composer_apply_original = nullptr;
      return;
   }
   DiagLogF("APPLY: hook at %p installed", target);
}

// Dev convenience: drive the live rebuild from a file instead of the panel slider,
// so a crash bisection does not need a human dragging anything. "live_target.txt"
// (next to the exe) holds the scale to switch to; it fires once, at frame 200.
static void MaybeAutoApplyFromFile()
{
   static LONG s_frames = 0;
   static bool s_done = false;
   if (s_done)
      return;
   if (InterlockedIncrement(&s_frames) != 200)
      return;
   s_done = true;
   FILE* file = nullptr;
   if (fopen_s(&file, "live_target.txt", "r") != 0 || file == nullptr)
      return;
   float target = 0.0f;
   if (fscanf_s(file, "%f", &target) == 1 && target > 0.05f && target < 1.0f)
   {
      s_view_scale = target;
      InterlockedExchange(&s_apply_change_tick, (LONG)GetTickCount() - 1000);
      InterlockedExchange(&s_apply_pending, 1);
      DiagLogF("AUTO: target scale %.4f requested at frame 200", (double)target);
   }
   fclose(file);
}

// The exits around a live replay are silent (no VEH record), so the only way to
// learn how far the process got is a short breadcrumb trail: one line per present
// for the first 60 frames after a replay, with the view slots the workers use.
static void LogPostReplay()
{
   const LONG left = InterlockedCompareExchange(&s_post_replay_frames, 0, 0);
   if (left <= 0)
      return;
   const LONG n = 60 - left;
   InterlockedDecrement(&s_post_replay_frames);
   if (n >= 8 && (n % 10) != 0)
      return;
   void* G = *(void**)((char*)GetModuleHandleW(nullptr) + (__int64)(0x141ECFE40ull - 0x140000000ull));
   void* view = (G != nullptr) ? *(void**)((char*)G + 0x50) : nullptr;
   void* v120 = (view != nullptr) ? *(void**)((char*)view + 0x120) : nullptr;
   void* v128 = (view != nullptr) ? *(void**)((char*)view + 0x128) : nullptr;
   void* vt = (view != nullptr) ? *(void**)view : nullptr;
   unsigned w = 0, h = 0;
   float fov = 0.0f, aspect = 0.0f, nearp = 0.0f, farp = 0.0f;
   if (v120 != nullptr)
   {
      struct MirrorTail { float a, b, c, d, e, f; } tail = {};
      memcpy(&tail, (char*)v120 + 0x6C4, sizeof(tail));
      fov = tail.a; aspect = tail.b; nearp = tail.d; farp = tail.e;
   }
   w = (unsigned)InterlockedCompareExchange(&g_graph_width, 0, 0);
   h = (unsigned)InterlockedCompareExchange(&g_graph_height, 0, 0);
   DiagLogF("POST: +%ld view=%p vt=%p v120=%p v128=%p graph=%ux%u fov=%.4f aspect=%.4f nf=%.3f/%.1f",
      (long)n, view, vt, v120, v128, w, h, (double)fov, (double)aspect, (double)nearp, (double)farp);
}

// ---------------------------------------------------------------------------
// 30 task 3.4 criterion: is the per frame view state slot a per frame value
// (transient -> the replay merely races the worker thread) or a startup
// constant (a missing wiring step)? Read it from the present thread instead of
// hooking the crashing per frame function (0x14029CDF0, TLS based, unknown
// signature - not worth the risk). Logs on every change plus a slow heartbeat.
// ---------------------------------------------------------------------------
static bool VsReadable(const void* p)
{
   if (p == nullptr)
      return false;
   MEMORY_BASIC_INFORMATION info = {};
   return VirtualQuery(p, &info, sizeof(info)) == sizeof(info) && info.State == MEM_COMMIT &&
      (info.Protect & (PAGE_READONLY | PAGE_READWRITE | PAGE_EXECUTE_READ | PAGE_EXECUTE_READWRITE)) != 0;
}

// Logs the engine's view state wiring: G = *(0x141ECFE40), view = [G+0x50] (what
// the composer apply publishes), the mirror view = [[G+0x18]+0x10] (allocated by
// the G+0x18 holder ctor and by the resource rebuild as three 0x750 objects).
// The per frame function reads [view+0x120] and expects it to be that mirror;
// after a live replay it is null and workers crash. Normal runs should show
// v120 == mirror, which is the invariant the replay has to restore.
static void LogViewStateSlot()
{
   static LONG s_vs_frame = 0;
   static void* s_vs_last_view = (void*)(uintptr_t)1;
   static void* s_vs_last_v120 = (void*)(uintptr_t)1;
   static void* s_vs_last_mirror = (void*)(uintptr_t)1;
   static LONG s_vs_log_left = 80;
   const LONG frame = InterlockedIncrement(&s_vs_frame);
   if (s_vs_log_left <= 0)
      return;
   void* G = *(void**)((char*)GetModuleHandleW(nullptr) + (__int64)(0x141ECFE40ull - 0x140000000ull));
   void* view = nullptr;
   void* view_vt = nullptr;
   void* v120 = nullptr;
   void* g18 = nullptr;
   void* mirror = nullptr;
   if (VsReadable(G))
   {
      view = *(void**)((char*)G + 0x50);
      g18 = *(void**)((char*)G + 0x18);
   }
   if (VsReadable(view))
   {
      view_vt = *(void**)view;
      v120 = *(void**)((char*)view + 0x120);
   }
   if (VsReadable(g18))
      mirror = *(void**)((char*)g18 + 0x10);
   if (view != s_vs_last_view || v120 != s_vs_last_v120 || mirror != s_vs_last_mirror || (frame % 900) == 0)
   {
      --s_vs_log_left;
      DiagLogF("VSLOT: frame=%ld G=%p view=%p vt=%p v120=%p g18=%p mirror=%p",
         (long)frame, G, view, view_vt, v120, g18, mirror);
      s_vs_last_view = view;
      s_vs_last_v120 = v120;
      s_vs_last_mirror = mirror;
   }
}
#endif // DEVELOPMENT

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

#if DEVELOPMENT || ENABLE_MATJIT_PATCH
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

// Release builds have no pass dump and therefore no draw counter of their own, but the camera
// patch still needs "which draw of this frame am I" to reset the binding table once per frame.
static volatile LONG g_patch_draw_index = 0;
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
// A1 probe bookkeeping, reset for every dumped frame.
static std::set<uint64_t> g_cb_dump_keys;
static int g_cb_dump_count = 0;
static bool g_taa_cb_dumped = false;
// The A1 investigation only needs one clean frame; a single dump also makes the file
// readable without racing the writer (it stays closed afterwards).
static bool g_pass_dump_done = false;

// A constant buffer range that looked interesting while the frame was being recorded and
// has to be read back at the next present (the GPU is idle there, so the Map does not
// stall and cannot wedge the render thread).
struct PendingCbCopy
{
   com_ptr<ID3D11Buffer> buffer;
   UINT first = 0;
   UINT num = 0;
   UINT max_bytes = 0;
   const char* tag = "VCB";
   long draw = 0;
   int slot = 0;
};
static std::vector<PendingCbCopy> g_pending_cb_copies;
static FILE* g_cb_bytes_file = nullptr;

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
   g_cb_dump_keys.clear();
   g_cb_dump_count = 0;
   g_taa_cb_dumped = false;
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
   g_pass_dump_done = true;

   if (g_cb_bytes_file != nullptr)
   {
      fclose(g_cb_bytes_file);
      g_cb_bytes_file = nullptr;
   }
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

static void TrackBigBufferMap(uint64_t handle, void* data, uint64_t offset, uint64_t size);
static void TrackMappedBuffer(uint64_t handle, void* data, uint64_t offset, uint64_t size);
static void PatchSceneCbUpdate(const void* data, uint64_t dest_offset, uint64_t size, uint64_t handle, float dx, float dy);

static bool ProbeUpdateBufferRegion(reshade::api::device* device, const void* data, reshade::api::resource dest, uint64_t dest_offset, uint64_t size)
{
   InterlockedIncrement(&g_cb_update_calls);

#if DEVELOPMENT || ENABLE_MATJIT_PATCH
   // Mode 8, second route: some constant buffers never go through Map at all.
   if (g_matjit_mode == 8 && data != nullptr && dest.handle != 0)
   {
      float dx = 0.0f, dy = 0.0f;
      if (ComputeMatJitDelta(&dx, &dy))
         PatchSceneCbUpdate(data, dest_offset, size, (uint64_t)dest.handle, dx, dy);
   }
#endif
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

#if DEVELOPMENT || ENABLE_MATJIT_PATCH
   // The event hands over size = UINT64_MAX ("whole buffer"), so the real size has to come
   // from the description, otherwise the scan below can never be bounded.
   UINT64 buffer_size = 0;
   if (resource.handle != 0)
   {
      D3D11_BUFFER_DESC desc = {};
      reinterpret_cast<ID3D11Buffer*>(resource.handle)->GetDesc(&desc);
      buffer_size = desc.ByteWidth;
   }
   TrackBigBufferMap(resource.handle, (data != nullptr) ? *data : nullptr, offset, buffer_size);
   // ReShade reports size = UINT64_MAX for "the whole buffer"; the offset is always real.
   uint64_t mapped_size = size;
   if (mapped_size == UINT64_MAX || mapped_size > buffer_size - offset)
      mapped_size = buffer_size - offset;
   TrackMappedBuffer(resource.handle, (data != nullptr) ? *data : nullptr, offset, mapped_size);
#endif
}

// A2 probe: the engine uploads every draw's constants into a big pool with Map(DISCARD),
// so the CPU side is the only place where a "jitter the projection" patch can be applied
// without a GPU readback. These two callbacks only observe; nothing is modified yet.
#if DEVELOPMENT || ENABLE_MATJIT_PATCH
struct BigBufferMap
{
   uint64_t handle = 0;
   void* data = nullptr;
   uint64_t offset = 0;
   uint64_t size = 0;
   int maps = 0;
   bool scanned = false;
};
static BigBufferMap g_big_maps[8];
static int g_big_map_events = 0;
static volatile LONG g_matrix_scan_request = 0;
static volatile LONG g_matrix_scan_done = 0;

// One slot per buffer, always overwritten: a DISCARD map hands out a new pointer every
// time, so keeping the old one would leave a stale address behind and the scan would read
// freed memory. (That is exactly what crashed the first version of this probe.)
static void TrackBigBufferMap(uint64_t handle, void* data, uint64_t offset, uint64_t size)
{
   if (size < (256u << 10) || data == nullptr)
      return;
   for (int i = 0; i < 8; ++i)
   {
      if (g_big_maps[i].handle == handle)
      {
         g_big_maps[i].data = data;
         g_big_maps[i].offset = offset;
         g_big_maps[i].size = size;
         ++g_big_maps[i].maps;
         return;
      }
      if (g_big_maps[i].handle == 0)
      {
         g_big_maps[i].handle = handle;
         g_big_maps[i].data = data;
         g_big_maps[i].offset = offset;
         g_big_maps[i].size = size;
         g_big_maps[i].maps = 1;
         ++g_big_map_events;
         return;
      }
   }
}

// Looks for the "same 64 byte block repeated at a 512 byte stride" pattern: the engine
// writes one identical view/projection matrix in front of every draw of a pass, and b0
// advances by exactly 32 constants per draw, so the matrix shows up as a long run.
static void ScanForRepeatedMatrix(const BigBufferMap& map)
{
   const uint8_t* base = (const uint8_t*)map.data;
   if (base == nullptr || map.size < (2u << 20) || map.size > (32u << 20))
      return;

   FILE* f = nullptr;
   if (fopen_s(&f, "C:\\Users\\da7\\dev\\luma-fw\\Binaries\\matrix_scan.txt", "a") != 0 || f == nullptr)
      return;

   fprintf(f, "BUFFER handle=%llX size=%llu offset=%llu maps=%d\n",
      (unsigned long long)map.handle, (unsigned long long)map.size,
      (unsigned long long)map.offset, map.maps);
   fflush(f); // Keep whatever was found if the scan trips over bad memory.

   const uint64_t stride = 512;
   int runs = 0;
   for (uint64_t p = 0; p + stride + 64 <= map.size && runs < 64; p += 16)
   {
      const float* a = (const float*)(base + p);
      if (a[0] == 0.0f && a[1] == 0.0f && a[2] == 0.0f && a[3] == 0.0f)
         continue;
      if (memcmp(base + p, base + p + stride, 64) != 0)
         continue;

      // Walk forward while the run continues, so one matrix is reported once.
      uint64_t run = 1;
      while (p + (run + 1) * stride + 64 <= map.size &&
         memcmp(base + p, base + p + run * stride, 64) == 0)
         ++run;

      fprintf(f, "RUN off=%llu copies=%llu value=", (unsigned long long)p, (unsigned long long)run);
      for (int i = 0; i < 16; ++i)
         fprintf(f, " % .5f", a[i]);
      fprintf(f, "\n");
      fflush(f);
      ++runs;
      p += run * stride;
   }
   fclose(f);
}
#endif // DEVELOPMENT
// A3 probe: a pixel offset written straight into the CPU copy of the camera matrix.
//
// The engine uploads every draw's b0 into the 4 MB Map(DISCARD) pool once per frame and the
// camera 4x4 sits at a handful of fixed offsets inside it (09-阶段四-A1-矩阵定位.md),
// repeated once per draw at a 512 byte stride. Editing the mapped copy at unmap time is
// free: no readback, no extra draw, no shader change.
//
// Which convention the matrix follows decides whether the offset belongs in the axis row
// (column vector, v_clip = M * v) or the axis column (row vector, v_clip = v * M).
// Binaries/matjit.txt picks one, so a wrong guess costs a file edit instead of a rebuild:
//     <mode> <px_x> <px_y>     0 = off, 1 = column vector, 2 = row vector
struct MatJitRun { uint32_t offset; uint16_t copies; };
static const MatJitRun kMatJitRuns[] = {
   { 0, 38 }, { 19712, 13 }, { 26624, 15 }, { 34560, 19 },
   { 44544, 16 }, { 52992, 141 }, { 125440, 13 }, { 132352, 5 },
};
constexpr int kMatJitRunCount = (int)(sizeof(kMatJitRuns) / sizeof(kMatJitRuns[0]));
constexpr int kMatJitMaxCopies = 141;
constexpr uint32_t kMatJitStride = 512;

// Value written last, per run and copy. A block that still matches it is already patched,
// and patching twice would shift by two pixels.
static float g_matjit_written[64][kMatJitMaxCopies][16];
static LONG g_matjit_cached_mode = 0;

// Five exact zeros plus a unit length w row: the measured signature. It survives a one
// pixel patch of a single axis, so untouched and already patched blocks both pass.
static bool IsCameraMatrix(const float* m)
{
   // Zeros of the measured matrix: indices 1, 4, 6, 9, 13 (not 8 -- that is the x of the
   // forward vector, see the value dump in the trace).
   if (m[1] != 0.0f || m[4] != 0.0f || m[6] != 0.0f || m[9] != 0.0f || m[13] != 0.0f)
      return false;
   const float sx = fabsf(m[0]);
   const float sy = fabsf(m[5]);
   if (sx < 0.2f || sx > 8.0f || sy < 0.2f || sy > 8.0f)
      return false;
   const float len = sqrtf(m[8] * m[8] + m[9] * m[9] + m[10] * m[10]);
   return len > 0.9f && len < 1.1f;
}

// Learned layout for the scene currently loaded: the offsets measured offline do not
// survive a scene change (the pool is packed per draw, so every scene shifts the runs).
constexpr int kMatJitMaxRuns = 64;
static MatJitRun g_matjit_learned[kMatJitMaxRuns];
static int g_matjit_learned_count = 0;

// Mode 3: walk the mapped pool once and record every run of identical camera matrices.
// Expensive (one pass over the pool), so it runs once per mode change and the patch modes
// reuse the result.
// Some passes store the matrix transposed (measured: every 256 bytes inside the same 512
// byte block, see the MATJIT proj lines in the trace). Both orientations are the same
// camera, so the patch works on a normalised copy and writes back in the original layout.
static bool NormaliseCameraMatrix(const float* m, float* out, bool* was_transposed)
{
   if (IsCameraMatrix(m))
   {
      memcpy(out, m, 64);
      *was_transposed = false;
      return true;
   }

   float t[16];
   for (int r = 0; r < 4; ++r)
      for (int c = 0; c < 4; ++c)
         t[r * 4 + c] = m[c * 4 + r];
   if (IsCameraMatrix(t))
   {
      memcpy(out, t, 64);
      *was_transposed = true;
      return true;
   }
   return false;
}

static void LearnCameraMatrixRuns(void* base, uint64_t size)
{
   g_matjit_learned_count = 0;
   DiagLogF("MATJIT learn start size=%llu", (unsigned long long)size);
   const uint8_t* bytes = (const uint8_t*)base;
   for (uint64_t off = 0; off + 64 <= size && g_matjit_learned_count < kMatJitMaxRuns; off += 16)
   {
      const float* m = (const float*)(bytes + off);
      float norm[16];
      bool transposed = false;
      if (!NormaliseCameraMatrix(m, norm, &transposed))
         continue;

      uint32_t copies = 1;
      while (copies < 512 && off + (uint64_t)(copies + 1) * kMatJitStride + 64 <= size &&
         memcmp(m, bytes + off + (uint64_t)copies * kMatJitStride, 64) == 0)
         ++copies;

      DiagLogF("MATJIT learned off=%llu copies=%u transposed=%d value=%.5f %.5f %.5f %.5f | %.5f %.5f %.5f %.5f | %.5f %.5f %.5f %.5f | %.5f %.5f %.5f %.5f",
         (unsigned long long)off, copies, (int)transposed,
         norm[0], norm[1], norm[2], norm[3], norm[4], norm[5], norm[6], norm[7],
         norm[8], norm[9], norm[10], norm[11], norm[12], norm[13], norm[14], norm[15]);

      g_matjit_learned[g_matjit_learned_count].offset = (uint32_t)off;
      // The patch table is bounded even when the run is longer: overflowing it corrupted
      // memory and crashed the game while a save was loading.
      g_matjit_learned[g_matjit_learned_count].copies =
         (uint16_t)((copies > (uint32_t)kMatJitMaxCopies) ? kMatJitMaxCopies : copies);
      ++g_matjit_learned_count;
      off += (uint64_t)copies * kMatJitStride;   // continue past the run
      off -= 16;
   }
   // Second sweep: any block that looks like a projection (its two axis scales differ by the
   // 16:9 aspect ratio). Today's scene yields runs above that carry no projection scale at
   // all, so this tells us whether the view/projection pair lives somewhere else entirely.
   int proj_hits = 0;
   int logged = 0;
   for (uint64_t off = 0; off + 64 <= size; off += 16)
   {
      const float* m = (const float*)(bytes + off);
      const float sx = fabsf(m[0]);
      const float sy = fabsf(m[5]);
      if (!(sx > 0.8f && sx < 3.0f && sy > 1.3f && sy < 6.0f))
         continue;
      const float ratio = sy / sx;
      if (ratio < 1.72f || ratio > 1.84f)
         continue;
      ++proj_hits;
      if (logged < 8)
      {
         ++logged;
         DiagLogF("MATJIT proj off=%llu value=%.5f %.5f %.5f %.5f | %.5f %.5f %.5f %.5f | %.5f %.5f %.5f %.5f | %.5f %.5f %.5f %.5f",
            (unsigned long long)off,
            m[0], m[1], m[2], m[3], m[4], m[5], m[6], m[7],
            m[8], m[9], m[10], m[11], m[12], m[13], m[14], m[15]);
      }
   }

   DiagLogF("MATJIT learn done runs=%d proj_hits=%d", g_matjit_learned_count, proj_hits);
}

// Mode 7: no offset table at all. The pool is repacked every frame, so the learned offsets
// go stale within seconds; instead the first megabyte is walked and every camera matrix in
// it is patched in place. The direct mapped cache is what makes that idempotent: a block
// that still holds the value we wrote is skipped, a block the engine rewrote is patched.
constexpr uint32_t kMatJitScanLimit = 1u << 20;
constexpr int kMatJitCacheSlots = 1024;
struct MatJitCacheEntry { uint32_t off; float val[16]; };
static MatJitCacheEntry g_matjit_cache[kMatJitCacheSlots];

static void PatchScanInPlace(void* base, uint64_t size, float dx, float dy)
{
   const uint8_t* bytes = (const uint8_t*)base;
   const uint64_t end = (size < kMatJitScanLimit) ? size : kMatJitScanLimit;
   int found = 0;
   int patched = 0;
   for (uint64_t off = 0; off + 64 <= end; off += 16)
   {
      float* m = (float*)(bytes + off);
      if (m[1] != 0.0f || m[4] != 0.0f || m[6] != 0.0f)   // holds for both orientations
         continue;

      MatJitCacheEntry* slot = &g_matjit_cache[(off >> 4) & (kMatJitCacheSlots - 1)];
      if (slot->off == (uint32_t)off && memcmp(m, slot->val, 64) == 0)
         continue;                                        // already patched

      float norm[16];
      bool transposed = false;
      if (!NormaliseCameraMatrix(m, norm, &transposed))
         continue;
      ++found;

      float out[16];
      memcpy(out, norm, 64);
      out[0] += dx * norm[12]; out[1] += dx * norm[13]; out[2] += dx * norm[14]; out[3] += dx * norm[15];
      out[4] += dy * norm[12]; out[5] += dy * norm[13]; out[6] += dy * norm[14]; out[7] += dy * norm[15];
      if (transposed)
      {
         float back[16];
         for (int r = 0; r < 4; ++r)
            for (int c = 0; c < 4; ++c)
               back[r * 4 + c] = out[c * 4 + r];
         memcpy(out, back, 64);
      }
      memcpy(m, out, 64);
      slot->off = (uint32_t)off;
      memcpy(slot->val, out, 64);
      ++patched;
   }

   static int s_log_tick = 0;
   if ((++s_log_tick % 200) == 0)
      DiagLogF("MATJIT scan res=%ux%u limit=%llu found=%d patched=%d", (unsigned int)g_graph_width,
         (unsigned int)g_graph_height, (unsigned long long)end, found, patched);
}

static int PatchSceneCbBinding(void* base, uint64_t region_offset, uint64_t region_size, uint64_t handle, float dx, float dy);

static void ApplyCameraMatrixJitter(void* base, uint64_t size, uint64_t handle)
{
   const LONG mode = g_matjit_mode;
   if (mode == 0 || base == nullptr)
      return;

   // A learn run and a patch run must not overlap in the same buffer pass.
   if (mode != g_matjit_cached_mode)
   {
      memset(g_matjit_written, 0, sizeof(g_matjit_written));
      g_matjit_cached_mode = mode;
      if (mode == 3)
      {
         LearnCameraMatrixRuns(base, size);
         return;
      }
   }
   if (mode == 3)
      return;

   const unsigned int w = (g_graph_width > 0) ? (unsigned int)g_graph_width : 0;
   const unsigned int h = (g_graph_height > 0) ? (unsigned int)g_graph_height : 0;
   if (w == 0 || h == 0)
      return;

   // One pixel in clip space: the viewport maps [-1,1] onto w pixels.
   const float dx = 2.0f * g_matjit_px[0] / (float)w;
   const float dy = 2.0f * g_matjit_px[1] / (float)h;

   if (mode == 7)
   {
      PatchScanInPlace(base, size, dx, dy);
      return;
   }

   // Modes 8/9/10/13/15/16 are driven from ProbeUnmapBufferRegion or WrapRebindDraw, which know
   // the exact (handle, first) the scene VS binds; the blind pool scan must stay out of their
   // way or it patches hundreds of unrelated matrices on every unmap of every big buffer.
   if (mode == 8 || mode == 9 || mode == 10 || mode == 13 || mode == 15 || mode == 16 ||
      mode == 17 || mode == 18 || mode == 19 || mode == 20 || mode == 21 || mode == 22 ||
      mode == 23 || mode == 24 || mode == 25 || mode == 26 || mode == 27 || mode == 28 ||
      mode == 29 || mode == 30 || mode == 31 || mode == 32 || mode == 33 || mode == 34 ||
      mode == 35 || mode == 36 || mode == 37 || mode == 38 || mode == 40)
      return;

   // Prefer the layout learned for the scene that is actually loaded; the offline table is
   // only a fallback for when nothing has been learned yet.
   const MatJitRun* runs = (g_matjit_learned_count > 0) ? g_matjit_learned : kMatJitRuns;
   int run_count = (g_matjit_learned_count > 0) ? g_matjit_learned_count : kMatJitRunCount;

   // Mode 4: only the biggest run, i.e. the one the main scene draws share. Patching every
   // learned run at once also hits shadow/reflection cameras, which hides the answer.
   int first_run = 0;
   if (mode == 4)
   {
      int best = 0;
      for (int r = 1; r < run_count; ++r)
         if (runs[r].copies > runs[best].copies)
            best = r;
      first_run = best;
      run_count = best + 1;
   }

   int found = 0;
   int patched = 0;
   for (int r = first_run; r < run_count; ++r)
   {
      const uint64_t run_base = runs[r].offset;
      int copies = runs[r].copies;
      if (copies > kMatJitMaxCopies)
         copies = kMatJitMaxCopies;
      if (run_base + (uint64_t)copies * kMatJitStride + 64 > size)
         continue;

      for (int c = 0; c < copies; ++c)
      {
         float* m = (float*)((uint8_t*)base + run_base + (uint64_t)c * kMatJitStride);
         float* written = g_matjit_written[r][c];
         if (memcmp(m, written, 64) == 0)
            continue;                // this block is already patched for this frame
         float norm[16];
         bool transposed = false;
         if (!NormaliseCameraMatrix(m, norm, &transposed))
            continue;
         ++found;

         float out[16];
         memcpy(out, norm, 64);
         // Modes 5/6 split the two orientations apart: only one of them drives the scene
         // vertex transform, the other one is a copy some later pass reads back.
         if ((mode == 5 && !transposed) || (mode == 6 && transposed))
            continue;

         if (mode != 2)
         {
            // v_clip = M * v: x is row 0, w is row 3.
            out[0] += dx * norm[12]; out[1] += dx * norm[13]; out[2] += dx * norm[14]; out[3] += dx * norm[15];
            out[4] += dy * norm[12]; out[5] += dy * norm[13]; out[6] += dy * norm[14]; out[7] += dy * norm[15];
         }
         else
         {
            // v_clip = v * M: x is column 0, w is column 3.
            out[0] += dx * norm[3]; out[4] += dx * norm[7]; out[8] += dx * norm[11]; out[12] += dx * norm[15];
            out[1] += dy * norm[3]; out[5] += dy * norm[7]; out[9] += dy * norm[11]; out[13] += dy * norm[15];
         }

         if (transposed)
         {
            float back[16];
            for (int r = 0; r < 4; ++r)
               for (int c = 0; c < 4; ++c)
                  back[r * 4 + c] = out[c * 4 + r];
            memcpy(out, back, 64);
         }
         memcpy(written, out, 64);
         memcpy(m, out, 64);
         ++patched;
      }
   }

   static int s_log_tick = 0;
   if ((++s_log_tick % 5000) == 0)
      DiagLogF("MATJIT mode=%ld px=%.3f %.3f res=%ux%u runs=%d found=%d patched=%d", (long)mode,
         g_matjit_px[0], g_matjit_px[1], w, h, run_count, found, patched);
}

// Mode 8: patch exactly the block the scene VS binds.
//
// Mode 7 patched every camera matrix it could find in the pool (up to 850 blocks per unmap)
// and the picture did not move, so the copies we were editing are not what the GPU reads.
// The draw hook is the only place that knows the truth: it sees the bound ID3D11Buffer* and
// the first constant, so first*16 is the byte offset the GPU will fetch. Patching there
// removes the guessing (and the per-frame layout instability) completely.
struct SceneCbBinding
{
   uint64_t handle = 0;
   uint32_t first = 0;
   uint32_t num = 0;
   int state = 0;              // 0 = nothing logged yet, 1 = hit logged, 2 = miss logged
   bool mapseen = false;       // the unmap hook ever handed us this buffer
   LONG patched_frame = -1;    // frame the shift was written in, so a repeat map is free
   uint8_t block[256] = {};    // mode 13: the bound constants, copied and shifted on our side
   bool captured = false;
   int main_pass = 0;          // mode 22: this block feeds the dominant scene render target
   int slot = 0;               // mode 25: which VS constant slot the draw bound it in
   uint64_t rt0 = 0;           // mode 25: first render target of that draw, i.e. its pass
   uint32_t cam_off = 0;       // mode 33/34: absolute offset of the camera found in this block
   int cam_found = 0;          // 0 = not searched yet this frame, 1 = camera here, 2 = none
   void* rebind_cb = nullptr;  // mode 13/16: our own constant buffer holding that copy
   uint32_t rebind_num = 0;    // mode 13/16: constant count currently uploaded in rebind_cb
   bool block_dirty = false;   // mode 13/16: copy changed, needs an upload on the right context
   float value[16] = {};       // what we wrote last, so a second patch does not double shift
   uint8_t p40_view = 0;       // mode 40: this window holds the TAA view matrix (cb 4..19)
   uint8_t p40_vp = 0;         // mode 40: this window holds the TAA view projection (cb 60..75)
   LONG p40_frame = -1;        // mode 40: frame the window was scored in, so it is scored once
};
// Was 512. Every run so far sat exactly at the cap, so "how many blocks does a frame really
// bind" was never measured: if the scene pass binds more than this, the camera blocks are
// dropped by the dedupe and the table fills up with object transforms instead - which is
// exactly the symptom A9 hit (512 binds, 0 of them a camera).
constexpr int kSceneBindMax = 2048;
static SceneCbBinding g_scene_binds[kSceneBindMax];
static int g_scene_bind_count = 0;
static LONG g_bind_dropped = 0;   // learns the table could not hold, to size kSceneBindMax
// The b0 query is issued from the draw hook, and this engine reaches that hook from several
// threads at once (measured in A8: four distinct thread ids inside one run, and the unmap hook
// runs on a different set). A single cached context is a use after free in that world: the
// thread that sees a different context next resets the com_ptr, and release drops the object
// while another thread is still calling through it. The symptom is exactly what A7 chased -
// an access violation reading address 0 inside this addon, from a thread that is in the middle
// of a query. One cache per thread is also all the caching this needs.
struct SceneBindContext
{
   ID3D11DeviceContext* ctx = nullptr;
   com_ptr<ID3D11DeviceContext1> ctx1;
};
static thread_local SceneBindContext g_scene_bind_ctx;

static bool IsPooledHandle(uint64_t handle)
{
   for (int i = 0; i < 8; ++i)
      if (g_big_maps[i].handle == handle)
         return true;
   return false;
}

// Every mapped buffer, not just the eight big pools: the scene VS b0 is a per pass buffer
// whose handle never shows up in g_big_maps (measured, see MATJIT bind ... pooled=0), and the
// only way to reach its bytes is the pointer the engine got from Map.
constexpr int kMappedMax = 64;
struct MappedBuffer
{
   uint64_t handle = 0;
   void* data = nullptr;    // points at the start of the mapped region, not the buffer
   uint64_t offset = 0;     // where that region starts inside the buffer
   uint64_t size = 0;       // region length in bytes
};
static MappedBuffer g_mapped[kMappedMax];
static LONG g_bind_unmap_events = 0;
static LONG g_bind_patch_count = 0;   // blocks actually written, to see the per unmap ratio

// Once every bind of a pool is stamped for the frame, the remaining ~9k maps of that pool
// in the same frame have nothing to do; this keeps the hook out of the 8 MB buffer entirely.
struct BindHandleProgress { uint64_t handle = 0; LONG frame = -1; int total = 0; int written = 0; };
static BindHandleProgress g_bind_progress[8];

// The engine maps these pools per draw, not once per frame (measured: ~10k unmaps of a bind
// handle per frame), so the offset a bind points at is usually outside the mapped region.
// Patching only what the region covers turns 512 offset probes per unmap into one compare.
static void TrackMappedBuffer(uint64_t handle, void* data, uint64_t offset, uint64_t size)
{
   if (handle == 0 || size == 0)
      return;
   int free_slot = -1;
   for (int i = 0; i < kMappedMax; ++i)
   {
      if (g_mapped[i].handle == handle)
      {
         g_mapped[i].data = data;
         g_mapped[i].offset = offset;
         g_mapped[i].size = size;
         return;
      }
      if (g_mapped[i].handle == 0 && free_slot < 0)
         free_slot = i;
   }
   // Table full: recycle the slot with the oldest (smallest) size. A DISCARD map always
   // brings a fresh pointer so a stale entry can only cost us one frame.
   int slot = free_slot;
   if (slot < 0)
   {
      slot = 0;
      for (int i = 1; i < kMappedMax; ++i)
         if (g_mapped[i].size < g_mapped[slot].size)
            slot = i;
   }
   g_mapped[slot].handle = handle;
   g_mapped[slot].data = data;
   g_mapped[slot].offset = offset;
   g_mapped[slot].size = size;
}

// The per draw question "what does this draw bind as VS b0?" costs ~5 us to ask and is
// dominated by RSGetViewports (measured: mode 8 minus the viewport query is 13.6 ms instead
// of 37 ms). The answer is a property of the draw index, not of the frame: draw order is
// stable inside a scene (measured 4874 vs 4876 draws), and so is what each index binds. So it
// is learned by one full sweep and then only refreshed one slice at a time; in between, the
// draw hook does nothing at all. That was 25 ms of the 57 ms frame.
struct SceneDrawPlan
{
   uint64_t handle = 0;     // VS b0 this draw binds; 0 = it binds none
   uint64_t rt0 = 0;        // first render target, i.e. which pass this draw feeds
   uint32_t first = 0;
   uint32_t num = 0;
   uint8_t valid = 0;       // a sweep has filled this slot
   uint8_t scene = 0;       // the viewport was the frame graph size
   uint8_t has_dsv = 0;
   uint8_t with_b0 = 0;     // scene && handle != 0, so the hook needs no branch
};
constexpr int kScenePlanMax = 16384;         // ~4900 draws in a scene, ~6500 in a transition
constexpr int kScenePlanSlices = 32;         // a refresh covers the table in 32 slices
constexpr int kScenePlanRefreshPeriod = 128; // ... and one slice runs every 128 frames
constexpr int kScenePlanSliceWidth = kScenePlanMax / kScenePlanSlices;
static SceneDrawPlan g_scene_plan[kScenePlanMax];
static volatile LONG g_scene_plan_invalid = 1;   // 1 = re-sweep from scratch
static volatile LONG g_scene_plan_sweep = 0;     // 1 = the current frame is a full sweep
static LONG g_scene_plan_draws = 0;              // draws the last full sweep counted

// Appends one (handle, first) to the patch list unless it is already known.
static void AddSceneCbBinding(uint64_t handle, uint32_t first, uint32_t num, float vp_w, float vp_h,
   int slot = 0, uint64_t rt0 = 0)
{
   const int count = g_scene_bind_count;
   if (count >= kSceneBindMax)
   {
      ++g_bind_dropped;
      return;
   }
   for (int i = 0; i < count; ++i)
      if (g_scene_binds[i].handle == handle && g_scene_binds[i].first == first &&
         g_scene_binds[i].slot == slot)
         return;

   SceneCbBinding& bind = g_scene_binds[count];
   bind.handle = handle;
   bind.first = first;
   bind.num = num;
   bind.slot = slot;
   bind.rt0 = rt0;
   bind.state = 0;
   bind.patched_frame = -1;
   bind.main_pass = 0;
   bind.captured = false;
   bind.block_dirty = false;
   bind.cam_found = 0;
   bind.cam_off = 0;
   memset(bind.value, 0, sizeof(bind.value));
   // Published last: the unmap hook walks this table while the draw hook grows it, and a slot
   // that is visible before it is filled hands the patch path a stale (first).
   g_scene_bind_count = count + 1;
   if (DiagBindLogWanted())
   {
      DiagLogF("MATJIT bind handle=%llX first=%u num=%u off=%llu pooled=%d vp=%.0fx%.0f",
         (unsigned long long)handle, first, num, (unsigned long long)first * 16ull,
         (int)IsPooledHandle(handle), vp_w, vp_h);
   }
}

static void ResetScenePlan()
{
   g_scene_bind_count = 0;
   g_bind_patch_count = 0;
   memset(g_bind_progress, 0, sizeof(g_bind_progress));
   for (int i = 0; i < kScenePlanMax; ++i)
      g_scene_plan[i].valid = 0;
}

// Fills one plan slot: the viewport gate, the bound b0, and the render target the draw
// writes. Only the draws the sweep picked this frame reach it.
static void LearnSceneDrawPlan(ID3D11DeviceContext* ctx, LONG frame_draw_index)
{
   if (frame_draw_index < 0 || frame_draw_index >= kScenePlanMax)
      return;

   SceneDrawPlan& plan = g_scene_plan[frame_draw_index];
   plan.valid = 1;
   plan.scene = 0;
   plan.with_b0 = 0;
   plan.handle = 0;
   plan.first = 0;
   plan.num = 0;
   plan.rt0 = 0;
   plan.has_dsv = 0;
   if (g_graph_width <= 0 || g_graph_height <= 0)
      return;

   UINT vp_count = 1;
   D3D11_VIEWPORT vp = {};
   ctx->RSGetViewports(&vp_count, &vp);
   if (vp_count != 1 ||
      (unsigned int)vp.Width != (unsigned int)g_graph_width ||
      (unsigned int)vp.Height != (unsigned int)g_graph_height)
      return;
   plan.scene = 1;

   if (g_scene_bind_ctx.ctx != ctx)
   {
      g_scene_bind_ctx.ctx1.reset();
      ctx->QueryInterface(&g_scene_bind_ctx.ctx1);
      g_scene_bind_ctx.ctx = ctx;
   }
   if (g_scene_bind_ctx.ctx1.get() == nullptr)
      return;

   ID3D11Buffer* cb = nullptr;
   UINT first = 0;
   UINT num = 0;
   g_scene_bind_ctx.ctx1->VSGetConstantBuffers1(0, 1, &cb, &first, &num);
   if (cb == nullptr || num == 0)
      return;
   plan.handle = (uint64_t)(uintptr_t)cb;
   cb->Release();
   plan.first = first;
   plan.num = num;
   plan.with_b0 = 1;

   com_ptr<ID3D11RenderTargetView> rtv;
   com_ptr<ID3D11DepthStencilView> dsv;
   ctx->OMGetRenderTargets(1, &rtv, &dsv);
   plan.has_dsv = (dsv.get() != nullptr) ? 1 : 0;
   if (rtv.get() != nullptr)
   {
      com_ptr<ID3D11Resource> res;
      rtv->GetResource(&res);
      plan.rt0 = (uint64_t)(uintptr_t)res.get();
   }
   AddSceneCbBinding(plan.handle, plan.first, plan.num, vp.Width, vp.Height);
}

// Mode 24: the exact per draw query, used on the frame the block is patched in. This is what
// A4 did and it is the only configuration that ever moved the picture; the plan table cannot
// replace it because the same draw index does not bind the same block from one frame to the next.
constexpr int kBlkClassMax = 2048;
struct BlkClass
{
   uint64_t handle;
   uint32_t first;
   int32_t verdict;            // 0 = not classified yet, 1 = scene pass camera, -1 = ignore
};
static BlkClass g_blk_class[kBlkClassMax];
static LONG g_blk_class_frame[kBlkClassMax];   // frame the verdict was already applied in

static void ClearBlkClass()
{
   memset(g_blk_class, 0, sizeof(g_blk_class));
   memset(g_blk_class_frame, 0, sizeof(g_blk_class_frame));
}

static void LearnExactCbBindingNocache(ID3D11DeviceContext* ctx)
{
   if (g_graph_width <= 0 || g_graph_height <= 0)
      return;

   if (g_scene_bind_ctx.ctx != ctx)
   {
      g_scene_bind_ctx.ctx1.reset();
      ctx->QueryInterface(&g_scene_bind_ctx.ctx1);
      g_scene_bind_ctx.ctx = ctx;
   }
   if (g_scene_bind_ctx.ctx1.get() == nullptr)
      return;

   UINT vp_count = 1;
   D3D11_VIEWPORT vp = {};
   ctx->RSGetViewports(&vp_count, &vp);
   if (vp_count != 1 ||
      (unsigned int)vp.Width != (unsigned int)g_graph_width ||
      (unsigned int)vp.Height != (unsigned int)g_graph_height)
      return;

   ID3D11Buffer* cb = nullptr;
   UINT first = 0;
   UINT num = 0;
   g_scene_bind_ctx.ctx1->VSGetConstantBuffers1(0, 1, &cb, &first, &num);
   if (cb == nullptr || num == 0)
      return;
   cb->Release();
   AddSceneCbBinding((uint64_t)(uintptr_t)cb, first, num, vp.Width, vp.Height);
}

// Mode 25: "the camera is VS b0" has been an assumption since A4, and A9 measured a scene
// where only 102 of 1153 scene draws had a camera at b0[0] - and shifting those 102 moved
// nothing. Two explanations are still open: the camera lives in a different slot for this
// scene's passes, or first*16 is not where the camera sits inside the bound window. So ask
// all four vertex slots, remember the pass each bind feeds (rt0), and let the unmap side
// check the whole window instead of just its first 64 bytes.
static void LearnExactCbBindingSlots(ID3D11DeviceContext* ctx)
{
   if (g_graph_width <= 0 || g_graph_height <= 0)
      return;

   if (g_scene_bind_ctx.ctx != ctx)
   {
      g_scene_bind_ctx.ctx1.reset();
      ctx->QueryInterface(&g_scene_bind_ctx.ctx1);
      g_scene_bind_ctx.ctx = ctx;
   }
   if (g_scene_bind_ctx.ctx1.get() == nullptr)
      return;

   UINT vp_count = 1;
   D3D11_VIEWPORT vp = {};
   ctx->RSGetViewports(&vp_count, &vp);
   if (vp_count != 1 ||
      (unsigned int)vp.Width != (unsigned int)g_graph_width ||
      (unsigned int)vp.Height != (unsigned int)g_graph_height)
      return;

   // Eight slots, not four: nothing so far rules out the camera sitting in a slot above 3, and
   // asking for eight in one call costs the same as asking for one.
   ID3D11Buffer* cbs[kSlotProbeMax] = {};
   UINT firsts[kSlotProbeMax] = {};
   UINT nums[kSlotProbeMax] = {};
   g_scene_bind_ctx.ctx1->VSGetConstantBuffers1(0, kSlotProbeMax, cbs, firsts, nums);

   uint64_t rt0 = 0;
   {
      com_ptr<ID3D11RenderTargetView> rtv;
      com_ptr<ID3D11DepthStencilView> dsv;
      ctx->OMGetRenderTargets(1, &rtv, &dsv);
      if (rtv.get() != nullptr)
      {
         com_ptr<ID3D11Resource> res;
         rtv->GetResource(&res);
         rt0 = (uint64_t)(uintptr_t)res.get();
      }
   }

   for (int slot = 0; slot < kSlotProbeMax; ++slot)
   {
      ID3D11Buffer* cb = cbs[slot];
      if (cb == nullptr)
         continue;
      if (nums[slot] != 0 && (g_matjit_slot_filter < 0 || slot == g_matjit_slot_filter))
         AddSceneCbBinding((uint64_t)(uintptr_t)cb, firsts[slot], nums[slot], vp.Width, vp.Height,
            slot, rt0);
      cb->Release();
   }
}

static void LearnExactCbBinding(ID3D11DeviceContext* ctx, LONG frame)
{
   if (g_graph_width <= 0 || g_graph_height <= 0)
      return;

   if (g_scene_bind_ctx.ctx != ctx)
   {
      g_scene_bind_ctx.ctx1.reset();
      ctx->QueryInterface(&g_scene_bind_ctx.ctx1);
      g_scene_bind_ctx.ctx = ctx;
   }
   if (g_scene_bind_ctx.ctx1.get() == nullptr)
      return;

   ID3D11Buffer* cb = nullptr;
   UINT first = 0;
   UINT num = 0;
   g_scene_bind_ctx.ctx1->VSGetConstantBuffers1(0, 1, &cb, &first, &num);
   if (cb == nullptr || num == 0)
      return;
   cb->Release();

   const uint64_t handle = (uint64_t)(uintptr_t)cb;
   uint32_t slot = (uint32_t)(((handle >> 4) ^ (handle >> 13) ^ ((uint64_t)first * 2654435761ull)) %
      (uint64_t)kBlkClassMax);
   for (int probe = 0; probe < 32; ++probe, slot = (slot + 1) % (uint32_t)kBlkClassMax)
   {
      BlkClass& c = g_blk_class[slot];
      if (c.verdict != 0 && c.handle == handle && c.first == first)
      {
         if (c.verdict == 1 && g_blk_class_frame[slot] != frame)
         {
            g_blk_class_frame[slot] = frame;
            AddSceneCbBinding(handle, first, num, (float)g_graph_width, (float)g_graph_height);
         }
         return;
      }
      if (c.verdict == 0)
      {
         UINT vp_count = 1;
         D3D11_VIEWPORT vp = {};
         ctx->RSGetViewports(&vp_count, &vp);
         const bool scene = (vp_count == 1 &&
            (unsigned int)vp.Width == (unsigned int)g_graph_width &&
            (unsigned int)vp.Height == (unsigned int)g_graph_height);
         c.handle = handle;
         c.first = first;
         c.verdict = scene ? 1 : -1;
         if (scene)
         {
            g_blk_class_frame[slot] = frame;
            AddSceneCbBinding(handle, first, num, vp.Width, vp.Height);
         }
         return;
      }
   }
}

// True while this draw index is one the current frame is (re)learning.
static bool ScenePlanWants(LONG frame_draw_index)
{
   if (g_scene_plan_sweep != 0)
      return true;
   const LONG frame = g_pass_frame_id;
   if ((frame % kScenePlanRefreshPeriod) != 0)
      return false;
   const LONG slice = (frame / kScenePlanRefreshPeriod) % kScenePlanSlices;
   const LONG lo = slice * kScenePlanSliceWidth;
   return frame_draw_index >= lo && frame_draw_index < lo + kScenePlanSliceWidth;
}

// Plan report: how many scene draws bind a camera, which render targets they feed, and how
// many distinct blocks carry a depth buffer. The last number is the write budget a narrowed
// patch would have.
static void LogScenePlanStats()
{
   uint64_t rt_seen[8];
   uint64_t blk_handle[kSceneBindMax];
   uint32_t blk_first[kSceneBindMax];
   int rt_n = 0, blk_n = 0;
   int scene = 0, with_b0 = 0, with_rt = 0, b0_dsv = 0, b0_no_dsv = 0;

   for (int i = 0; i < kScenePlanMax; ++i)
   {
      const SceneDrawPlan& plan = g_scene_plan[i];
      if (!plan.valid || !plan.scene)
         continue;
      ++scene;
      if (!plan.with_b0)
         continue;
      ++with_b0;
      if (plan.has_dsv)
         ++b0_dsv;
      else
         ++b0_no_dsv;
      if (plan.rt0 != 0)
      {
         ++with_rt;
         bool known = false;
         for (int k = 0; k < rt_n; ++k)
            if (rt_seen[k] == plan.rt0)
               known = true;
         if (!known && rt_n < 8)
         {
            rt_seen[rt_n] = plan.rt0;
            DiagLogF("MATJIT plan rt[%d]=%llX", rt_n, (unsigned long long)plan.rt0);
            ++rt_n;
         }
      }
      if (plan.has_dsv && blk_n < kSceneBindMax)
      {
         bool known = false;
         for (int k = 0; k < blk_n; ++k)
            if (blk_handle[k] == plan.handle && blk_first[k] == plan.first)
               known = true;
         if (!known)
         {
            blk_handle[blk_n] = plan.handle;
            blk_first[blk_n] = plan.first;
            ++blk_n;
         }
      }
   }
   DiagLogF("MATJIT plan scene=%d b0=%d rt=%d rt_uniq=%d dsv_b0=%d nods_b0=%d dsv_blocks=%d binds=%d draws=%ld",
      scene, with_b0, with_rt, rt_n, b0_dsv, b0_no_dsv, blk_n, g_scene_bind_count,
      (long)g_scene_plan_draws);
}

// Mode 22: which of the bound blocks actually reach the screen. The plan records the render
// target of every scene draw, so the target that appears most often is taken as the colour
// pass and only the blocks that pass binds get shifted. Mode 15 shifted every camera block,
// which also moved the motion vector and shadow cameras and visibly damaged the frame.
static uint64_t g_main_rt0 = 0;

static void MarkMainPassBindings()
{
   uint64_t rt_seen[8] = {};
   int rt_count[8] = {};
   int rt_n = 0;
   for (int i = 0; i < kScenePlanMax; ++i)
   {
      const SceneDrawPlan& plan = g_scene_plan[i];
      if (!plan.valid || !plan.with_b0 || plan.rt0 == 0)
         continue;
      int slot = -1;
      for (int k = 0; k < rt_n; ++k)
         if (rt_seen[k] == plan.rt0)
            slot = k;
      if (slot < 0)
      {
         if (rt_n >= 8)
            continue;
         slot = rt_n++;
         rt_seen[slot] = plan.rt0;
      }
      ++rt_count[slot];
   }

   int best = -1;
   for (int k = 0; k < rt_n; ++k)
      if (best < 0 || rt_count[k] > rt_count[best])
         best = k;
   g_main_rt0 = (best >= 0) ? rt_seen[best] : 0;

   for (int i = 0; i < g_scene_bind_count; ++i)
      g_scene_binds[i].main_pass = 0;
   int marked = 0;
   if (g_main_rt0 != 0)
   {
      for (int i = 0; i < kScenePlanMax; ++i)
      {
         const SceneDrawPlan& plan = g_scene_plan[i];
         if (!plan.valid || !plan.with_b0 || plan.rt0 != g_main_rt0)
            continue;
         for (int b = 0; b < g_scene_bind_count; ++b)
            if (g_scene_binds[b].handle == plan.handle && g_scene_binds[b].first == plan.first)
            {
               if (!g_scene_binds[b].main_pass)
               {
                  g_scene_binds[b].main_pass = 1;
                  ++marked;
               }
               break;
            }
      }
   }
   DiagLogF("MATJIT mainpass rt=%llX draws=%d marked=%d binds=%d",
      (unsigned long long)g_main_rt0, (best >= 0) ? rt_count[best] : 0, marked, g_scene_bind_count);
}

// Frame boundary, called right before the draw counter is reset: decides when to re-sweep
// (scene change) and reports what the plan looks like, which is also the measurement needed
// to decide whether the writes can be narrowed down to the passes that reach the screen.
static void TickScenePlan()
{
   if (g_scene_plan_sweep == 1)
   {
      g_scene_plan_draws = g_frame_draw_index;
      g_scene_plan_sweep = 0;
      if (g_matjit_mode == 22 || g_matjit_mode == 23)
         MarkMainPassBindings();
   }
   else if (g_scene_plan_invalid != 0)
   {
      ResetScenePlan();
      g_scene_plan_sweep = 1;
      g_scene_plan_invalid = 0;
   }
   else if (g_scene_plan_draws > 0 && g_frame_draw_index > 0)
   {
      const LONG delta = (g_frame_draw_index > g_scene_plan_draws)
         ? (g_frame_draw_index - g_scene_plan_draws)
         : (g_scene_plan_draws - g_frame_draw_index);
      const LONG slack = (g_scene_plan_draws / 8 > 80) ? (g_scene_plan_draws / 8) : 80;
      if (delta > slack)
         g_scene_plan_invalid = 1;   // menus, transitions: the whole layout is different
   }

   if ((g_pass_frame_id % 120) == 60 && (g_matjit_mode == 8 || g_matjit_mode == 9 || g_matjit_mode == 10))
      LogScenePlanStats();
   if ((g_pass_frame_id % 60) == 20 && (g_matjit_mode == 22 || g_matjit_mode == 23))
      MarkMainPassBindings();
}

// Called from the draw hook for every draw of a frame until the table is full. Only draws
// whose viewport is the frame graph size are recorded; the shadow/character passes run at
// their own resolutions and would only waste slots.
static void RecordSceneCbBinding(ID3D11DeviceContext* ctx, LONG frame_draw_index)
{
   if (frame_draw_index == 0)
      g_scene_bind_count = 0;         // the layout is re-learned every frame
   if (g_scene_bind_count >= kSceneBindMax || g_graph_width <= 0 || g_graph_height <= 0)
      return;

   UINT vp_count = 1;
   D3D11_VIEWPORT vp = {};
   ctx->RSGetViewports(&vp_count, &vp);
   if (vp_count != 1 ||
      (unsigned int)vp.Width != (unsigned int)g_graph_width ||
      (unsigned int)vp.Height != (unsigned int)g_graph_height)
      return;

   if (g_scene_bind_ctx.ctx != ctx)
   {
      g_scene_bind_ctx.ctx1.reset();
      ctx->QueryInterface(&g_scene_bind_ctx.ctx1);
      g_scene_bind_ctx.ctx = ctx;
   }
   if (g_scene_bind_ctx.ctx1.get() == nullptr)
      return;

   ID3D11Buffer* cb = nullptr;
   UINT first = 0;
   UINT num = 0;
   g_scene_bind_ctx.ctx1->VSGetConstantBuffers1(0, 1, &cb, &first, &num);
   if (cb == nullptr)
      return;
   const uint64_t handle = (uint64_t)(uintptr_t)cb;
   cb->Release();
   if (num == 0)
      return;

   for (int i = 0; i < g_scene_bind_count; ++i)
      if (g_scene_binds[i].handle == handle && g_scene_binds[i].first == first)
         return;

   SceneCbBinding& bind = g_scene_binds[g_scene_bind_count++];
   bind.handle = handle;
   bind.first = first;
   bind.num = num;
   bind.state = 0;
   bind.patched_frame = -1;
   memset(bind.value, 0, sizeof(bind.value));
   DiagLogF("MATJIT bind handle=%llX first=%u num=%u off=%llu pooled=%d vp=%.0fx%.0f",
      (unsigned long long)handle, first, num, (unsigned long long)first * 16ull,
      (int)IsPooledHandle(handle), vp.Width, vp.Height);
}

// Writes a pixel shift into one 4x4 block, normalising the transposed orientation first.
// Returns false when the block is not a camera matrix at all, so the caller can say so.
static bool PatchCameraMatrixBlock(float* m, float dx, float dy, bool* was_transposed)
{
   float norm[16];
   bool transposed = false;
   if (!NormaliseCameraMatrix(m, norm, &transposed))
      return false;

   float out[16];
   memcpy(out, norm, 64);
   // v_clip = M * v: x is row 0, w is row 3.
   out[0] += dx * norm[12]; out[1] += dx * norm[13]; out[2] += dx * norm[14]; out[3] += dx * norm[15];
   out[4] += dy * norm[12]; out[5] += dy * norm[13]; out[6] += dy * norm[14]; out[7] += dy * norm[15];
   if (transposed)
   {
      float back[16];
      for (int r = 0; r < 4; ++r)
         for (int c = 0; c < 4; ++c)
            back[r * 4 + c] = out[c * 4 + r];
      memcpy(out, back, 64);
   }
   memcpy(m, out, 64);
   if (was_transposed != nullptr)
      *was_transposed = transposed;
   return true;
}

// Mode 12: what does it cost to ask every draw for its vertex b0? A delivery that rebinds a
// private constant buffer has to know, for every draw, whether it uses one of the pools, and
// that question is only answerable through VSGetConstantBuffers1. Measured before building it.
static LONG g_cb_query_draws = 0;
static LONG g_cb_query_hits = 0;
static void ProbeCbQueryCost(ID3D11DeviceContext* ctx)
{
   if (g_scene_bind_ctx.ctx != ctx)
   {
      g_scene_bind_ctx.ctx1.reset();
      ctx->QueryInterface(&g_scene_bind_ctx.ctx1);
      g_scene_bind_ctx.ctx = ctx;
   }
   if (g_scene_bind_ctx.ctx1.get() == nullptr)
      return;

   ID3D11Buffer* cb = nullptr;
   UINT first = 0;
   UINT num = 0;
   g_scene_bind_ctx.ctx1->VSGetConstantBuffers1(0, 1, &cb, &first, &num);
   ++g_cb_query_draws;
   if (cb != nullptr)
   {
      const uint64_t handle = (uint64_t)(uintptr_t)cb;
      cb->Release();
      for (int i = 0; i < g_scene_bind_count; ++i)
         if (g_scene_binds[i].handle == handle)
         {
            ++g_cb_query_hits;
            break;
         }
   }
}

// Mode 31: which draws the probe is not looking at. Every mode so far gates on "viewport equals
// the graph size", which silently drops every draw whose viewport is anything else - and if the
// scene pass is one of those, no amount of block matching can ever find its camera. This counts
// the viewports of a whole frame, and how many draws in each actually bind a vertex cb0.
constexpr int kVpHistMax = 24;
struct VpHistEntry { volatile LONG w, h, nvp, draws, with_b0; };
static VpHistEntry g_vp_hist[kVpHistMax];

static void ProbeViewportHistogram(ID3D11DeviceContext* ctx)
{
   UINT vp_count = 1;
   D3D11_VIEWPORT vp = {};
   ctx->RSGetViewports(&vp_count, &vp);
   const LONG w = (vp_count > 0) ? (LONG)vp.Width : -1;
   const LONG h = (vp_count > 0) ? (LONG)vp.Height : -1;

   bool with_b0 = false;
   if (g_scene_bind_ctx.ctx != ctx)
   {
      g_scene_bind_ctx.ctx1.reset();
      ctx->QueryInterface(&g_scene_bind_ctx.ctx1);
      g_scene_bind_ctx.ctx = ctx;
   }
   if (g_scene_bind_ctx.ctx1.get() != nullptr)
   {
      ID3D11Buffer* cb = nullptr;
      UINT first = 0, num = 0;
      g_scene_bind_ctx.ctx1->VSGetConstantBuffers1(0, 1, &cb, &first, &num);
      with_b0 = (cb != nullptr && num != 0);
      if (cb != nullptr)
         cb->Release();
   }

   for (int i = 0; i < kVpHistMax; ++i)
   {
      if (g_vp_hist[i].w == w && g_vp_hist[i].h == h)
      {
         InterlockedIncrement(&g_vp_hist[i].draws);
         if (with_b0)
            InterlockedIncrement(&g_vp_hist[i].with_b0);
         if ((LONG)vp_count > g_vp_hist[i].nvp)
            g_vp_hist[i].nvp = (LONG)vp_count;
         return;
      }
      if (g_vp_hist[i].w == 0)
      {
         if (InterlockedCompareExchange(&g_vp_hist[i].w, w, 0) == 0)
         {
            g_vp_hist[i].h = h;
            g_vp_hist[i].nvp = (LONG)vp_count;
            g_vp_hist[i].draws = 1;
            g_vp_hist[i].with_b0 = with_b0 ? 1 : 0;
            return;
         }
         --i;   // another thread took the slot this frame, look again
      }
   }
}

static void LogVpHistogram(void)
{
   for (int i = 0; i < kVpHistMax; ++i)
   {
      if (g_vp_hist[i].w == 0)
         continue;
      DiagLogF("MATJIT vp %ldx%ld draws=%ld b0=%ld nvp=%ld",
         (long)g_vp_hist[i].w, (long)g_vp_hist[i].h, (long)g_vp_hist[i].draws,
         (long)g_vp_hist[i].with_b0, (long)g_vp_hist[i].nvp);
      g_vp_hist[i].draws = 0;
      g_vp_hist[i].with_b0 = 0;
   }
   DiagLogF("MATJIT vp graph=%ldx%ld", (long)g_graph_width, (long)g_graph_height);
}

// Mode 15: patch on every map of the pool instead of only on the first one per frame. Whether
// the engine rewrites the pool after the first map is the open question; the writes are cheap
// now (measured ~3 us), so paying them per map is affordable if it is what makes the shift
// survive until the draw.
static bool g_patch_every_map = false;
static LONG g_patch_calls = 0;        // PatchSceneCbBinding runs, to see how often the frame reaches it
static LONG g_patch_resolved = 0;     // blocks settled (written, or known not to be a camera)
static LONG g_patch_written = 0;      // blocks actually written

static int PatchSceneCbBinding(void* base, uint64_t region_offset, uint64_t region_size, uint64_t handle, float dx, float dy)
{
   const LONG frame = g_pass_frame_id;
   int resolved = 0;                    // settled this frame, patched or known not a camera
   ++g_patch_calls;
   for (int i = 0; i < g_scene_bind_count; ++i)
   {
      SceneCbBinding& bind = g_scene_binds[i];
      if (bind.handle != handle)
         continue;
      // The engine maps this pool about twice per draw, so the same block shows up ~19 times
      // per frame. Skipping on the frame stamp keeps that from turning into 19 cache cold
      // reads of an 8 MB buffer per block per frame.
      if (!g_patch_every_map && bind.patched_frame == frame)
         continue;

      // Mode 22 narrows mode 15 to the passes that reach the screen: shifting every camera
      // block also shifted the motion vector and shadow cameras, which is what damaged the
      // picture. main_pass is recomputed from the plan's render targets.
      if ((g_matjit_mode == 22 || g_matjit_mode == 23) && bind.main_pass != 1)
         continue;

      const uint64_t off = (uint64_t)bind.first * 16ull;
      if (off < region_offset || off + 64 > region_offset + region_size)
         continue;                     // this map does not cover the bound slot

      float* m = (float*)((uint8_t*)base + (off - region_offset));
      if (bind.state == 1 && memcmp(m, bind.value, 64) == 0)
      {
         bind.patched_frame = frame;   // still holds our own value, do not shift twice
         ++resolved;
         continue;
      }

      bool transposed = false;
      g_diag_phase.stage = 2;
      g_diag_phase.frame = frame;
      g_diag_phase.first = (LONG)bind.first;
      g_diag_phase.handle_lo = (LONG)(handle & 0xffffffffull);
      if (!PatchCameraMatrixBlock(m, dx, dy, &transposed))
      {
         bind.patched_frame = frame;   // not a camera block; no point re-reading it
         ++resolved;
         if (bind.state == 0)
         {
            bind.state = 2;
            // A9: the scene pass reports 1153 bound blocks and only ~100 pass the camera test,
            // and shifting those does not move the picture. So the open question is what the
            // rejected blocks actually hold. A handful of full dumps answers it without
            // another build: a real camera shows up as an orthonormal 3x3 with a zero fourth
            // row (or column), an object transform as a scale/shear with no such structure.
            static int s_miss_dump_left = 40;
            if (s_miss_dump_left > 0)
            {
               --s_miss_dump_left;
               DiagLogF("MATJIT missdump off=%llu first=%u num=%u m=%.4f %.4f %.4f %.4f | %.4f %.4f %.4f %.4f | %.4f %.4f %.4f %.4f | %.4f %.4f %.4f %.4f",
                  (unsigned long long)off, bind.first, bind.num,
                  m[0], m[1], m[2], m[3], m[4], m[5], m[6], m[7],
                  m[8], m[9], m[10], m[11], m[12], m[13], m[14], m[15]);
            }
            else if (DiagBindLogWanted())
               DiagLogF("MATJIT bind miss off=%llu first=%u head=%.4f %.4f %.4f %.4f %.4f %.4f %.4f %.4f",
                  (unsigned long long)off, bind.first,
                  m[0], m[1], m[2], m[3], m[4], m[5], m[6], m[7]);
         }
         continue;
      }
      if (g_matjit_mode == 10)      // 10 = exercise the reads, never write back
      {
         memcpy(bind.value, m, 64);
         bind.patched_frame = frame;
         ++resolved;
         continue;
      }
      memcpy(bind.value, m, 64);
      bind.patched_frame = frame;
      ++resolved;
      ++g_bind_patch_count;
      ++g_patch_written;

      if (bind.state != 1)
      {
         bind.state = 1;
         if (DiagBindLogWanted())
            DiagLogF("MATJIT bind hit off=%llu first=%u transposed=%d px=%.3f %.3f",
               (unsigned long long)off, bind.first, (int)transposed, dx, dy);
      }
   }
   g_diag_phase.stage = 0;
   g_patch_resolved += resolved;
   return resolved;
}

// Mode 25: read only, never write. For every bind of the frame it walks the whole bound
// window ([first*16, (first+num)*16) in 16 byte steps) and looks for a camera matrix anywhere
// inside it, which separates the two remaining explanations for A9: "the camera is at b0[0]
// but in a slot other than 0" from "first*16 is not where the camera sits in the window".
// The results are grouped by slot and by the render target the draw fed, so a camera that
// only feeds an offscreen pass is visible as such.
struct SlotProbe
{
   volatile LONG binds = 0;
   volatile LONG d0 = 0;      // camera exactly at first*16, the offset A4 patched
   volatile LONG dk = 0;      // camera somewhere else inside the window
   volatile LONG dsum = 0;    // sum of the found constant offsets, so a fixed shift shows up
   volatile LONG none = 0;    // no camera anywhere inside the window
   volatile LONG oob = 0;     // window not covered by this map, so no bytes were read
};
static SlotProbe g_slot_probe[kSlotProbeMax];
struct ProbeRt { volatile LONG64 rt; volatile LONG binds; volatile LONG cams; };
static ProbeRt g_probe_rt[8];
static LONG g_probe_binds = 0;

static void NoteProbeRt(uint64_t rt, bool camera)
{
   if (rt == 0)
      return;
   for (int i = 0; i < 8; ++i)
      if (InterlockedCompareExchange64(&g_probe_rt[i].rt, 0, 0) == (LONG64)rt)
      {
         InterlockedIncrement(camera ? &g_probe_rt[i].cams : &g_probe_rt[i].binds);
         return;
      }
   for (int i = 0; i < 8; ++i)
      if (InterlockedCompareExchange64(&g_probe_rt[i].rt, (LONG64)rt, 0) == 0)
      {
         InterlockedIncrement(camera ? &g_probe_rt[i].cams : &g_probe_rt[i].binds);
         return;
      }
}

static int ProbeSceneCbWindow(void* base, uint64_t region_offset, uint64_t region_size, uint64_t handle)
{
   const uint8_t* bytes = (const uint8_t*)base;
   const LONG frame = g_pass_frame_id;
   int probed = 0;
   for (int i = 0; i < g_scene_bind_count; ++i)
   {
      SceneCbBinding& bind = g_scene_binds[i];
      if (bind.handle != handle)
         continue;
      if (bind.patched_frame == frame)
         continue;               // one read of the block per frame is enough
      bind.patched_frame = frame;
      ++probed;

      const int slot = (bind.slot >= 0 && bind.slot < kSlotProbeMax) ? bind.slot : 0;
      SlotProbe& st = g_slot_probe[slot];
      InterlockedIncrement(&st.binds);
      InterlockedIncrement(&g_probe_binds);

      const uint64_t off = (uint64_t)bind.first * 16ull;
      uint32_t count = (bind.num > 0) ? bind.num : 1u;
      if (count > 64u)            // 1 KB is more than any block this engine binds
         count = 64u;
      const uint64_t end = off + (uint64_t)count * 16ull;
      if (off < region_offset || end > region_offset + region_size)
      {
         InterlockedIncrement(&st.oob);
         NoteProbeRt(bind.rt0, false);
         continue;
      }

      int delta = -1;
      for (uint32_t k = 0; k < count; ++k)
      {
         float norm[16];
         bool transposed = false;
         if (NormaliseCameraMatrix((const float*)(bytes + (off - region_offset) + (uint64_t)k * 16ull),
            norm, &transposed))
         {
            delta = (int)k;
            break;
         }
      }

      // Once per bind, log what was found: the offset delta matters, the handle and the rt
      // identify the pass. Bounded by the shared bind budget so the log cannot flood.
      if (DiagBindLogWanted())
         DiagLogF("MATJIT probe bind slot=%d first=%u num=%u off=%llu rs=%llu delta=%d rt=%llX handle=%llX",
            slot, bind.first, bind.num, (unsigned long long)off,
            (unsigned long long)region_size, delta, (unsigned long long)bind.rt0,
            (unsigned long long)handle);

      if (delta == 0)
      {
         InterlockedIncrement(&st.d0);
         InterlockedIncrement(&st.dsum);
      }
      else if (delta > 0)
      {
         InterlockedIncrement(&st.dk);
         InterlockedAdd(&st.dsum, (LONG)delta);
      }
      else
         InterlockedIncrement(&st.none);
      NoteProbeRt(bind.rt0, delta >= 0);
   }
   return probed;
}

// Mode 28: patch wherever the camera actually is inside the bound window. Mode 26 settled one
// thing: the slot whose camera sits at the window start (slot 1, ~54% of the scene binds) is
// not the one the visible frame is drawn from - writing all of them leaves shiftest at dx=+0.
// The remaining candidate is the slot 0 pool, where the same scan does find a camera, but at a
// constant offset that varies per draw (mean ~+4.7). So walk the window and write at the offset
// the scan found instead of assuming first*16.
static int PatchSceneCbScanWindow(void* base, uint64_t region_offset, uint64_t region_size,
   uint64_t handle, float dx, float dy)
{
   uint8_t* bytes = (uint8_t*)base;
   const LONG frame = g_pass_frame_id;
   int written = 0;
   for (int i = 0; i < g_scene_bind_count; ++i)
   {
      SceneCbBinding& bind = g_scene_binds[i];
      if (bind.handle != handle)
         continue;

      const uint64_t off = (uint64_t)bind.first * 16ull;
      uint32_t count = (bind.num > 0) ? bind.num : 1u;
      if (count > 64u)
         count = 64u;
      const uint64_t end = off + (uint64_t)count * 16ull;
      if (off < region_offset || end > region_offset + region_size)
         continue;

      for (uint32_t k = 0; k < count; ++k)
      {
         float* m = (float*)(bytes + (off - region_offset) + (uint64_t)k * 16ull);
         // No per frame guard: this runs on every map of the handle, which is what makes the
         // shift survive an engine that rewrites the block before each draw. Patching twice is
         // prevented by the value itself - a block that still holds what we wrote is left alone.
         if (bind.state == 1 && memcmp(m, bind.value, 64) == 0)
            break;
         bool transposed = false;
         g_diag_phase.stage = 2;
         g_diag_phase.frame = frame;
         g_diag_phase.first = (LONG)(bind.first + k);
         g_diag_phase.handle_lo = (LONG)(handle & 0xffffffffull);
         if (!PatchCameraMatrixBlock(m, dx, dy, &transposed))
            continue;
         g_diag_phase.stage = 0;
         memcpy(bind.value, m, 64);
         bind.state = 1;
         ++written;
         ++g_patch_written;
         if (DiagBindLogWanted())
            DiagLogF("MATJIT scan hit slot=%d first=%u k=%u off=%llu transposed=%d rt=%llX",
               bind.slot, bind.first, k, (unsigned long long)(off + (uint64_t)k * 16ull),
               (int)transposed, (unsigned long long)bind.rt0);
         break;
      }
      g_diag_phase.stage = 0;
   }
   return written;
}

// Mode 29: stop guessing which pass a camera block belongs to and compare it to the camera
// the TAA pass itself uses (g_taa_cam, read back from its PS cb0). Every block that looks like
// a matrix is scored against it in both orientations; the best score of the frame says whether
// the main camera is inside any vertex constant buffer at all. Blocks that match are patched,
// so a match would also be the fix.
static float MatrixMatchScore(const float* a, const float* b)
{
   float direct = 0.0f;
   float transposed = 0.0f;
   for (int i = 0; i < 16; ++i)
   {
      const float scale = (fabsf(b[i]) > 1.0f) ? fabsf(b[i]) : 1.0f;
      const float d0 = fabsf(a[i] - b[i]) / scale;
      if (d0 > direct)
         direct = d0;
      const float d1 = fabsf(a[i] - b[(i % 4) * 4 + (i / 4)]) / scale;
      if (d1 > transposed)
         transposed = d1;
   }
   return (direct < transposed) ? direct : transposed;
}

static void NoteMatchScore(float score, int slot, uint32_t first, uint32_t k)
{
   const LONG v = (LONG)(score * 1000000.0f);
   for (;;)
   {
      const LONG cur = g_match_best_micro;
      if (v >= cur)
         return;
      if (InterlockedCompareExchange(&g_match_best_micro, v, cur) == cur)
      {
         // Best effort locator: a race can only point at another equally good block.
         g_match_best_slot = slot;
         g_match_best_first = (LONG)first;
         g_match_best_k = (LONG)k;
         return;
      }
   }
}

// Mode 30: the same idea as 29, but view vs view projection cannot be compared element by
// element - a projection matrix scales the rotation rows by 1/tan(fov/2) and 1/aspect, so the
// numbers differ even when the camera is the same. Comparing row normalised rotation parts
// survives that (and the transposed storage), which is what decides "is this the camera the
// final frame is drawn with".
static float RowNormalised3x3Score(const float* a, const float* b, bool transpose_b)
{
   float worst = 0.0f;
   for (int r = 0; r < 3; ++r)
   {
      float av[3] = { a[r * 4 + 0], a[r * 4 + 1], a[r * 4 + 2] };
      float bv[3];
      for (int c = 0; c < 3; ++c)
         bv[c] = transpose_b ? b[c * 4 + r] : b[r * 4 + c];
      const float al = sqrtf(av[0] * av[0] + av[1] * av[1] + av[2] * av[2]);
      const float bl = sqrtf(bv[0] * bv[0] + bv[1] * bv[1] + bv[2] * bv[2]);
      if (al < 1e-6f || bl < 1e-6f)
         return 1.0f;
      const float dot = (av[0] * bv[0] + av[1] * bv[1] + av[2] * bv[2]) / (al * bl);
      const float bad = 1.0f - fabsf(dot);
      if (bad > worst)
         worst = bad;
   }
   return worst;
}

static float MatrixRotationScore(const float* a, const float* b)
{
   const float s0 = RowNormalised3x3Score(a, b, false);
   const float s1 = RowNormalised3x3Score(a, b, true);
   return (s0 < s1) ? s0 : s1;
}

static LONG g_rot_blocks = 0;
static LONG g_rot_hits = 0;
static LONG g_rot_written = 0;
static volatile LONG g_rot_best_micro = 1000000000;
static float g_rot_dump_a[16] = {};
static float g_rot_dump_b[16] = {};
static volatile LONG g_rot_dump_ready = 0;

static int PatchSceneCbRotationWindow(void* base, uint64_t region_offset, uint64_t region_size,
   uint64_t handle, float dx, float dy)
{
   if (g_taa_cam_valid == 0)
      return 0;
   uint8_t* bytes = (uint8_t*)base;
   int written = 0;
   for (int i = 0; i < g_scene_bind_count; ++i)
   {
      SceneCbBinding& bind = g_scene_binds[i];
      if (bind.handle != handle)
         continue;

      const uint64_t off = (uint64_t)bind.first * 16ull;
      uint32_t count = (bind.num > 0) ? bind.num : 1u;
      if (count > 64u)
         count = 64u;
      const uint64_t end = off + (uint64_t)count * 16ull;
      if (off < region_offset || end > region_offset + region_size)
         continue;

      for (uint32_t k = 0; k < count; ++k)
      {
         float norm[16];
         bool transposed = false;
         float* m = (float*)(bytes + (off - region_offset) + (uint64_t)k * 16ull);
         if (!NormaliseCameraMatrix(m, norm, &transposed))
            continue;
         const float score = MatrixRotationScore(norm, g_taa_cam);
         InterlockedIncrement(&g_rot_blocks);

         const LONG micro = (LONG)(score * 1000000.0f);
         if (micro < g_rot_best_micro)
         {
            if (InterlockedCompareExchange(&g_rot_best_micro, micro, g_rot_best_micro) == micro)
            {
               if (g_rot_dump_ready == 0)
               {
                  memcpy(g_rot_dump_a, norm, 64);
                  memcpy(g_rot_dump_b, g_taa_cam, 64);
                  InterlockedExchange(&g_rot_dump_ready, 1);
               }
            }
         }

         if (score > 0.01f)
            continue;
         InterlockedIncrement(&g_rot_hits);
         if (bind.state == 1 && memcmp(m, bind.value, 64) == 0)
            break;
         if (!PatchCameraMatrixBlock(m, dx, dy, nullptr))
            break;
         memcpy(bind.value, m, 64);
         bind.state = 1;
         ++written;
         ++g_rot_written;
         if (DiagBindLogWanted())
            DiagLogF("MATJIT rot slot=%d first=%u k=%u off=%llu score=%.6f rt=%llX",
               bind.slot, bind.first, k, (unsigned long long)(off + (uint64_t)k * 16ull),
               score, (unsigned long long)bind.rt0);
         break;
      }
   }
   return written;
}

static void LogRotationProbe(void)
{
   DiagLogF("MATJIT rot best=%ld.%06ld blocks=%ld hits=%ld wrote=%ld",
      (long)(g_rot_best_micro / 1000000), (long)(g_rot_best_micro % 1000000),
      (long)g_rot_blocks, (long)g_rot_hits, (long)g_rot_written);
   if (g_taa_cam_valid != 0)
   {
      DiagLogF("MATJIT cam taa=%.4f %.4f %.4f %.4f | %.4f %.4f %.4f %.4f | %.4f %.4f %.4f %.4f | %.4f %.4f %.4f %.4f",
         g_taa_cam[0], g_taa_cam[1], g_taa_cam[2], g_taa_cam[3],
         g_taa_cam[4], g_taa_cam[5], g_taa_cam[6], g_taa_cam[7],
         g_taa_cam[8], g_taa_cam[9], g_taa_cam[10], g_taa_cam[11],
         g_taa_cam[12], g_taa_cam[13], g_taa_cam[14], g_taa_cam[15]);
      DiagLogF("MATJIT cam blk=%.4f %.4f %.4f %.4f | %.4f %.4f %.4f %.4f | %.4f %.4f %.4f %.4f | %.4f %.4f %.4f %.4f",
         g_rot_dump_a[0], g_rot_dump_a[1], g_rot_dump_a[2], g_rot_dump_a[3],
         g_rot_dump_a[4], g_rot_dump_a[5], g_rot_dump_a[6], g_rot_dump_a[7],
         g_rot_dump_a[8], g_rot_dump_a[9], g_rot_dump_a[10], g_rot_dump_a[11],
         g_rot_dump_a[12], g_rot_dump_a[13], g_rot_dump_a[14], g_rot_dump_a[15]);
      InterlockedExchange(&g_rot_dump_ready, 0);
   }
   g_rot_best_micro = 1000000000;
   g_rot_blocks = 0;
   g_rot_hits = 0;
   g_rot_written = 0;
}

// Mode 33: the detector was wrong, not the blocks. IsCameraMatrix was written from a dump of a
// different scene and demands zeros at 1/4/6/9/13; the camera this scene actually uses (read
// back from the TAA pass) has its basis in rows 1..3 and its position in row 0, so that test
// rejects the real camera and accepts other matrices that happen to fit the zero pattern. The
// replacement is structural: a matrix that carries a camera has three orthonormal 3-vectors and
// one translation vector, in rows or in columns. On top of that the basis has to agree with the
// camera the TAA pass used, so "an object transform with a clean basis" cannot pass.
static bool IsAffineCameraV2(const float* m, bool* transposed_out)
{
   for (int transpose = 0; transpose < 2; ++transpose)
   {
      float v[4][3];
      for (int r = 0; r < 4; ++r)
         for (int c = 0; c < 3; ++c)
            v[r][c] = transpose ? m[c * 4 + r] : m[r * 4 + c];

      float len[4];
      for (int r = 0; r < 4; ++r)
         len[r] = sqrtf(v[r][0] * v[r][0] + v[r][1] * v[r][1] + v[r][2] * v[r][2]);

      for (int t = 0; t < 4; ++t)
      {
         if (len[t] < 0.05f || len[t] > 1e6f)
            continue;                     // the translation row/column must be somewhere else
         int axis[3];
         int n = 0;
         bool unit = true;
         for (int r = 0; r < 4; ++r)
         {
            if (r == t)
               continue;
            if (len[r] < 0.7f || len[r] > 1.4f)
            {
               unit = false;
               break;
            }
            axis[n++] = r;
         }
         if (!unit)
            continue;
         bool ortho = true;
         for (int a = 0; a < 3 && ortho; ++a)
            for (int b = a + 1; b < 3 && ortho; ++b)
            {
               const float dot = (v[axis[a]][0] * v[axis[b]][0] + v[axis[a]][1] * v[axis[b]][1] +
                  v[axis[a]][2] * v[axis[b]][2]) / (len[axis[a]] * len[axis[b]]);
               if (fabsf(dot) > 0.02f)
                  ortho = false;
            }
         if (!ortho)
            continue;
         if (transposed_out != nullptr)
            *transposed_out = (transpose != 0);
         return true;
      }
   }
   return false;
}

// How well the three unit vectors of a block agree with those of the reference camera, ignoring
// order and sign (a transposed or permuted copy is still the same camera).
static float CameraBasisSimilarity(const float* m, const float* reference)
{
   float a[4][3], b[4][3];
   float alen[4], blen[4];
   for (int r = 0; r < 4; ++r)
   {
      for (int c = 0; c < 3; ++c)
      {
         a[r][c] = m[r * 4 + c];
         b[r][c] = reference[r * 4 + c];
      }
      alen[r] = sqrtf(a[r][0] * a[r][0] + a[r][1] * a[r][1] + a[r][2] * a[r][2]);
      blen[r] = sqrtf(b[r][0] * b[r][0] + b[r][1] * b[r][1] + b[r][2] * b[r][2]);
   }

   const int max_vec = 8;
   float av[max_vec][3], bv[max_vec][3];
   int an = 0, bn = 0;
   for (int r = 0; r < 4; ++r)
   {
      if (alen[r] > 0.7f && alen[r] < 1.4f && an < max_vec)
      {
         for (int c = 0; c < 3; ++c)
            av[an][c] = a[r][c] / alen[r];
         ++an;
      }
      if (blen[r] > 0.7f && blen[r] < 1.4f && bn < max_vec)
      {
         for (int c = 0; c < 3; ++c)
            bv[bn][c] = b[r][c] / blen[r];
         ++bn;
      }
   }
   if (an < 3 || bn < 3)
      return 1.0f;

   float worst = 0.0f;
   for (int i = 0; i < 3; ++i)
   {
      float best = 0.0f;
      for (int j = 0; j < bn; ++j)
      {
         const float dot = fabsf(av[i][0] * bv[j][0] + av[i][1] * bv[j][1] + av[i][2] * bv[j][2]);
         if (dot > best)
            best = dot;
      }
      if (1.0f - best > worst)
         worst = 1.0f - best;
   }
   return worst;
}

// The shift math only works on one layout (basis rows 0..2, translation row 3, column vector
// convention), so the block is rotated into that layout, shifted, and rotated back.
static bool PatchCameraMatrixBlockV2(float* m, float dx, float dy, bool* was_transposed)
{
   bool transposed = false;
   if (!IsAffineCameraV2(m, &transposed))
      return false;

   float src[16];
   for (int r = 0; r < 4; ++r)
      for (int c = 0; c < 4; ++c)
         src[r * 4 + c] = transposed ? m[c * 4 + r] : m[r * 4 + c];

   float len[4];
   for (int r = 0; r < 4; ++r)
      len[r] = sqrtf(src[r * 4 + 0] * src[r * 4 + 0] + src[r * 4 + 1] * src[r * 4 + 1] +
         src[r * 4 + 2] * src[r * 4 + 2]);
   int t = 3;
   for (int r = 0; r < 4; ++r)
      if (!(len[r] > 0.7f && len[r] < 1.4f))
      {
         t = r;
         break;
      }

   // rotation: move row t to the last position, pushing the ones below it up
   float rot[16];
   for (int r = 0; r < 4; ++r)
   {
      const int from = (r < t) ? r : ((r == 3) ? t : r + 1);
      memcpy(&rot[r * 4], &src[from * 4], 16);
   }

   float out[16];
   memcpy(out, rot, 64);
   for (int c = 0; c < 4; ++c)
   {
      out[0 * 4 + c] += dx * rot[12 + c];
      out[4 + c] += dy * rot[12 + c];
   }

   // inverse rotation, then back to the storage orientation
   float back[16];
   for (int r = 0; r < 4; ++r)
   {
      const int to = (r < t) ? r : ((r == 3) ? t : r + 1);
      memcpy(&back[to * 4], &out[r * 4], 16);
   }
   for (int r = 0; r < 4; ++r)
      for (int c = 0; c < 4; ++c)
         m[r * 4 + c] = transposed ? back[c * 4 + r] : back[r * 4 + c];
   if (was_transposed != nullptr)
      *was_transposed = transposed;
   return true;
}

// The basis alone still lets object matrices through: a character facing the camera has the
// same three axes, which is what mode 34 corrupted (its skinning broke, the street did not
// move). The camera is also *at* the camera's position, so the translation row has to agree
// with the TAA camera's too - object transforms sit wherever their object is.
static bool MatrixTranslation(const float* m, float* out)
{
   for (int r = 0; r < 4; ++r)
   {
      const float len = sqrtf(m[r * 4 + 0] * m[r * 4 + 0] + m[r * 4 + 1] * m[r * 4 + 1] +
         m[r * 4 + 2] * m[r * 4 + 2]);
      if (len > 0.7f && len < 1.4f)
         continue;                     // this one is a basis row
      out[0] = m[r * 4 + 0];
      out[1] = m[r * 4 + 1];
      out[2] = m[r * 4 + 2];
      return true;
   }
   return false;
}

static bool TranslationMatchesCamera(const float* m)
{
   float a[3], b[3];
   if (!MatrixTranslation(m, a) || !MatrixTranslation(g_taa_cam, b))
      return false;
   return (fabsf(a[0] - b[0]) + fabsf(a[1] - b[1]) + fabsf(a[2] - b[2])) < 1.5f;
}

// Mode 36: identify a block instead of guessing. Every 4x4 window of the TAA constant buffer is
// a reference; the block is scored against all of them in both orientations, so the answer is
// "this block is cb window N", which says exactly what it is (view, view projection, previous
// view projection, ...) and whether the visible geometry reads it.
static float g_ref_best = 1e9f;
static volatile LONG g_ref_best_window = -1;
static volatile LONG g_ref_best_transposed = 0;
static LONG g_ref_blocks = 0;
static LONG g_ref_hits = 0;
static LONG g_ref_written = 0;
static float g_ref_dump[16] = {};
static volatile LONG g_ref_dump_ready = 0;

static float MatchAgainstTaaCb(const float* block, int* window_out, bool* transposed_out)
{
   const int n = (int)g_taa_cb_len;
   float best = 1e9f;
   int best_window = -1;
   bool best_transposed = false;
   for (int j = 0; j + 16 <= n; j += 4)
   {
      for (int t = 0; t < 2; ++t)
      {
         float worst = 0.0f;
         for (int i = 0; i < 16; ++i)
         {
            const float ref = (t != 0) ? g_taa_cb[j + (i % 4) * 4 + (i / 4)] : g_taa_cb[j + i];
            const float scale = (fabsf(ref) > 1.0f) ? fabsf(ref) : 1.0f;
            const float d = fabsf(block[i] - ref) / scale;
            if (d > worst)
            {
               worst = d;
               if (worst >= best)
                  break;
            }
         }
         if (worst < best)
         {
            best = worst;
            best_window = j;
            best_transposed = (t != 0);
         }
      }
   }
   if (window_out != nullptr)
      *window_out = best_window;
   if (transposed_out != nullptr)
      *transposed_out = best_transposed;
   return best;
}

static int PatchSceneCbRefWindow(void* base, uint64_t region_offset, uint64_t region_size,
   uint64_t handle, float dx, float dy)
{
   if (g_taa_cam_valid == 0 || g_taa_cb_len < 16)
      return 0;
   uint8_t* bytes = (uint8_t*)base;
   int written = 0;
   for (int i = 0; i < g_scene_bind_count; ++i)
   {
      SceneCbBinding& bind = g_scene_binds[i];
      if (bind.handle != handle)
         continue;
      const uint64_t off = (uint64_t)bind.first * 16ull;
      uint32_t count = (bind.num > 0) ? bind.num : 1u;
      if (count > 16u)
         count = 16u;
      const uint64_t end = off + (uint64_t)count * 16ull;
      if (off < region_offset || end > region_offset + region_size)
         continue;

      for (uint32_t k = 0; k < count; ++k)
      {
         float* m = (float*)(bytes + (off - region_offset) + (uint64_t)k * 16ull);
         int window = -1;
         bool transposed = false;
         const float score = MatchAgainstTaaCb(m, &window, &transposed);
         InterlockedIncrement(&g_ref_blocks);
         if (score < g_ref_best)
         {
            g_ref_best = score;
            g_ref_best_window = window;
            g_ref_best_transposed = transposed ? 1 : 0;
            if (g_ref_dump_ready == 0)
            {
               memcpy(g_ref_dump, m, 64);
               InterlockedExchange(&g_ref_dump_ready, 1);
            }
         }
         if (score > 0.004f)
            continue;
         InterlockedIncrement(&g_ref_hits);
         if (bind.state == 1 && memcmp(m, bind.value, 64) == 0)
            break;
         // The shift is applied in the block's own orientation: cb window N was found either as
         // itself or transposed, and both are the same matrix.
         if (!PatchCameraMatrixBlockV2(m, dx, dy, nullptr))
            break;
         memcpy(bind.value, m, 64);
         bind.state = 1;
         ++written;
         ++g_ref_written;
         if (DiagBindLogWanted())
            DiagLogF("MATJIT ref slot=%d first=%u k=%u off=%llu score=%.5f window=%d transposed=%d rt=%llX",
               bind.slot, bind.first, k, (unsigned long long)(off + (uint64_t)k * 16ull),
               score, window, (int)transposed, (unsigned long long)bind.rt0);
         break;
      }
   }
   return written;
}

static void LogRefProbe(void)
{
   DiagLogF("MATJIT ref best=%.6f window=%ld transposed=%ld blocks=%ld hits=%ld wrote=%ld len=%ld",
      g_ref_best, (long)g_ref_best_window, (long)g_ref_best_transposed,
      (long)g_ref_blocks, (long)g_ref_hits, (long)g_ref_written, (long)g_taa_cb_len);
   if (g_ref_dump_ready != 0)
   {
      DiagLogF("MATJIT ref blk=%.4f %.4f %.4f %.4f | %.4f %.4f %.4f %.4f | %.4f %.4f %.4f %.4f | %.4f %.4f %.4f %.4f",
         g_ref_dump[0], g_ref_dump[1], g_ref_dump[2], g_ref_dump[3],
         g_ref_dump[4], g_ref_dump[5], g_ref_dump[6], g_ref_dump[7],
         g_ref_dump[8], g_ref_dump[9], g_ref_dump[10], g_ref_dump[11],
         g_ref_dump[12], g_ref_dump[13], g_ref_dump[14], g_ref_dump[15]);
      const int w = (int)g_ref_best_window;
      if (w >= 0 && w + 16 <= kTaaCbMax)
         DiagLogF("MATJIT ref cb=%.4f %.4f %.4f %.4f | %.4f %.4f %.4f %.4f | %.4f %.4f %.4f %.4f | %.4f %.4f %.4f %.4f",
            g_taa_cb[w], g_taa_cb[w + 1], g_taa_cb[w + 2], g_taa_cb[w + 3],
            g_taa_cb[w + 4], g_taa_cb[w + 5], g_taa_cb[w + 6], g_taa_cb[w + 7],
            g_taa_cb[w + 8], g_taa_cb[w + 9], g_taa_cb[w + 10], g_taa_cb[w + 11],
            g_taa_cb[w + 12], g_taa_cb[w + 13], g_taa_cb[w + 14], g_taa_cb[w + 15]);
      InterlockedExchange(&g_ref_dump_ready, 0);
   }
   g_ref_best = 1e9f;
   g_ref_best_window = -1;
   g_ref_blocks = 0;
   g_ref_hits = 0;
   g_ref_written = 0;
}

// Mode 37: mode 36 identified the block (TAA cb window 60, stored transposed; A1 had already
// written "the same matrix as the TAA cb0 c15, transposed"). So the search is not needed any
// more: canonicalise the block by that orientation, apply the clip space shift, write it back in
// the storage order it had. No structural detector, which is what rejected these blocks before.
constexpr int kRefWindow = 60;

static float ScoreAgainstRefWindow(const float* block, bool transposed)
{
   float worst = 0.0f;
   for (int i = 0; i < 16; ++i)
   {
      const float ref = transposed ? g_taa_cb[kRefWindow + (i % 4) * 4 + (i / 4)]
                                   : g_taa_cb[kRefWindow + i];
      const float scale = (fabsf(ref) > 1.0f) ? fabsf(ref) : 1.0f;
      const float d = fabsf(block[i] - ref) / scale;
      if (d > worst)
         worst = d;
   }
   return worst;
}

// Mode 39 is mode 38 with the two axes swapped: mode 38 showed that a px offset on this block
// moved the image vertically, so the block's "x row" is not the clip x row. Mode 41 is the other
// half of the same question: adding dx to row 0 scales it by row 3 (the w row) and that is only a
// translation if the matrix is used as M*v. If the 16 floats are stored for v*M, clip x is
// column 0 and the shift has to be added to the column instead; getting this wrong turns the
// 16 pixel shift into a ~1% shear (invisible to a correlation) and a 1000 pixel one into shredded
// geometry, which is exactly what mode 38 produced.
static bool g_ref_swap_axes = false;
static bool g_ref_column_shift = false;
// Mode 42: only patch binds whose render target is the one the view projection is bound for most
// often (learned by mode 40), to tell "this is the pass that draws the visible geometry" apart
// from "the same pool is reused by seven other passes".
static bool g_ref_only_rt = false;
static uint64_t g_p42_rt = 0;
// Mode 42: two rounds of guessing which element carries the clip x offset have failed, so dump the
// live block once per selected render target instead. The canonical form is the one the shift
// formulas assume, so raw + canonical + TAA reference side by side answers the question directly:
// a w row of (0,0,-1,0) or (0,0,a,b) with nothing in the other rows means M*v and the x offset
// belongs in row 0; if the perspective term sits in a column instead, it is v*M and the offset
// belongs in column 0 (mode 41's convention).
static uint64_t g_p42_dumped_rt = 0;
// -1 = use the pass that carries the view projection most often (mode 42 default). 0..7 selects
// that entry of the mode 40 report instead, so every candidate pass can be tried in one session
// through the fourth field of matjit.txt: "42 400 0 3".
static int g_p42_idx = -1;
// The pass index has to be read while mode 40 is running (that is the only mode whose report
// rewrites g_p42_rt), so it is kept separately from the mode 42 parsing above.
static int g_p42_want_idx = -1;
// Mode 44: patch every pass the report counts more than a couple of thousand times instead of one
// index. The two heavy passes are the only candidates for "the geometry pass", and a frame that
// rasterises into several targets at once (colour + gbuffer, or depth prepass + colour) has to be
// shifted in all of them or the shift shows up as a depth/colour mismatch, not as a translation.
static bool g_p42_pair_big = false;
static uint64_t g_p42_sel[8] = {};        // the single selected pass
static int g_p42_sel_n = 0;
static uint64_t g_p42_big[8] = {};        // every pass the report counts as "heavy"
static int g_p42_big_n = 0;

static bool P42Selected(uint64_t rt)
{
   if (g_p42_pair_big)
   {
      for (int i = 0; i < g_p42_big_n; ++i)
         if (g_p42_big[i] == rt)
            return true;
      return false;
   }
   for (int i = 0; i < g_p42_sel_n; ++i)
      if (g_p42_sel[i] == rt)
         return true;
   return false;
}

// DLSS is told the jitter in pixels and compensates for it, so the sign of the shift has to match
// its convention exactly; the wrong one turns the accumulation into blur instead of detail. The
// direction is measured, not derived: jitsign.txt = 1 negates both axes, 2 negates x only.
static float g_ref_sign[2] = { 1.0f, 1.0f };

static void ApplyRefSign(float* dx, float* dy)
{
   *dx *= g_ref_sign[0];
   *dy *= g_ref_sign[1];
}

static void PatchRefBlock(float* m, bool transposed, float dx, float dy)
{
   ApplyRefSign(&dx, &dy);
   if (g_ref_swap_axes)
   {
      const float t = dx;
      dx = dy;
      dy = t;
   }
   // Built from the reference matrix, not from what the pool currently holds. With a constant
   // offset the two are the same, but the jitter changes dx every frame, and "current + dx" would
   // then accumulate last frame's shift on top of this frame's. The block is a copy of the
   // reference (score 0.000000 in practice), so the absolute form is also the exact one.
   float c[16];
   for (int i = 0; i < 16; ++i)
      c[i] = g_taa_cb[kRefWindow + i];
   float out[16];
   memcpy(out, c, 64);
   if (g_ref_column_shift)
   {
      // v*M: clip x is column 0, w is column 3.
      for (int r = 0; r < 4; ++r)
      {
         out[r * 4 + 0] += dx * c[r * 4 + 3];
         out[r * 4 + 1] += dy * c[r * 4 + 3];
      }
   }
   else
   {
      for (int col = 0; col < 4; ++col)
      {
         out[0 * 4 + col] += dx * c[12 + col];
         out[4 + col] += dy * c[12 + col];
      }
   }
   for (int r = 0; r < 4; ++r)
      for (int col = 0; col < 4; ++col)
         m[r * 4 + col] = transposed ? out[col * 4 + r] : out[r * 4 + col];
}


// A block that already carries the shift must not be shifted again. The same 64 bytes are covered
// by many bind entries (same memory, different (handle, first, slot) combinations), so remembering
// "what this bind wrote" is not enough: with mode 42 the same matrix was shifted once per alias,
// and at 64 pixels the accumulated offset threw the whole scene off screen. This compares against
// the reference matrix with the shift already applied, so the answer does not depend on which bind
// is asking.
static bool RefAlreadyShifted(const float* m, bool transposed, float dx, float dy)
{
   ApplyRefSign(&dx, &dy);
   if (g_ref_swap_axes)
   {
      const float t = dx;
      dx = dy;
      dy = t;
   }
   float c[16];
   for (int i = 0; i < 16; ++i)
      c[i] = transposed ? g_taa_cb[kRefWindow + (i % 4) * 4 + (i / 4)] : g_taa_cb[kRefWindow + i];
   float out[16];
   memcpy(out, c, 64);
   if (g_ref_column_shift)
   {
      for (int r = 0; r < 4; ++r)
      {
         out[r * 4 + 0] += dx * c[r * 4 + 3];
         out[r * 4 + 1] += dy * c[r * 4 + 3];
      }
   }
   else
   {
      for (int col = 0; col < 4; ++col)
      {
         out[0 * 4 + col] += dx * c[12 + col];
         out[4 + col] += dy * c[12 + col];
      }
   }
   for (int r = 0; r < 4; ++r)
      for (int col = 0; col < 4; ++col)
      {
         const float want = transposed ? out[col * 4 + r] : out[r * 4 + col];
         const float have = m[r * 4 + col];
         const float scale = (fabsf(want) > 1.0f) ? fabsf(want) : 1.0f;
         if (fabsf(have - want) > 1e-5f * scale)
            return false;
      }
   return true;
}
static LONG g_ref37_blocks = 0;
static LONG g_ref37_hits = 0;
static LONG g_ref37_written = 0;

static int PatchSceneCbRef37Window(void* base, uint64_t region_offset, uint64_t region_size,
   uint64_t handle, float dx, float dy)
{
   if (g_taa_cb_len < kRefWindow + 16)
      return 0;
   uint8_t* bytes = (uint8_t*)base;
   int written = 0;
   for (int i = 0; i < g_scene_bind_count; ++i)
   {
      SceneCbBinding& bind = g_scene_binds[i];
      if (bind.handle != handle)
         continue;
      const uint64_t off = (uint64_t)bind.first * 16ull;
      uint32_t count = (bind.num > 0) ? bind.num : 1u;
      if (count > 16u)
         count = 16u;
      const uint64_t end = off + (uint64_t)count * 16ull;
      if (off < region_offset || end > region_offset + region_size)
         continue;

      for (uint32_t k = 0; k < count; ++k)
      {
         float* m = (float*)(bytes + (off - region_offset) + (uint64_t)k * 16ull);
         const float direct = ScoreAgainstRefWindow(m, false);
         const float flipped = ScoreAgainstRefWindow(m, true);
         InterlockedIncrement(&g_ref37_blocks);
         const bool transposed = (flipped < direct);
         if ((transposed ? flipped : direct) > 0.004f)
            continue;
         InterlockedIncrement(&g_ref37_hits);
         if (bind.state == 1 && memcmp(m, bind.value, 64) == 0)
            break;
         PatchRefBlock(m, transposed, dx, dy);
         memcpy(bind.value, m, 64);
         bind.state = 1;
         ++written;
         ++g_ref37_written;
         if (DiagBindLogWanted())
            DiagLogF("MATJIT ref37 slot=%d first=%u k=%u off=%llu transposed=%d rt=%llX",
               bind.slot, bind.first, k, (unsigned long long)(off + (uint64_t)k * 16ull),
               (int)transposed, (unsigned long long)bind.rt0);
         break;
      }
   }
   return written;
}

static void LogRef37Probe(void)
{
   DiagLogF("MATJIT ref37 blocks=%ld hits=%ld wrote=%ld len=%ld",
      (long)g_ref37_blocks, (long)g_ref37_hits, (long)g_ref37_written, (long)g_taa_cb_len);
   g_ref37_blocks = 0;
   g_ref37_hits = 0;
   g_ref37_written = 0;
}

// Mode 38: mode 36/37 located the block (TAA cb window 60, stored transposed) but mode 37 crashed
// because it wrote whenever a block scored close in whichever orientation won the comparison, even
// with a zero offset. One wrong orientation call turns the engine's own matrix into garbage.
// This writer refuses to guess: the orientation is voted on once per frame and is only accepted
// when the two orientations are separated by 100x. A frame without a decision writes nothing, a
// zero offset writes nothing, and a block is only written when it matches in the decided
// orientation. Writes repeat on every map of the frame (idempotent through bind.value), because
// the engine maps the pool thousands of times and an earlier patch is overwritten later.
static LONG g_ref38_blocks = 0;
static LONG g_ref38_direct = 0;
static LONG g_ref38_flipped = 0;
static LONG g_ref38_hits = 0;
static LONG g_ref38_written = 0;

static int PatchSceneCbRef38Window(void* base, uint64_t region_offset, uint64_t region_size,
   uint64_t handle, float dx, float dy)
{
   // px == 0 means "leave the image alone". Writing then can only damage engine state.
   if (dx == 0.0f && dy == 0.0f)
      return 0;
   if (g_taa_cb_len < kRefWindow + 16)
      return 0;

   uint8_t* bytes = (uint8_t*)base;
   int written = 0;
   for (int i = 0; i < g_scene_bind_count; ++i)
   {
      SceneCbBinding& bind = g_scene_binds[i];
      if (bind.handle != handle)
         continue;
      const uint64_t off = (uint64_t)bind.first * 16ull;
      uint32_t count = (bind.num > 0) ? bind.num : 1u;
      if (count > 16u)
         count = 16u;
      const uint64_t end = off + (uint64_t)count * 16ull;
      if (off < region_offset || end > region_offset + region_size)
         continue;

      for (uint32_t k = 0; k < count; ++k)
      {
         float* m = (float*)(bytes + (off - region_offset) + (uint64_t)k * 16ull);
         const float direct = ScoreAgainstRefWindow(m, false);
         const float flipped = ScoreAgainstRefWindow(m, true);
         InterlockedIncrement(&g_ref38_blocks);
         if (g_ref_only_rt && !P42Selected(bind.rt0))
            continue;

         // Both copies of this matrix live in the pool (one as stored, one transposed), so the
         // orientation is only trusted when the other one is 100x worse. A block that scores low
         // in both orientations, or low in one but not clearly better, is left alone.
         const bool is_flipped = (flipped < direct);
         const float good = is_flipped ? flipped : direct;
         const float bad = is_flipped ? direct : flipped;
         if (good > 0.002f || bad < 0.02f || bad < good * 100.0f)
            continue;
         InterlockedIncrement(is_flipped ? &g_ref38_flipped : &g_ref38_direct);
         InterlockedIncrement(&g_ref38_hits);
         if (g_ref_only_rt && g_p42_dumped_rt != bind.rt0)
         {
            g_p42_dumped_rt = bind.rt0;
            float can[16];
            for (int r = 0; r < 4; ++r)
               for (int col = 0; col < 4; ++col)
                  can[r * 4 + col] = is_flipped ? m[col * 4 + r] : m[r * 4 + col];
            DiagLogF("MATJIT p42 raw=%.4f %.4f %.4f %.4f | %.4f %.4f %.4f %.4f | %.4f %.4f %.4f %.4f | %.4f %.4f %.4f %.4f transposed=%d score=%.6f rt=%llX slot=%d first=%u k=%u off=%llu",
               m[0], m[1], m[2], m[3], m[4], m[5], m[6], m[7],
               m[8], m[9], m[10], m[11], m[12], m[13], m[14], m[15],
               (int)is_flipped, good, (unsigned long long)bind.rt0, bind.slot, bind.first, k,
               (unsigned long long)(off + (uint64_t)k * 16ull));
            DiagLogF("MATJIT p42 can=%.4f %.4f %.4f %.4f | %.4f %.4f %.4f %.4f | %.4f %.4f %.4f %.4f | %.4f %.4f %.4f %.4f",
               can[0], can[1], can[2], can[3], can[4], can[5], can[6], can[7],
               can[8], can[9], can[10], can[11], can[12], can[13], can[14], can[15]);
            DiagLogF("MATJIT p42 ref=%.4f %.4f %.4f %.4f | %.4f %.4f %.4f %.4f | %.4f %.4f %.4f %.4f | %.4f %.4f %.4f %.4f",
               g_taa_cb[kRefWindow + 0], g_taa_cb[kRefWindow + 1], g_taa_cb[kRefWindow + 2], g_taa_cb[kRefWindow + 3],
               g_taa_cb[kRefWindow + 4], g_taa_cb[kRefWindow + 5], g_taa_cb[kRefWindow + 6], g_taa_cb[kRefWindow + 7],
               g_taa_cb[kRefWindow + 8], g_taa_cb[kRefWindow + 9], g_taa_cb[kRefWindow + 10], g_taa_cb[kRefWindow + 11],
               g_taa_cb[kRefWindow + 12], g_taa_cb[kRefWindow + 13], g_taa_cb[kRefWindow + 14], g_taa_cb[kRefWindow + 15]);
            DiagLogF("MATJIT p42 view=%.4f %.4f %.4f %.4f | %.4f %.4f %.4f %.4f | %.4f %.4f %.4f %.4f | %.4f %.4f %.4f %.4f",
               g_taa_cb[4], g_taa_cb[5], g_taa_cb[6], g_taa_cb[7],
               g_taa_cb[8], g_taa_cb[9], g_taa_cb[10], g_taa_cb[11],
               g_taa_cb[12], g_taa_cb[13], g_taa_cb[14], g_taa_cb[15],
               g_taa_cb[16], g_taa_cb[17], g_taa_cb[18], g_taa_cb[19]);
         }
         if (RefAlreadyShifted(m, is_flipped, dx, dy))
            break;
         PatchRefBlock(m, is_flipped, dx, dy);
         memcpy(bind.value, m, 64);
         bind.state = 1;
         ++written;
         ++g_ref38_written;
         if (DiagBindLogWanted())
            DiagLogF("MATJIT ref38 slot=%d first=%u k=%u off=%llu score=%.6f transposed=%d rt=%llX",
               bind.slot, bind.first, k, (unsigned long long)(off + (uint64_t)k * 16ull),
               good, (int)is_flipped, (unsigned long long)bind.rt0);
         break;
      }
   }
   return written;
}

static void LogRef38Probe(void)
{
   DiagLogF("MATJIT ref38 blocks=%ld hits=%ld wrote=%ld direct=%ld flipped=%ld len=%ld",
      (long)g_ref38_blocks, (long)g_ref38_hits, (long)g_ref38_written,
      (long)g_ref38_direct, (long)g_ref38_flipped, (long)g_taa_cb_len);
   g_ref38_blocks = 0;
   g_ref38_hits = 0;
   g_ref38_written = 0;
   g_ref38_direct = 0;
   g_ref38_flipped = 0;
}

// Mode 40: mode 38 proved the pool holds blocks equal to the TAA cb's view projection (window
// 60), that they can be written, and that a huge shift wrecks the picture - yet a 16 pixel shift
// moves nothing, and neither mode 24 nor mode 15 moves anything in this scene any more. That
// leaves exactly one question: does the pass that draws the visible geometry bind a window that
// holds that matrix? The draw hook knows (slot, handle, first, rt0), the unmap hook knows the
// bytes, so this mode only asks and never writes: every bind's window is scored against both
// reference matrices (view = TAA cb 4..19, view projection = TAA cb 60..75) and the answer is
// reported per vertex slot and per render target.
static LONG g_p40_binds = 0;
static LONG g_p40_view = 0;
static LONG g_p40_vp = 0;
static LONG g_p40_slot_binds[kSlotProbeMax] = {};
static LONG g_p40_slot_view[kSlotProbeMax] = {};
static LONG g_p40_slot_vp[kSlotProbeMax] = {};
static uint64_t g_p40_hit_rt[8] = {};
static LONG g_p40_hit_rt_cnt[8] = {};
static int g_p40_hit_rt_n = 0;
// g_p42_rt (declared with the mode 38 switches) is filled by the mode 40 report: the pass that
// carries the view projection most often.

static float ScoreAgainstRef16(const float* block, const float* ref, bool transposed)
{
   float worst = 0.0f;
   for (int i = 0; i < 16; ++i)
   {
      const float r = transposed ? ref[(i % 4) * 4 + (i / 4)] : ref[i];
      const float scale = (fabsf(r) > 1.0f) ? fabsf(r) : 1.0f;
      const float d = fabsf(block[i] - r) / scale;
      if (d > worst)
         worst = d;
   }
   return worst;
}

static void ProbeSceneCbRef40Window(void* base, uint64_t region_offset, uint64_t region_size,
   uint64_t handle)
{
   if (g_taa_cam_valid == 0 || g_taa_cb_len < kRefWindow + 16)
      return;
   uint8_t* bytes = (uint8_t*)base;
   for (int i = 0; i < g_scene_bind_count; ++i)
   {
      SceneCbBinding& bind = g_scene_binds[i];
      if (bind.handle != handle)
         continue;
      const uint64_t off = (uint64_t)bind.first * 16ull;
      uint32_t count = (bind.num > 0) ? bind.num : 1u;
      if (count > 16u)
         count = 16u;
      const uint64_t end = off + (uint64_t)count * 16ull;
      if (off < region_offset || end > region_offset + region_size)
         continue;
      if (bind.p40_frame == g_pass_frame_id)
         continue;
      bind.p40_frame = g_pass_frame_id;

      bind.p40_view = 0;
      bind.p40_vp = 0;
      for (uint32_t k = 0; k < count && bind.p40_vp == 0; ++k)
      {
         const float* m = (const float*)(bytes + (off - region_offset) + (uint64_t)k * 16ull);
         if (ScoreAgainstRef16(m, g_taa_cb + kRefWindow, false) <= 0.004f ||
            ScoreAgainstRef16(m, g_taa_cb + kRefWindow, true) <= 0.004f)
            bind.p40_vp = 1;
         if (ScoreAgainstRef16(m, g_taa_cam, false) <= 0.004f ||
            ScoreAgainstRef16(m, g_taa_cam, true) <= 0.004f)
            bind.p40_view = 1;
      }

      const int slot = (bind.slot >= 0 && bind.slot < kSlotProbeMax) ? bind.slot : 0;
      ++g_p40_binds;
      ++g_p40_slot_binds[slot];
      if (bind.p40_view != 0)
      {
         ++g_p40_view;
         ++g_p40_slot_view[slot];
      }
      if (bind.p40_vp != 0)
      {
         ++g_p40_vp;
         ++g_p40_slot_vp[slot];
         {
            bool known = false;
            for (int r = 0; r < g_p40_hit_rt_n; ++r)
               if (g_p40_hit_rt[r] == bind.rt0)
               {
                  ++g_p40_hit_rt_cnt[r];
                  known = true;
               }
            if (!known && g_p40_hit_rt_n < 8)
            {
               g_p40_hit_rt[g_p40_hit_rt_n] = bind.rt0;
               g_p40_hit_rt_cnt[g_p40_hit_rt_n] = 1;
               ++g_p40_hit_rt_n;
            }
         }
      }
   }
}

static void LogP40Probe(void)
{
   DiagLogF("MATJIT p40 binds=%ld view=%ld vp=%ld camlen=%ld cblen=%ld",
      (long)g_p40_binds, (long)g_p40_view, (long)g_p40_vp, (long)g_taa_cam_valid,
      (long)g_taa_cb_len);
   for (int s = 0; s < kSlotProbeMax; ++s)
      if (g_p40_slot_binds[s] != 0)
         DiagLogF("MATJIT p40 slot=%d binds=%ld view=%ld vp=%ld", s,
            (long)g_p40_slot_binds[s], (long)g_p40_slot_view[s], (long)g_p40_slot_vp[s]);
   int best = -1;
   for (int r = 0; r < g_p40_hit_rt_n; ++r)
   {
      DiagLogF("MATJIT p40 vp feeds idx=%d rt=%llX n=%ld", r, (unsigned long long)g_p40_hit_rt[r],
         (long)g_p40_hit_rt_cnt[r]);
      if (best < 0 || g_p40_hit_rt_cnt[r] > g_p40_hit_rt_cnt[best])
         best = r;
   }
   g_p42_sel_n = 0;
   if (g_p42_want_idx >= 0 && g_p42_want_idx < g_p40_hit_rt_n)
      g_p42_rt = g_p40_hit_rt[g_p42_want_idx];
   else if (best >= 0)
      g_p42_rt = g_p40_hit_rt[best];
   if (g_p42_rt != 0)
      g_p42_sel[g_p42_sel_n++] = g_p42_rt;
   g_p42_big_n = 0;
   for (int r = 0; r < g_p40_hit_rt_n && g_p42_big_n < 8; ++r)
      if (g_p40_hit_rt_cnt[r] >= 2000)
         g_p42_big[g_p42_big_n++] = g_p40_hit_rt[r];
   g_p40_binds = 0;
   g_p40_view = 0;
   g_p40_vp = 0;
   g_p40_hit_rt_n = 0;
   for (int r = 0; r < 8; ++r)
      g_p40_hit_rt_cnt[r] = 0;
   for (int s = 0; s < kSlotProbeMax; ++s)
   {
      g_p40_slot_binds[s] = 0;
      g_p40_slot_view[s] = 0;
      g_p40_slot_vp[s] = 0;
   }
}

static int g_v2_require_pos = 0;     // mode 35: also require the camera position
static LONG g_v2_blocks = 0;
static LONG g_v2_hits = 0;
static LONG g_v2_written = 0;
static volatile LONG g_v2_best_micro = 1000000000;
static float g_v2_dump[16] = {};
static volatile LONG g_v2_dump_ready = 0;

static int PatchSceneCbV2Window(void* base, uint64_t region_offset, uint64_t region_size,
   uint64_t handle, float dx, float dy)
{
   if (g_taa_cam_valid == 0)
      return 0;
   uint8_t* bytes = (uint8_t*)base;
   int written = 0;
   for (int i = 0; i < g_scene_bind_count; ++i)
   {
      SceneCbBinding& bind = g_scene_binds[i];
      if (bind.handle != handle)
         continue;

      const uint64_t off = (uint64_t)bind.first * 16ull;
      uint32_t count = (bind.num > 0) ? bind.num : 1u;
      if (count > 64u)
         count = 64u;
      const uint64_t end = off + (uint64_t)count * 16ull;
      if (off < region_offset || end > region_offset + region_size)
         continue;

      // The search runs once per bind per frame and the answer is cached: this function is
      // called on every map of the handle in mode 34, and rescanning 64 constants thousands of
      // times per frame is what makes the every map variant unaffordable.
      if (bind.cam_found == 0)
      {
         bind.cam_found = 2;
         for (uint32_t k = 0; k < count; ++k)
         {
            float* m = (float*)(bytes + (off - region_offset) + (uint64_t)k * 16ull);
            bool transposed = false;
            if (!IsAffineCameraV2(m, &transposed))
               continue;
            const float score = CameraBasisSimilarity(m, g_taa_cam);
            InterlockedIncrement(&g_v2_blocks);
            const LONG micro = (LONG)(score * 1000000.0f);
            if (micro < g_v2_best_micro)
            {
               const LONG previous = InterlockedCompareExchange(&g_v2_best_micro, micro,
                  g_v2_best_micro);
               if (micro < previous && g_v2_dump_ready == 0)
               {
                  memcpy(g_v2_dump, m, 64);
                  InterlockedExchange(&g_v2_dump_ready, 1);
               }
            }
            if (score > 0.02f)
               continue;
            if (g_v2_require_pos != 0 && !TranslationMatchesCamera(m))
               continue;
            InterlockedIncrement(&g_v2_hits);
            bind.cam_found = 1;
            bind.cam_off = (uint32_t)(off + (uint64_t)k * 16ull);
            if (DiagBindLogWanted())
               DiagLogF("MATJIT v2 slot=%d first=%u k=%u off=%llu score=%.5f transposed=%d rt=%llX",
                  bind.slot, bind.first, k, (unsigned long long)bind.cam_off,
                  score, (int)transposed, (unsigned long long)bind.rt0);
            break;
         }
      }
      if (bind.cam_found != 1)
         continue;
      if (bind.cam_off < region_offset || (uint64_t)bind.cam_off + 64 > region_offset + region_size)
         continue;

      float* m = (float*)(bytes + (bind.cam_off - region_offset));
      if (bind.state == 1 && memcmp(m, bind.value, 64) == 0)
         continue;                  // still holds what we wrote, so this map needs nothing
      if (!PatchCameraMatrixBlockV2(m, dx, dy, nullptr))
         continue;
      memcpy(bind.value, m, 64);
      bind.state = 1;
      ++written;
      ++g_v2_written;
   }
   return written;
}

static void LogV2Probe(void)
{
   DiagLogF("MATJIT v2 best=%ld.%06ld blocks=%ld hits=%ld wrote=%ld",
      (long)(g_v2_best_micro / 1000000), (long)(g_v2_best_micro % 1000000),
      (long)g_v2_blocks, (long)g_v2_hits, (long)g_v2_written);
   if (g_v2_dump_ready != 0)
   {
      DiagLogF("MATJIT v2 blk=%.4f %.4f %.4f %.4f | %.4f %.4f %.4f %.4f | %.4f %.4f %.4f %.4f | %.4f %.4f %.4f %.4f",
         g_v2_dump[0], g_v2_dump[1], g_v2_dump[2], g_v2_dump[3],
         g_v2_dump[4], g_v2_dump[5], g_v2_dump[6], g_v2_dump[7],
         g_v2_dump[8], g_v2_dump[9], g_v2_dump[10], g_v2_dump[11],
         g_v2_dump[12], g_v2_dump[13], g_v2_dump[14], g_v2_dump[15]);
      InterlockedExchange(&g_v2_dump_ready, 0);
   }
   g_v2_best_micro = 1000000000;
   g_v2_blocks = 0;
   g_v2_hits = 0;
   g_v2_written = 0;
}

static LONG g_match_blocks = 0;      // blocks that passed the camera test
static LONG g_match_hits = 0;        // ... and matched the TAA camera
static LONG g_match_written = 0;     // ... and were written

static int PatchSceneCbMatchedWindow(void* base, uint64_t region_offset, uint64_t region_size,
   uint64_t handle, float dx, float dy)
{
   if (g_taa_cam_valid == 0)
      return 0;
   uint8_t* bytes = (uint8_t*)base;
   int written = 0;
   for (int i = 0; i < g_scene_bind_count; ++i)
   {
      SceneCbBinding& bind = g_scene_binds[i];
      if (bind.handle != handle)
         continue;

      const uint64_t off = (uint64_t)bind.first * 16ull;
      uint32_t count = (bind.num > 0) ? bind.num : 1u;
      if (count > 64u)
         count = 64u;
      const uint64_t end = off + (uint64_t)count * 16ull;
      if (off < region_offset || end > region_offset + region_size)
         continue;

      for (uint32_t k = 0; k < count; ++k)
      {
         float norm[16];
         bool transposed = false;
         if (!NormaliseCameraMatrix((const float*)(bytes + (off - region_offset) + (uint64_t)k * 16ull),
            norm, &transposed))
            continue;
         const float score = MatrixMatchScore(norm, g_taa_cam);
         NoteMatchScore(score, bind.slot, bind.first, k);
         InterlockedIncrement(&g_match_blocks);
         if (score > 0.002f)
            continue;
         InterlockedIncrement(&g_match_hits);

         float* m = (float*)(bytes + (off - region_offset) + (uint64_t)k * 16ull);
         if (bind.state == 1 && memcmp(m, bind.value, 64) == 0)
            break;
         if (!PatchCameraMatrixBlock(m, dx, dy, nullptr))
            break;
         memcpy(bind.value, m, 64);
         bind.state = 1;
         ++written;
         ++g_match_written;
         if (DiagBindLogWanted())
            DiagLogF("MATJIT match slot=%d first=%u k=%u off=%llu score=%.6f rt=%llX",
               bind.slot, bind.first, k, (unsigned long long)(off + (uint64_t)k * 16ull),
               score, (unsigned long long)bind.rt0);
         break;
      }
   }
   return written;
}

static void LogMatchProbe(void)
{
   DiagLogF("MATJIT match best=%ld.%06ld at slot=%ld first=%ld k=%ld | blocks=%ld hits=%ld wrote=%ld",
      (long)(g_match_best_micro / 1000000), (long)(g_match_best_micro % 1000000),
      (long)g_match_best_slot, (long)g_match_best_first, (long)g_match_best_k,
      (long)g_match_blocks, (long)g_match_hits, (long)g_match_written);
   g_match_best_micro = 1000000000;
   g_match_best_slot = -1;
   g_match_blocks = 0;
   g_match_hits = 0;
   g_match_written = 0;
}

static void LogSlotProbe(void)
{
   for (int s = 0; s < kSlotProbeMax; ++s)
   {
      SlotProbe& st = g_slot_probe[s];
      if (st.binds == 0)
         continue;
      DiagLogF("MATJIT probe slot=%d binds=%ld d0=%ld dk=%ld dsum=%ld none=%ld oob=%ld",
         s, (long)st.binds, (long)st.d0, (long)st.dk, (long)st.dsum, (long)st.none, (long)st.oob);
      st.binds = st.d0 = st.dk = st.dsum = st.none = st.oob = 0;
   }
   for (int i = 0; i < 8; ++i)
   {
      const LONG64 rt = InterlockedCompareExchange64(&g_probe_rt[i].rt, 0, 0);
      if (rt == 0)
         continue;
      DiagLogF("MATJIT probe rt=%llX binds=%ld cams=%ld", (unsigned long long)rt,
         (long)g_probe_rt[i].binds, (long)g_probe_rt[i].cams);
      InterlockedExchange64(&g_probe_rt[i].rt, 0);
      InterlockedExchange(&g_probe_rt[i].binds, 0);
      InterlockedExchange(&g_probe_rt[i].cams, 0);
   }
   DiagLogF("MATJIT probe total binds=%ld", (long)g_probe_binds);
   g_probe_binds = 0;
}

// Second route to the same bytes: if the engine uploads the bound constant buffer with
// UpdateSubresource instead of Map, the source array is what the GPU receives. dest_offset
// is where it lands inside the buffer, so the block sits at data + off - dest_offset.
static void PatchSceneCbUpdate(const void* data, uint64_t dest_offset, uint64_t size, uint64_t handle, float dx, float dy)
{
   if (data == nullptr || handle == 0)
      return;
   for (int i = 0; i < g_scene_bind_count; ++i)
   {
      SceneCbBinding& bind = g_scene_binds[i];
      if (bind.handle != handle)
         continue;

      const uint64_t off = (uint64_t)bind.first * 16ull;
      if (off < dest_offset || off + 64 > dest_offset + size)
         continue;

      float* m = (float*)((uint8_t*)(uintptr_t)data + (off - dest_offset));
      if (bind.state == 1 && memcmp(m, bind.value, 64) == 0)
         return;

      bool transposed = false;
      if (!PatchCameraMatrixBlock(m, dx, dy, &transposed))
      {
         if (bind.state == 0)
         {
            bind.state = 2;
            DiagLogF("MATJIT bind miss (update) off=%llu first=%u dest_off=%llu size=%llu",
               (unsigned long long)off, bind.first, (unsigned long long)dest_offset,
               (unsigned long long)size);
         }
         return;
      }
      memcpy(bind.value, m, 64);
      if (bind.state != 1)
      {
         bind.state = 1;
         DiagLogF("MATJIT bind hit (update) off=%llu first=%u dest_off=%llu size=%llu transposed=%d",
            (unsigned long long)off, bind.first, (unsigned long long)dest_offset,
            (unsigned long long)size, (int)transposed);
      }
      return;
   }
}

// Mode 13: never write into the engine's pool at all.
//
// Writing the mapped pool measured ~50 us per 64 byte store (see 13-阶段四-A4-绑定定位.md), which
// turns a 12 ms frame into 57 ms. The same shift can be delivered without touching it: copy the
// bound constants out of the pool while it is mapped (reads are free), shift the copy, upload it
// into a small constant buffer of our own, and bind that one for the draws that read the pool.
// The copy happens once per frame per block; the draw side only sets state.
static int g_rebind_block_diff = 0;
static LONG g_rebind_binds = 0;

static void CaptureSceneCbBlocks(void* base, uint64_t region_offset, uint64_t region_size, uint64_t handle, float dx, float dy)
{
   for (int i = 0; i < g_scene_bind_count; ++i)
   {
      SceneCbBinding& bind = g_scene_binds[i];
      if (bind.handle != handle)
         continue;
      const uint64_t off = (uint64_t)bind.first * 16ull;
      if (off < region_offset || off + 256 > region_offset + region_size)
         continue;

      memcpy(bind.block, (const uint8_t*)base + (off - region_offset), 256);
      PatchCameraMatrixBlock((float*)bind.block, dx, dy, nullptr);
      bind.captured = true;
      bind.block_dirty = true;
   }

   // All copies of the camera block in a frame are identical today; if that ever stops being
   // true, the single shared constant buffer below would be wrong, so it is counted.
   const SceneCbBinding* first = nullptr;
   int diff = 0;
   for (int i = 0; i < g_scene_bind_count; ++i)
   {
      if (g_scene_binds[i].handle != handle || !g_scene_binds[i].captured)
         continue;
      if (first == nullptr)
      {
         first = &g_scene_binds[i];
         continue;
      }
      if (memcmp(first->block, g_scene_binds[i].block, 256) != 0)
         ++diff;
   }
   g_rebind_block_diff = diff;
}

static LONG g_rebind_created = 0;   // how many of our constant buffers exist (mode 17/19)

static ID3D11Buffer* GetRebindCb(ID3D11Device* device, SceneCbBinding& bind, bool cpu_writable)
{
   if (bind.rebind_cb == nullptr && device != nullptr)
   {
      D3D11_BUFFER_DESC desc = {};
      // Deliberately bigger than the 16 constants that get bound: a constant buffer that is
      // smaller than what the shader declares is rejected by some drivers, and the shader here
      // may well declare more than the per draw window.
      desc.ByteWidth = 4096;
      desc.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
      if (cpu_writable)
      {
         desc.Usage = D3D11_USAGE_DYNAMIC;
         desc.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
      }
      else
         desc.Usage = D3D11_USAGE_DEFAULT;   // mode 20: written by UpdateSubresource only
      ID3D11Buffer* buffer = nullptr;
      if (SUCCEEDED(device->CreateBuffer(&desc, nullptr, &buffer)))
      {
         bind.rebind_cb = buffer;
         ++g_rebind_created;
      }
   }
   return (ID3D11Buffer*)bind.rebind_cb;
}

// Called for every draw while mode 13 is on: ask for b0 (cheap, measured at ~1 ms/frame for all
// 4900 draws), and if it is one of the pools, point it at our copy for this draw only.
static void ApplyRebindCb(ID3D11Device* device, ID3D11DeviceContext* ctx)
{
   if (g_scene_bind_ctx.ctx != ctx)
   {
      g_scene_bind_ctx.ctx1.reset();
      ctx->QueryInterface(&g_scene_bind_ctx.ctx1);
      g_scene_bind_ctx.ctx = ctx;
   }
   if (g_scene_bind_ctx.ctx1.get() == nullptr)
      return;

   ID3D11Buffer* cb = nullptr;
   UINT first = 0;
   UINT num = 0;
   g_scene_bind_ctx.ctx1->VSGetConstantBuffers1(0, 1, &cb, &first, &num);
   if (cb == nullptr)
      return;
   const uint64_t handle = (uint64_t)(uintptr_t)cb;
   cb->Release();

   SceneCbBinding* bind = nullptr;
   for (int i = 0; i < g_scene_bind_count; ++i)
      if (g_scene_binds[i].handle == handle && g_scene_binds[i].first == first)
      {
         bind = &g_scene_binds[i];
         break;
      }
   if (bind == nullptr || !bind->captured)
      return;
   if (num == 0 || num > 16)      // one camera block is all we hold
      return;

   ID3D11Buffer* ours = GetRebindCb(device, *bind, true);
   if (ours == nullptr)
      return;

   if (bind->block_dirty)
   {
      D3D11_MAPPED_SUBRESOURCE mapped = {};
      if (FAILED(ctx->Map(ours, 0, D3D11_MAP_WRITE_DISCARD, 0, &mapped)))
         return;
      memset(mapped.pData, 0, 4096);
      memcpy(mapped.pData, bind->block, 256);
      ctx->Unmap(ours, 0);
      bind->block_dirty = false;

      static int s_log = 0;
      if ((++s_log % 400) == 1)
         DiagLogF("MATJIT rebind upload binds=%d differing=%d", g_scene_bind_count, g_rebind_block_diff);
   }

   const UINT zero = 0;
   g_scene_bind_ctx.ctx1->VSSetConstantBuffers1(0, 1, &ours, &zero, &num);
   ++g_rebind_binds;
}

// Mode 13/16: deliver the shift from a constant buffer of our own, wrapped around the draw
// itself so the engine's binding is restored the moment it returns. This has no timing
// question at all: the value is in our buffer before the draw and gone after it, so it cannot
// be overwritten by the next Map(DISCARD) of the pool (see 15-交接-阶段四A5后.md §5).
//
//   13 = rebind at most one eligible draw per frame (the crash bisect: is rebinding legal at all)
//   16 = rebind every eligible draw (the real thing)
static LONG g_cur_draw_index = -1;      // draw index of the draw the hook is inside of
static LONG g_rebind_this_frame = 0;
static LONG g_rebind_draws = 0;
static LONG g_rebind_uploads = 0;

static bool WrapRebindDraw(ID3D11Device* device, ID3D11DeviceContext* ctx, LONG draw_index,
   std::function<void()>* draw)
{
   if (draw == nullptr || draw_index < 0 || draw_index >= kScenePlanMax)
      return false;
   // 13/17 stay capped at one draw per frame so the bisect cannot be hidden by a burst; 19 is
   // deliberately uncapped, it has to reach all 512 creates in a single frame.
   if ((g_matjit_mode == 13 || g_matjit_mode == 17) && g_rebind_this_frame >= 1)
      return false;

   const SceneDrawPlan& plan = g_scene_plan[draw_index];
   if (!plan.valid || !plan.with_b0)
      return false;

   SceneCbBinding* bind = nullptr;
   for (int i = 0; i < g_scene_bind_count; ++i)
      if (g_scene_binds[i].handle == plan.handle && g_scene_binds[i].first == plan.first)
      {
         bind = &g_scene_binds[i];
         break;
      }
   if (bind == nullptr || !bind->captured)
      return false;

   if (g_scene_bind_ctx.ctx != ctx)
   {
      g_scene_bind_ctx.ctx1.reset();
      ctx->QueryInterface(&g_scene_bind_ctx.ctx1);
      g_scene_bind_ctx.ctx = ctx;
   }
   if (g_scene_bind_ctx.ctx1.get() == nullptr)
      return false;

   // Nothing to restore means we would leave our buffer bound for the rest of the frame.
   ID3D11Buffer* original = nullptr;
   UINT original_first = 0;
   UINT original_num = 0;
   g_scene_bind_ctx.ctx1->VSGetConstantBuffers1(0, 1, &original, &original_first, &original_num);
   if (original == nullptr)
      return false;

   ID3D11Buffer* ours = GetRebindCb(device, *bind, g_matjit_mode != 20 && g_matjit_mode != 21);
   if (ours == nullptr)
   {
      original->Release();
      return false;
   }

   // Mode 19 splits mode 17 in half: the constant buffer is created, but nothing is mapped,
   // nothing is uploaded and nothing is bound. Stable here but not in 17 means Map(ours) is
   // the killer; a crash here means CreateBuffer at draw time is already fatal.
   if (g_matjit_mode == 19)
   {
      original->Release();
      ++g_rebind_this_frame;
      return false;
   }

   static int s_trace = 0;
   const bool trace = (s_trace < 6);

   if (trace)
      DiagLogF("REBIND step1 handle=%llX first=%u num=%u dirty=%d trace=%d",
         (unsigned long long)plan.handle, plan.first, bind->num, (int)bind->block_dirty, s_trace);

   // Mode 20: exactly what mode 16 does, except the upload never goes through Map. Map on our
   // own buffer from inside a draw is the only call modes 13 and 17 both died on (17 crashed
   // while mode 19, which creates the same buffer and never maps it, ran for minutes), so the
   // bytes go in with UpdateSubresource into a DEFAULT resource instead.
   if (g_matjit_mode == 20 || g_matjit_mode == 21)
   {
      // Mode 21 is mode 20 with the upload removed: the buffer exists, the engine's slot is
      // replaced by it, but nothing is written. If that dies, binding at draw time is fatal on
      // its own; if it lives, the per frame write is the fatal half.
      if (g_matjit_mode == 20 && (bind->block_dirty || bind->rebind_num != bind->num))
      {
         // UpdateSubresource reads ByteWidth bytes from the pointer, and block is only 256, so
         // the copy is staged in a zeroed scratch buffer of the buffer's real size.
         static uint8_t s_scratch[4096];
         memset(s_scratch, 0, sizeof(s_scratch));
         memcpy(s_scratch, bind->block, 256);
         ctx->UpdateSubresource(ours, 0, nullptr, s_scratch, 0, 0);
         bind->block_dirty = false;
         bind->rebind_num = bind->num;
         ++g_rebind_uploads;
      }
   }
   else if (bind->block_dirty || bind->rebind_num != bind->num)
   {
      D3D11_MAPPED_SUBRESOURCE mapped = {};
      if (FAILED(ctx->Map(ours, 0, D3D11_MAP_WRITE_DISCARD, 0, &mapped)))
      {
         original->Release();
         return false;
      }
      memcpy(mapped.pData, bind->block, 256);
      ctx->Unmap(ours, 0);
      bind->block_dirty = false;
      bind->rebind_num = bind->num;
      ++g_rebind_uploads;
      if (trace)
         DiagLogF("REBIND step2 uploaded");
      // Mode 17 is the bisect of the bisect: create and upload, never bind and never wrap.
      if (g_matjit_mode == 17)
      {
         original->Release();
         ++g_rebind_this_frame;
         return false;
      }
   }

      const UINT zero = 0;
   if (trace)
      DiagLogF("REBIND step3 bind ours=%p num=%u", (void*)ours, bind->num);
   g_scene_bind_ctx.ctx1->VSSetConstantBuffers1(0, 1, &ours, &zero, &bind->num);
   if (trace)
      DiagLogF("REBIND step4 draw");
   (*draw)();
   if (trace)
      DiagLogF("REBIND step5 restore orig=%p first=%u num=%u", (void*)original, original_first, original_num);
   g_scene_bind_ctx.ctx1->VSSetConstantBuffers1(0, 1, &original, &original_first, &original_num);
   if (trace)
      DiagLogF("REBIND step6 ok");
   if (trace)
      ++s_trace;
   original->Release();
   ++g_rebind_this_frame;
   ++g_rebind_draws;
   return true;
}

static void ProbeUnmapBufferRegion(reshade::api::device* device, reshade::api::resource resource)
{
   BigBufferMap* map = nullptr;
   for (int i = 0; i < 8; ++i)
   {
      if (g_big_maps[i].handle == resource.handle)
      {
         map = &g_big_maps[i];
         break;
      }
   }
   // Mode 8: the scene VS b0 lives in a buffer that never shows up in g_big_maps (measured:
   // every scene bind logged pooled=0), so the lookup runs on the full mapped table and does
   // not need a pool match. The pointer dies with the unmap, so it is cleared either way.
   if ((g_matjit_mode == 8 || g_matjit_mode == 10 || g_matjit_mode == 13 || g_matjit_mode == 15 ||
      g_matjit_mode == 16 || g_matjit_mode == 17 || g_matjit_mode == 18 || g_matjit_mode == 19 ||
      g_matjit_mode == 20 || g_matjit_mode == 21 || g_matjit_mode == 22 || g_matjit_mode == 23 ||
      g_matjit_mode == 24 || g_matjit_mode == 25 || g_matjit_mode == 26 ||
      g_matjit_mode == 27 || g_matjit_mode == 28 || g_matjit_mode == 29 ||
      g_matjit_mode == 30 || g_matjit_mode == 32 || g_matjit_mode == 33 ||
      g_matjit_mode == 34 || g_matjit_mode == 35 || g_matjit_mode == 36 ||
      g_matjit_mode == 37 || g_matjit_mode == 38 || g_matjit_mode == 40) && resource.handle != 0)
   {
      NoteDiagThread(g_diag_unmap_threads);
      for (int i = 0; i < kMappedMax; ++i)
      {
         if (g_mapped[i].handle != resource.handle)
            continue;
         void* bytes = g_mapped[i].data;
         const uint64_t region_offset = g_mapped[i].offset;
         const uint64_t region_size = g_mapped[i].size;
         g_mapped[i].data = nullptr;
         ++g_bind_unmap_events;
         if (bytes != nullptr && region_size != 0)
         {
            const LONG frame = g_pass_frame_id;
            int slot = -1;
            for (int h = 0; h < 8; ++h)
               if (g_bind_progress[h].handle == resource.handle)
               {
                  slot = h;
                  break;
               }
            BindHandleProgress& prog = g_bind_progress[(slot >= 0) ? slot : 0];
            const bool fresh = (prog.handle != resource.handle || prog.frame != frame);
            if (fresh)
            {
               prog.handle = resource.handle;
               prog.frame = frame;
               prog.total = 0;
               prog.written = 0;
               for (int b = 0; b < g_scene_bind_count; ++b)
                  if (g_scene_binds[b].handle == resource.handle)
                  {
                     ++prog.total;
                     if (!g_scene_binds[b].mapseen)
                     {
                        g_scene_binds[b].mapseen = true;
                        if (DiagBindLogWanted())
                           DiagLogF("MATJIT bind mapseen handle=%llX first=%u region=%llu+%llu n_binds=%d",
                              (unsigned long long)resource.handle, g_scene_binds[b].first,
                              (unsigned long long)region_offset, (unsigned long long)region_size,
                              g_scene_bind_count);
                     }
                  }
            }

            // All blocks of this pool are written in the first map cycle of the frame: the
            // camera is constant for the whole frame, and spreading the writes over ~9k
            // separate map cycles is what made each 64 byte store cost tens of microseconds.
            if (g_patch_every_map || (fresh && prog.written < prog.total))
            {
               float dx = 0.0f, dy = 0.0f;
               if (ComputeMatJitDelta(&dx, &dy))
               {
                  if (g_matjit_mode == 13 || g_matjit_mode == 16 || g_matjit_mode == 17 ||
                     g_matjit_mode == 18 || g_matjit_mode == 19 || g_matjit_mode == 20 ||
                     g_matjit_mode == 21)
                  {
                     CaptureSceneCbBlocks(bytes, region_offset, region_size, resource.handle, dx, dy);
                     prog.written = prog.total;
                  }
                  else if (g_matjit_mode == 25)
                     prog.written += ProbeSceneCbWindow(bytes, region_offset, region_size,
                        resource.handle);
                  else if (g_matjit_mode == 28)
                     prog.written += PatchSceneCbScanWindow(bytes, region_offset, region_size,
                        resource.handle, dx, dy);
                  else if (g_matjit_mode == 29)
                     prog.written += PatchSceneCbMatchedWindow(bytes, region_offset, region_size,
                        resource.handle, dx, dy);
                  else if (g_matjit_mode == 30)
                     prog.written += PatchSceneCbRotationWindow(bytes, region_offset, region_size,
                        resource.handle, dx, dy);
                  else if (g_matjit_mode == 32)
                     prog.written += PatchSceneCbScanWindow(bytes, region_offset, region_size,
                        resource.handle, dx, dy);
                  else if (g_matjit_mode == 36)
                     prog.written += PatchSceneCbRefWindow(bytes, region_offset, region_size,
                        resource.handle, dx, dy);
                  else if (g_matjit_mode == 37)
                     prog.written += PatchSceneCbRef37Window(bytes, region_offset, region_size,
                        resource.handle, dx, dy);
                  else if (g_matjit_mode == 38)
                  {
                     // A pass restricted writer needs the pass table first. Learning it on the fly
                     // means a fresh start only has to say "44" in matjit.txt instead of running
                     // mode 40 by hand and switching over.
                     if (g_ref_only_rt && g_p42_big_n == 0)
                        ProbeSceneCbRef40Window(bytes, region_offset, region_size, resource.handle);
                     prog.written += PatchSceneCbRef38Window(bytes, region_offset, region_size,
                        resource.handle, dx, dy);
                  }
                  else if (g_matjit_mode == 40)
                     ProbeSceneCbRef40Window(bytes, region_offset, region_size, resource.handle);
                  else if (g_matjit_mode >= 33)
                     prog.written += PatchSceneCbV2Window(bytes, region_offset, region_size,
                        resource.handle, dx, dy);
                  else
                     prog.written += PatchSceneCbBinding(bytes, region_offset, region_size,
                        resource.handle, dx, dy);
               }
            }
         }
         break;
      }
   }

   if (map == nullptr || map->handle == 0)
      return;

   // The mapped pointer dies with the unmap, so everything that writes has to happen here.
   if (map->data != nullptr)
   {
      if (map->size >= (256u << 10))   // every pool that can hold per draw constants
         ApplyCameraMatrixJitter(map->data, map->size, map->handle);

      // Every big buffer gets scanned once, on its next unmap: which one holds the per draw
      // constants is exactly what this probe is trying to find out.
      if (g_matrix_scan_request != 0 && !map->scanned)
      {
         map->scanned = true;
         ScanForRepeatedMatrix(*map);
      }
   }

   // Never leave a pointer behind that the driver already took back.
   map->data = nullptr;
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
// A1 probe: raw byte readback of an arbitrary constant buffer range. Unlike the helper
// above this keeps all four bytes of every float and works on any slot, which is what the
// "where does the scene vertex shader get its view projection" question needs. Blocking,
// so it only runs on the one diagnostic frame.
static bool DiagReadCbBytes(ID3D11DeviceContext* ctx, ID3D11Buffer* cb, UINT first, UINT num,
   UINT max_bytes, std::vector<uint8_t>& out)
{
   out.clear();
   if (ctx == nullptr || cb == nullptr)
      return false;

   D3D11_BUFFER_DESC desc = {};
   cb->GetDesc(&desc);

   UINT byte_offset = first * 16;
   UINT byte_width = (num == 0 || num == 0xFFFFFFFFu) ? desc.ByteWidth : (num * 16);
   if (byte_offset >= desc.ByteWidth)
      byte_offset = 0;
   if (byte_offset + byte_width > desc.ByteWidth)
      byte_width = desc.ByteWidth - byte_offset;
   if (byte_width > max_bytes)
      byte_width = max_bytes;
   byte_width &= ~15u;
   if (byte_width < 16)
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
   if (device.get() == nullptr)
      return false;
   com_ptr<ID3D11Buffer> staging;
   if (FAILED(device->CreateBuffer(&staging_desc, nullptr, &staging)))
      return false;

   D3D11_BOX box = { byte_offset, 0, 0, byte_offset + byte_width, 1, 1 };
   ctx->CopySubresourceRegion(staging.get(), 0, 0, 0, 0, cb, 0, &box);

   D3D11_MAPPED_SUBRESOURCE mapped = {};
   if (FAILED(ctx->Map(staging.get(), 0, D3D11_MAP_READ, 0, &mapped)))
      return false;

   out.resize(byte_width);
   memcpy(out.data(), mapped.pData, byte_width);
   ctx->Unmap(staging.get(), 0);
   return true;
}

// A1 probe: hex-free float dump, one constant buffer slot per line.
static void DiagDumpCbFloats(FILE* file, const char* tag, long draw_index, int slot, void* ptr,
   UINT first, UINT num, const std::vector<uint8_t>& bytes)
{
   fprintf(file, "%s d=%3ld slot=%d ptr=%p first=%u num=%u bytes=%u\n",
      tag, draw_index, slot, ptr, first, num, (unsigned)bytes.size());
   const size_t floats = bytes.size() / 4;
   for (size_t i = 0; i < floats; i += 4)
   {
      float quad[4] = { 0.f, 0.f, 0.f, 0.f };
      memcpy(quad, bytes.data() + i * 4, sizeof(float) * (std::min)((size_t)4, floats - i));
      fprintf(file, "  C %3d % .7e % .7e % .7e % .7e\n", (int)i, quad[0], quad[1], quad[2], quad[3]);
   }
}

// A1 probe, part 3: run the pending readbacks. Called from OnPresent, i.e. after the frame
// is submitted and the GPU has nothing queued, so Map returns immediately.
static void FlushPendingCbCopies(ID3D11Device* device)
{
   // Only while a dump is open: the readbacks belong to the frame that was just recorded,
   // and mixing them into a later frame's file would silently misalign the draw indices.
   if (g_pending_cb_copies.empty() || device == nullptr || g_pass_dump_file == nullptr)
      return;

   com_ptr<ID3D11DeviceContext> ctx;
   device->GetImmediateContext(&ctx);
   if (ctx.get() != nullptr)
   {
      if (g_cb_bytes_file == nullptr)
         fopen_s(&g_cb_bytes_file, "C:\\Users\\da7\\dev\\luma-fw\\Binaries\\vcb_out.txt", "w");
      if (g_cb_bytes_file != nullptr)
         fprintf(g_cb_bytes_file, "FRAME draws=%ld\n", (long)g_frame_draw_index);

      if (g_cb_bytes_file != nullptr)
      {
         for (const PendingCbCopy& rec : g_pending_cb_copies)
         {
            std::vector<uint8_t> bytes;
            if (DiagReadCbBytes(ctx.get(), rec.buffer.get(), rec.first, rec.num, rec.max_bytes, bytes))
               DiagDumpCbFloats(g_cb_bytes_file, rec.tag, rec.draw, rec.slot, rec.buffer.get(), rec.first, rec.num, bytes);
            else
               fprintf(g_cb_bytes_file, "%s d=%3ld READ FAILED (first=%u num=%u)\n", rec.tag, rec.draw, rec.first, rec.num);
         }
         fflush(g_cb_bytes_file);
      }
   }

   g_pending_cb_copies.clear();
}
#endif // DEVELOPMENT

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
// Third jitter carrier: the camera matrix (matjit mode 8) instead of the viewport. The
// viewport route depends on the rasterizer's 1/16 px snapping and on every pass rebuilding
// its viewport from it; the matrix is what the projection is actually derived from, so a
// shift there reaches every camera driven draw exactly once. jitter_on.txt value 3 turns
// this on (1 = viewport, 2 = jitter off with DLSS still running).
static bool g_jitter_via_matrix = false;
// Amplitude multiplier for the jitter, from the third field of jitsign.txt (default 1).
static float g_jitter_scale = 1.0f;
// Fourth field: a factor applied to the jitter value handed to DLSS only, leaving the geometry at
// the unscaled offset. Both sides have to agree on the same pixels; if the picture gets softer
// with jitter even though it does not slide, the two disagree by a constant factor and this is the
// knob that finds it (0.5, 1, 2, ... / negative flips the sign).
static float g_dlss_jitter_factor = 1.0f;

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
      // The camera patch ships in release too: Map/Unmap are the only way to reach the bytes
      // the scene VS actually reads (A2/A4), so both builds need these two.
      reshade::register_event<reshade::addon_event::map_buffer_region>(&ProbeMapBufferRegion);
      reshade::register_event<reshade::addon_event::unmap_buffer_region>(&ProbeUnmapBufferRegion);
      // Crash breadcrumbs must exist in release too: a silent exit with no
      // code/address/RIP record is exactly what cost A6 a whole round of bisection.
      InstallDiagExceptionLogger();
#if DEVELOPMENT
      // Plan A probe: log the per pass view size and drive the frame pass dump.
      InstallPassSizeHook();
      // 30 task 3.1: capture the startup callers of the composer apply function.
      InstallComposerApplyHook();
      reshade::register_event<reshade::addon_event::update_buffer_region>(&ProbeUpdateBufferRegion);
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

#if ENABLE_SR
   // The graph was rebuilt in place, so every render resolution the SR backend was
   // created with is now wrong. DLSS in particular keeps the feature (and its
   // internal buffers) at the old size, and mixing the two blew up later with a
   // corrupted heap object (fault at addon+0x53FFB, inside Luma's shader registry
   // vector, one frame after a save load). Tear the instance down and create a new
   // one for the new sizes; the upscale state is re-captured on the next frame.
   void RecreateSrInstance(ID3D11Device* native_device, DeviceData& device_data, TemplateGameDeviceData& game_device_data)
   {
      auto& state = game_device_data.upscale;
      state.captured = false;
      state.scene_w = 0;
      state.scene_h = 0;
      state.mv_copy.reset();
      state.depth_copy.reset();
      state.upscale_out.reset();
      state.upscale_srv.reset();
      state.upscale_srv_owner = nullptr;
      state.logged = false;

      auto impl_it = sr_implementations.find(device_data.sr_type);
      SR::InstanceData* instance_data = device_data.GetSRInstanceData();
      if (impl_it == sr_implementations.end() || impl_it->second == nullptr || instance_data == nullptr)
         return;
      com_ptr<IDXGIDevice> dxgi_device;
      com_ptr<IDXGIAdapter> adapter;
      if (SUCCEEDED(native_device->QueryInterface(&dxgi_device)) && dxgi_device.get() != nullptr)
         dxgi_device->GetAdapter(&adapter);
      impl_it->second->Deinit(instance_data, native_device);
      instance_data = nullptr;
      impl_it->second->Init(instance_data, native_device, adapter.get());
      device_data.sr_implementations_instances[device_data.sr_type] = instance_data;
      DiagLogF("SRRE: re-created SR instance, supported=%d render=%ux%u",
         (instance_data != nullptr && instance_data->is_supported) ? 1 : 0,
         (unsigned)g_graph_width, (unsigned)g_graph_height);
      // Release builds have no diag trace, so the size the SR backend was re-created
      // for has to go to ReShade.log too.
      char recreate_buffer[160];
      sprintf_s(recreate_buffer, "[Luma] SR: SR backend re-created for %ux%u (supported=%d)",
         (unsigned)g_graph_width, (unsigned)g_graph_height,
         (instance_data != nullptr && instance_data->is_supported) ? 1 : 0);
      reshade::log::message(reshade::log::level::info, recreate_buffer);
   }
#endif

   bool RunFinalUpscale(ID3D11Device* native_device, ID3D11DeviceContext* native_device_context,
                        DeviceData& device_data, TemplateGameDeviceData& game_device_data,
                        std::function<void()>* original_draw_dispatch_func)
   {
      auto& state = game_device_data.upscale;
      if (!g_enable_sr || device_data.sr_type == SR::Type::None || !state.captured || original_draw_dispatch_func == nullptr)
         return false;
      if (s_sr_cooldown_frames > 0)
         return false; // graph was just rebuilt in place; let the engine settle first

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
      draw_data.near_plane = 0.2f;
      draw_data.far_plane = 100000.f;
      // FSR RCAS strength, from the Luma panel "FSR Sharpness" slider (DLSS ignores it).
      draw_data.user_sharpness = fsr_sharpness;
      draw_data.jitter_x = game_device_data.jitter_px[0] * g_dlss_jitter_factor;
      draw_data.jitter_y = game_device_data.jitter_px[1] * g_dlss_jitter_factor;
      // One frame of history reset right after an in-place graph rebuild, otherwise the
      // first upscaled frame blends across two different render sizes.
      draw_data.reset = InterlockedCompareExchange(&s_sr_reset_pending, 0, 0) != 0;
      if (draw_data.reset)
         InterlockedExchange(&s_sr_reset_pending, 0);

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
      const char* composite_sr_name = (sr_it->first == SR::Type::FSR) ? "FSR 3" : (sr_it->first == SR::Type::DLSS ? "DLSS" : "SR");
      sprintf_s(sr_buffer, "SR: %s upscaling the final composite (%ux%u -> %ux%u)", composite_sr_name, state.scene_w, state.scene_h, out_w, out_h);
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
      if (s_sr_cooldown_frames > 0)
         return false; // graph was just rebuilt in place; let the engine settle first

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
      // Camera planes (DLSS ignores them, FSR 3 linearises depth with them). The engine
      // uses reverse-Z with an effectively infinite far plane (clip.z - clip.w is a
      // constant -0.2 in the TAA pass), so near = 0.2 and far is "very far".
      // FSR.cpp swaps these when inverted_depth is set, so they are given normal semantics.
      draw_data.near_plane = 0.2f;
      draw_data.far_plane = 100000.f;
      // FSR RCAS strength, from the Luma panel "FSR Sharpness" slider (DLSS ignores it).
      draw_data.user_sharpness = fsr_sharpness;
      draw_data.jitter_x = game_device_data.jitter_px[0] * g_dlss_jitter_factor;
      draw_data.jitter_y = game_device_data.jitter_px[1] * g_dlss_jitter_factor;
      // One frame of history reset right after an in-place graph rebuild (see above).
      draw_data.reset = InterlockedCompareExchange(&s_sr_reset_pending, 0, 0) != 0;
      if (draw_data.reset)
         InterlockedExchange(&s_sr_reset_pending, 0);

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
      const char* sr_name = (sr_it->first == SR::Type::FSR) ? "FSR 3" : (sr_it->first == SR::Type::DLSS ? "DLSS" : "SR");
      if (drawn)
         SrLog(4, "SR: %s is running (%ux%u -> %ux%u, inverted depth, camera motion vectors)", sr_name, scene_w, scene_h, settings_data.output_width, settings_data.output_height);
      else
         SrLog(5, "SR: %s Draw() failed, is the output texture UAV capable?", sr_name);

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
      if (g_inject_jitter && !g_jitter_via_matrix && is_graphics_draw && !is_custom_pass)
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

#if !DEVELOPMENT
      // Release delivery: the same per draw learning mode 24 does in the development build.
      // No plan table, no probes: one b0 query per draw, in the frame the block is patched in,
      // because that is the only configuration that both moves the picture and stays alive.
      if (g_matjit_mode == 24)
      {
         const LONG draw_index = InterlockedIncrement(&g_patch_draw_index) - 1;
         if (draw_index == 0)
            ResetScenePlan();
         LearnExactCbBindingNocache(native_device_context);
      }
#endif

#if DEVELOPMENT
      // Plan A probe: append this draw to the frame dump while one is open. Queried
      // state is cheap here (only runs for the one frame out of kPassDumpInterval).
      {
         const LONG frame_draw_index = InterlockedIncrement(&g_frame_draw_index) - 1;

         // Mode 8: what the scene VS binds (handle + first) is a property of the draw index,
         // so it comes out of the plan instead of a query per draw (see SceneDrawPlan). The
         // two probes use the same plan: they report what the sweep found.
         if ((g_matjit_mode == 8 || g_matjit_mode == 9 || g_matjit_mode == 10 || g_matjit_mode == 15 ||
            g_matjit_mode == 13 || g_matjit_mode == 16 || g_matjit_mode == 17 || g_matjit_mode == 18 ||
            g_matjit_mode == 19 || g_matjit_mode == 20 || g_matjit_mode == 21 || g_matjit_mode == 22 ||
            g_matjit_mode == 23) && ScenePlanWants(frame_draw_index))
            LearnSceneDrawPlan(native_device_context, frame_draw_index);

         // Mode 24: the A4 delivery without the plan. Every draw is asked for its b0 in the same
         // frame its block gets patched, because the plan's (handle, first) drifts from frame to
         // frame: mode 8, since A5 reads it out of the table, no longer moves the picture at all.
         NoteDiagThread(g_diag_draw_threads);
         if (g_matjit_mode == 24 || (g_matjit_mode >= 25 && g_matjit_mode <= 30) ||
            g_matjit_mode == 32 || g_matjit_mode == 33 || g_matjit_mode == 34 ||
            g_matjit_mode == 35 || g_matjit_mode == 36 || g_matjit_mode == 37 ||
            g_matjit_mode == 38 || g_matjit_mode == 40)
         {
            if (frame_draw_index == 0)
            {
               // A big change in draw count means the scene changed and the memoised verdicts
               // may belong to a different set of blocks.
               ResetScenePlan();
            }
            g_diag_phase.stage = 1;
            g_diag_phase.frame = g_pass_frame_id;
            g_diag_phase.draw = frame_draw_index;
            // 25-30 ask every vertex slot and remember the pass, 24 asks slot 0 only.
            if (g_matjit_mode >= 25)
               LearnExactCbBindingSlots(native_device_context);
            else
               LearnExactCbBindingNocache(native_device_context);
            g_diag_phase.stage = 0;
            g_scene_plan_draws = frame_draw_index + 1;
         }
         g_cur_draw_index = frame_draw_index;

         // Mode 12: cost probe only. Asks every draw for its b0 (no viewport query, the
         // filter is "is this one of the pinned pool handles") and counts the hits, so the
         // price of the per draw query that a rebind based delivery would need is known
         // before building it.
         if (g_matjit_mode == 12)
            ProbeCbQueryCost(native_device_context);

         if (g_matjit_mode == 31)
            ProbeViewportHistogram(native_device_context);

         // Mode 13/16 deliver the shift from our own constant buffer; that has to happen
         // around the draw itself, so it runs at the end of this function (WrapRebindDraw).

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
            // A1 probe: which vertex side constant buffer does this draw see? Printed as
            // ptr#first+num so the offline script can group draws without knowing the pool.
            ID3D11Buffer* raw_vcb[4] = {};
            UINT vcb_first[4] = {};
            UINT vcb_num[4] = {};
            com_ptr<ID3D11DeviceContext1> dump_ctx1;
            native_device_context->QueryInterface(&dump_ctx1);
            if (dump_ctx1.get() != nullptr)
               dump_ctx1->VSGetConstantBuffers1(0, 4, &raw_vcb[0], vcb_first, vcb_num);
            else
               native_device_context->VSGetConstantBuffers(0, 4, &raw_vcb[0]);

            if (vp_count == 1)
               fprintf(g_pass_dump_file, " vp=%.0fx%.0f+%.0f+%.0f", vp.Width, vp.Height, vp.TopLeftX, vp.TopLeftY);
            for (int slot = 0; slot < 4; ++slot)
               fprintf(g_pass_dump_file, " vcb%d=%p#%u+%u", slot,
                  (void*)raw_vcb[slot], vcb_first[slot], vcb_num[slot]);
            fprintf(g_pass_dump_file, "%s\n", is_custom_pass ? " CUSTOM" : "");

            // A1 probe, part 2: do NOT read the buffers here. A blocking Map in the middle
            // of the frame is exactly the 4 ms stall stage 3 removed, and with a dozen of
            // them the game can wedge. Only remember the interesting bindings; the copy
            // happens at the next present, with the GPU idle (see FlushPendingCbCopies).
            {
               const unsigned int graph_w = (unsigned int)g_graph_width;
               const unsigned int graph_h = (unsigned int)g_graph_height;
               const bool scene_sized = (vp_count == 1 && graph_w > 0 &&
                  (unsigned int)vp.Width == graph_w && (unsigned int)vp.Height == graph_h);
               if (scene_sized && dump_dsv.get() != nullptr)
               {
                  for (int slot = 0; slot < 4 && g_cb_dump_count < 8; ++slot)
                  {
                     if (raw_vcb[slot] == nullptr || vcb_num[slot] == 0)
                        continue;
                     const uint64_t key = ((uint64_t)(uintptr_t)raw_vcb[slot] << 20) ^ ((uint64_t)vcb_first[slot] << 4) ^ vcb_num[slot];
                     if (!g_cb_dump_keys.insert(key).second)
                        continue;
                     PendingCbCopy rec;
                     rec.buffer = raw_vcb[slot];
                     rec.first = vcb_first[slot];
                     rec.num = vcb_num[slot];
                     rec.max_bytes = 1024;
                     rec.tag = "VCB";
                     rec.draw = (long)frame_draw_index;
                     rec.slot = slot;
                     g_pending_cb_copies.push_back(std::move(rec));
                     ++g_cb_dump_count;
                  }
               }

               // The TAA pass' own cb0, same frame, is the reference the VS blocks get
               // matched against: the only buffer whose layout is already decoded (c23 =
               // ViewProj), so it tells us what the matrix we are hunting looks like.
               if (diag_has_ps && original_shader_hashes.pixel_shaders[0] == taa_ps_hash && !g_taa_cb_dumped)
               {
                  ID3D11Buffer* raw_pcb = nullptr;
                  UINT pcb_first = 0;
                  UINT pcb_num = 0;
                  com_ptr<ID3D11DeviceContext1> pctx1;
                  native_device_context->QueryInterface(&pctx1);
                  if (pctx1.get() != nullptr)
                     pctx1->PSGetConstantBuffers1(0, 1, &raw_pcb, &pcb_first, &pcb_num);
                  else
                     native_device_context->PSGetConstantBuffers(0, 1, &raw_pcb);
                  if (raw_pcb != nullptr)
                  {
                     g_taa_cb_dumped = true;
                     PendingCbCopy rec;
                     rec.buffer = raw_pcb;
                     rec.first = pcb_first;
                     rec.num = pcb_num;
                     rec.max_bytes = 4096;
                     rec.tag = "TCB";
                     rec.draw = (long)frame_draw_index;
                     rec.slot = 0;
                     g_pending_cb_copies.push_back(std::move(rec));
                     raw_pcb->Release();
                  }
               }
            }

            for (int slot = 0; slot < 4; ++slot)
               if (raw_vcb[slot] != nullptr)
                  raw_vcb[slot]->Release();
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
            memcpy(g_taa_cam, &cam_data[4], sizeof(float) * 16);
            InterlockedExchange(&g_taa_cam_valid, 1);
            {
               int n = (int)cam_data.size();
               if (n > kTaaCbMax)
                  n = kTaaCbMax;
               memcpy(g_taa_cb, cam_data.data(), sizeof(float) * (size_t)n);
               InterlockedExchange(&g_taa_cb_len, n);
            }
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

#if DEVELOPMENT
      // Mode 13/16: bind our own copy, let the draw run, put the engine's binding back.
      if ((g_matjit_mode == 13 || g_matjit_mode == 16 || g_matjit_mode == 17 || g_matjit_mode == 19 ||
         g_matjit_mode == 20 || g_matjit_mode == 21) &&
         original_draw_dispatch_func != nullptr &&
         WrapRebindDraw(native_device, native_device_context, g_cur_draw_index, original_draw_dispatch_func))
         return DrawOrDispatchOverrideType::Replaced;
#endif
      return DrawOrDispatchOverrideType::None; // Don't cancel the original draw call
   }
   void OnPresent(ID3D11Device* native_device, DeviceData& device_data) override
   {
      // Frame boundary: the only safe place to tear down and rebuild engine resources.
      ApplyPendingViewScale();
#if DEVELOPMENT
      MaybeAutoApplyFromFile();
      LogPostReplay();
#endif
      if (s_sr_cooldown_frames > 0)
         InterlockedDecrement(&s_sr_cooldown_frames);
      auto& game_device_data = GetGameDeviceData(device_data);
      // A panel switch between DLSS and FSR keeps our upscale state (a full size
      // output texture plus a captured MV/depth pair) from the previous backend.
      // Drop it so the new backend starts from a clean capture instead of being
      // handed resources laid out for the other one.
      {
         static int s_last_sr_type = -1;
         if ((int)device_data.sr_type != s_last_sr_type)
         {
            if (s_last_sr_type != -1)
            {
               auto& st = game_device_data.upscale;
               st.captured = false;
               st.scene_w = 0;
               st.scene_h = 0;
               st.mv_copy.reset();
               st.depth_copy.reset();
               st.upscale_out.reset();
               st.upscale_srv.reset();
               st.upscale_srv_owner = nullptr;
               st.logged = false;
               DiagLogF("SRTYPE: switched %d -> %d, upscale state cleared", s_last_sr_type, (int)device_data.sr_type);
               // Release builds have no diag trace. Runtime backend switches are the one
               // thing that has ever deadlocked this addon (see _sr_research/33), so the
               // switch itself has to show up in ReShade.log.
               {
                  char switch_buffer[160];
                  sprintf_s(switch_buffer, "[Luma] SR: backend switched %d -> %d at runtime", s_last_sr_type, (int)device_data.sr_type);
                  reshade::log::message(reshade::log::level::info, switch_buffer);
               }
            }
            s_last_sr_type = (int)device_data.sr_type;
         }
      }
      if (InterlockedExchange(&s_sr_recreate_pending, 0) != 0)
      {
#if ENABLE_SR
         RecreateSrInstance(native_device, device_data, game_device_data);
#endif
      }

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
      LogViewStateSlot();
#endif

#if DEVELOPMENT
      // Plan A probe: frame boundary for the pass dump. Opened here so the draws that
      // follow land in the file (the engine builds and draws the whole graph between two
      // presents) and closed at the next present. The A1 constant buffer readbacks run
      // here, before the file is closed and with the GPU idle.
      // A2 probe: trigger the one-off scan of the big upload buffer on a full scene frame.
      if (!g_matrix_scan_done && g_pass_frame_id > 300 &&
         g_frame_draw_index > 4000 && g_frame_draw_index < 5600)
         InterlockedExchange(&g_matrix_scan_request, 1);

      FlushPendingCbCopies(native_device);
      if (g_pass_dump_file != nullptr)
         PassDumpEnd();
      else if (!g_pass_dump_done && g_pass_frame_id > 300 &&
         g_frame_draw_index > 4000 && g_frame_draw_index < 5600)
         PassDumpBegin(); // Gameplay only, and only a full scene frame: the draw count
                          // swings from ~50 (menus) to ~6500 (transitions).
      if (g_matjit_mode == 8 || g_matjit_mode == 9 || g_matjit_mode == 10 || g_matjit_mode == 15 ||
         g_matjit_mode == 13 || g_matjit_mode == 16 || g_matjit_mode == 17 || g_matjit_mode == 18 ||
         g_matjit_mode == 19 || g_matjit_mode == 20 || g_matjit_mode == 21 || g_matjit_mode == 22 ||
         g_matjit_mode == 23)
         TickScenePlan();
      // Mode 24 heartbeat: the exits are silent, so one short line every 15 frames is the only
      // record of how far the frame that killed the process got. It also reports how many
      // threads reached the hooks, which is the first thing to check when a table read by one
      // hook is written by another.
      if (g_matjit_mode == 24 && (g_pass_frame_id % 15) == 0)
      {
         char draw_tids[64];
         char unmap_tids[64];
         FormatDiagThreads(draw_tids, sizeof(draw_tids), g_diag_draw_threads);
         FormatDiagThreads(unmap_tids, sizeof(unmap_tids), g_diag_unmap_threads);
         DiagLogF("MATJIT beat f=%ld draws=%ld binds=%d calls=%ld wrote=%ld px=%.3f %.3f dthreads=[%s] uthreads=[%s]",
            (long)g_pass_frame_id, (long)g_frame_draw_index, g_scene_bind_count,
            (long)g_patch_calls, (long)g_patch_written, g_matjit_px[0], g_matjit_px[1],
            draw_tids, unmap_tids);
      }
      g_rebind_this_frame = 0;
      g_cur_draw_index = -1;
      g_frame_draw_index = 0;
      ++g_pass_frame_id;
#endif
#if !DEVELOPMENT
      // Frame boundary for the release delivery. The binding table is rebuilt every frame, so
      // the draw counter restarts here, and the same two toggle files the development build
      // uses are read here so a released build can be A/B tested without a rebuild.
      g_patch_draw_index = 0;
      ++g_pass_frame_id;
      {
         static int s_cfg_tick = 0;
         if ((++s_cfg_tick % 20) == 0)
         {
            FILE* toggle = nullptr;
            if (fopen_s(&toggle, "C:\\Users\\da7\\dev\\luma-fw\\Binaries\\jitter_on.txt", "r") == 0 && toggle != nullptr)
            {
               int value = 0;
               if (fscanf_s(toggle, "%d", &value) == 1)
               {
                  g_inject_jitter = (value != 0);
                  g_jitter_force_zero = (value == 2);
                  g_jitter_via_matrix = (value == 3);
               }
               fclose(toggle);
            }
            FILE* mat_toggle = nullptr;
            if (fopen_s(&mat_toggle, "C:\\Users\\da7\\dev\\luma-fw\\Binaries\\matjit.txt", "r") == 0 && mat_toggle != nullptr)
            {
               int mode = 0;
               float px = 1.0f;
               float py = 0.0f;
               const int got = fscanf_s(mat_toggle, "%d %f %f", &mode, &px, &py);
               // The file must not fight the jitter for the mode and the offset when the
               // matrix is carrying it.
               if (got >= 1 && !g_jitter_via_matrix)
               {
                  g_matjit_px[0] = px;
                  g_matjit_px[1] = (got >= 3) ? py : 0.0f;
                  if (mode < 0 || mode > 24)
                     mode = 0;
                  InterlockedExchange(&g_matjit_mode, mode);
               }
               fclose(mat_toggle);
            }
         }

         // The release build has no diag trace, so the only proof that the patch is live has to
         // go to ReShade.log: one line every ~4 s (the same convention the view size hook uses).
         static int s_report_tick = 0;
         if ((++s_report_tick % 240) == 0)
         {
            char buffer[192];
            sprintf_s(buffer, "[Luma] SR: camera patch mode=%ld px=%.3f %.3f binds=%d writes=%ld",
               (long)g_matjit_mode, g_matjit_px[0], g_matjit_px[1], g_scene_bind_count,
               (long)g_patch_written);
            reshade::log::message(reshade::log::level::info, buffer);
         }
      }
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
      // g_jitter_scale multiplies the amplitude on both sides at once (the geometry patch reads
      // the same jitter_px this hands to DLSS). A large amplitude is the cheapest way to tell
      // "DLSS compensates the jitter" (image stays sharp and still) from "DLSS ignores it" (the
      // whole frame visibly slides by that many pixels).
      game_device_data.jitter_px[0] = use_jitter ? roundf(jx * 16.f) / 16.f * g_jitter_scale : 0.f;
      game_device_data.jitter_px[1] = use_jitter ? roundf(jy * 16.f) / 16.f * g_jitter_scale : 0.f;
      game_device_data.jitter_used_this_frame = false;

      // Matrix jitter: the camera patch below (matjit mode 8) gets the exact number DLSS is
      // told, so the sample really sits where DLSS assumes it does. Set here, read during the
      // next frame's draws, i.e. the same value the DLSS draw of that frame passes on.
      if (g_jitter_via_matrix)
      {
         // The delivery mode now comes from matjit.txt like any other (it used to be forced to
         // mode 24 here, which is why A9 jitter only ever ran the dead path); only the pixel
         // offset is taken from the jitter, so the file cannot fight DLSS for it.
         g_matjit_px[0] = game_device_data.jitter_px[0];
         g_matjit_px[1] = game_device_data.jitter_px[1];
      }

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
               g_jitter_via_matrix = (value == 3);   // 3 = jitter through the camera matrix
            }
            fclose(toggle);
         }

         // A3: pixel offset on the camera matrix, picked from a file so the row/column
         // convention can be tried without a rebuild. "<mode> <px_x> <px_y>".
         FILE* sign_toggle = nullptr;
         if (fopen_s(&sign_toggle, "C:\\Users\\da7\\dev\\luma-fw\\Binaries\\jitsign.txt", "r") == 0 && sign_toggle != nullptr)
         {
            int sx = 1;
            int sy = 1;
            int scale = 1;
            float dlss_factor = 1.0f;
            const int got_sign = fscanf_s(sign_toggle, "%d %d %d %f", &sx, &sy, &scale, &dlss_factor);
            if (got_sign >= 1)
            {
               g_ref_sign[0] = (sx < 0) ? -1.0f : 1.0f;
               g_ref_sign[1] = (got_sign >= 2 && sy < 0) ? -1.0f : 1.0f;
               g_jitter_scale = (got_sign >= 3 && scale > 0 && scale <= 32) ? (float)scale : 1.0f;
               g_dlss_jitter_factor = (got_sign >= 4) ? dlss_factor : 1.0f;
            }
            fclose(sign_toggle);
         }

         FILE* mat_toggle = nullptr;
         if (fopen_s(&mat_toggle, "C:\\Users\\da7\\dev\\luma-fw\\Binaries\\matjit.txt", "r") == 0 && mat_toggle != nullptr)
         {
            int mode = 0;
            float px = 1.0f;
            float py = 0.0f;
            int slot_field = -1;
            const int got = fscanf_s(mat_toggle, "%d %f %f %d", &mode, &px, &py, &slot_field);
            // While the matrix carries the DLSS jitter, the file must not fight it for
            // the mode and the pixel offset.
            if (got >= 1)
            {
               // With the matrix carrying the jitter the offset belongs to DLSS, but the mode
               // still has to be readable or the delivery path cannot be changed without a
               // restart.
               if (!g_jitter_via_matrix)
               {
                  g_matjit_px[0] = px;
                  g_matjit_px[1] = (got >= 3) ? py : 0.0f;
               }
               // 25 = slot/window probe, 26/27 = patch slot 1 / slot 0 only, 28 = patch at the
               // offset the window scan finds, 33-35 = the structural camera detector.
               if (mode < 0 || mode > 44)
                  mode = 0;
               // 39/41 are 38 with a different shift convention; the rest of the wiring is shared.
               // 43 is the combination the mode 42 dump called for: the block is v*M (clip x is
               // column 0, clip w is column 3), so the offset goes into the column, and only the
               // pass that actually draws the visible geometry is written.
               g_ref_swap_axes = (mode == 39);
               // 44 is 43 with "every heavy pass" instead of one index.
               g_ref_column_shift = (mode == 41 || mode == 43 || mode == 44);
               g_ref_only_rt = (mode == 42 || mode == 43 || mode == 44);
               g_p42_pair_big = (mode == 44);
               g_p42_idx = ((mode == 42 || mode == 43) && got >= 4 && slot_field >= 0 && slot_field < 8) ? slot_field : -1;
               // Same field, honoured by the mode 40 report as well: "40 0 0 3" selects pass 3.
               g_p42_want_idx = (got >= 4 && slot_field >= 0 && slot_field < 8) ? slot_field : -1;
               if (mode == 39 || mode == 41 || mode == 42 || mode == 43 || mode == 44)
                  mode = 38;
               g_v2_require_pos = (mode == 35) ? 1 : 0;
               // A fourth field pins the patch to one slot ("28 16 0 0"); without it mode 26/27
               // pick their slot and everything else listens to all four.
               // Mode 42 takes the fourth field as a pass index instead, so the bind learning must
               // keep every vertex slot.
               // Mode 40 uses the fourth field as a pass index too, and must keep learning every
               // slot or the view projection (always in slot 0) never shows up in its report.
               g_matjit_slot_filter = (mode == 40 || mode == 42 || mode == 43 || mode == 44) ? -1
                  : (got >= 4) ? ((slot_field < 0 || slot_field >= kSlotProbeMax) ? -1 : slot_field)
                               : ((mode == 26) ? 1 : (mode == 27) ? 0 : -1);
               InterlockedExchange(&g_matjit_mode, mode); // 3 = learn the layout, 1/2 = patch
               // 32 is the window scan spread over every map of the frame. Mode 24-30 only look
               // at the first map of a handle per frame, and this engine maps a pool thousands of
               // times per frame, so the blocks written later never got patched at all - mode 15
               // (which does patch on every map) is the one A5 measured as actually moving the
               // picture. The scan is idempotent per value, so repeating it is safe.
               // 34 = the new detector spread over every map of the frame: the pool is mapped
               // thousands of times per frame and later writes overwrite an earlier patch in the
               // same slot, which is why every "patch once per frame" mode ends at dx=+0.
               g_patch_every_map = (mode == 15 || mode == 22 || mode == 23 || mode == 32 ||
                  mode == 34 || mode == 35 || mode == 38);
            }
            fclose(mat_toggle);
         }

         if (g_matjit_mode == 12)
            DiagLogF("MATJIT querycost draws=%ld hits=%ld binds=%d",
               (long)g_cb_query_draws, (long)g_cb_query_hits, g_scene_bind_count);

         if (g_matjit_mode == 13 || g_matjit_mode == 16 || g_matjit_mode == 17 ||
            g_matjit_mode == 18 || g_matjit_mode == 19 || g_matjit_mode == 20 ||
            g_matjit_mode == 21)
         {
            int captured = 0;
            for (int i = 0; i < g_scene_bind_count; ++i)
               captured += g_scene_binds[i].captured ? 1 : 0;
            DiagLogF("MATJIT rebind binds=%d captured=%d created=%ld draws=%ld uploads=%ld",
               g_scene_bind_count, captured, (long)g_rebind_created, (long)g_rebind_draws,
               (long)g_rebind_uploads);
         }

         if (g_matjit_mode == 8 || g_matjit_mode == 15 || g_matjit_mode == 9 || g_matjit_mode == 22 ||
            g_matjit_mode == 23 || g_matjit_mode == 24 || g_matjit_mode == 25 ||
            g_matjit_mode == 26 || g_matjit_mode == 27 || g_matjit_mode == 28 ||
            g_matjit_mode == 29 || g_matjit_mode == 30 || g_matjit_mode == 32 ||
            g_matjit_mode == 33 || g_matjit_mode == 34 || g_matjit_mode == 35 ||
            g_matjit_mode == 36 || g_matjit_mode == 37 || g_matjit_mode == 38 ||
            g_matjit_mode == 40)
         {
            int mapseen = 0, hit = 0, miss = 0;
            for (int i = 0; i < g_scene_bind_count; ++i)
            {
               mapseen += g_scene_binds[i].mapseen ? 1 : 0;
               hit += (g_scene_binds[i].state == 1) ? 1 : 0;
               miss += (g_scene_binds[i].state == 2) ? 1 : 0;
            }
            DiagLogF("MATJIT binds=%d mapseen=%d hit=%d miss=%d dropped=%ld unmap_ev=%ld patched=%ld calls=%ld resolved=%ld wrote=%ld",
               g_scene_bind_count, mapseen, hit, miss, (long)g_bind_dropped, (long)g_bind_unmap_events,
               (long)g_bind_patch_count, (long)g_patch_calls, (long)g_patch_resolved,
               (long)g_patch_written);
            g_patch_calls = 0;
            g_patch_resolved = 0;
            g_patch_written = 0;
         }

         // Mode 25 report: which slot holds the camera, at which constant inside the window,
         // and which pass the camera carrying binds feed. Every 60 frames keeps it readable.
         if (g_matjit_mode == 25 && (g_pass_frame_id % 60) == 0)
            LogSlotProbe();
         if (g_matjit_mode == 29 && (g_pass_frame_id % 120) == 0)
            LogMatchProbe();
         if (g_matjit_mode == 30 && (g_pass_frame_id % 120) == 0)
            LogRotationProbe();
         if (g_matjit_mode == 31 && (g_pass_frame_id % 120) == 0)
            LogVpHistogram();
         if (g_matjit_mode == 36 && (g_pass_frame_id % 60) == 0)
            LogRefProbe();
         if (g_matjit_mode == 37 && (g_pass_frame_id % 120) == 0)
            LogRef37Probe();
         if (g_matjit_mode == 38 && (g_pass_frame_id % 120) == 0)
            LogRef38Probe();
         if (g_matjit_mode == 40 && (g_pass_frame_id % 120) == 0)
            LogP40Probe();
         // Same report, but produced while a restricted writer is already running, so the pass
         // table it fills is the one that writer needs.
         if (g_matjit_mode == 38 && g_ref_only_rt && g_p42_big_n == 0 &&
            (g_pass_frame_id % 60) == 0)
            LogP40Probe();
         if (g_matjit_mode >= 33 && g_matjit_mode <= 35 && (g_pass_frame_id % 120) == 0)
            LogV2Probe();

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

      // ---- upscale quality (render scale) ----
      // The hooked function (NDSEffectPassResource::vfunc+0xA0) is a self contained
      // "rebuild every post chain resource for this size", so a scale change no longer
      // needs a restart: the slider updates the live scale, writes sr_rate.txt (what a
      // fresh start reads) and asks OnPresent to replay the engine's own rebuild at the
      // next frame boundary once the value has been stable for a moment. FSR re-creates
      // its context on its own (UpdateSettings), DLSS takes the sizes per frame.
      static float s_scale_slider = -1.0f;
      if (s_scale_slider < 0.0f)
         s_scale_slider = s_view_scale;
      ImGui::Text("Upscale quality");
      if (ImGui::SliderFloat("##sr_render_scale", &s_scale_slider, 0.5f, 1.0f, "%.3f") && !s_panel_slider_off)
      {
         s_view_scale = s_scale_slider;
         WriteSrRateFile(s_scale_slider);
         s_scale_pending = true;
         if (s_live_apply_enabled)
         {
            InterlockedExchange(&s_apply_change_tick, (LONG)GetTickCount());
            InterlockedExchange(&s_apply_pending, 1);
         }
      }
      ImGui::Text("  render %ux%u -> output %ux%u  (%.2fx)", (unsigned)g_graph_width,
         (unsigned)g_graph_height, (unsigned)device_data.output_resolution.x,
         (unsigned)device_data.output_resolution.y,
         (s_scale_slider > 0.0f) ? (1.0f / s_scale_slider) : 1.0f);
      ImGui::Text(s_live_apply_enabled ? (s_scale_pending ? "  applying at the next frame boundary"
                                                          : "  applied immediately (saved to sr_rate.txt for the next launch)")
                                       : "  takes effect after a restart of the game (live_apply.txt = 0)");
      ImGui::Separator();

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
