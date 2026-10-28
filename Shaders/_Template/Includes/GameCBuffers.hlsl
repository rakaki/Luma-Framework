#ifndef LUMA_GAME_CB_STRUCTS
#define LUMA_GAME_CB_STRUCTS

#ifdef __cplusplus
// This include is needed to allow reading shader types from c++.
#include "../../../Source/Core/includes/shader_types.h"
#endif

// Mirrors c++ name spaces.
namespace CB
{
	// Define the game specific cbuffer settings here. They don't need 4 bytes alignment.
	struct LumaGameSettings
	{
		float GameSetting01;
		uint GameSetting02;
	};
	
// Define the game specific cbuffer (instance/pass) data here
// Per pass data consumed by the TAA replacement shader to build motion vectors.
// The "current" camera is read straight from the engine's own $Params cbuffer (b0),
// only the previous frame has to be smuggled through here.
struct LumaGameData
{
float4 PrevCamRight;   // xyz = right vector, w = tan(fovX/2)
float4 PrevCamUp;      // xyz = up vector,    w = tan(fovY/2)
float4 PrevCamFront;   // xyz = front vector
float4 PrevCamPos;     // xyz = camera position
float2 OutputSize;     // full output/swapchain size, for converting UV deltas to pixels
float  PrevCamValid;   // 1 when PrevCam* holds a real previous frame
float  Pad0;
};
}

#endif // LUMA_GAME_CB_STRUCTS
