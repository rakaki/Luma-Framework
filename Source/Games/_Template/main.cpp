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
      data.GameData.Pad0 = 0.f;
   }

#if ENABLE_SR
   // Takes over the engine TAA pass with DLSS/FSR.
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

      SR::SettingsData settings_data;
      settings_data.output_width = scene_w;
      settings_data.output_height = scene_h;
      settings_data.render_width = scene_w;   // stage 1: native resolution, DLAA-like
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
         SrLog(4, "SR: DLSS is running (%ux%u, inverted depth, camera motion vectors)", scene_w, scene_h);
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
      if (g_inject_jitter && is_graphics_draw && !is_custom_pass && !game_device_data.jitter_used_this_frame)
      {
         com_ptr<ID3D11DepthStencilView> scene_dsv;
         native_device_context->OMGetRenderTargets(0, nullptr, &scene_dsv);
         if (scene_dsv.get() != nullptr)
         {
            UINT vp_count = D3D11_VIEWPORT_AND_SCISSORRECT_OBJECT_COUNT_PER_PIPELINE;
            D3D11_VIEWPORT viewports[D3D11_VIEWPORT_AND_SCISSORRECT_OBJECT_COUNT_PER_PIPELINE];
            native_device_context->RSGetViewports(&vp_count, viewports);

            const unsigned int scene_w = (unsigned int)device_data.render_resolution.x;
            const unsigned int scene_h = (unsigned int)device_data.render_resolution.y;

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
            DiagLogF("DIAG new ps %08X at draw %d", ps_hash, draw_index);
      }

      if (diag_has_ps && original_shader_hashes.Contains(taa_ps_hash, reshade::api::shader_stage::pixel))
      {
         const int hit = ++s_taa_hits;
         if (hit <= 3 || (hit % 15) == 0)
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
      if (diag_has_ps && original_shader_hashes.Contains(taa_ps_hash, reshade::api::shader_stage::pixel))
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
      // Super resolution takeover of the TAA pass.
      // ---------------------------------------------------------------------
      if (diag_has_ps && original_shader_hashes.Contains(taa_ps_hash, reshade::api::shader_stage::pixel))
      {
         if (RunSuperResolution(native_device, native_device_context, device_data, game_device_data, original_draw_dispatch_func))
            return DrawOrDispatchOverrideType::Replaced; // Draw already ran, DLSS overwrote its output
      }

      return DrawOrDispatchOverrideType::None; // Don't cancel the original draw call
   }
   void OnPresent(ID3D11Device* native_device, DeviceData& device_data) override
   {
      auto& game_device_data = GetGameDeviceData(device_data);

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
