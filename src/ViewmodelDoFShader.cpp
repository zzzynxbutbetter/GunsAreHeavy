#include "pch.h"
#include "ViewmodelDoFShader.h"
#include "CameraHooks.h"
#include "RaiseSuppression.h"
#include "Flinch.h"

#include <d3d11.h>
#include <wrl/client.h>
#include <MinHook.h>
#include <algorithm>
#include <array>
#include <chrono>
#include <cstddef>
#include <cstring>
#include <fstream>
#include <vector>

// Near-field viewmodel DoF: depth-threshold mask + per-frame GPU min/max depth reduction + hex
// bokeh blur (Prep -> CoC dilation -> MRT Vertical+Diagonal -> Rhombus composite), composited at
// Present time against read-only captures diffed earlier the same frame (UI/HUD, scope reticle).
// See ARCHITECTURE.md#ViewmodelDoFShader for full pipeline rationale and rejected-approach history.

namespace
{
	using Microsoft::WRL::ComPtr;

	// D3D11 state — populated by our own device hook, or by DebugOverlay via AttachExternalDevice.
	static ComPtr<ID3D11Device>        s_device;
	static ComPtr<ID3D11DeviceContext> s_context;
	static ComPtr<IDXGISwapChain>      s_swapChain;
	static bool                        s_deviceAttached = false;

	using FnCreateDeviceAndSwapChain = HRESULT(__stdcall*)(
		IDXGIAdapter*, D3D_DRIVER_TYPE, HMODULE, UINT,
		const D3D_FEATURE_LEVEL*, UINT, UINT,
		const DXGI_SWAP_CHAIN_DESC*,
		IDXGISwapChain**, ID3D11Device**,
		D3D_FEATURE_LEVEL*, ID3D11DeviceContext**);
	using FnPresent = HRESULT(__stdcall*)(IDXGISwapChain*, UINT, UINT);
	using FnOMSetRenderTargets = void(__stdcall*)(
		ID3D11DeviceContext*, UINT, ID3D11RenderTargetView* const*, ID3D11DepthStencilView*);

	static FnCreateDeviceAndSwapChain s_origCreate  = nullptr;
	static FnPresent                  s_origPresent = nullptr;
	static FnOMSetRenderTargets       s_origOMSetRenderTargets = nullptr;
	static bool                       s_omHooked = false;

	// Heuristic: last non-null DSV whose backing texture matches the backbuffer size — the game's
	// own main-scene depth buffer.
	static ComPtr<ID3D11Texture2D> s_lastMainDSVTex;
	static DXGI_FORMAT             s_lastMainDSVFormat = DXGI_FORMAT_UNKNOWN;

	// Lazily-created render resources.
	static ComPtr<ID3D11VertexShader> s_vs;
	static ComPtr<ID3D11PixelShader>  s_ps;
	static ComPtr<ID3D11Buffer>       s_constantBuffer;
	static ComPtr<ID3D11SamplerState> s_sampler;         // point — color/depth sampling
	static ComPtr<ID3D11SamplerState> s_linearSampler;   // bilinear — hex-bokeh directional-average taps
	static ComPtr<ID3D11BlendState>   s_blendState;      // opaque overwrite
	static bool                       s_shadersReady  = false;
	static bool                       s_shadersFailed = false;
#ifdef GUNSAREHEAVY_OVERLAY
	static std::string                s_lastShaderError;
	static ViewmodelDoFShader::DebugData s_debugData;
#endif

	// Behavioral-parity state (ADS ramp/fire/focus pulses) — see ARCHITECTURE.md#ViewmodelDoFShader.
	// Not overlay-gated: drives RenderFrame()'s ramp/pulse math in both build types.
	static bool  s_adsActive   = false;
	static float s_adsElapsed  = 0.f;  // drives both the persistent ramp and the focus-pulse decay
	static float s_fireElapsed = 0.f;  // time since last OnFire(); drives the fire-pulse decay
	static std::chrono::steady_clock::time_point s_lastTickTime{};

	// Min/max depth reduction shaders/cbuffer. PSMain_First classifies vs. the viewmodel/world
	// threshold while downsampling SceneDepth; PSMain_Reduce combines (min,max) pairs down to 1x1.
	static ComPtr<ID3D11PixelShader> s_minMaxFirstPS;
	static ComPtr<ID3D11PixelShader> s_minMaxReducePS;
	static ComPtr<ID3D11Buffer>      s_minMaxCB;

	// Hexagonal bokeh blur pass shaders — see ARCHITECTURE.md#ViewmodelDoFShader for technique
	// history. s_hexVerticalDiagonalPS is a single MRT pixel shader (VerticalDiagonalPS) writing
	// two render targets at once.
	static ComPtr<ID3D11PixelShader> s_prepPS;
	static ComPtr<ID3D11PixelShader> s_dilateHPS;
	static ComPtr<ID3D11PixelShader> s_dilateVPS;
	static ComPtr<ID3D11PixelShader> s_hexVerticalDiagonalPS;

	static ComPtr<ID3D11Texture2D>          s_sceneColorTex;
	static ComPtr<ID3D11ShaderResourceView> s_sceneColorSRV;
	static ComPtr<ID3D11Texture2D>          s_sceneDepthTex;
	static ComPtr<ID3D11ShaderResourceView> s_sceneDepthSRV;
	static UINT                             s_scratchW = 0, s_scratchH = 0;
	static DXGI_FORMAT                      s_scratchDepthTypeless = DXGI_FORMAT_UNKNOWN;

	// Before/after snapshot around UI::ImageSpace_RenderMenus — see HookedImageSpaceRenderMenus and
	// ARCHITECTURE.md#ViewmodelDoFShader ("UI mask replaced with ImageSpace_RenderMenus diff").
	static ComPtr<ID3D11Texture2D>          s_hudMenuPreTex;
	static ComPtr<ID3D11ShaderResourceView> s_hudMenuPreSRV;
	static ComPtr<ID3D11Texture2D>          s_hudMenuPostTex;
	static ComPtr<ID3D11ShaderResourceView> s_hudMenuPostSRV;
	static bool                             s_hudMenuSeenThisFrame = false;

	// Reticle exclusion via GPU buffer-identity diff (HookedDrawIndexed) — see
	// ARCHITECTURE.md#ViewmodelDoFShader. Format/resolution queried fresh; likely differs from s_sceneColorTex.
	static ComPtr<ID3D11Texture2D>          s_reticlePreTex, s_reticlePostTex;
	static ComPtr<ID3D11ShaderResourceView> s_reticlePreSRV, s_reticlePostSRV;
	static UINT                             s_reticleTexW = 0, s_reticleTexH = 0;
	static DXGI_FORMAT                      s_reticleTexFormat = DXGI_FORMAT_UNKNOWN;

	// MagnaScopes "Automatic STS Scopes" fix — see ARCHITECTURE.md#ViewmodelDoFShader.
	// Remembers which resource our redirected capture wrote to, so a later draw reading it back can be caught.
	static ComPtr<ID3D11Resource>           s_reticleRedirectResource;
	static bool                             s_reticleComposePending = false;
	static bool                             s_reticleComposeFoundThisFrame = false;
	static ComPtr<ID3D11Texture2D>          s_reticleComposePreTex, s_reticleComposePostTex;
	static ComPtr<ID3D11ShaderResourceView> s_reticleComposePreSRV, s_reticleComposePostSRV;
	static UINT                             s_reticleComposeTexW = 0, s_reticleComposeTexH = 0;
	static DXGI_FORMAT                      s_reticleComposeTexFormat = DXGI_FORMAT_UNKNOWN;

	// Second-pass background capture (viewmodel hidden) — see ARCHITECTURE.md#ViewmodelDoFShader.
	static ComPtr<ID3D11Texture2D>          s_backgroundColorTex;
	static ComPtr<ID3D11ShaderResourceView> s_backgroundColorSRV;
	static UINT                             s_backgroundColorTexW = 0, s_backgroundColorTexH = 0;
	static DXGI_FORMAT                      s_backgroundColorTexFormat = DXGI_FORMAT_UNKNOWN;
	static bool                             s_backgroundCapturedThisFrame = false;

	// TEMPORARY (see HookedMainRenderSetup below): 0 = background pass's MainRenderSetup call this
	// frame, 1 = real pass's. Reset at the top of HookedRenderPreUI.
	static int s_mainRenderSetupCallIndexThisFrame = 0;

	// Whether the double-invocation is happening THIS frame — see ARCHITECTURE.md#ViewmodelDoFShader.
	static bool s_seeThroughCaptureActiveThisFrame = false;

	// Motion-vector G-buffer target (RT index 32, R16G16_FLOAT), grabbed from MainRenderSetup since
	// it's no longer the bound RTV by the time MergeSeeThroughBackground runs.
	static ComPtr<ID3D11RenderTargetView> s_motionVectorRTV;
	static UINT                           s_motionVectorW = 0, s_motionVectorH = 0;
	static DXGI_FORMAT                    s_motionVectorFormat = DXGI_FORMAT_UNKNOWN;
	constexpr int kMotionVectorSlotCandidate = 5;

	// Pre-tonemap see-through background merge — own state, independent of the Present-time
	// composite's (runs earlier, inside Render_PreUI).
	static ComPtr<ID3D11VertexShader>       s_mergeVS;
	static ComPtr<ID3D11PixelShader>        s_mergePS;
	static ComPtr<ID3D11Buffer>             s_mergeCB;
	static ComPtr<ID3D11BlendState>         s_mergeBlendState;   // alpha blend: SRC_ALPHA/INV_SRC_ALPHA
	static ComPtr<ID3D11RasterizerState>    s_mergeRasterState;  // explicit ScissorEnable=FALSE — see ARCHITECTURE.md's rasterizer-state lesson
	static ComPtr<ID3D11SamplerState>       s_mergeSampler;      // point
	static bool                             s_mergeShadersReady = false;
	static bool                             s_mergeShadersFailed = false;
	static ComPtr<ID3D11Texture2D>          s_mergeDepthTex;
	static ComPtr<ID3D11ShaderResourceView> s_mergeDepthSRV;
	static UINT                             s_mergeDepthW = 0, s_mergeDepthH = 0;
	static DXGI_FORMAT                      s_mergeDepthTypeless = DXGI_FORMAT_UNKNOWN;

	struct MergeCBData
	{
		float params[4];     // x = rawDepthThreshold, y = kSeeThroughCenterRadiusUV, z = kSeeThroughCenterFalloffExponent, w = 1.0 for debug-vis-mode-5 fullscreen override
		float fadeParams[4]; // x = kFadeWindowCenterFraction, y = kFadeWindowWidthFraction, z = 1.0 if reticle diff mask valid this frame, w unused
	};

	// DrawWorld::Set1stPersonEnable_bool_ — toggles viewmodel submission for the background pass.
	static std::uintptr_t g_setFirstPersonEnabledAddr = 0;

	void ResolveSetFirstPersonEnabledAddr()
	{
		if (g_setFirstPersonEnabledAddr) return;
		constexpr REL::ID kSetFirstPersonEnabledID{ 225348 };
		g_setFirstPersonEnabledAddr = REL::Relocation<std::uintptr_t>{ kSetFirstPersonEnabledID }.address();
		if (g_setFirstPersonEnabledAddr) {
			F4SE::log::info("ViewmodelDoFShader: DrawWorld::Set1stPersonEnable_bool_ resolved at {:016X}", g_setFirstPersonEnabledAddr);
		} else {
			F4SE::log::error("ViewmodelDoFShader: DrawWorld::Set1stPersonEnable_bool_ failed to resolve (REL::ID 225348) — see-through capture disabled");
		}
	}

	void SetFirstPersonEnabled(bool a_enabled)
	{
		if (!g_setFirstPersonEnabledAddr) return;
		reinterpret_cast<void(*)(bool)>(g_setFirstPersonEnabledAddr)(a_enabled);
	}

	// RE::ShadowSceneNode/RE::BSLight — not exposed by vendored CommonLibF4. Offsets confirmed via
	// Ghidra. See ARCHITECTURE.md#ViewmodelDoFShader.
	namespace ShadowSceneNodeShim
	{
		// Three light-type lists, each an array-pointer field immediately followed (+0x10) by a
		// uint16 visible-count field. Array elements are plain 8-byte BSLight*.
		constexpr std::ptrdiff_t kNonShadowArrayOffset = 0x158;
		constexpr std::ptrdiff_t kNonShadowCountOffset = 0x168;
		constexpr std::ptrdiff_t kShadowArrayOffset    = 0x170;
		constexpr std::ptrdiff_t kShadowCountOffset    = 0x180;
		constexpr std::ptrdiff_t kAmbientArrayOffset   = 0x188;
		constexpr std::ptrdiff_t kAmbientCountOffset   = 0x198;

		// BSLight's frustum-cull field — a 32-bit dword (confirmed via raw disassembly, not just
		// decompiler typing). 0 = unculled/visible; 0xFF (and, in some paths, 0xFE) = culled.
		constexpr std::ptrdiff_t kFrustumCullOffset = 0x18;

		// Sanity cap — defensive only; a real light list is never anywhere near this large.
		constexpr std::uint16_t kMaxLightsPerList = 2048;
	}

	// ShadowSceneNode singleton — REL::ID(879298), a global RE::ShadowSceneNode** (dereference once
	// for the live instance).
	static std::uintptr_t g_shadowSceneNodeSingletonAddr = 0;

	void ResolveShadowSceneNodeSingletonAddr()
	{
		if (g_shadowSceneNodeSingletonAddr) return;
		constexpr REL::ID kShadowSceneNodeSingletonID{ 879298 };
		g_shadowSceneNodeSingletonAddr = REL::Relocation<std::uintptr_t>{ kShadowSceneNodeSingletonID }.address();
		if (g_shadowSceneNodeSingletonAddr) {
			F4SE::log::info("ViewmodelDoFShader: ShadowSceneNode singleton resolved at {:016X}", g_shadowSceneNodeSingletonAddr);
		} else {
			F4SE::log::error("ViewmodelDoFShader: ShadowSceneNode singleton failed to resolve (REL::ID 879298) — light force-unmask disabled");
		}
	}

	std::byte* GetShadowSceneNode()
	{
		if (!g_shadowSceneNodeSingletonAddr) return nullptr;
		return *reinterpret_cast<std::byte**>(g_shadowSceneNodeSingletonAddr);
	}

	// Backup/restore for ShadowSceneNodeShim::kFrustumCullOffset — see ForceUnmaskAllLights below.
	struct LightCullBackupEntry
	{
		std::byte*    lightPtr;
		std::uint32_t originalCullValue;
	};
	static std::vector<LightCullBackupEntry> s_lightCullBackup;

	// ShadowSceneNode's three visible-light COUNTERS — DeferredLightsImpl's per-list loop bound.
	struct LightCountBackup
	{
		std::uint16_t nonShadow = 0, shadow = 0, ambient = 0;
	};
	static LightCountBackup s_lightCountBackup;

	// Backs up then zeroes every light's frustum-cull field + the three counters. Pair with
	// RestoreLightCullStates(). Called from HookedDeferredLightsImpl.
	void ForceUnmaskAllLights()
	{
		s_lightCullBackup.clear();

		auto* ssn = GetShadowSceneNode();
		if (!ssn) return;

		s_lightCountBackup.nonShadow = *reinterpret_cast<std::uint16_t*>(ssn + ShadowSceneNodeShim::kNonShadowCountOffset);
		s_lightCountBackup.shadow    = *reinterpret_cast<std::uint16_t*>(ssn + ShadowSceneNodeShim::kShadowCountOffset);
		s_lightCountBackup.ambient   = *reinterpret_cast<std::uint16_t*>(ssn + ShadowSceneNodeShim::kAmbientCountOffset);

		auto processList = [ssn](std::ptrdiff_t a_arrayOffset, std::ptrdiff_t a_countOffset) {
			auto* arrayPtr = *reinterpret_cast<std::byte**>(ssn + a_arrayOffset);
			const auto count = (std::min)(*reinterpret_cast<std::uint16_t*>(ssn + a_countOffset), ShadowSceneNodeShim::kMaxLightsPerList);
			if (!arrayPtr) return;

			for (std::uint16_t i = 0; i < count; ++i) {
				auto* lightPtr = *reinterpret_cast<std::byte**>(arrayPtr + i * sizeof(void*));
				if (!lightPtr) continue;
				auto* cullField = reinterpret_cast<std::uint32_t*>(lightPtr + ShadowSceneNodeShim::kFrustumCullOffset);
				s_lightCullBackup.push_back({ lightPtr, *cullField });
				*cullField = 0;
			}
		};

		processList(ShadowSceneNodeShim::kNonShadowArrayOffset, ShadowSceneNodeShim::kNonShadowCountOffset);
		processList(ShadowSceneNodeShim::kShadowArrayOffset, ShadowSceneNodeShim::kShadowCountOffset);
		processList(ShadowSceneNodeShim::kAmbientArrayOffset, ShadowSceneNodeShim::kAmbientCountOffset);
	}

	// Directional-ambient color state — two flat NiColor[3][2] arrays, resolved via Ghidra.
	namespace AmbientColorShim
	{
		constexpr std::size_t kColorArrayBytes = 0x48; // NiColor[3][2] — 18 floats
	}

	static std::uintptr_t g_directionalAmbientColorsAddr = 0;
	static std::uintptr_t g_localDirectionalAmbientColorsAddr = 0;
	static std::array<std::byte, AmbientColorShim::kColorArrayBytes> s_directionalAmbientBackup{};
	static std::array<std::byte, AmbientColorShim::kColorArrayBytes> s_localDirectionalAmbientBackup{};

	void ResolveAmbientColorAddrs()
	{
		if (g_directionalAmbientColorsAddr && g_localDirectionalAmbientColorsAddr) return;
		constexpr REL::ID kDirectionalAmbientColorsID{ 1444949 };
		constexpr REL::ID kLocalDirectionalAmbientColorsID{ 474137 };
		g_directionalAmbientColorsAddr = REL::Relocation<std::uintptr_t>{ kDirectionalAmbientColorsID }.address();
		g_localDirectionalAmbientColorsAddr = REL::Relocation<std::uintptr_t>{ kLocalDirectionalAmbientColorsID }.address();
		if (g_directionalAmbientColorsAddr && g_localDirectionalAmbientColorsAddr) {
			F4SE::log::info("ViewmodelDoFShader: ambient color arrays resolved at {:016X} / {:016X}",
				g_directionalAmbientColorsAddr, g_localDirectionalAmbientColorsAddr);
		} else {
			F4SE::log::error("ViewmodelDoFShader: ambient color array resolution failed (REL::ID 1444949 / 474137) — ambient backup disabled");
		}
	}

	// Backup/restore bracket around the background pass's Render_PreUI call — protects the REAL
	// pass's ambient lighting from anything the background (viewmodel-hidden) pass's own internal
	// processing might do to this shared global state. Pure copy-out/copy-back, no forcing.
	void BackupAmbientColors()
	{
		if (!g_directionalAmbientColorsAddr || !g_localDirectionalAmbientColorsAddr) return;
		std::memcpy(s_directionalAmbientBackup.data(), reinterpret_cast<void*>(g_directionalAmbientColorsAddr), AmbientColorShim::kColorArrayBytes);
		std::memcpy(s_localDirectionalAmbientBackup.data(), reinterpret_cast<void*>(g_localDirectionalAmbientColorsAddr), AmbientColorShim::kColorArrayBytes);
	}

	void RestoreAmbientColors()
	{
		if (!g_directionalAmbientColorsAddr || !g_localDirectionalAmbientColorsAddr) return;

		static int s_ambientChangeLogsRemaining = 30; // separate throttle, same convention as s_countChangeLogsRemaining
		if (s_ambientChangeLogsRemaining > 0 &&
			(std::memcmp(reinterpret_cast<void*>(g_directionalAmbientColorsAddr), s_directionalAmbientBackup.data(), AmbientColorShim::kColorArrayBytes) != 0 ||
			 std::memcmp(reinterpret_cast<void*>(g_localDirectionalAmbientColorsAddr), s_localDirectionalAmbientBackup.data(), AmbientColorShim::kColorArrayBytes) != 0)) {
			--s_ambientChangeLogsRemaining;
			F4SE::log::info("ViewmodelDoFShader[SeeThrough]: ambient color arrays changed by background pass (restoring originals)");
		}

		std::memcpy(reinterpret_cast<void*>(g_directionalAmbientColorsAddr), s_directionalAmbientBackup.data(), AmbientColorShim::kColorArrayBytes);
		std::memcpy(reinterpret_cast<void*>(g_localDirectionalAmbientColorsAddr), s_localDirectionalAmbientBackup.data(), AmbientColorShim::kColorArrayBytes);
	}

	void RestoreLightCullStates()
	{
		for (const auto& entry : s_lightCullBackup) {
			*reinterpret_cast<std::uint32_t*>(entry.lightPtr + ShadowSceneNodeShim::kFrustumCullOffset) = entry.originalCullValue;
		}
		s_lightCullBackup.clear();

		if (auto* ssn = GetShadowSceneNode()) {
			const auto nowNonShadow = *reinterpret_cast<std::uint16_t*>(ssn + ShadowSceneNodeShim::kNonShadowCountOffset);
			const auto nowShadow    = *reinterpret_cast<std::uint16_t*>(ssn + ShadowSceneNodeShim::kShadowCountOffset);
			const auto nowAmbient   = *reinterpret_cast<std::uint16_t*>(ssn + ShadowSceneNodeShim::kAmbientCountOffset);
			static int s_countChangeLogsRemaining = 30; // separate throttle from s_seeThroughDiagLogsRemaining — this fires from RestoreLightCullStates, not HookedRenderPreUI's own log block
			if ((nowNonShadow != s_lightCountBackup.nonShadow || nowShadow != s_lightCountBackup.shadow || nowAmbient != s_lightCountBackup.ambient) &&
				s_countChangeLogsRemaining > 0) {
				--s_countChangeLogsRemaining;
				F4SE::log::info("ViewmodelDoFShader[SeeThrough]: light counters changed by background pass — "
					"nonShadow {}->{}, shadow {}->{}, ambient {}->{} (restoring originals)",
					s_lightCountBackup.nonShadow, nowNonShadow, s_lightCountBackup.shadow, nowShadow, s_lightCountBackup.ambient, nowAmbient);
			}
			*reinterpret_cast<std::uint16_t*>(ssn + ShadowSceneNodeShim::kNonShadowCountOffset) = s_lightCountBackup.nonShadow;
			*reinterpret_cast<std::uint16_t*>(ssn + ShadowSceneNodeShim::kShadowCountOffset)    = s_lightCountBackup.shadow;
			*reinterpret_cast<std::uint16_t*>(ssn + ShadowSceneNodeShim::kAmbientCountOffset)   = s_lightCountBackup.ambient;
		}
	}

	// Set once per frame by HookedRenderPreUI, before the reticle draws — nullptr when no
	// ReticleNode/Reticle:0 resolves, so HookedDrawIndexed's hot path is just an empty-vector check.
	static RE::NiAVObject* s_cachedReticleNode = nullptr;

	// GPU buffer identity of every TriShape under s_cachedReticleNode (CollectReticleBufferIdentities) —
	// see ARCHITECTURE.md#ViewmodelDoFShader and BSGraphicsShim below for the raw offsets used.
	struct ReticleBufferIdentity
	{
		ID3D11Buffer* vertexBuffer     = nullptr;
		ID3D11Buffer* indexBuffer      = nullptr;
		UINT          indexCount       = 0;
		UINT          vertexStride     = 0;
		UINT          vertexDataOffset = 0;
		UINT          indexDataOffset  = 0;
	};
	static std::vector<ReticleBufferIdentity> s_reticleBufferIdentities;

	// Reset at the top of HookedRenderPreUI, read back later the same frame by RenderFrame() (Present
	// hook, always runs after Render_PreUI). s_hudMenuSeenThisFrame reuses the same reset site.
	static bool s_reticleDrawSeenThisFrame = false;

	// Min/max reduction chain: level 0 is ~half SceneDepth resolution, each subsequent level a
	// ceiling-halving of the one before, down to 1x1 (this frame's masked min/max depth).
	static std::vector<ComPtr<ID3D11Texture2D>>          s_minMaxTex;
	static std::vector<ComPtr<ID3D11RenderTargetView>>   s_minMaxRTV;
	static std::vector<ComPtr<ID3D11ShaderResourceView>> s_minMaxSRV;
	static std::vector<UINT>                             s_minMaxW, s_minMaxH;
	static UINT                                          s_minMaxSourceW = 0, s_minMaxSourceH = 0;

	// Hexagonal bokeh working textures (Prep, DilateH/V, Vertical+Diagonal MRT outputs). Full
	// backbuffer resolution, fixed FLOAT format — alpha carries an unbounded pixel-radius value a
	// UNORM format would clamp.
	constexpr DXGI_FORMAT kHexBlurFormat = DXGI_FORMAT_R16G16B16A16_FLOAT;
	static ComPtr<ID3D11Texture2D>          s_prepTex, s_dilateHTex, s_dilateVTex, s_hexVerticalTex, s_hexDiagonalTex;
	static ComPtr<ID3D11RenderTargetView>   s_prepRTV, s_dilateHRTV, s_dilateVRTV, s_hexVerticalRTV, s_hexDiagonalRTV;
	static ComPtr<ID3D11ShaderResourceView> s_prepSRV, s_dilateHSRV, s_dilateVSRV, s_hexVerticalSRV, s_hexDiagonalSRV;
	static UINT                             s_hexBlurW = 0, s_hexBlurH = 0;

	struct ConstantBufferData
	{
		float params[4];        // x = rawDepthThreshold, y = blurStrength, z = blurRadiusUV, w = debug mode
		float fadeParams[4];    // x = fadeWindowCenterFraction, y = fadeWindowWidthFraction, z = 1.0 if HUDMenuPre/Post captured this frame (else 0.0), w = 1.0 if the see-through background was captured this frame (else 0.0)
		float reticleParams[4]; // x = 1.0 if reticle diff-mask captured this frame; y = kReticleMaskPaddingPx; z = reticleRevealFraction (1=protected, 0=withdrawn); w unused
		float viewParams[4];    // x = viewport width in pixels, y = viewport height in pixels, z = kSeeThroughCenterRadiusUV, w = kSeeThroughCenterFalloffExponent
	};

	// cbuffer for the min/max reduction passes: threshold (PSMain_First only), source level's exact
	// (width, height) so Load() clamps at odd-dimension edges instead of reading out of bounds.
	struct MinMaxReduceCB
	{
		float threshold;
		float srcWidth;
		float srcHeight;
		float unused;
	};

	// Shaders compiled offline via fxc (see CMakeLists.txt) and deployed to Data\Shaders\GunsAreHeavy\
	// — no runtime D3DCompile / d3dcompiler_47.dll dependency, matching MagnaScopes' own pattern.
	bool ReadFileBytes(const wchar_t* a_path, std::vector<char>& outBytes)
	{
		std::ifstream file(a_path, std::ios::binary | std::ios::ate);
		if (!file) return false;
		const std::streamsize size = file.tellg();
		if (size <= 0) return false;
		file.seekg(0, std::ios::beg);
		outBytes.resize(static_cast<size_t>(size));
		return static_cast<bool>(file.read(outBytes.data(), size));
	}

	bool EnsureShaders()
	{
		if (s_shadersReady || s_shadersFailed) return s_shadersReady;

		auto fail = [](const char* a_what) {
			F4SE::log::error("ViewmodelDoFShader: {} failed", a_what);
#ifdef GUNSAREHEAVY_OVERLAY
			s_lastShaderError = a_what;
#endif
			s_shadersFailed = true;
		};

		std::vector<char> vsBytes, psBytes, minMaxFirstBytes, minMaxReduceBytes, prepBytes, dilateHBytes, dilateVBytes, hexVerticalDiagonalBytes;
		if (!ReadFileBytes(L"Data\\Shaders\\GunsAreHeavy\\ViewmodelDoF_VS.cso", vsBytes)) {
			fail("VS .cso load (Data\\Shaders\\GunsAreHeavy\\ViewmodelDoF_VS.cso not found)");
			return false;
		}
		if (!ReadFileBytes(L"Data\\Shaders\\GunsAreHeavy\\ViewmodelDoF_PS.cso", psBytes)) {
			fail("PS .cso load (Data\\Shaders\\GunsAreHeavy\\ViewmodelDoF_PS.cso not found)");
			return false;
		}
		if (!ReadFileBytes(L"Data\\Shaders\\GunsAreHeavy\\ViewmodelDoFMinMaxFirst.cso", minMaxFirstBytes)) {
			fail("min/max first-pass .cso load (Data\\Shaders\\GunsAreHeavy\\ViewmodelDoFMinMaxFirst.cso not found)");
			return false;
		}
		if (!ReadFileBytes(L"Data\\Shaders\\GunsAreHeavy\\ViewmodelDoFMinMaxReduce.cso", minMaxReduceBytes)) {
			fail("min/max reduce-pass .cso load (Data\\Shaders\\GunsAreHeavy\\ViewmodelDoFMinMaxReduce.cso not found)");
			return false;
		}
		if (!ReadFileBytes(L"Data\\Shaders\\GunsAreHeavy\\ViewmodelDoFPrep.cso", prepBytes)) {
			fail("hex-bokeh prep .cso load (Data\\Shaders\\GunsAreHeavy\\ViewmodelDoFPrep.cso not found)");
			return false;
		}
		if (!ReadFileBytes(L"Data\\Shaders\\GunsAreHeavy\\ViewmodelDoFDilateH.cso", dilateHBytes)) {
			fail("CoC dilation horizontal-pass .cso load (Data\\Shaders\\GunsAreHeavy\\ViewmodelDoFDilateH.cso not found)");
			return false;
		}
		if (!ReadFileBytes(L"Data\\Shaders\\GunsAreHeavy\\ViewmodelDoFDilateV.cso", dilateVBytes)) {
			fail("CoC dilation vertical-pass .cso load (Data\\Shaders\\GunsAreHeavy\\ViewmodelDoFDilateV.cso not found)");
			return false;
		}
		if (!ReadFileBytes(L"Data\\Shaders\\GunsAreHeavy\\ViewmodelDoFHexVertical.cso", hexVerticalDiagonalBytes)) {
			fail("hex-bokeh vertical+diagonal MRT-pass .cso load (Data\\Shaders\\GunsAreHeavy\\ViewmodelDoFHexVertical.cso not found)");
			return false;
		}

		if (FAILED(s_device->CreateVertexShader(vsBytes.data(), vsBytes.size(), nullptr, &s_vs)) ||
			FAILED(s_device->CreatePixelShader(psBytes.data(), psBytes.size(), nullptr, &s_ps)) ||
			FAILED(s_device->CreatePixelShader(minMaxFirstBytes.data(), minMaxFirstBytes.size(), nullptr, &s_minMaxFirstPS)) ||
			FAILED(s_device->CreatePixelShader(minMaxReduceBytes.data(), minMaxReduceBytes.size(), nullptr, &s_minMaxReducePS)) ||
			FAILED(s_device->CreatePixelShader(prepBytes.data(), prepBytes.size(), nullptr, &s_prepPS)) ||
			FAILED(s_device->CreatePixelShader(dilateHBytes.data(), dilateHBytes.size(), nullptr, &s_dilateHPS)) ||
			FAILED(s_device->CreatePixelShader(dilateVBytes.data(), dilateVBytes.size(), nullptr, &s_dilateVPS)) ||
			FAILED(s_device->CreatePixelShader(hexVerticalDiagonalBytes.data(), hexVerticalDiagonalBytes.size(), nullptr, &s_hexVerticalDiagonalPS))) {
			fail("shader object creation");
			return false;
		}

		D3D11_BUFFER_DESC cbDesc{};
		cbDesc.ByteWidth      = sizeof(ConstantBufferData);
		cbDesc.Usage          = D3D11_USAGE_DYNAMIC;
		cbDesc.BindFlags      = D3D11_BIND_CONSTANT_BUFFER;
		cbDesc.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
		if (FAILED(s_device->CreateBuffer(&cbDesc, nullptr, &s_constantBuffer))) {
			fail("constant buffer creation");
			return false;
		}

		D3D11_BUFFER_DESC minMaxCBDesc{};
		minMaxCBDesc.ByteWidth      = sizeof(MinMaxReduceCB);
		minMaxCBDesc.Usage          = D3D11_USAGE_DYNAMIC;
		minMaxCBDesc.BindFlags      = D3D11_BIND_CONSTANT_BUFFER;
		minMaxCBDesc.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
		if (FAILED(s_device->CreateBuffer(&minMaxCBDesc, nullptr, &s_minMaxCB))) {
			fail("min/max reduction constant buffer creation");
			return false;
		}

		D3D11_SAMPLER_DESC sampDesc{};
		sampDesc.Filter   = D3D11_FILTER_MIN_MAG_MIP_POINT;
		sampDesc.AddressU = D3D11_TEXTURE_ADDRESS_CLAMP;
		sampDesc.AddressV = D3D11_TEXTURE_ADDRESS_CLAMP;
		sampDesc.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
		sampDesc.ComparisonFunc = D3D11_COMPARISON_NEVER;
		if (FAILED(s_device->CreateSamplerState(&sampDesc, &s_sampler))) {
			fail("sampler creation");
			return false;
		}

		// Bilinear — hex-bokeh directional-average taps want smooth interpolation; s_sampler stays
		// point for SceneColor/SceneDepth/min-max reads.
		D3D11_SAMPLER_DESC linearSampDesc{};
		linearSampDesc.Filter   = D3D11_FILTER_MIN_MAG_MIP_LINEAR;
		linearSampDesc.AddressU = D3D11_TEXTURE_ADDRESS_CLAMP;
		linearSampDesc.AddressV = D3D11_TEXTURE_ADDRESS_CLAMP;
		linearSampDesc.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
		linearSampDesc.ComparisonFunc = D3D11_COMPARISON_NEVER;
		if (FAILED(s_device->CreateSamplerState(&linearSampDesc, &s_linearSampler))) {
			fail("linear sampler creation");
			return false;
		}

		// Opaque overwrite — without it, leftover alpha-blend state from the game's own UI/particle
		// work rendered our draw fully transparent (confirmed cause of a "drew: YES, no visible effect" bug).
		D3D11_BLEND_DESC blendDesc{};
		blendDesc.RenderTarget[0].BlendEnable = FALSE;
		blendDesc.RenderTarget[0].RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_ALL;
		if (FAILED(s_device->CreateBlendState(&blendDesc, &s_blendState))) {
			fail("blend state creation");
			return false;
		}

		s_shadersReady = true;
		F4SE::log::info("ViewmodelDoFShader: shaders ready");
		return true;
	}

	// Depth-stencil formats FO4 has been observed to use.
	bool ResolveDepthCopyFormats(DXGI_FORMAT a_dsvFormat, DXGI_FORMAT& outTypeless, DXGI_FORMAT& outSRVFormat)
	{
		switch (a_dsvFormat) {
		case DXGI_FORMAT_R24G8_TYPELESS:
		case DXGI_FORMAT_D24_UNORM_S8_UINT:
			outTypeless = DXGI_FORMAT_R24G8_TYPELESS;
			outSRVFormat = DXGI_FORMAT_R24_UNORM_X8_TYPELESS;
			return true;
		case DXGI_FORMAT_R32_TYPELESS:
		case DXGI_FORMAT_D32_FLOAT:
			outTypeless = DXGI_FORMAT_R32_TYPELESS;
			outSRVFormat = DXGI_FORMAT_R32_FLOAT;
			return true;
		case DXGI_FORMAT_R32G8X24_TYPELESS:
		case DXGI_FORMAT_D32_FLOAT_S8X24_UINT:
			outTypeless = DXGI_FORMAT_R32G8X24_TYPELESS;
			outSRVFormat = DXGI_FORMAT_R32_FLOAT_X8X24_TYPELESS;
			return true;
		default:
			return false;
		}
	}

	bool EnsureScratchTextures(UINT a_width, UINT a_height, DXGI_FORMAT a_backbufferFormat)
	{
		DXGI_FORMAT depthTypeless, depthSRVFormat;
		if (!ResolveDepthCopyFormats(s_lastMainDSVFormat, depthTypeless, depthSRVFormat)) return false;

		if (s_sceneColorTex && s_sceneDepthTex &&
			s_scratchW == a_width && s_scratchH == a_height && s_scratchDepthTypeless == depthTypeless) {
			return true;
		}

		s_sceneColorTex.Reset(); s_sceneColorSRV.Reset();
		s_sceneDepthTex.Reset(); s_sceneDepthSRV.Reset();
		s_hudMenuPreTex.Reset(); s_hudMenuPreSRV.Reset();
		s_hudMenuPostTex.Reset(); s_hudMenuPostSRV.Reset();

		D3D11_TEXTURE2D_DESC colorDesc{};
		colorDesc.Width = a_width; colorDesc.Height = a_height;
		colorDesc.MipLevels = 1; colorDesc.ArraySize = 1;
		colorDesc.Format = a_backbufferFormat;
		colorDesc.SampleDesc.Count = 1;
		colorDesc.Usage = D3D11_USAGE_DEFAULT;
		colorDesc.BindFlags = D3D11_BIND_SHADER_RESOURCE;
		if (FAILED(s_device->CreateTexture2D(&colorDesc, nullptr, &s_sceneColorTex))) return false;
		if (FAILED(s_device->CreateShaderResourceView(s_sceneColorTex.Get(), nullptr, &s_sceneColorSRV))) return false;
		if (FAILED(s_device->CreateTexture2D(&colorDesc, nullptr, &s_hudMenuPreTex))) return false;
		if (FAILED(s_device->CreateShaderResourceView(s_hudMenuPreTex.Get(), nullptr, &s_hudMenuPreSRV))) return false;
		if (FAILED(s_device->CreateTexture2D(&colorDesc, nullptr, &s_hudMenuPostTex))) return false;
		if (FAILED(s_device->CreateShaderResourceView(s_hudMenuPostTex.Get(), nullptr, &s_hudMenuPostSRV))) return false;

		D3D11_TEXTURE2D_DESC depthDesc{};
		depthDesc.Width = a_width; depthDesc.Height = a_height;
		depthDesc.MipLevels = 1; depthDesc.ArraySize = 1;
		depthDesc.SampleDesc.Count = 1;
		depthDesc.Usage = D3D11_USAGE_DEFAULT;
		depthDesc.BindFlags = D3D11_BIND_SHADER_RESOURCE;
		depthDesc.Format = depthTypeless;
		if (FAILED(s_device->CreateTexture2D(&depthDesc, nullptr, &s_sceneDepthTex))) return false;

		D3D11_SHADER_RESOURCE_VIEW_DESC depthSRVDesc{};
		depthSRVDesc.Format = depthSRVFormat;
		depthSRVDesc.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2D;
		depthSRVDesc.Texture2D.MipLevels = 1;
		if (FAILED(s_device->CreateShaderResourceView(s_sceneDepthTex.Get(), &depthSRVDesc, &s_sceneDepthSRV))) return false;

		s_scratchW = a_width; s_scratchH = a_height; s_scratchDepthTypeless = depthTypeless;
		return true;
	}

	// Builds/resizes the reticle pre/post capture textures — format/resolution queried fresh since
	// the reticle draw's bound target isn't known ahead of time.
	bool EnsureReticleCaptureTextures(UINT a_width, UINT a_height, DXGI_FORMAT a_format)
	{
		if (s_reticlePreTex && s_reticleTexW == a_width && s_reticleTexH == a_height && s_reticleTexFormat == a_format) {
			return true;
		}

		s_reticlePreTex.Reset(); s_reticlePreSRV.Reset();
		s_reticlePostTex.Reset(); s_reticlePostSRV.Reset();

		D3D11_TEXTURE2D_DESC desc{};
		desc.Width = a_width; desc.Height = a_height;
		desc.MipLevels = 1; desc.ArraySize = 1;
		desc.Format = a_format;
		desc.SampleDesc.Count = 1;
		desc.Usage = D3D11_USAGE_DEFAULT;
		desc.BindFlags = D3D11_BIND_SHADER_RESOURCE;
		if (FAILED(s_device->CreateTexture2D(&desc, nullptr, &s_reticlePreTex))) return false;
		if (FAILED(s_device->CreateShaderResourceView(s_reticlePreTex.Get(), nullptr, &s_reticlePreSRV))) return false;
		if (FAILED(s_device->CreateTexture2D(&desc, nullptr, &s_reticlePostTex))) return false;
		if (FAILED(s_device->CreateShaderResourceView(s_reticlePostTex.Get(), nullptr, &s_reticlePostSRV))) return false;

		s_reticleTexW = a_width; s_reticleTexH = a_height; s_reticleTexFormat = a_format;
		return true;
	}

	// Same shape as EnsureReticleCaptureTextures, for the MagnaScopes composite-draw capture (a
	// separate texture pair — different draw, possibly different size/format).
	bool EnsureReticleComposeCaptureTextures(UINT a_width, UINT a_height, DXGI_FORMAT a_format)
	{
		if (s_reticleComposePreTex && s_reticleComposeTexW == a_width && s_reticleComposeTexH == a_height && s_reticleComposeTexFormat == a_format) {
			return true;
		}

		s_reticleComposePreTex.Reset(); s_reticleComposePreSRV.Reset();
		s_reticleComposePostTex.Reset(); s_reticleComposePostSRV.Reset();

		D3D11_TEXTURE2D_DESC desc{};
		desc.Width = a_width; desc.Height = a_height;
		desc.MipLevels = 1; desc.ArraySize = 1;
		desc.Format = a_format;
		desc.SampleDesc.Count = 1;
		desc.Usage = D3D11_USAGE_DEFAULT;
		desc.BindFlags = D3D11_BIND_SHADER_RESOURCE;
		if (FAILED(s_device->CreateTexture2D(&desc, nullptr, &s_reticleComposePreTex))) return false;
		if (FAILED(s_device->CreateShaderResourceView(s_reticleComposePreTex.Get(), nullptr, &s_reticleComposePreSRV))) return false;
		if (FAILED(s_device->CreateTexture2D(&desc, nullptr, &s_reticleComposePostTex))) return false;
		if (FAILED(s_device->CreateShaderResourceView(s_reticleComposePostTex.Get(), nullptr, &s_reticleComposePostSRV))) return false;

		s_reticleComposeTexW = a_width; s_reticleComposeTexH = a_height; s_reticleComposeTexFormat = a_format;
		return true;
	}

	// See-through translucency background capture — same shape as EnsureReticleCaptureTextures.
	// See ARCHITECTURE.md#ViewmodelDoFShader.
	bool EnsureBackgroundColorCaptureTexture(UINT a_width, UINT a_height, DXGI_FORMAT a_format)
	{
		if (s_backgroundColorTex && s_backgroundColorTexW == a_width && s_backgroundColorTexH == a_height && s_backgroundColorTexFormat == a_format) {
			return true;
		}

		s_backgroundColorTex.Reset(); s_backgroundColorSRV.Reset();

		D3D11_TEXTURE2D_DESC desc{};
		desc.Width = a_width; desc.Height = a_height;
		desc.MipLevels = 1; desc.ArraySize = 1;
		desc.Format = a_format;
		desc.SampleDesc.Count = 1;
		desc.Usage = D3D11_USAGE_DEFAULT;
		desc.BindFlags = D3D11_BIND_SHADER_RESOURCE;
		if (FAILED(s_device->CreateTexture2D(&desc, nullptr, &s_backgroundColorTex))) return false;
		if (FAILED(s_device->CreateShaderResourceView(s_backgroundColorTex.Get(), nullptr, &s_backgroundColorSRV))) return false;

		s_backgroundColorTexW = a_width; s_backgroundColorTexH = a_height; s_backgroundColorTexFormat = a_format;
		return true;
	}

	// Builds/resizes the min/max reduction chain — level 0 is ceil(w/2) x ceil(h/2), each subsequent
	// level ceil-halves the one before, down to 1x1. Only rebuilds on a resolution change.
	bool EnsureMinMaxChain(UINT a_sourceWidth, UINT a_sourceHeight)
	{
		if (!s_minMaxTex.empty() && s_minMaxSourceW == a_sourceWidth && s_minMaxSourceH == a_sourceHeight) {
			return true;
		}

		s_minMaxTex.clear(); s_minMaxRTV.clear(); s_minMaxSRV.clear();
		s_minMaxW.clear(); s_minMaxH.clear();

		UINT w = a_sourceWidth, h = a_sourceHeight;
		while (w > 1 || h > 1) {
			w = (w + 1) / 2;
			h = (h + 1) / 2;

			D3D11_TEXTURE2D_DESC desc{};
			desc.Width = w; desc.Height = h;
			desc.MipLevels = 1; desc.ArraySize = 1;
			desc.Format = DXGI_FORMAT_R32G32_FLOAT; // full float precision — depth signal here is numerically narrow, confirmed empirically
			desc.SampleDesc.Count = 1;
			desc.Usage = D3D11_USAGE_DEFAULT;
			desc.BindFlags = D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_RENDER_TARGET;

			ComPtr<ID3D11Texture2D> tex;
			if (FAILED(s_device->CreateTexture2D(&desc, nullptr, &tex))) return false;
			ComPtr<ID3D11RenderTargetView> rtv;
			if (FAILED(s_device->CreateRenderTargetView(tex.Get(), nullptr, &rtv))) return false;
			ComPtr<ID3D11ShaderResourceView> srv;
			if (FAILED(s_device->CreateShaderResourceView(tex.Get(), nullptr, &srv))) return false;

			s_minMaxTex.push_back(tex);
			s_minMaxRTV.push_back(rtv);
			s_minMaxSRV.push_back(srv);
			s_minMaxW.push_back(w);
			s_minMaxH.push_back(h);
		}

		s_minMaxSourceW = a_sourceWidth; s_minMaxSourceH = a_sourceHeight;
		return !s_minMaxTex.empty();
	}

	// Runs the min/max reduction chain (see EnsureMinMaxChain) against an arbitrary depth SRV —
	// shared by RenderFrame()'s Present-time pass and MergeSeeThroughBackground's earlier,
	// pre-tonemap pass so both compute the fade-window fadeFactor identically off the same real
	// depth data, just from different depth-copy textures (the depth buffer itself is unchanged
	// between the two call sites — nothing renders world/viewmodel geometry again in between).
	// Caller must have already called EnsureShaders() (needs s_vs/s_minMaxFirstPS/s_minMaxReducePS/
	// s_minMaxCB/s_blendState) and EnsureMinMaxChain(a_width, a_height).
	void RunMinMaxDepthReduction(ID3D11ShaderResourceView* a_sourceDepthSRV, UINT a_width, UINT a_height, float a_rawThreshold)
	{
		s_context->IASetInputLayout(nullptr);
		s_context->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
		s_context->VSSetShader(s_vs.Get(), nullptr, 0);
		s_context->OMSetBlendState(s_blendState.Get(), nullptr, 0xFFFFFFFF);

		ID3D11ShaderResourceView* nullSRV[] = { nullptr };
		ID3D11Buffer* minMaxCBs[] = { s_minMaxCB.Get() };

		for (size_t level = 0; level < s_minMaxRTV.size(); ++level) {
			MinMaxReduceCB cb{};
			cb.threshold = (level == 0) ? a_rawThreshold : 0.f;
			cb.srcWidth  = static_cast<float>(level == 0 ? a_width  : s_minMaxW[level - 1]);
			cb.srcHeight = static_cast<float>(level == 0 ? a_height : s_minMaxH[level - 1]);
			cb.unused = 0.f;

			D3D11_MAPPED_SUBRESOURCE mapped{};
			if (FAILED(s_context->Map(s_minMaxCB.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &mapped))) return;
			std::memcpy(mapped.pData, &cb, sizeof(cb));
			s_context->Unmap(s_minMaxCB.Get(), 0);

			D3D11_VIEWPORT levelVp{};
			levelVp.Width = static_cast<float>(s_minMaxW[level]);
			levelVp.Height = static_cast<float>(s_minMaxH[level]);
			levelVp.MinDepth = 0.f; levelVp.MaxDepth = 1.f;
			s_context->RSSetViewports(1, &levelVp);

			ID3D11RenderTargetView* levelRtv[] = { s_minMaxRTV[level].Get() };
			s_context->OMSetRenderTargets(1, levelRtv, nullptr);

			s_context->PSSetShader(level == 0 ? s_minMaxFirstPS.Get() : s_minMaxReducePS.Get(), nullptr, 0);
			// SceneDepthSrc (PSMain_First) at t0, PrevLevel (PSMain_Reduce) at t1 — kept distinct
			// registers to avoid a register-conflict compile error. See ViewmodelDoFMinMaxReduce.hlsl.
			ID3D11ShaderResourceView* srcSRV[] = { level == 0 ? a_sourceDepthSRV : s_minMaxSRV[level - 1].Get() };
			s_context->PSSetShaderResources(level == 0 ? 0 : 1, 1, srcSRV);
			s_context->PSSetConstantBuffers(0, 1, minMaxCBs);

			s_context->Draw(3, 0);

			s_context->PSSetShaderResources(level == 0 ? 0 : 1, 1, nullSRV);
		}
	}

	// Builds/resizes the five hex-bokeh working textures at full backbuffer resolution and the fixed
	// kHexBlurFormat. Only rebuilds on a resolution change.
	bool EnsureHexBlurTargets(UINT a_width, UINT a_height)
	{
		if (s_prepTex && s_hexBlurW == a_width && s_hexBlurH == a_height) return true;

		auto makeTarget = [](UINT w, UINT h, ComPtr<ID3D11Texture2D>& tex, ComPtr<ID3D11RenderTargetView>& rtv, ComPtr<ID3D11ShaderResourceView>& srv) {
			D3D11_TEXTURE2D_DESC desc{};
			desc.Width = w; desc.Height = h;
			desc.MipLevels = 1; desc.ArraySize = 1;
			desc.Format = kHexBlurFormat;
			desc.SampleDesc.Count = 1;
			desc.Usage = D3D11_USAGE_DEFAULT;
			desc.BindFlags = D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_RENDER_TARGET;

			if (FAILED(s_device->CreateTexture2D(&desc, nullptr, &tex))) return false;
			if (FAILED(s_device->CreateRenderTargetView(tex.Get(), nullptr, &rtv))) return false;
			if (FAILED(s_device->CreateShaderResourceView(tex.Get(), nullptr, &srv))) return false;
			return true;
		};

		if (!makeTarget(a_width, a_height, s_prepTex, s_prepRTV, s_prepSRV)) return false;
		if (!makeTarget(a_width, a_height, s_dilateHTex, s_dilateHRTV, s_dilateHSRV)) return false;
		if (!makeTarget(a_width, a_height, s_dilateVTex, s_dilateVRTV, s_dilateVSRV)) return false;
		if (!makeTarget(a_width, a_height, s_hexVerticalTex, s_hexVerticalRTV, s_hexVerticalSRV)) return false;
		if (!makeTarget(a_width, a_height, s_hexDiagonalTex, s_hexDiagonalRTV, s_hexDiagonalSRV)) return false;

		s_hexBlurW = a_width; s_hexBlurH = a_height;
		return true;
	}

	void __stdcall HookedOMSetRenderTargets(
		ID3D11DeviceContext* a_context, UINT a_numViews,
		ID3D11RenderTargetView* const* a_rtvs, ID3D11DepthStencilView* a_dsv)
	{
		if (a_dsv && s_swapChain) {
			ComPtr<ID3D11Resource> res;
			a_dsv->GetResource(&res);
			ComPtr<ID3D11Texture2D> tex;
			if (res && SUCCEEDED(res.As(&tex))) {
				D3D11_TEXTURE2D_DESC desc{};
				tex->GetDesc(&desc);

				DXGI_SWAP_CHAIN_DESC scDesc{};
				if (SUCCEEDED(s_swapChain->GetDesc(&scDesc)) &&
					desc.Width == scDesc.BufferDesc.Width && desc.Height == scDesc.BufferDesc.Height) {
					s_lastMainDSVTex    = tex;
					s_lastMainDSVFormat = desc.Format;
				}
			}
		}

		s_origOMSetRenderTargets(a_context, a_numViews, a_rtvs, a_dsv);
	}

	void InstallOMSetRenderTargetsHook()
	{
		if (s_omHooked || !s_context) return;

		void** ctxVtbl = *reinterpret_cast<void***>(s_context.Get());
		s_origOMSetRenderTargets = reinterpret_cast<FnOMSetRenderTargets>(ctxVtbl[33]);

		DWORD oldProtect;
		::VirtualProtect(&ctxVtbl[33], sizeof(void*), PAGE_EXECUTE_READWRITE, &oldProtect);
		ctxVtbl[33] = reinterpret_cast<void*>(&HookedOMSetRenderTargets);
		::VirtualProtect(&ctxVtbl[33], sizeof(void*), oldProtect, &oldProtect);

		s_omHooked = true;
		F4SE::log::info("ViewmodelDoFShader: OMSetRenderTargets hooked (depth tracking)");
	}

	// RETIRED — superseded by HookedImageSpaceRenderMenus; see ARCHITECTURE.md#ViewmodelDoFShader.
	// Lesson kept: SetCurrentRenderTarget with an unvalidated index crashed once — don't reintroduce it.

	// Resolves this frame's reticle node by plain name search — identity only ("ReticleNode" or
	// "Reticle:0"), no structural validation needed (see ARCHITECTURE.md#ViewmodelDoFShader).
	RE::NiAVObject* ResolveReticleNode()
	{
		if (!ViewmodelDoFShader::kEnabled) return nullptr;

		auto* playerCam = RE::PlayerCamera::GetSingleton();
		const bool inFirstPerson = playerCam && playerCam->currentState && playerCam->currentState->id == RE::CameraStates::kFirstPerson;
		if (!inFirstPerson || !RaiseSuppression::IsADSActive()) return nullptr;

		auto* player = RE::PlayerCharacter::GetSingleton();
		auto* root = player ? player->firstPerson3D.get() : nullptr;
		if (!root) return nullptr;

		if (auto* n = root->GetObjectByName(RE::BSFixedString{ "ReticleNode" })) return n;
		if (auto* n = root->GetObjectByName(RE::BSFixedString{ "Reticle:0" })) return n;
		return nullptr;
	}

	// RE::BSGraphics::Buffer/TriShape — GPU-buffer-identity fields not exposed by vendored CommonLibF4.
	// Offsets confirmed against DCCStudios/MagnaScopes' own fork — see ARCHITECTURE.md#ViewmodelDoFShader
	// and the "Unwrapped-type shims" convention (top-level CLAUDE.md).
	namespace BSGraphicsShim
	{
		// RE::BSGraphics::Buffer (size 0x50) — only the two fields this file needs are named.
		struct Buffer
		{
			void* buffer; // +0x00 — underlying ID3D11Buffer*, opaque void* to avoid pulling in <d3d11.h>
			std::byte     _unused[0x40];
			std::uint32_t dataOffset; // +0x48
		};
		static_assert(offsetof(Buffer, dataOffset) == 0x48);

		// RE::BSGraphics::TriShape (size 0x20) — BSTriShape/BSDynamicTriShape's rendererData payload.
		struct TriShape
		{
			std::uint64_t _vertexDescBits; // +0x00 — unused; kept only for correct member offsets
			Buffer* vertexBuffer; // +0x08
			Buffer* indexBuffer;  // +0x10
		};

		// BSGeometry-relative offsets, absolute from a BSTriShape* (NiAVObject is 0x120 bytes, so
		// BSGeometry's own members start at 0x120).
		constexpr std::size_t kRendererDataOffset = 0x148; // void* — BSGraphicsShim::TriShape*
		constexpr std::size_t kVertexDescOffset   = 0x150; // uint64 — BSGraphics::VertexDesc::desc
		constexpr std::size_t kNumTrianglesOffset = 0x160; // uint32 — BSTriShape-added member
	}

	// Extracts a_geom's GPU vertex/index-buffer identity if it's a TriShape uploaded to the GPU.
	// Game-thread only, a_geom must be alive — raw-offset read via BSGraphicsShim, not CommonLibF4.
	bool GetTriShapeBufferIdentity(RE::NiAVObject* a_geom, ReticleBufferIdentity& out)
	{
		auto* triShape = a_geom ? a_geom->IsTriShape() : nullptr;
		if (!triShape) return false;

		auto* base = reinterpret_cast<std::byte*>(triShape);
		const auto vertexDescBits = *reinterpret_cast<std::uint64_t*>(base + BSGraphicsShim::kVertexDescOffset);
		const auto numTriangles   = *reinterpret_cast<std::uint32_t*>(base + BSGraphicsShim::kNumTrianglesOffset);
		auto* rendererData        = *reinterpret_cast<void**>(base + BSGraphicsShim::kRendererDataOffset);
		if (!rendererData || numTriangles == 0) return false;

		auto* shape = static_cast<BSGraphicsShim::TriShape*>(rendererData);
		if (!shape->vertexBuffer || !shape->indexBuffer || !shape->vertexBuffer->buffer || !shape->indexBuffer->buffer) {
			return false;
		}

		out.vertexBuffer     = static_cast<ID3D11Buffer*>(shape->vertexBuffer->buffer);
		out.indexBuffer      = static_cast<ID3D11Buffer*>(shape->indexBuffer->buffer);
		out.indexCount       = numTriangles * 3U;
		out.vertexStride     = static_cast<UINT>((vertexDescBits & 0xF) * 4U); // BSGraphics::VertexDesc::GetSize()
		out.vertexDataOffset = shape->vertexBuffer->dataOffset;
		out.indexDataOffset  = shape->indexBuffer->dataOffset;
		return true;
	}

	// Walks a_root's whole subtree (depth-capped, matching CameraHooks.cpp's ComposeUpTo), collecting
	// every TriShape's GPU buffer identity — a scope reticle often spans several sibling meshes.
	void CollectReticleBufferIdentities(RE::NiAVObject* a_root, int a_depth = 0)
	{
		if (!a_root || a_depth >= 32) return;
		ReticleBufferIdentity identity;
		if (GetTriShapeBufferIdentity(a_root, identity)) {
			s_reticleBufferIdentities.push_back(identity);
		}
		if (auto* node = a_root->IsNode()) {
			for (auto& child : node->children) {
				if (auto* c = child.get()) {
					CollectReticleBufferIdentities(c, a_depth + 1);
				}
			}
		}
	}

	// ID3D11DeviceContext::DrawIndexed — identifies the reticle's own draw call(s) by GPU vertex/
	// index buffer identity (same technique DCCStudios/MagnaScopes uses for its STS reticle
	// rescaling); replaced an earlier BSBatchRenderer::Draw hook that crashed twice and never
	// correctly matched — see ARCHITECTURE.md#ViewmodelDoFShader.
	using FnDrawIndexed = void(__stdcall*)(ID3D11DeviceContext*, UINT, UINT, INT);
	static FnDrawIndexed s_origDrawIndexed{ nullptr };
	static bool          s_drawIndexedHooked{ false };

	void __stdcall HookedDrawIndexed(ID3D11DeviceContext* a_context, UINT a_indexCount, UINT a_startIndexLocation, INT a_baseVertexLocation)
	{
		// HookedPSSetShaderResources flagged this as MagnaScopes' real on-screen composite draw — see
		// ARCHITECTURE.md#ViewmodelDoFShader. Capture ITS render target before/after instead.
		if (s_reticleComposePending) {
			s_reticleComposePending = false;
			if (s_deviceAttached && s_context) {
				ComPtr<ID3D11RenderTargetView> composeRtv;
				s_context->OMGetRenderTargets(1, &composeRtv, nullptr);
				ComPtr<ID3D11Resource> composeRes;
				ComPtr<ID3D11Texture2D> composeTex;
				D3D11_TEXTURE2D_DESC composeDesc{};
				if (composeRtv) composeRtv->GetResource(&composeRes);
				if (composeRes && SUCCEEDED(composeRes.As(&composeTex))) {
					composeTex->GetDesc(&composeDesc);
				}

				// Require the target to be literally the swapchain backbuffer — other systems (SSR,
				// glass/water refraction) can also sample scene color, causing a false-positive
				// (confirmed in-game — see ARCHITECTURE.md#ViewmodelDoFShader).
				ComPtr<ID3D11Texture2D> backbufferTex;
				bool isBackbuffer = false;
				if (composeRes && s_swapChain &&
					SUCCEEDED(s_swapChain->GetBuffer(0, IID_PPV_ARGS(&backbufferTex)))) {
					ComPtr<ID3D11Resource> backbufferRes;
					backbufferTex.As(&backbufferRes);
					isBackbuffer = backbufferRes.Get() == composeRes.Get();
				}

				if (isBackbuffer && composeDesc.Width != 0 && composeDesc.Height != 0 &&
					EnsureReticleComposeCaptureTextures(composeDesc.Width, composeDesc.Height, composeDesc.Format)) {
					s_context->CopyResource(s_reticleComposePreTex.Get(), composeTex.Get());
					s_origDrawIndexed(a_context, a_indexCount, a_startIndexLocation, a_baseVertexLocation);
					s_context->CopyResource(s_reticleComposePostTex.Get(), composeTex.Get());
					s_reticleComposeFoundThisFrame = true;
					return;
				}
			}
			// Not a match or capture setup failed — fall through to the ordinary path; the draw
			// still happens. s_reticleComposeFoundThisFrame stays false so scanning continues.
		}

		// Cheap bail for the common case: no reticle identities resolved this frame (not ADS'd, or
		// no ReticleNode/Reticle:0) — just an empty-vector check.
		if (s_reticleBufferIdentities.empty() || !a_context) {
			s_origDrawIndexed(a_context, a_indexCount, a_startIndexLocation, a_baseVertexLocation);
			return;
		}

		ComPtr<ID3D11Buffer> vb;
		UINT                 vbStride = 0, vbOffset = 0;
		a_context->IAGetVertexBuffers(0, 1, vb.GetAddressOf(), &vbStride, &vbOffset);

		ComPtr<ID3D11Buffer> ib;
		DXGI_FORMAT          ibFormat = DXGI_FORMAT_UNKNOWN;
		UINT                 ibOffset = 0;
		a_context->IAGetIndexBuffer(ib.GetAddressOf(), &ibFormat, &ibOffset);

		const UINT indexElemSize = ibFormat == DXGI_FORMAT_R32_UINT ? 4U : (ibFormat == DXGI_FORMAT_R16_UINT ? 2U : 0U);

		bool isReticle = false;
		if (vb && ib && indexElemSize != 0 && a_indexCount > 0 && a_baseVertexLocation >= 0) {
			// Same effective-byte-offset arithmetic as MagnaScopes' MatchesAutomaticSTSReticleSet —
			// a shared buffer pool means pointer identity alone isn't enough.
			const std::uint64_t effVertexOffset = static_cast<std::uint64_t>(vbOffset) +
				static_cast<std::uint64_t>(a_baseVertexLocation) * vbStride;
			const std::uint64_t effIndexOffset = static_cast<std::uint64_t>(ibOffset) +
				static_cast<std::uint64_t>(a_startIndexLocation) * indexElemSize;
			for (const auto& identity : s_reticleBufferIdentities) {
				if (identity.vertexBuffer == vb.Get() && identity.indexBuffer == ib.Get() &&
					identity.indexCount == a_indexCount && identity.vertexStride == vbStride &&
					identity.vertexDataOffset == effVertexOffset && identity.indexDataOffset == effIndexOffset) {
					isReticle = true;
					break;
				}
			}
		}

		if (!isReticle || !s_deviceAttached || !s_context) {
			s_origDrawIndexed(a_context, a_indexCount, a_startIndexLocation, a_baseVertexLocation);
			return;
		}

		// This draw renders the reticle — snapshot the currently-bound render target before/after
		// (same before/after-diff technique HookedImageSpaceRenderMenus uses for UI).
		ComPtr<ID3D11RenderTargetView> rtv;
		s_context->OMGetRenderTargets(1, &rtv, nullptr);
		if (!rtv) {
			s_origDrawIndexed(a_context, a_indexCount, a_startIndexLocation, a_baseVertexLocation);
			return;
		}

		ComPtr<ID3D11Resource> res;
		rtv->GetResource(&res);
		ComPtr<ID3D11Texture2D> tex;
		if (!res || FAILED(res.As(&tex))) {
			s_origDrawIndexed(a_context, a_indexCount, a_startIndexLocation, a_baseVertexLocation);
			return;
		}

		D3D11_TEXTURE2D_DESC desc{};
		tex->GetDesc(&desc);
		if (desc.Width == 0 || desc.Height == 0 || !EnsureReticleCaptureTextures(desc.Width, desc.Height, desc.Format)) {
			s_origDrawIndexed(a_context, a_indexCount, a_startIndexLocation, a_baseVertexLocation);
			return;
		}

		// Only the first reticle draw this frame captures "pre" — later draws would shrink the
		// diffed region. "post" recaptures every time — last write wins.
		if (!s_reticleDrawSeenThisFrame) {
			s_context->CopyResource(s_reticlePreTex.Get(), tex.Get());
			// Remember this resource — the real scene target normally, or MagnaScopes' private
			// redirect capture texture when that feature is active.
			s_reticleRedirectResource = res;
		}
		s_origDrawIndexed(a_context, a_indexCount, a_startIndexLocation, a_baseVertexLocation);
		s_context->CopyResource(s_reticlePostTex.Get(), tex.Get());
		s_reticleDrawSeenThisFrame = true;
	}

	// KNOWN LIMITATION (see ARCHITECTURE.md#ViewmodelDoFShader for the failed-attempt history before
	// trying again): MagnaScopes' "Automatic STS Scopes" can still leave the reticle unprotected.

	// MinHook inline patch, not a persistent vtable-slot overwrite — forced by a confirmed field
	// failure where a vtable-slot write got silently reverted. See ARCHITECTURE.md#ViewmodelDoFShader
	// ("RESOLVED SEPARATE BUG").
	void InstallDrawIndexedHook()
	{
		if (s_drawIndexedHooked || !s_context) return;

		void** ctxVtbl = *reinterpret_cast<void***>(s_context.Get());
		void*  target   = ctxVtbl[12];

		const MH_STATUS initStatus = MH_Initialize();
		if (initStatus != MH_OK && initStatus != MH_ERROR_ALREADY_INITIALIZED) {
			F4SE::log::error("ViewmodelDoFShader: MH_Initialize failed ({}); reticle exclusion will not run", MH_StatusToString(initStatus));
			return;
		}

		const MH_STATUS createStatus = MH_CreateHook(
			target,
			reinterpret_cast<LPVOID>(&HookedDrawIndexed),
			reinterpret_cast<LPVOID*>(&s_origDrawIndexed));
		if (createStatus != MH_OK) {
			F4SE::log::error("ViewmodelDoFShader: MH_CreateHook(DrawIndexed) failed ({})", MH_StatusToString(createStatus));
			return;
		}

		const MH_STATUS enableStatus = MH_EnableHook(target);
		if (enableStatus != MH_OK) {
			F4SE::log::error("ViewmodelDoFShader: MH_EnableHook(DrawIndexed) failed ({})", MH_StatusToString(enableStatus));
			return;
		}

		s_drawIndexedHooked = true;
		F4SE::log::info("ViewmodelDoFShader: ID3D11DeviceContext::DrawIndexed hooked via MinHook at {:016X} (reticle identification)",
			reinterpret_cast<std::uintptr_t>(target));
	}

	// ID3D11DeviceContext::PSSetShaderResources — watches for a later draw reading back our
	// redirected reticle capture; HookedDrawIndexed's s_reticleComposePending branch is the other half.
	using FnPSSetShaderResources = void(__stdcall*)(ID3D11DeviceContext*, UINT, UINT, ID3D11ShaderResourceView* const*);
	static FnPSSetShaderResources s_origPSSetShaderResources{ nullptr };
	static bool                   s_psSetShaderResourcesHooked{ false };

	void __stdcall HookedPSSetShaderResources(ID3D11DeviceContext* a_context, UINT a_startSlot, UINT a_numViews, ID3D11ShaderResourceView* const* a_views)
	{
		if (!s_reticleRedirectResource || s_reticleComposeFoundThisFrame || !a_context || !a_views) {
			s_origPSSetShaderResources(a_context, a_startSlot, a_numViews, a_views);
			return;
		}

		for (UINT i = 0; i < a_numViews; ++i) {
			if (!a_views[i]) continue;
			ComPtr<ID3D11Resource> res;
			a_views[i]->GetResource(&res);
			if (res.Get() == s_reticleRedirectResource.Get()) {
				s_reticleComposePending = true;
				break;
			}
		}

		s_origPSSetShaderResources(a_context, a_startSlot, a_numViews, a_views);
	}

	// MinHook, matching InstallDrawIndexedHook's reasoning. Vtable slot 8 (standard COM layout).
	void InstallPSSetShaderResourcesHook()
	{
		if (s_psSetShaderResourcesHooked || !s_context) return;

		void** ctxVtbl = *reinterpret_cast<void***>(s_context.Get());
		void*  target   = ctxVtbl[8];

		const MH_STATUS initStatus = MH_Initialize();
		if (initStatus != MH_OK && initStatus != MH_ERROR_ALREADY_INITIALIZED) {
			F4SE::log::error("ViewmodelDoFShader: MH_Initialize failed ({}); MagnaScopes reticle-composite detection will not run", MH_StatusToString(initStatus));
			return;
		}

		const MH_STATUS createStatus = MH_CreateHook(
			target,
			reinterpret_cast<LPVOID>(&HookedPSSetShaderResources),
			reinterpret_cast<LPVOID*>(&s_origPSSetShaderResources));
		if (createStatus != MH_OK) {
			F4SE::log::error("ViewmodelDoFShader: MH_CreateHook(PSSetShaderResources) failed ({})", MH_StatusToString(createStatus));
			return;
		}

		const MH_STATUS enableStatus = MH_EnableHook(target);
		if (enableStatus != MH_OK) {
			F4SE::log::error("ViewmodelDoFShader: MH_EnableHook(PSSetShaderResources) failed ({})", MH_StatusToString(enableStatus));
			return;
		}

		s_psSetShaderResourcesHooked = true;
		F4SE::log::info("ViewmodelDoFShader: ID3D11DeviceContext::PSSetShaderResources hooked via MinHook at {:016X} (MagnaScopes reticle-composite detection)",
			reinterpret_cast<std::uintptr_t>(target));
	}

	// DrawWorld::Render_PreUI (REL::ID 984743) — runs the alpha-geometry pass that draws the reticle;
	// used only for timing (HookedDrawIndexed does identification). Hooked at entry since the pass runs inside the original call.
	using RenderPreUIFn_t = void (*)();
	static RenderPreUIFn_t s_origRenderPreUI{ nullptr };
	static bool            s_renderPreUIHooked{ false };

	// Coarser subset of RenderFrame()'s own gate chain. See ARCHITECTURE.md#ViewmodelDoFShader.
	bool ShouldRunSeeThroughCapture()
	{
		if (!ViewmodelDoFShader::kEnabled || !ViewmodelDoFShader::kSeeThroughEnabled) return false;
		if (!s_deviceAttached || !s_context || !g_setFirstPersonEnabledAddr || !g_shadowSceneNodeSingletonAddr) return false;
		if (!g_directionalAmbientColorsAddr || !g_localDirectionalAmbientColorsAddr) return false;

		auto* playerCam = RE::PlayerCamera::GetSingleton();
		const bool inFirstPerson = playerCam && playerCam->currentState && playerCam->currentState->id == RE::CameraStates::kFirstPerson;
		if (!inFirstPerson || !RaiseSuppression::IsADSActive()) return false;

		float camNear = 0.f, camFar = 0.f;
		return CameraHooks::GetViewmodelCameraFrustum(camNear, camFar) && camFar > camNear;
	}

	// Queries the real bound render target rather than assuming the backbuffer (see HookedImageSpaceRenderMenus).
	void CaptureBackgroundColor()
	{
		ComPtr<ID3D11RenderTargetView> rtv;
		s_context->OMGetRenderTargets(1, &rtv, nullptr);
		if (!rtv) { s_backgroundCapturedThisFrame = false; return; }

		ComPtr<ID3D11Resource> res;
		rtv->GetResource(&res);
		ComPtr<ID3D11Texture2D> tex;
		if (!res || FAILED(res.As(&tex))) { s_backgroundCapturedThisFrame = false; return; }

		D3D11_TEXTURE2D_DESC desc{};
		tex->GetDesc(&desc);
		if (desc.Width == 0 || desc.Height == 0 || !EnsureBackgroundColorCaptureTexture(desc.Width, desc.Height, desc.Format)) {
			s_backgroundCapturedThisFrame = false;
			return;
		}

		s_context->CopyResource(s_backgroundColorTex.Get(), tex.Get());
		s_backgroundCapturedThisFrame = true;
	}

	bool EnsureMergeShaders()
	{
		if (s_mergeShadersReady || s_mergeShadersFailed) return s_mergeShadersReady;

		auto fail = [](const char* a_what) {
			F4SE::log::error("ViewmodelDoFShader[SceneMerge]: {} failed", a_what);
			s_mergeShadersFailed = true;
		};

		std::vector<char> vsBytes, psBytes;
		if (!ReadFileBytes(L"Data\\Shaders\\GunsAreHeavy\\ViewmodelDoFSceneMerge_VS.cso", vsBytes)) {
			fail("VS .cso load (ViewmodelDoFSceneMerge_VS.cso not found)");
			return false;
		}
		if (!ReadFileBytes(L"Data\\Shaders\\GunsAreHeavy\\ViewmodelDoFSceneMerge_PS.cso", psBytes)) {
			fail("PS .cso load (ViewmodelDoFSceneMerge_PS.cso not found)");
			return false;
		}
		if (FAILED(s_device->CreateVertexShader(vsBytes.data(), vsBytes.size(), nullptr, &s_mergeVS)) ||
			FAILED(s_device->CreatePixelShader(psBytes.data(), psBytes.size(), nullptr, &s_mergePS))) {
			fail("shader object creation");
			return false;
		}

		D3D11_BUFFER_DESC cbDesc{};
		cbDesc.ByteWidth      = sizeof(MergeCBData);
		cbDesc.Usage          = D3D11_USAGE_DYNAMIC;
		cbDesc.BindFlags      = D3D11_BIND_CONSTANT_BUFFER;
		cbDesc.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
		if (FAILED(s_device->CreateBuffer(&cbDesc, nullptr, &s_mergeCB))) {
			fail("constant buffer creation");
			return false;
		}

		D3D11_SAMPLER_DESC sampDesc{};
		sampDesc.Filter   = D3D11_FILTER_MIN_MAG_MIP_POINT;
		sampDesc.AddressU = D3D11_TEXTURE_ADDRESS_CLAMP;
		sampDesc.AddressV = D3D11_TEXTURE_ADDRESS_CLAMP;
		sampDesc.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
		sampDesc.ComparisonFunc = D3D11_COMPARISON_NEVER;
		if (FAILED(s_device->CreateSamplerState(&sampDesc, &s_mergeSampler))) {
			fail("sampler creation");
			return false;
		}

		// RT0 (scene color): standard alpha blend, shader output alpha as weight. RT1 (motion
		// vectors, when bound): opaque overwrite, never blended.
		D3D11_BLEND_DESC blendDesc{};
		blendDesc.IndependentBlendEnable = TRUE;
		blendDesc.RenderTarget[0].BlendEnable = TRUE;
		blendDesc.RenderTarget[0].SrcBlend = D3D11_BLEND_SRC_ALPHA;
		blendDesc.RenderTarget[0].DestBlend = D3D11_BLEND_INV_SRC_ALPHA;
		blendDesc.RenderTarget[0].BlendOp = D3D11_BLEND_OP_ADD;
		blendDesc.RenderTarget[0].SrcBlendAlpha = D3D11_BLEND_ONE;
		blendDesc.RenderTarget[0].DestBlendAlpha = D3D11_BLEND_ZERO;
		blendDesc.RenderTarget[0].BlendOpAlpha = D3D11_BLEND_OP_ADD;
		blendDesc.RenderTarget[0].RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_ALL;
		blendDesc.RenderTarget[1].BlendEnable = FALSE;
		blendDesc.RenderTarget[1].RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_ALL;
		if (FAILED(s_device->CreateBlendState(&blendDesc, &s_mergeBlendState))) {
			fail("blend state creation");
			return false;
		}

		// Explicit rasterizer state, not inherited from whatever the engine last bound — this draw
		// runs mid-Render_PreUI, not at a settled point.
		D3D11_RASTERIZER_DESC rsDesc{};
		rsDesc.FillMode = D3D11_FILL_SOLID;
		rsDesc.CullMode = D3D11_CULL_NONE;
		rsDesc.ScissorEnable = FALSE;
		rsDesc.DepthClipEnable = TRUE;
		if (FAILED(s_device->CreateRasterizerState(&rsDesc, &s_mergeRasterState))) {
			fail("rasterizer state creation");
			return false;
		}

		s_mergeShadersReady = true;
		F4SE::log::info("ViewmodelDoFShader[SceneMerge]: shaders ready");
		return true;
	}

	bool EnsureMergeDepthTexture(UINT a_width, UINT a_height)
	{
		DXGI_FORMAT depthTypeless, depthSRVFormat;
		if (!ResolveDepthCopyFormats(s_lastMainDSVFormat, depthTypeless, depthSRVFormat)) return false;

		if (s_mergeDepthTex && s_mergeDepthW == a_width && s_mergeDepthH == a_height && s_mergeDepthTypeless == depthTypeless) {
			return true;
		}

		s_mergeDepthTex.Reset(); s_mergeDepthSRV.Reset();

		D3D11_TEXTURE2D_DESC depthDesc{};
		depthDesc.Width = a_width; depthDesc.Height = a_height;
		depthDesc.MipLevels = 1; depthDesc.ArraySize = 1;
		depthDesc.SampleDesc.Count = 1;
		depthDesc.Usage = D3D11_USAGE_DEFAULT;
		depthDesc.BindFlags = D3D11_BIND_SHADER_RESOURCE;
		depthDesc.Format = depthTypeless;
		if (FAILED(s_device->CreateTexture2D(&depthDesc, nullptr, &s_mergeDepthTex))) return false;

		D3D11_SHADER_RESOURCE_VIEW_DESC depthSRVDesc{};
		depthSRVDesc.Format = depthSRVFormat;
		depthSRVDesc.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2D;
		depthSRVDesc.Texture2D.MipLevels = 1;
		if (FAILED(s_device->CreateShaderResourceView(s_mergeDepthTex.Get(), &depthSRVDesc, &s_mergeDepthSRV))) return false;

		s_mergeDepthW = a_width; s_mergeDepthH = a_height; s_mergeDepthTypeless = depthTypeless;
		return true;
	}

	// Pre-tonemap see-through background merge — see ARCHITECTURE.md#ViewmodelDoFShader. Called
	// from HookedRenderPreUI right after the REAL Render_PreUI call returns.
	void MergeSeeThroughBackground()
	{
		if (!s_backgroundCapturedThisFrame || !s_deviceAttached || !s_context || !s_lastMainDSVTex) return;
		if (!EnsureMergeShaders()) return;
		if (!EnsureShaders()) return; // needs s_vs/s_minMaxFirstPS/s_minMaxReducePS/s_minMaxCB/s_blendState for the reduction below

		float camNear = 0.f, camFar = 0.f;
		if (!CameraHooks::GetViewmodelCameraFrustum(camNear, camFar) || camFar <= camNear) return;
		auto rawDepthFromWorldDistance = [camNear, camFar](float D) {
			return D > 0.f ? std::clamp((camFar * (D - camNear)) / (D * (camFar - camNear)), 0.0f, 1.0f) : 0.f;
		};
		constexpr float kDepthThresholdUnits = 1.02f; // same fixed constant RenderFrame() uses
		const float rawThreshold = rawDepthFromWorldDistance(kDepthThresholdUnits);

		// Currently-bound RTV — this IS the live HDR scene-color target, read-only query, never
		// SetCurrentRenderTarget. See this function's own top comment and the HLSL file's.
		ComPtr<ID3D11RenderTargetView> liveRTV;
		s_context->OMGetRenderTargets(1, &liveRTV, nullptr);
		if (!liveRTV) return;
		ComPtr<ID3D11Resource> liveRes;
		liveRTV->GetResource(&liveRes);
		ComPtr<ID3D11Texture2D> liveTex;
		if (!liveRes || FAILED(liveRes.As(&liveTex))) return;
		D3D11_TEXTURE2D_DESC liveDesc{};
		liveTex->GetDesc(&liveDesc);
		if (liveDesc.Width == 0 || liveDesc.Height == 0) return;
		if (liveDesc.Width != s_backgroundColorTexW || liveDesc.Height != s_backgroundColorTexH) return; // background capture doesn't match this frame's target — skip rather than blend mismatched content

		if (!EnsureMergeDepthTexture(liveDesc.Width, liveDesc.Height)) return;
		s_context->CopyResource(s_mergeDepthTex.Get(), s_lastMainDSVTex.Get());
		if (!EnsureMinMaxChain(liveDesc.Width, liveDesc.Height)) return;

		// Save all D3D11 state this function touches (reduction pass + merge draw both rebind
		// freely) — must happen before the reduction runs, not just around the final draw.
		ComPtr<ID3D11RenderTargetView> oldRTVs[8]{};
		ComPtr<ID3D11DepthStencilView> oldDSV;
		{
			ID3D11RenderTargetView* rawRTVs[8]{};
			ID3D11DepthStencilView* rawDSV = nullptr;
			s_context->OMGetRenderTargets(8, rawRTVs, &rawDSV);
			for (int i = 0; i < 8; ++i) oldRTVs[i].Attach(rawRTVs[i]);
			oldDSV.Attach(rawDSV);
		}
		ComPtr<ID3D11BlendState> oldBlendState;
		float oldBlendFactor[4]{};
		UINT oldSampleMask = 0;
		s_context->OMGetBlendState(&oldBlendState, oldBlendFactor, &oldSampleMask);
		ComPtr<ID3D11RasterizerState> oldRS;
		s_context->RSGetState(&oldRS);
		UINT oldNumViewports = D3D11_VIEWPORT_AND_SCISSORRECT_OBJECT_COUNT_PER_PIPELINE;
		D3D11_VIEWPORT oldViewports[D3D11_VIEWPORT_AND_SCISSORRECT_OBJECT_COUNT_PER_PIPELINE]{};
		s_context->RSGetViewports(&oldNumViewports, oldViewports);
		ComPtr<ID3D11VertexShader> oldVS;
		ComPtr<ID3D11PixelShader>  oldPS;
		s_context->VSGetShader(&oldVS, nullptr, nullptr);
		s_context->PSGetShader(&oldPS, nullptr, nullptr);
		D3D11_PRIMITIVE_TOPOLOGY oldTopology{};
		s_context->IAGetPrimitiveTopology(&oldTopology);
		ComPtr<ID3D11InputLayout> oldInputLayout;
		s_context->IAGetInputLayout(&oldInputLayout);
		ComPtr<ID3D11ShaderResourceView> oldPSSRV[5]{};
		ComPtr<ID3D11SamplerState>       oldPSSampler;
		{
			ID3D11ShaderResourceView* rawSRV[5]{};
			s_context->PSGetShaderResources(0, 5, rawSRV);
			for (int i = 0; i < 5; ++i) oldPSSRV[i].Attach(rawSRV[i]);
			s_context->PSGetSamplers(0, 1, &oldPSSampler);
		}
		ComPtr<ID3D11Buffer> oldPSCB;
		s_context->PSGetConstantBuffers(0, 1, &oldPSCB);

		// Same fade-window min/max depth reduction RenderFrame() runs at Present, against this
		// function's own depth copy — see ViewmodelDoFSceneMerge.hlsl's PSMain.
		RunMinMaxDepthReduction(s_mergeDepthSRV.Get(), liveDesc.Width, liveDesc.Height, rawThreshold);

		// Reticle exclusion — same before/after diff textures the Present-time composite uses.
		const bool reticleMaskValid = s_reticleComposeFoundThisFrame || s_reticleDrawSeenThisFrame;
		ID3D11ShaderResourceView* const reticlePreSRVForMerge  = s_reticleComposeFoundThisFrame ? s_reticleComposePreSRV.Get()
			: s_reticleDrawSeenThisFrame ? s_reticlePreSRV.Get() : nullptr;
		ID3D11ShaderResourceView* const reticlePostSRVForMerge = s_reticleComposeFoundThisFrame ? s_reticleComposePostSRV.Get()
			: s_reticleDrawSeenThisFrame ? s_reticlePostSRV.Get() : nullptr;

		MergeCBData cbData{};
		cbData.params[0] = rawThreshold;
		cbData.params[1] = ViewmodelDoFShader::kSeeThroughCenterRadiusUV;
		cbData.params[2] = ViewmodelDoFShader::kSeeThroughCenterFalloffExponent;
		cbData.params[3] = static_cast<float>(ViewmodelDoFShader::kDebugVisualizeMode); // see ViewmodelDoFSceneMerge.hlsl
		cbData.fadeParams[0] = ViewmodelDoFShader::kFadeWindowCenterFraction;
		cbData.fadeParams[1] = ViewmodelDoFShader::kFadeWindowWidthFraction;
		cbData.fadeParams[2] = reticleMaskValid ? 1.f : 0.f;
		cbData.fadeParams[3] = 0.f;

		const bool mvValid = s_motionVectorRTV && s_motionVectorFormat == DXGI_FORMAT_R16G16_FLOAT &&
			s_motionVectorW == liveDesc.Width && s_motionVectorH == liveDesc.Height;

		{
			D3D11_MAPPED_SUBRESOURCE mapped{};
			if (FAILED(s_context->Map(s_mergeCB.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &mapped))) goto restore;
			std::memcpy(mapped.pData, &cbData, sizeof(cbData));
			s_context->Unmap(s_mergeCB.Get(), 0);
		}

		// Draw into the SAME scene-color RTV we already read, plus motion vectors as RT1 if valid.
		{
			ID3D11RenderTargetView* setRTVs[2] = { liveRTV.Get(), mvValid ? s_motionVectorRTV.Get() : nullptr };
			s_context->OMSetRenderTargets(2, setRTVs, nullptr);
			s_context->OMSetBlendState(s_mergeBlendState.Get(), nullptr, 0xFFFFFFFF);
			s_context->RSSetState(s_mergeRasterState.Get());
			D3D11_VIEWPORT vp{};
			vp.Width = static_cast<float>(liveDesc.Width);
			vp.Height = static_cast<float>(liveDesc.Height);
			vp.MinDepth = 0.f; vp.MaxDepth = 1.f;
			s_context->RSSetViewports(1, &vp);
			s_context->VSSetShader(s_mergeVS.Get(), nullptr, 0);
			s_context->PSSetShader(s_mergePS.Get(), nullptr, 0);
			s_context->IASetInputLayout(nullptr);
			s_context->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
			ID3D11ShaderResourceView* setSRVs[5] = {
				s_backgroundColorSRV.Get(), s_mergeDepthSRV.Get(), s_minMaxSRV.back().Get(),
				reticlePreSRVForMerge, reticlePostSRVForMerge
			};
			s_context->PSSetShaderResources(0, 5, setSRVs);
			ID3D11SamplerState* setSampler = s_mergeSampler.Get();
			s_context->PSSetSamplers(0, 1, &setSampler);
			ID3D11Buffer* setCB = s_mergeCB.Get();
			s_context->PSSetConstantBuffers(0, 1, &setCB);

			s_context->Draw(3, 0);
		}

	restore:
		{
			ID3D11RenderTargetView* restoreRTVs[8];
			for (int i = 0; i < 8; ++i) restoreRTVs[i] = oldRTVs[i].Get();
			s_context->OMSetRenderTargets(8, restoreRTVs, oldDSV.Get());
		}
		s_context->OMSetBlendState(oldBlendState.Get(), oldBlendFactor, oldSampleMask);
		s_context->RSSetState(oldRS.Get());
		s_context->RSSetViewports(oldNumViewports, oldViewports);
		s_context->VSSetShader(oldVS.Get(), nullptr, 0);
		s_context->PSSetShader(oldPS.Get(), nullptr, 0);
		s_context->IASetPrimitiveTopology(oldTopology);
		s_context->IASetInputLayout(oldInputLayout.Get());
		{
			ID3D11ShaderResourceView* restoreSRV[5] = {
				oldPSSRV[0].Get(), oldPSSRV[1].Get(), oldPSSRV[2].Get(), oldPSSRV[3].Get(), oldPSSRV[4].Get()
			};
			s_context->PSSetShaderResources(0, 5, restoreSRV);
			ID3D11SamplerState* restoreSampler = oldPSSampler.Get();
			s_context->PSSetSamplers(0, 1, &restoreSampler);
			ID3D11Buffer* restoreCB = oldPSCB.Get();
			s_context->PSSetConstantBuffers(0, 1, &restoreCB);
		}
	}

	void HookedRenderPreUI()
	{
		s_cachedReticleNode = ResolveReticleNode();
		s_reticleBufferIdentities.clear();
		if (s_cachedReticleNode) {
			CollectReticleBufferIdentities(s_cachedReticleNode);
		}
		s_reticleDrawSeenThisFrame = false;
		s_hudMenuSeenThisFrame = false;
		s_reticleRedirectResource.Reset();
		s_reticleComposePending = false;
		s_reticleComposeFoundThisFrame = false;

		// Second Render_PreUI invocation, viewmodel hidden — see ARCHITECTURE.md#ViewmodelDoFShader.
		s_mainRenderSetupCallIndexThisFrame = 0;

		const bool runCapture = ShouldRunSeeThroughCapture();
		s_seeThroughCaptureActiveThisFrame = runCapture;
		if (runCapture) {
			SetFirstPersonEnabled(false);
			s_origRenderPreUI();
			CaptureBackgroundColor();
			SetFirstPersonEnabled(true);
		} else {
			s_backgroundCapturedThisFrame = false;
		}

		s_origRenderPreUI();

		if (runCapture) {
			MergeSeeThroughBackground(); // must run before Render_UI's tonemap pass
		}
	}

	void InstallRenderPreUIHook()
	{
		if (s_renderPreUIHooked) return;

		constexpr REL::ID kRenderPreUIID{ 984743 };
		REL::Relocation<RenderPreUIFn_t> renderPreUIFn{ kRenderPreUIID };
		const auto fnAddr = renderPreUIFn.address();

		const MH_STATUS initStatus = MH_Initialize();
		if (initStatus != MH_OK && initStatus != MH_ERROR_ALREADY_INITIALIZED) {
			F4SE::log::error("ViewmodelDoFShader: MH_Initialize failed ({}); reticle exclusion will not run", MH_StatusToString(initStatus));
			return;
		}

		const MH_STATUS createStatus = MH_CreateHook(
			reinterpret_cast<LPVOID>(fnAddr),
			reinterpret_cast<LPVOID>(&HookedRenderPreUI),
			reinterpret_cast<LPVOID*>(&s_origRenderPreUI));
		if (createStatus != MH_OK) {
			F4SE::log::error("ViewmodelDoFShader: MH_CreateHook(Render_PreUI) failed ({})", MH_StatusToString(createStatus));
			return;
		}

		const MH_STATUS enableStatus = MH_EnableHook(reinterpret_cast<LPVOID>(fnAddr));
		if (enableStatus != MH_OK) {
			F4SE::log::error("ViewmodelDoFShader: MH_EnableHook(Render_PreUI) failed ({})", MH_StatusToString(enableStatus));
			return;
		}

		s_renderPreUIHooked = true;
		F4SE::log::info("ViewmodelDoFShader: DrawWorld::Render_PreUI hooked at {:016X}", fnAddr);
	}

	// UI::ImageSpace_RenderMenus (REL::ID 337550) — real gameplay Scaleform UI draws; fires once per
	// enabled renderer per pass, filtered by render-target size (excludes Pipboy). See ARCHITECTURE.md#ViewmodelDoFShader.
	using ImageSpaceRenderMenusFn_t = bool (*)(RE::UI*, RE::BSFixedString*, bool);
	static ImageSpaceRenderMenusFn_t s_origImageSpaceRenderMenus{ nullptr };
	static bool                      s_imageSpaceRenderMenusHooked{ false };

	// Same before/after-diff principle as HookedDrawIndexed — first matching call captures "pre,"
	// every call recaptures "post." Only reads via OMGetRenderTargets — never SetCurrentRenderTarget
	// with an unvalidated index (crashed once before).
	bool HookedImageSpaceRenderMenus(RE::UI* a_ui, RE::BSFixedString* a_name, bool a_showMenus)
	{
		if (!ViewmodelDoFShader::kEnabled || !s_deviceAttached || !s_context) {
			return s_origImageSpaceRenderMenus(a_ui, a_name, a_showMenus);
		}

		auto* playerCam = RE::PlayerCamera::GetSingleton();
		const bool inFirstPerson = playerCam && playerCam->currentState && playerCam->currentState->id == RE::CameraStates::kFirstPerson;
		if (!inFirstPerson || !RaiseSuppression::IsADSActive()) {
			return s_origImageSpaceRenderMenus(a_ui, a_name, a_showMenus);
		}

		ComPtr<ID3D11RenderTargetView> preRtv;
		s_context->OMGetRenderTargets(1, &preRtv, nullptr);

		auto resolveMainTargetTexture = [](ID3D11RenderTargetView* a_rtv, ComPtr<ID3D11Texture2D>& outTex, D3D11_TEXTURE2D_DESC& outDesc) -> bool {
			if (!a_rtv) return false;
			ComPtr<ID3D11Resource> res;
			a_rtv->GetResource(&res);
			if (!res || FAILED(res.As(&outTex))) return false;
			outTex->GetDesc(&outDesc);
			return outDesc.Width != 0 && outDesc.Height != 0;
		};

		ComPtr<ID3D11Texture2D> preTex;
		D3D11_TEXTURE2D_DESC preDesc{};
		const bool havePre = resolveMainTargetTexture(preRtv.Get(), preTex, preDesc);

		DXGI_SWAP_CHAIN_DESC scDesc{};
		const bool haveSwapChainDesc = s_swapChain && SUCCEEDED(s_swapChain->GetDesc(&scDesc));
		const bool isMainTarget = havePre && haveSwapChainDesc &&
			preDesc.Width == scDesc.BufferDesc.Width && preDesc.Height == scDesc.BufferDesc.Height;

		if (!isMainTarget || !EnsureScratchTextures(preDesc.Width, preDesc.Height, preDesc.Format)) {
			return s_origImageSpaceRenderMenus(a_ui, a_name, a_showMenus);
		}

		if (!s_hudMenuSeenThisFrame) {
			s_context->CopyResource(s_hudMenuPreTex.Get(), preTex.Get());
		}

		const bool result = s_origImageSpaceRenderMenus(a_ui, a_name, a_showMenus);

		s_context->CopyResource(s_hudMenuPostTex.Get(), preTex.Get());
		s_hudMenuSeenThisFrame = true;

		return result;
	}

	void InstallImageSpaceRenderMenusHook()
	{
		if (s_imageSpaceRenderMenusHooked || !s_context) return;

		constexpr REL::ID kImageSpaceRenderMenusID{ 337550 };
		REL::Relocation<ImageSpaceRenderMenusFn_t> fn{ kImageSpaceRenderMenusID };
		const auto fnAddr = fn.address();

		const MH_STATUS initStatus = MH_Initialize();
		if (initStatus != MH_OK && initStatus != MH_ERROR_ALREADY_INITIALIZED) {
			F4SE::log::error("ViewmodelDoFShader: MH_Initialize failed ({}); ImageSpace_RenderMenus diagnostic will not run", MH_StatusToString(initStatus));
			return;
		}

		const MH_STATUS createStatus = MH_CreateHook(
			reinterpret_cast<LPVOID>(fnAddr),
			reinterpret_cast<LPVOID>(&HookedImageSpaceRenderMenus),
			reinterpret_cast<LPVOID*>(&s_origImageSpaceRenderMenus));
		if (createStatus != MH_OK) {
			F4SE::log::error("ViewmodelDoFShader: MH_CreateHook(ImageSpace_RenderMenus) failed ({})", MH_StatusToString(createStatus));
			return;
		}

		const MH_STATUS enableStatus = MH_EnableHook(reinterpret_cast<LPVOID>(fnAddr));
		if (enableStatus != MH_OK) {
			F4SE::log::error("ViewmodelDoFShader: MH_EnableHook(ImageSpace_RenderMenus) failed ({})", MH_StatusToString(enableStatus));
			return;
		}

		s_imageSpaceRenderMenusHooked = true;
		F4SE::log::info("ViewmodelDoFShader: UI::ImageSpace_RenderMenus hooked at {:016X}", fnAddr);
	}

	// DrawWorld::DeferredLightsImpl (REL::ID 1108521) — hooked directly, bracketing force/restore
	// immediately around it. See ARCHITECTURE.md#ViewmodelDoFShader.
	using DeferredLightsImplFn_t = void (*)();
	static DeferredLightsImplFn_t s_origDeferredLightsImpl{ nullptr };
	static bool                   s_deferredLightsImplHooked{ false };

	void HookedDeferredLightsImpl()
	{
		// Only during the see-through capture's active window.
		const bool active = ViewmodelDoFShader::kEnabled && ViewmodelDoFShader::kSeeThroughEnabled &&
			g_shadowSceneNodeSingletonAddr != 0;
		if (!active) {
			s_origDeferredLightsImpl();
			return;
		}

		ForceUnmaskAllLights();
		BackupAmbientColors();
		s_origDeferredLightsImpl();
		RestoreAmbientColors();
		RestoreLightCullStates();
	}

	void InstallDeferredLightsImplHook()
	{
		if (s_deferredLightsImplHooked) return;

		constexpr REL::ID kDeferredLightsImplID{ 1108521 };
		REL::Relocation<DeferredLightsImplFn_t> fn{ kDeferredLightsImplID };
		const auto fnAddr = fn.address();

		const MH_STATUS initStatus = MH_Initialize();
		if (initStatus != MH_OK && initStatus != MH_ERROR_ALREADY_INITIALIZED) {
			F4SE::log::error("ViewmodelDoFShader: MH_Initialize failed ({}); DeferredLightsImpl light-state fix will not run", MH_StatusToString(initStatus));
			return;
		}

		const MH_STATUS createStatus = MH_CreateHook(
			reinterpret_cast<LPVOID>(fnAddr),
			reinterpret_cast<LPVOID>(&HookedDeferredLightsImpl),
			reinterpret_cast<LPVOID*>(&s_origDeferredLightsImpl));
		if (createStatus != MH_OK) {
			F4SE::log::error("ViewmodelDoFShader: MH_CreateHook(DeferredLightsImpl) failed ({})", MH_StatusToString(createStatus));
			return;
		}

		const MH_STATUS enableStatus = MH_EnableHook(reinterpret_cast<LPVOID>(fnAddr));
		if (enableStatus != MH_OK) {
			F4SE::log::error("ViewmodelDoFShader: MH_EnableHook(DeferredLightsImpl) failed ({})", MH_StatusToString(enableStatus));
			return;
		}

		s_deferredLightsImplHooked = true;
		F4SE::log::info("ViewmodelDoFShader: DrawWorld::DeferredLightsImpl hooked at {:016X}", fnAddr);
	}

	// DrawWorld::MainRenderSetup (REL::ID 339369) — grabs the motion-vector RTV and applies the
	// camera-history fix below. See ARCHITECTURE.md#ViewmodelDoFShader.
	using MainRenderSetupFn_t = void (*)();
	static MainRenderSetupFn_t s_origMainRenderSetup{ nullptr };
	static bool                s_mainRenderSetupHooked{ false };

	// Camera-history double-shift fix (REL::ID 875771) — see ARCHITECTURE.md#ViewmodelDoFShader for
	// the full bug and why the inlined 64-byte block at raw offset 0x6723300 also needs saving.
	using UpdateAllPreviousFrameCameraDataFn_t = void (*)(void*);
	static UpdateAllPreviousFrameCameraDataFn_t s_origUpdateAllPreviousFrameCameraData{ nullptr };
	static bool                                 s_updateAllPreviousFrameCameraDataHooked{ false };
	static bool                                 s_skipCameraHistoryUpdate = false;

	void HookedUpdateAllPreviousFrameCameraData(void* a_this)
	{
		if (s_skipCameraHistoryUpdate) return;
		s_origUpdateAllPreviousFrameCameraData(a_this);
	}

	void InstallUpdateAllPreviousFrameCameraDataHook()
	{
		if (s_updateAllPreviousFrameCameraDataHooked) return;

		constexpr REL::ID kUpdateAllPreviousFrameCameraDataID{ 875771 };
		REL::Relocation<UpdateAllPreviousFrameCameraDataFn_t> fn{ kUpdateAllPreviousFrameCameraDataID };
		const auto fnAddr = fn.address();

		const MH_STATUS initStatus = MH_Initialize();
		if (initStatus != MH_OK && initStatus != MH_ERROR_ALREADY_INITIALIZED) {
			F4SE::log::error("ViewmodelDoFShader: MH_Initialize failed ({}); camera-history double-shift fix will not run", MH_StatusToString(initStatus));
			return;
		}

		const MH_STATUS createStatus = MH_CreateHook(
			reinterpret_cast<LPVOID>(fnAddr),
			reinterpret_cast<LPVOID>(&HookedUpdateAllPreviousFrameCameraData),
			reinterpret_cast<LPVOID*>(&s_origUpdateAllPreviousFrameCameraData));
		if (createStatus != MH_OK) {
			F4SE::log::error("ViewmodelDoFShader: MH_CreateHook(UpdateAllPreviousFrameCameraData) failed ({})", MH_StatusToString(createStatus));
			return;
		}

		const MH_STATUS enableStatus = MH_EnableHook(reinterpret_cast<LPVOID>(fnAddr));
		if (enableStatus != MH_OK) {
			F4SE::log::error("ViewmodelDoFShader: MH_EnableHook(UpdateAllPreviousFrameCameraData) failed ({})", MH_StatusToString(enableStatus));
			return;
		}

		s_updateAllPreviousFrameCameraDataHooked = true;
		F4SE::log::info("ViewmodelDoFShader: BSGraphics::State::UpdateAllPreviousFrameCameraData hooked at {:016X}", fnAddr);
	}

	void HookedMainRenderSetup()
	{
		const bool active = s_seeThroughCaptureActiveThisFrame && s_deviceAttached && s_context;
		const bool isBackgroundPass = active && s_mainRenderSetupCallIndexThisFrame == 0;

		// Inlined 64-byte camera-history block — not a callable function, raw offset only.
		static REL::Relocation<std::byte*> s_cameraHistoryBlock{ REL::Offset(0x6723300) };
		std::array<std::byte, 0x40> savedCameraHistory{};
		std::byte* cameraHistoryPtr = nullptr;
		if (isBackgroundPass) {
			cameraHistoryPtr = s_cameraHistoryBlock.get();
			if (cameraHistoryPtr) std::memcpy(savedCameraHistory.data(), cameraHistoryPtr, savedCameraHistory.size());
			s_skipCameraHistoryUpdate = true;
		}

		s_origMainRenderSetup();

		if (isBackgroundPass) {
			s_skipCameraHistoryUpdate = false;
			if (cameraHistoryPtr) std::memcpy(cameraHistoryPtr, savedCameraHistory.data(), savedCameraHistory.size());
		}

		if (!active) {
			++s_mainRenderSetupCallIndexThisFrame;
			return;
		}

		const bool isRealPass = !isBackgroundPass;

		if (isRealPass) {
			ComPtr<ID3D11RenderTargetView> mvCandidate;
			{
				ID3D11RenderTargetView* rawRtvs[8]{};
				s_context->OMGetRenderTargets(8, rawRtvs, nullptr);
				mvCandidate.Attach(rawRtvs[kMotionVectorSlotCandidate]);
				for (int i = 0; i < 8; ++i) {
					if (i != kMotionVectorSlotCandidate && rawRtvs[i]) rawRtvs[i]->Release();
				}
			}
			if (mvCandidate) {
				s_motionVectorRTV = mvCandidate;
				ComPtr<ID3D11Resource> res;
				s_motionVectorRTV->GetResource(&res);
				ComPtr<ID3D11Texture2D> tex;
				if (res && SUCCEEDED(res.As(&tex))) {
					D3D11_TEXTURE2D_DESC desc{};
					tex->GetDesc(&desc);
					s_motionVectorW = desc.Width; s_motionVectorH = desc.Height; s_motionVectorFormat = desc.Format;
				} else {
					s_motionVectorRTV.Reset();
					s_motionVectorFormat = DXGI_FORMAT_UNKNOWN;
				}
			}
		}

		++s_mainRenderSetupCallIndexThisFrame;
	}

	void InstallMainRenderSetupHook()
	{
		if (s_mainRenderSetupHooked) return;

		constexpr REL::ID kMainRenderSetupID{ 339369 };
		REL::Relocation<MainRenderSetupFn_t> fn{ kMainRenderSetupID };
		const auto fnAddr = fn.address();

		const MH_STATUS initStatus = MH_Initialize();
		if (initStatus != MH_OK && initStatus != MH_ERROR_ALREADY_INITIALIZED) {
			F4SE::log::error("ViewmodelDoFShader: MH_Initialize failed ({}); MainRenderSetup G-buffer ID hook will not run", MH_StatusToString(initStatus));
			return;
		}

		const MH_STATUS createStatus = MH_CreateHook(
			reinterpret_cast<LPVOID>(fnAddr),
			reinterpret_cast<LPVOID>(&HookedMainRenderSetup),
			reinterpret_cast<LPVOID*>(&s_origMainRenderSetup));
		if (createStatus != MH_OK) {
			F4SE::log::error("ViewmodelDoFShader: MH_CreateHook(MainRenderSetup) failed ({})", MH_StatusToString(createStatus));
			return;
		}

		const MH_STATUS enableStatus = MH_EnableHook(reinterpret_cast<LPVOID>(fnAddr));
		if (enableStatus != MH_OK) {
			F4SE::log::error("ViewmodelDoFShader: MH_EnableHook(MainRenderSetup) failed ({})", MH_StatusToString(enableStatus));
			return;
		}

		s_mainRenderSetupHooked = true;
		F4SE::log::info("ViewmodelDoFShader: DrawWorld::MainRenderSetup hooked at {:016X}", fnAddr);
	}

	HRESULT __stdcall HookedPresent(IDXGISwapChain* a_swapChain, UINT a_syncInterval, UINT a_flags)
	{
		ViewmodelDoFShader::RenderFrame();
		return s_origPresent(a_swapChain, a_syncInterval, a_flags);
	}

	HRESULT __stdcall HookedD3D11CreateDeviceAndSwapChain(
		IDXGIAdapter* a_adapter, D3D_DRIVER_TYPE a_driverType, HMODULE a_software, UINT a_flags,
		const D3D_FEATURE_LEVEL* a_featureLevels, UINT a_numFeatureLevels, UINT a_sdkVersion,
		const DXGI_SWAP_CHAIN_DESC* a_swapChainDesc, IDXGISwapChain** a_ppSwapChain,
		ID3D11Device** a_ppDevice, D3D_FEATURE_LEVEL* a_pFeatureLevel, ID3D11DeviceContext** a_ppImmediateContext)
	{
		const HRESULT hr = s_origCreate(
			a_adapter, a_driverType, a_software, a_flags,
			a_featureLevels, a_numFeatureLevels, a_sdkVersion,
			a_swapChainDesc, a_ppSwapChain, a_ppDevice,
			a_pFeatureLevel, a_ppImmediateContext);

		if (SUCCEEDED(hr) && a_ppSwapChain && a_ppDevice && a_ppImmediateContext) {
			s_swapChain = *a_ppSwapChain;
			s_device    = *a_ppDevice;
			s_context   = *a_ppImmediateContext;
			s_deviceAttached = true;

			void** vtbl = *reinterpret_cast<void***>(s_swapChain.Get());
			s_origPresent = reinterpret_cast<FnPresent>(vtbl[8]);

			DWORD oldProtect;
			::VirtualProtect(&vtbl[8], sizeof(void*), PAGE_EXECUTE_READWRITE, &oldProtect);
			vtbl[8] = reinterpret_cast<void*>(&HookedPresent);
			::VirtualProtect(&vtbl[8], sizeof(void*), oldProtect, &oldProtect);

			InstallOMSetRenderTargetsHook();
			InstallDrawIndexedHook();
			InstallPSSetShaderResourcesHook();
			InstallImageSpaceRenderMenusHook();

			F4SE::log::info("ViewmodelDoFShader: D3D11 device acquired, Present hooked");
			F4SE::log::info("ViewmodelDoFShader: device={:016X} context={:016X} swapChain={:016X}",
				reinterpret_cast<std::uintptr_t>(s_device.Get()),
				reinterpret_cast<std::uintptr_t>(s_context.Get()),
				reinterpret_cast<std::uintptr_t>(s_swapChain.Get()));
		}

		return hr;
	}
}

namespace ViewmodelDoFShader
{
	void Install()
	{
#ifndef GUNSAREHEAVY_OVERLAY
		constexpr REL::ID kD3DCreateCallSite{ 224250 };
		const auto callAddr = REL::Relocation<std::uintptr_t>{ kD3DCreateCallSite }.address() + 0x419;

		F4SE::log::info("ViewmodelDoFShader: hooking D3D11CreateDeviceAndSwapChain call at {:016X}", callAddr);

		auto& trampoline = F4SE::GetTrampoline();
		s_origCreate = reinterpret_cast<FnCreateDeviceAndSwapChain>(
			trampoline.write_call<5>(callAddr, &HookedD3D11CreateDeviceAndSwapChain));
#endif
		// Independent of device acquisition and of GUNSAREHEAVY_OVERLAY — always installed.
		InstallRenderPreUIHook();
		InstallDeferredLightsImplHook();
		InstallUpdateAllPreviousFrameCameraDataHook();
		InstallMainRenderSetupHook();
		ResolveSetFirstPersonEnabledAddr();
		ResolveShadowSceneNodeSingletonAddr();
		ResolveAmbientColorAddrs();
	}

	void AttachExternalDevice(ID3D11Device* a_device, ID3D11DeviceContext* a_context, IDXGISwapChain* a_swapChain)
	{
		if (s_deviceAttached) return;
		s_device    = a_device;
		s_context   = a_context;
		s_swapChain = a_swapChain;
		s_deviceAttached = true;
		InstallOMSetRenderTargetsHook();
		InstallDrawIndexedHook();
		InstallPSSetShaderResourcesHook();
		InstallImageSpaceRenderMenusHook();

		F4SE::log::info("ViewmodelDoFShader: external device attached (overlay build)");
		F4SE::log::info("ViewmodelDoFShader: device={:016X} context={:016X} swapChain={:016X}",
			reinterpret_cast<std::uintptr_t>(s_device.Get()),
			reinterpret_cast<std::uintptr_t>(s_context.Get()),
			reinterpret_cast<std::uintptr_t>(s_swapChain.Get()));
	}

	void OnFire()
	{
		s_fireElapsed = 0.f;
	}

	void OnADSEnter()
	{
		// Idempotent against a redundant Enter (e.g. the crouch/stand spurious Exit/Enter round-trip
		// — see ARCHITECTURE.md#AnimEventHook's "Stance-transition continuation") restarting the ramp.
		if (s_adsActive) return;
		s_adsActive  = true;
		s_adsElapsed = 0.f;
	}

	void OnADSExit()
	{
		s_adsActive  = false;
		s_adsElapsed = 0.f;
	}

	void RenderFrame()
	{
#ifdef GUNSAREHEAVY_OVERLAY
		DebugData dd;
		struct ScopeExit { DebugData* d; ~ScopeExit() { s_debugData = *d; } } scopeExit{ &dd };

		dd.deviceAttached = s_deviceAttached;
		dd.depthCaptured  = (s_lastMainDSVTex != nullptr);
		dd.depthFormat    = static_cast<int>(s_lastMainDSVFormat);
		dd.shadersReady   = s_shadersReady;
		dd.shadersFailed  = s_shadersFailed;
		dd.lastShaderError = s_lastShaderError;
#endif
		// Must run unconditionally before any gate/early-return below — the timers need to keep
		// decaying every real frame even if a gate (first-person, device) flickers, or
		// fireFactor/focusFactor would freeze mid-decay instead of settling to 0.
		const auto now = std::chrono::steady_clock::now();
		float dt = 0.f;
		if (s_lastTickTime.time_since_epoch().count() != 0) {
			dt = std::clamp(std::chrono::duration<float>(now - s_lastTickTime).count(), 0.f, 0.1f);
		}
		s_lastTickTime = now;
		if (s_adsActive) s_adsElapsed += dt;
		s_fireElapsed += dt;

		if (!kEnabled || !s_deviceAttached || !s_lastMainDSVTex) return;

		auto* playerCam = RE::PlayerCamera::GetSingleton();
		const bool inFirstPerson = playerCam && playerCam->currentState && playerCam->currentState->id == RE::CameraStates::kFirstPerson;
		const bool adsActive = RaiseSuppression::IsADSActive();
#ifdef GUNSAREHEAVY_OVERLAY
		dd.inFirstPerson = inFirstPerson;
		dd.adsActive = adsActive;
#endif
		// First-person is the only hard gate — the fire pulse must render outside ADS too (hip-fire).
		if (!inFirstPerson) return;

		// s_adsActive (OnADSEnter/OnADSExit-tracked) drives ramp state, distinct from the `adsActive`
		// local above (gate/debug display only). See ARCHITECTURE.md#ViewmodelDoFShader.
		const bool  adsTransitioning = s_adsActive;
		const float rampFactor  = adsTransitioning ? std::clamp(s_adsElapsed / kImpulseDecayDuration, 0.f, 1.f) : 0.f;
		const float focusFactor = (adsTransitioning && kFocusPulseOnADSEntry) ? (1.f - rampFactor) : 0.f;
		const float fireFactor  = std::clamp(1.f - s_fireElapsed / kImpulseDecayDuration, 0.f, 1.f);

		const bool  persistentActive = kPersistentDoFEnabled && adsTransitioning;
		const float combatPressure = Flinch::GetCombatPressure();
		const float pressureGrowth = persistentActive ? kCombatPressureBlurGrowth * combatPressure : 0.f;
		const float effectiveRadius = kBlurRadiusUV * (1.f + pressureGrowth);

		// Fire/focus pulses are additive on the persistent strength, not multiplicative — see
		// ARCHITECTURE.md#ViewmodelDoFShader for the bug history behind that choice.
		const float persistentStrength = persistentActive ? kGlobalBlurStrength * rampFactor : 0.f;
		const float effectiveStrength = persistentStrength + kFireImpulseStrength * fireFactor + kADSFocusImpulse * focusFactor;

		// Persistent-only: pulls toward 1.0 the same way a fresh shot or ADS entry does.
		const float combatPull = persistentActive ? combatPressure : 0.f;

		// Shared "pull toward the extreme" signal; std::max (not sum) so overlapping events land
		// exactly at the extreme instead of overshooting. Drives both transients below.
		const float pull = (std::max)({ fireFactor, focusFactor, combatPull });

		// Rack-focus transient: fade window's center snaps toward 1.0 on pull, decays back to baseline.
		const float effectiveFadeWindowCenter = kFadeWindowCenterFraction + (1.f - kFadeWindowCenterFraction) * pull;

		// "Give back" the reticle mask on the same pull — see kReticleRefocusEnabled.
		const float reticleRevealFraction = kReticleRefocusEnabled ? (1.f - pull) : 1.f;

#ifdef GUNSAREHEAVY_OVERLAY
		dd.persistentActive  = persistentActive;
		dd.rampFactor        = rampFactor;
		dd.fireFactor        = fireFactor;
		dd.focusFactor       = focusFactor;
		dd.combatPressure    = combatPressure;
		dd.pressureGrowth    = pressureGrowth;
		dd.effectiveStrength = effectiveStrength;
		dd.effectiveRadius   = effectiveRadius;
		dd.reticleRevealFraction = reticleRevealFraction;
		dd.effectiveFadeWindowCenter = effectiveFadeWindowCenter;
		dd.combatPull = combatPull;
#endif
		if (effectiveStrength <= 0.f) return;

		float camNear = 0.f, camFar = 0.f;
		const bool frustumValid = CameraHooks::GetViewmodelCameraFrustum(camNear, camFar) && camFar > camNear;
#ifdef GUNSAREHEAVY_OVERLAY
		dd.frustumValid = frustumValid;
#endif
		if (!frustumValid) return;

		if (!EnsureShaders()) {
#ifdef GUNSAREHEAVY_OVERLAY
			dd.shadersReady = s_shadersReady;
			dd.shadersFailed = s_shadersFailed;
			dd.lastShaderError = s_lastShaderError;
#endif
			return;
		}

		// Present-time backbuffer — the only write mechanism proven reliable (see
		// ARCHITECTURE.md#ViewmodelDoFShader).
		DXGI_SWAP_CHAIN_DESC scDesc{};
		if (FAILED(s_swapChain->GetDesc(&scDesc))) return;
		const UINT width = scDesc.BufferDesc.Width, height = scDesc.BufferDesc.Height;
		if (width == 0 || height == 0) return;

		if (!EnsureScratchTextures(width, height, scDesc.BufferDesc.Format)) return;

		ComPtr<ID3D11Texture2D> backbuffer;
		if (FAILED(s_swapChain->GetBuffer(0, IID_PPV_ARGS(&backbuffer)))) return;
		ComPtr<ID3D11RenderTargetView> backbufferRTV;
		if (FAILED(s_device->CreateRenderTargetView(backbuffer.Get(), nullptr, &backbufferRTV))) return;

		s_context->CopyResource(s_sceneColorTex.Get(), backbuffer.Get());
		s_context->CopyResource(s_sceneDepthTex.Get(), s_lastMainDSVTex.Get());

		// World/viewmodel classification threshold — invert the depth-to-"units" formula:
		// d = f(D-n) / (D(f-n)).
		auto rawDepthFromWorldDistance = [camNear, camFar](float D) {
			return D > 0.f ? std::clamp((camFar * (D - camNear)) / (D * (camFar - camNear)), 0.0f, 1.0f) : 0.f;
		};
		// Fixed, not tunable: viewmodel geometry never reads above ~1.01 units, confirmed empirically.
		constexpr float kDepthThresholdUnits = 1.02f;
		const float rawThreshold = rawDepthFromWorldDistance(kDepthThresholdUnits);
#ifdef GUNSAREHEAVY_OVERLAY
		dd.rawDepthThreshold = rawThreshold;
#endif

		// Min/max depth reduction — see ARCHITECTURE.md#ViewmodelDoFShader. Runs entirely off the
		// game's own render targets.
		if (!EnsureMinMaxChain(width, height)) return;
		RunMinMaxDepthReduction(s_sceneDepthSRV.Get(), width, height, rawThreshold);

		// Prefer the MagnaScopes composite-draw capture when found (the real on-screen reticle
		// location); falls back to the identity-matched capture otherwise.
		const bool reticleMaskValid = s_reticleComposeFoundThisFrame || s_reticleDrawSeenThisFrame;
		ID3D11ShaderResourceView* const reticlePreSRV  = s_reticleComposeFoundThisFrame ? s_reticleComposePreSRV.Get()
			: s_reticleDrawSeenThisFrame ? s_reticlePreSRV.Get() : nullptr;
		ID3D11ShaderResourceView* const reticlePostSRV = s_reticleComposeFoundThisFrame ? s_reticleComposePostSRV.Get()
			: s_reticleDrawSeenThisFrame ? s_reticlePostSRV.Get() : nullptr;
#ifdef GUNSAREHEAVY_OVERLAY
		dd.reticleNodeFound = s_cachedReticleNode != nullptr;
		dd.reticleMaskCaptured = reticleMaskValid;
		dd.reticleComposeDrawFound = s_reticleComposeFoundThisFrame;
#endif

		// Falls back to the backbuffer copy (s_sceneColorSRV) for "pre" when unavailable; "post" goes
		// null and HUDMenuTouched short-circuits to false (ViewmodelDoF.hlsl).
		const bool hudMenuValid = s_hudMenuSeenThisFrame;
		ID3D11ShaderResourceView* const hudMenuPreSRV  = hudMenuValid ? s_hudMenuPreSRV.Get()  : s_sceneColorSRV.Get();
		ID3D11ShaderResourceView* const hudMenuPostSRV = hudMenuValid ? s_hudMenuPostSRV.Get() : nullptr;
#ifdef GUNSAREHEAVY_OVERLAY
		dd.hudMenuCaptured = hudMenuValid;
#endif

		ConstantBufferData cbData{};
		cbData.params[0] = rawThreshold;
		cbData.params[1] = effectiveStrength;
		cbData.params[2] = effectiveRadius;
		cbData.params[3] = static_cast<float>(kDebugVisualizeMode);
		cbData.fadeParams[0] = effectiveFadeWindowCenter;
		cbData.fadeParams[1] = kFadeWindowWidthFraction;
		cbData.fadeParams[2] = hudMenuValid ? 1.f : 0.f; // see ViewmodelDoF.hlsl's HUDMenuTouched
		cbData.fadeParams[3] = s_backgroundCapturedThisFrame ? 1.f : 0.f; // see ViewmodelDoF.hlsl's see-through blend
		cbData.reticleParams[0] = reticleMaskValid ? 1.f : 0.f;
		cbData.reticleParams[1] = kReticleMaskPaddingPx;
		cbData.reticleParams[2] = reticleRevealFraction;
		cbData.reticleParams[3] = 0.f;
		cbData.viewParams[0] = static_cast<float>(width);
		cbData.viewParams[1] = static_cast<float>(height);
		cbData.viewParams[2] = kSeeThroughCenterRadiusUV;
		cbData.viewParams[3] = kSeeThroughCenterFalloffExponent;
#ifdef GUNSAREHEAVY_OVERLAY
		dd.seeThroughEnabled = kSeeThroughEnabled;
		dd.backgroundCaptured = s_backgroundCapturedThisFrame;
		dd.set1stPersonAddrResolved = (g_setFirstPersonEnabledAddr != 0);
#endif

		// Every hex-bokeh pass and the final composite draw share this single mapped cbuffer at b0.
		{
			D3D11_MAPPED_SUBRESOURCE mapped{};
			if (FAILED(s_context->Map(s_constantBuffer.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &mapped))) return;
			std::memcpy(mapped.pData, &cbData, sizeof(cbData));
			s_context->Unmap(s_constantBuffer.Get(), 0);
		}

		if (!EnsureHexBlurTargets(width, height)) return;

		s_context->IASetInputLayout(nullptr);
		s_context->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
		s_context->VSSetShader(s_vs.Get(), nullptr, 0);
		s_context->OMSetBlendState(s_blendState.Get(), nullptr, 0xFFFFFFFF); // opaque overwrite

		D3D11_VIEWPORT vp{};
		vp.Width = static_cast<float>(width); vp.Height = static_cast<float>(height);
		vp.MinDepth = 0.f; vp.MaxDepth = 1.f;
		s_context->RSSetViewports(1, &vp);

		ID3D11Buffer* cbs[] = { s_constantBuffer.Get() };
		s_context->PSSetConstantBuffers(0, 1, cbs);
		ID3D11ShaderResourceView* nullSRV3[] = { nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr };

		ID3D11SamplerState* pointSampler[] = { s_sampler.Get() };
		s_context->PSSetSamplers(0, 1, pointSampler);

		// Prep — classifies+packs this frame's per-pixel CoC radius (see ViewmodelDoFPrep.hlsl).
		{
			s_context->PSSetShader(s_prepPS.Get(), nullptr, 0);
			ID3D11RenderTargetView* prepRtv[] = { s_prepRTV.Get() };
			s_context->OMSetRenderTargets(1, prepRtv, nullptr);
			// Real scene color (s_sceneColorSRV, not hudMenuPreSRV) — HUDMenuPre/Post are a diff
			// signal only, not blur color; see ViewmodelDoFPrep.hlsl.
			ID3D11ShaderResourceView* srvs[] = {
				s_sceneColorSRV.Get(), s_sceneDepthSRV.Get(), s_minMaxSRV.back().Get(),
				reticlePreSRV, reticlePostSRV, hudMenuPreSRV, hudMenuPostSRV
			};
			s_context->PSSetShaderResources(0, 7, srvs);
			s_context->Draw(3, 0);
			s_context->PSSetShaderResources(0, 7, nullSRV3);
		}

		// DilateH/DilateV — screen-space CoC dilation so the silhouette blurs smoothly instead of a
		// hard cutout (see ViewmodelDoFDilate.hlsl). Point sampling — exact-texel reads matter for a max filter.
		{
			s_context->PSSetShader(s_dilateHPS.Get(), nullptr, 0);
			ID3D11RenderTargetView* dilateHRtv[] = { s_dilateHRTV.Get() };
			s_context->OMSetRenderTargets(1, dilateHRtv, nullptr);
			ID3D11ShaderResourceView* srvs[] = { s_prepSRV.Get() };
			s_context->PSSetShaderResources(0, 1, srvs);
			s_context->Draw(3, 0);
			s_context->PSSetShaderResources(0, 1, nullSRV3);
		}
		{
			s_context->PSSetShader(s_dilateVPS.Get(), nullptr, 0);
			ID3D11RenderTargetView* dilateVRtv[] = { s_dilateVRTV.Get() };
			s_context->OMSetRenderTargets(1, dilateVRtv, nullptr);
			ID3D11ShaderResourceView* srvs[] = { s_dilateHSRV.Get() };
			s_context->PSSetShaderResources(0, 1, srvs);
			s_context->Draw(3, 0);
			s_context->PSSetShaderResources(0, 1, nullSRV3);
		}

		// Vertical+Diagonal — single MRT pass, both directional averages off DilateV's dilated CoC
		// (see ViewmodelDoFHexBlur.hlsl's VerticalDiagonalPS).
		{
			ID3D11SamplerState* linearSampler[] = { s_linearSampler.Get() };
			s_context->PSSetSamplers(0, 1, linearSampler);
			s_context->PSSetShader(s_hexVerticalDiagonalPS.Get(), nullptr, 0);
			ID3D11RenderTargetView* verticalDiagonalRtvs[] = { s_hexVerticalRTV.Get(), s_hexDiagonalRTV.Get() };
			s_context->OMSetRenderTargets(2, verticalDiagonalRtvs, nullptr);
			ID3D11ShaderResourceView* srvs[] = { s_dilateVSRV.Get() };
			s_context->PSSetShaderResources(0, 1, srvs);
			s_context->Draw(3, 0);
			s_context->PSSetShaderResources(0, 1, nullSRV3);
		}

		// Composite — Pass 2 ("Rhomboid Blur"): re-blurs Vertical/Diagonal into two rhombi, averages
		// 50/50 into the hexagon (see ViewmodelDoF.hlsl's PSMain), preserves whatever UI touched.
		{
			ID3D11RenderTargetView* rtvs[] = { backbufferRTV.Get() };
			s_context->OMSetRenderTargets(1, rtvs, nullptr);
			s_context->PSSetShader(s_ps.Get(), nullptr, 0);

			ID3D11ShaderResourceView* srvs[] = {
				s_sceneColorSRV.Get(), s_sceneDepthSRV.Get(), s_minMaxSRV.back().Get(),
				s_hexVerticalSRV.Get(), s_hexDiagonalSRV.Get(), hudMenuPreSRV,
				hudMenuPostSRV, reticlePreSRV, reticlePostSRV
			};
			s_context->PSSetShaderResources(0, 9, srvs);
			ID3D11SamplerState* samplers[] = { s_sampler.Get(), s_linearSampler.Get() };
			s_context->PSSetSamplers(0, 2, samplers);

			s_context->Draw(3, 0);

			ID3D11ShaderResourceView* nullSRVs[] = { nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr };
			s_context->PSSetShaderResources(0, 9, nullSRVs);
		}

#ifdef GUNSAREHEAVY_OVERLAY
		dd.drewThisFrame = true;
#endif
	}

#ifdef GUNSAREHEAVY_OVERLAY
	DebugData GetDebugData()
	{
		return s_debugData;
	}

#endif
}
