/**
 * @file usage_graphics.cpp
 *
 * Fills the graphics snapshot of usage statistics (usage_graphics.hpp) from the game's options and, in the classic
 * executable, its SDL window and renderer. Under the Toxoid host the window and the GPU belong to the host, which
 * hands them over with HostSetUsageGraphics.
 */
#include "usage_graphics.hpp"

#include <string>

#include "engine/render/hd_graphics.hpp"
#include "host/host_hooks.hpp"
#include "options.h"
#include "utils/display.h"

#ifdef DAMNATIONX_HOST_LIB
#include "host/host_internal.hpp"
#include "utils/file_util.h"
#endif

#if !defined(USE_SDL1) && !defined(USE_SDL3)
#define DX_USAGE_SDL2_WINDOW
#ifdef __APPLE__
#include <objc/message.h>
#include <objc/runtime.h>
#endif
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <d3d9.h>
#if SDL_VERSION_ATLEAST(2, 0, 16)
#include <d3d11.h>
#include <dxgi.h>
#endif
#endif
#endif

namespace devilution::usage_metrics {

namespace {

/** HostSetUsageGraphics. The host and the game thread take turns (host_hooks.hpp), so no lock is needed. */
std::string HostFacts;

#ifdef DX_USAGE_SDL2_WINDOW
uint16_t Pixels(int value)
{
	return static_cast<uint16_t>(std::clamp<int>(value, 0, MaxPixels));
}

struct Gpu {
	std::string name;
	std::string driver;
	uint32_t vendorId = 0;
};

#ifdef _WIN32
#define DX_GL_CALL __stdcall
#else
#define DX_GL_CALL
#endif

/** What the renderer's API says about its GPU, where that is cheap: OpenGL, Metal and Direct3D 9 / 11. */
Gpu ProbeGpu(SDL_Renderer *sdlRenderer, std::string_view api)
{
	Gpu gpu;
	if (api.starts_with("opengl")) {
		using GetString = const unsigned char *(DX_GL_CALL *)(unsigned);
		const auto getString = reinterpret_cast<GetString>(SDL_GL_GetProcAddress("glGetString"));
		const auto text = [getString](unsigned name) {
			const unsigned char *value = getString != nullptr ? getString(name) : nullptr;
			return value != nullptr ? std::string(reinterpret_cast<const char *>(value)) : std::string();
		};
		gpu.name = text(0x1F01);   // GL_RENDERER
		gpu.driver = text(0x1F02); // GL_VERSION
	}
#ifdef __APPLE__
	if (api == "metal") {
		void *layer = SDL_RenderGetMetalLayer(sdlRenderer);
		const auto send = reinterpret_cast<void *(*)(void *, SEL)>(objc_msgSend);
		void *device = layer != nullptr ? send(layer, sel_registerName("device")) : nullptr;
		void *name = device != nullptr ? send(device, sel_registerName("name")) : nullptr;
		const auto utf8 = reinterpret_cast<const char *(*)(void *, SEL)>(objc_msgSend);
		const char *text = name != nullptr ? utf8(name, sel_registerName("UTF8String")) : nullptr;
		if (text != nullptr) gpu.name = text;
	}
#endif
#ifdef _WIN32
	const auto version = [](uint32_t high, uint32_t low) {
		return std::format("{}.{}.{}.{}", high >> 16, high & 0xFFFF, low >> 16, low & 0xFFFF);
	};
	if (api == "direct3d") {
		if (IDirect3DDevice9 *device = SDL_RenderGetD3D9Device(sdlRenderer)) {
			IDirect3D9 *d3d = nullptr;
			D3DDEVICE_CREATION_PARAMETERS params {};
			D3DADAPTER_IDENTIFIER9 id {};
			if (SUCCEEDED(device->GetDirect3D(&d3d)) && SUCCEEDED(device->GetCreationParameters(&params))
			    && SUCCEEDED(d3d->GetAdapterIdentifier(params.AdapterOrdinal, 0, &id))) {
				gpu.name = id.Description;
				gpu.driver = version(id.DriverVersion.HighPart, id.DriverVersion.LowPart);
				gpu.vendorId = id.VendorId;
			}
			if (d3d != nullptr) d3d->Release();
			device->Release();
		}
	}
#if SDL_VERSION_ATLEAST(2, 0, 16)
	if (api == "direct3d11") {
		if (ID3D11Device *device = SDL_RenderGetD3D11Device(sdlRenderer)) {
			IDXGIDevice *dxgi = nullptr;
			IDXGIAdapter *adapter = nullptr;
			DXGI_ADAPTER_DESC desc {};
			LARGE_INTEGER umd {};
			if (SUCCEEDED(device->QueryInterface(__uuidof(IDXGIDevice), reinterpret_cast<void **>(&dxgi)))
			    && SUCCEEDED(dxgi->GetAdapter(&adapter)) && SUCCEEDED(adapter->GetDesc(&desc))) {
				for (const WCHAR c : desc.Description) {
					if (c == 0) break;
					if (c < 128) gpu.name += static_cast<char>(c);
				}
				gpu.vendorId = desc.VendorId;
				if (SUCCEEDED(adapter->CheckInterfaceSupport(__uuidof(IDXGIDevice), &umd)))
					gpu.driver = version(static_cast<uint32_t>(umd.HighPart), umd.LowPart);
			}
			if (adapter != nullptr) adapter->Release();
			if (dxgi != nullptr) dxgi->Release();
			device->Release();
		}
	}
#endif
#endif
	return gpu;
}

void ClassicWindow(GraphicsSnapshot &s)
{
	if (ghMainWnd == nullptr)
		return;
	int width = 0;
	int height = 0;
	SDL_GetWindowSize(ghMainWnd, &width, &height);
	s.windowWidth = Pixels(width);
	s.windowHeight = Pixels(height);
	// SDL_WINDOW_FULLSCREEN_DESKTOP includes this bit.
	s.fullscreen = (SDL_GetWindowFlags(ghMainWnd) & SDL_WINDOW_FULLSCREEN) != 0;
	SDL_DisplayMode mode {};
	if (SDL_GetCurrentDisplayMode(SDL_GetWindowDisplayIndex(ghMainWnd), &mode) == 0) {
		s.displayWidth = Pixels(mode.w);
		s.displayHeight = Pixels(mode.h);
		s.refreshHz = static_cast<uint16_t>(std::clamp<int>(mode.refresh_rate, 0, MaxRefreshHz));
	}
	if (renderer == nullptr)
		return;
	if (SDL_GetRendererOutputSize(renderer, &width, &height) == 0) {
		s.drawableWidth = Pixels(width);
		s.drawableHeight = Pixels(height);
	}
	SDL_RendererInfo info {};
	if (SDL_GetRendererInfo(renderer, &info) != 0 || info.name == nullptr)
		return;
	s.gpuApi = ApiToken(info.name);
	// The GPU does not change under a renderer: ask once per renderer.
	static SDL_Renderer *probed = nullptr;
	static Gpu gpu;
	if (probed != renderer) {
		probed = renderer;
		gpu = ProbeGpu(renderer, info.name);
	}
	s.gpuName = PlainText(gpu.name, MaxGpuText);
	s.gpuDriver = PlainText(gpu.driver, MaxGpuText);
	s.gpuVendor = GpuVendorFromId(gpu.vendorId).value_or(GpuVendorFromName(s.gpuName));
}
#endif

} // namespace

void SetHostGraphics(std::string_view facts)
{
	HostFacts = facts.substr(0, 4096);
}

GraphicsSnapshot CurrentGraphics()
{
	GraphicsSnapshot s;
#ifdef DEVILUTIONX_D2_SOUND_IMPORT
	switch (*GetOptions().Audio.soundPack) {
	case SoundPack::Diablo2ResurrectedClassic: s.d2rSounds = "classic"; break;
	case SoundPack::Diablo2ResurrectedAdvanced: s.d2rSounds = "remastered"; break;
	default: break;
	}
#endif
	const GraphicsOptions &graphics = GetOptions().Graphics;
#ifdef DAMNATIONX_HOST_LIB
	if (host::IsActive()) {
		s.runtime = "toxoid";
		const host::HostRenderMode mode = host::CurrentRenderMode();
		s.renderer = mode == host::HostRenderMode::World3D ? "world_3d" : mode == host::HostRenderMode::Hd2D ? "hd_2d" : "classic_2d";
		// The pack this run found; `--hd off` hides it from the game.
		const std::string &hd = host::HdDirectory();
		s.hdPack = !hd.empty();
		s.hdGraphics = s.hdPack && mode != host::HostRenderMode::Classic;
		if (s.hdPack && mode == host::HostRenderMode::World3D) {
			s.warrior3d = FileExists(hd + "3d/warrior/warrior.glb");
			s.rogue3d = FileExists(hd + "3d/rogue/rogue.glb");
			s.sorcerer3d = FileExists(hd + "3d/sorcerer/sorcerer.glb");
		}
		ApplyHostFacts(s, HostFacts);
		return s;
	}
#endif
	s.hdPack = HdGraphicsAvailable();
	s.hdGraphics = s.hdPack && HdGraphicsEnabled();
	s.renderer = s.hdGraphics ? "hd_2d" : "classic_2d";
	s.warrior3d = s.hdGraphics && *graphics.warrior3dModel;
	s.rogue3d = s.hdGraphics && *graphics.rogue3dModel;
	s.sorcerer3d = s.hdGraphics && *graphics.sorcerer3dModel;
	switch (*graphics.frameRateControl) {
	case FrameRateControl::CPUSleep: s.frameLimit = "sleep"; break;
	case FrameRateControl::None: s.frameLimit = "none"; break;
	default: s.frameLimit = "vsync"; break;
	}
#ifndef USE_SDL1
	if (*graphics.upscale) {
		switch (*graphics.scaleQuality) {
		case ScalingQuality::NearestPixel: s.upscale = "nearest"; break;
		case ScalingQuality::BilinearFiltering: s.upscale = "linear"; break;
		case ScalingQuality::AnisotropicFiltering: s.upscale = "best"; break;
		}
	}
	s.integerScaling = *graphics.integerScaling;
#endif
#if !defined(USE_SDL1) || defined(__3DS__)
	s.fitToScreen = *graphics.fitToScreen;
#endif
#ifdef DX_USAGE_SDL2_WINDOW
	ClassicWindow(s);
#endif
	return s;
}

} // namespace devilution::usage_metrics
