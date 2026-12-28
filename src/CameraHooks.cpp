#include "pch.h"
#include "CameraHooks.h"
#include "SprintSpeedModulation.h"
#include <MinHook.h>
#include <vector>
#include <string>
#include <algorithm>
#include <cctype>
#include <cstring>
#include <unordered_map>
#include "MathUtils.h"
#include "InertiaUpdate.h"
#include "SkeletonUtils.h"
#include "AnimEventHook.h"
#include "SprintTransition.h"
#include "ReloadADSHold.h"
#include "ScopeBranchOverride.h"
#include "ReloadBlurOverride.h"
#include "PoseGuard.h"
#include "CQBAiming.h"
#include "Flinch.h"
#include "RelaxedLower.h"
#include "JumpImpulse.h"
#include "LookInertia.h"
#include "RaiseSuppression.h"
#include "MotionLimits.h"
#include "ClipSpeed.h"
#include "TransitionTuning.h"
#include "FovSmoothing.h"
#include "Misc.h"
#include "WeaponUtils.h"
#include <RE/Bethesda/IMovementInterface.h>
#include <RE/Bethesda/Movement.h>

namespace RE
{
	struct NiFrustum
	{
		float fLeft;   // 00
		float fRight;  // 04
		float fTop;    // 08
		float fBottom; // 0C
		float fNear;   // 10
		float fFar;    // 14
		bool  bOrtho;  // 18
	};

	class NiCamera : public NiAVObject
	{
	public:
		float         worldToCam[4][4]; // 120
		NiFrustum     frustum;          // 160
		float         minPrecip;        // 178
	};
}

namespace
{
	static RE::NiPoint3 s_procTranslate{ 0.f, 0.f, 0.f };
	static RE::NiMatrix3 s_procRotate;

	static RE::NiPoint3  s_muzzleCamRelRenderPos{ FLT_MAX, FLT_MAX, FLT_MAX };
	static std::uint64_t s_frameCounter{ 0 };

	// Same world-space basis as s_muzzleCamRelRenderPos (see fireCamRender).
	static RE::NiPoint3 s_renderCamPos{ 0.f, 0.f, 0.f };
	static RE::NiPoint3 s_renderCamFwd{ 0.f, 0.f, 0.f };
	static RE::NiPoint3 s_renderCamRight{ 0.f, 0.f, 0.f };
	static RE::NiPoint3 s_renderCamUp{ 0.f, 0.f, 0.f };

	static RE::NiPoint3 s_weaponNodeCamRelRenderPos{ FLT_MAX, FLT_MAX, FLT_MAX };

	// 0 = origin at muzzle (hip-fire), 1 = pulled back to eye (ADS) — keeps long barrels from
	// firing from inside cover while aiming.
	static float s_adsOriginBlend = 0.f;
	static float s_adsOriginVel   = 0.f;

	static RE::NiPoint3  s_oldADSRelPos{ FLT_MAX, FLT_MAX, FLT_MAX };
	static RE::NiMatrix3 s_oldADSRelRotMatrix;
	static RE::NiPoint3  s_lastADSRelRotEuler{ 0.f, 0.f, 0.f };
	static RE::NiPoint3  s_lastFrameRelPos{ FLT_MAX, FLT_MAX, FLT_MAX };
	static RE::NiMatrix3 s_lastFrameRelRotMatrix;
	static bool          s_lastFrameRelRotValid = false;
	static RE::NiPoint3  s_lastFrameCamPos{ 0.f, 0.f, 0.f }; // one-frame-back stance-free Camera pos, for ReloadADSHold
	static float        s_adsExitTrackTimer = 0.0f;
	static float        s_adsEnterTrackTimer = 0.0f;
	static bool          s_wasADSActive = false;

#ifdef GUNSAREHEAVY_OVERLAY
	// Purely additive — read by DebugOverlay/[ADSFOLLOW...], never by the real gating logic.
	static CameraHooks::DebugData s_adsFollowerDebug;
	static CameraHooks::DebugData s_adsFollowerDebugPrev;
	static bool  s_adsFollowerDebugPrevValid = false;

	static float s_adsFollowerLogClock       = 0.f;
	static float s_adsFollowerLastEventTime  = -1000.f;
	static float s_adsFollowerBurstStartTime = 0.f;
	static int   s_adsFollowerBurstEventCount = 0;
	static constexpr float kADSFollowerFlapWindowSec = 0.25f;
	static constexpr int   kADSFollowerBurstLogCap    = 3;

	static float s_adsFollowerHeartbeatTimer = 0.f;
	static constexpr float kADSFollowerHeartbeatIntervalSec = 1.0f;

	bool ShouldLogADSFollowerEvent()
	{
		const float now = s_adsFollowerLogClock;
		const float gapSinceLastEvent = now - s_adsFollowerLastEventTime;

		if (gapSinceLastEvent >= kADSFollowerFlapWindowSec) {
			if (s_adsFollowerBurstEventCount > kADSFollowerBurstLogCap) {
				F4SE::log::info("[ADSFOLLOW/FLAP] {} events suppressed over {:.0f}ms",
					s_adsFollowerBurstEventCount - kADSFollowerBurstLogCap,
					(s_adsFollowerLastEventTime - s_adsFollowerBurstStartTime) * 1000.f);
			}
			s_adsFollowerBurstStartTime  = now;
			s_adsFollowerBurstEventCount = 0;
		}

		s_adsFollowerLastEventTime = now;
		++s_adsFollowerBurstEventCount;

		return s_adsFollowerBurstEventCount <= kADSFollowerBurstLogCap;
	}
#endif

	static float        s_currentZoomMagnification = 1.0f;
	static float        s_currentLeanRollRad = 0.0f;
	static float        s_smoothedLeanRollRad = 0.0f;
	static RE::NiNode*  s_cachedComNode = nullptr;

	static RE::NiMatrix3 s_neutralWeaponRelRot;
	static bool          s_neutralWeaponRelRotValid = false;
	static RE::NiPoint3  s_barrelPoseEuler{ 0.f, 0.f, 0.f };

	static RE::NiNode* s_currentWeaponNode = nullptr;

	// BSConnectPoint::Parents is not wrapped by CommonLibF4; layout from F4SE's NiExtraData.h.
	struct ConnectPoint
	{
		std::uint64_t     unk00;
		RE::BSFixedString parent;  // 08
		RE::BSFixedString name;    // 10
		float             rot[4];  // 18
		RE::NiPoint3      pos;     // 28
		float             scale;   // 34
	};
	static_assert(offsetof(ConnectPoint, pos) == 0x28);

	template <class T>
	struct Array  // F4SE tArray
	{
		T*            entries;
		std::uint32_t capacity;
		std::uint32_t pad0C;
		std::uint32_t count;
		std::uint32_t pad14;
	};

	struct ExtraData
	{
		void*             vtbl;
		std::uint64_t     refCount;
		RE::BSFixedString name;    // 10
		Array<ConnectPoint*> points;  // 18, BSConnectPoint::Parents only
	};
	static_assert(offsetof(ExtraData, points) == 0x18);

	struct ExtraDataContainer
	{
		Array<ExtraData*> data;
		RE::BSSpinLock    lock;  // 18
	};

	// Where a_root's own connect point list names P-Scope, or null.
	const ConnectPoint* FindScopePoint(RE::NiAVObject* a_obj)
	{
		auto* container = reinterpret_cast<ExtraDataContainer*>(a_obj->extra);
		if (!container) return nullptr;

		static const REL::Relocation<std::uintptr_t> parentsVtbl{ RE::VTABLE::BSConnectPoint__Parents[0] };
		RE::BSAutoLock lock{ container->lock };
		for (std::uint32_t i = 0; i < container->data.count; ++i) {
			auto* extra = container->data.entries[i];
			if (!extra || *reinterpret_cast<std::uintptr_t*>(extra) != parentsVtbl.address()) continue;
			for (std::uint32_t p = 0; p < extra->points.count; ++p) {
				const auto* point = extra->points.entries[p];
				if (point && _stricmp(point->name.c_str(), "P-Scope") == 0) return point;
			}
		}
		return nullptr;
	}

	// Depth of the first P-Scope under a_obj, in a_weaponNode space. Composed from local transforms so it
	// does not depend on which world transforms this mod has already rewritten this frame.
	bool FindScopeDepth(RE::NiAVObject* a_obj, const RE::NiAVObject* a_weaponNode, float& a_outDepth)
	{
		if (const auto* point = FindScopePoint(a_obj)) {
			RE::NiAVObject* base = a_obj;
			if (!point->parent.empty()) {
				if (auto* named = a_obj->GetObjectByName(point->parent)) base = named;
			}
			RE::NiPoint3 pos = point->pos;
			for (auto* node = base; node && node != a_weaponNode; node = node->parent) {
				const auto& local = node->local;
				pos = local.translate + MathUtils::VecMatMul(pos * local.scale, local.rotate);
			}
			a_outDepth = pos.y;  // weapon space: +Y runs along the barrel
			return true;
		}
		if (auto* node = a_obj->IsNode()) {
			for (auto& child : node->children) {
				if (child && FindScopeDepth(child.get(), a_weaponNode, a_outDepth)) return true;
			}
		}
		return false;
	}

	// The lookup is redone when the attached model or equipped weapon instance changes, and retried until found.
	const RE::NiAVObject* s_pivotModel = nullptr;
	const void*           s_pivotInstance = nullptr;
	bool                  s_scopeFound = false;
	float                 s_scopeDepth = 0.f;

	RE::NiPoint3 GetOrbitPivot(RE::NiNode* a_weaponNode)
	{
		const RE::NiPoint3 origin = a_weaponNode->world.translate;

		RE::NiAVObject* model = nullptr;
		for (auto& child : a_weaponNode->children) {
			if (child) {
				model = child.get();
				break;
			}
		}
		const auto* equip = WeaponUtils::FindEquippedWeapon(RE::PlayerCharacter::GetSingleton());
		const void* instance = equip ? static_cast<const void*>(equip->item.instanceData.get()) : nullptr;

		if (model != s_pivotModel || instance != s_pivotInstance) {
			s_pivotModel = model;
			s_pivotInstance = instance;
			s_scopeFound = false;
			s_scopeDepth = 0.f;
		}
		if (model && !s_scopeFound) {
			s_scopeFound = FindScopeDepth(model, a_weaponNode, s_scopeDepth);
			if (s_scopeFound) spdlog::debug("[CameraHooks] P-Scope depth {:.2f}", s_scopeDepth);
		}

		if (!CameraHooks::kSightDepthPivot || !s_scopeFound || std::abs(s_scopeDepth) > CameraHooks::kSightPivotMaxDepth) return origin;
		// world.rotate is WORLD->LOCAL via MatVecMul, so local->world is VecMatMul.
		return origin + MathUtils::VecMatMul({ 0.f, s_scopeDepth, 0.f }, a_weaponNode->world.rotate);
	}

	inline RE::NiMatrix3 GetRenderRotationFromNode(const RE::NiMatrix3& a_nodeRot)
	{
		RE::NiMatrix3 renderRot;
		renderRot.entry[0].pt[0] = -a_nodeRot.entry[2].pt[0];
		renderRot.entry[0].pt[1] = -a_nodeRot.entry[2].pt[1];
		renderRot.entry[0].pt[2] = -a_nodeRot.entry[2].pt[2];

		renderRot.entry[1].pt[0] = a_nodeRot.entry[1].pt[0];
		renderRot.entry[1].pt[1] = a_nodeRot.entry[1].pt[1];
		renderRot.entry[1].pt[2] = a_nodeRot.entry[1].pt[2];

		renderRot.entry[2].pt[0] = a_nodeRot.entry[0].pt[0];
		renderRot.entry[2].pt[1] = a_nodeRot.entry[0].pt[1];
		renderRot.entry[2].pt[2] = a_nodeRot.entry[0].pt[2];

		return renderRot;
	}

	using Set1stPersonCameraLocationFn = void(*)(RE::NiPoint3&);
	using Move1stPersonToOriginFn = void(*)();
	using RunActorUpdatesFn = void(*)(void*, float, bool);

	static Set1stPersonCameraLocationFn s_origSet1stPersonCameraLocation = nullptr;
	static Move1stPersonToOriginFn s_origMove1stPersonToOrigin = nullptr;
	static RunActorUpdatesFn s_origRunActorUpdates = nullptr;



	// Viewmodel-only camera — see ARCHITECTURE.md#CameraHooks (Camera identity).
	static REL::Relocation<RE::NiAVObject**> s_ptr_1stPersonCamera{ REL::ID(380177) };

	static constexpr const char* kStanceProxyName = "GunsAreHeavy_StanceProxy";

	inline float GetEngineDeltaTime() {
		static REL::Relocation<float*> s_deltaTime(REL::ID(1013228));
		return *s_deltaTime;
	}

	// Overlay screen-lock correction — see ARCHITECTURE.md#CameraHooks for the derivation.
	static float           s_lockBaseTanHalfFOV  = 0.577f; // base tan(FOV_v/2) at rest
	static float           s_lockBaseForwardDist = 32.0f;  // vignette forward dist at rest
	static bool            s_fovStable           = false;
	static RE::NiPoint3    s_origCamT{ FLT_MAX, FLT_MAX, FLT_MAX };
	static RE::NiMatrix3   s_origCamR;

	// The engine copies this camera's rotation onto the viewmodel camera inside Move1stPersonToOrigin, so anything
	// left over after the call was added by another mod's hook. See ARCHITECTURE.md#CameraHooks.
	static REL::Relocation<RE::NiAVObject**> s_ptr_sourceCamera{ REL::ID(1444212) };
	static RE::NiMatrix3   s_engineCamR;       // viewmodel camera rotation before other mods touched it
	static RE::NiPoint3    s_externalCamShift{ 0.f, 0.f, 0.f }; // world offset the viewmodel appears moved by
	static RE::NiMatrix3   s_externalCamRot;   // other mods' camera-local rotation, identity if none

	inline bool CaseInsensitiveContains(const char* a_str, const char* a_pattern)
	{
		if (!a_str || !a_pattern) return false;
		
		const size_t patternLen = std::strlen(a_pattern);
		if (patternLen == 0) return true;

		const size_t strLen = std::strlen(a_str);
		if (strLen < patternLen) return false;

		for (size_t i = 0; i <= strLen - patternLen; ++i) {
			bool match = true;
			for (size_t j = 0; j < patternLen; ++j) {
				char c1 = static_cast<char>(std::tolower(static_cast<unsigned char>(a_str[i + j])));
				char c2 = static_cast<char>(std::tolower(static_cast<unsigned char>(a_pattern[j])));
				if (c1 != c2) {
					match = false;
					break;
				}
			}
			if (match) return true;
		}
		return false;
	}

	static bool IsOverlayNode(RE::NiAVObject* a_obj)
	{
		if (!a_obj) return false;
		const char* name = a_obj->name.c_str();
		if (!name) return false;

		if (CaseInsensitiveContains(name, "overlay") || 
		    CaseInsensitiveContains(name, "vignette") ||
		    CaseInsensitiveContains(name, "HandRefraction")) {
			return true;
		}

		if (CaseInsensitiveContains(name, "Blood") ||
		    CaseInsensitiveContains(name, "Dirt") ||
		    CaseInsensitiveContains(name, "Dust") ||
		    CaseInsensitiveContains(name, "Snow")) {
			// Must be attached under Camera — otherwise this could match weapon parts.
			RE::NiAVObject* cur = a_obj;
			while (cur) {
				const char* curName = cur->name.c_str();
				if (curName && (std::strcmp(curName, "Camera") == 0)) {
					return true;
				}
				cur = cur->parent;
			}
		}

		return false;
	}

	// Source pose of each overlay geom in the engine camera's frame, plus what was last written. The engine doesn't
	// refresh world transforms while paused, so re-reading our own output would compound. See ARCHITECTURE.md#CameraHooks.
	struct OverlayCache
	{
		RE::NiPoint3    localOffset;
		RE::NiMatrix3   localRot;
		float           localScale = 1.f;
		RE::NiTransform written;
		bool            valid = false;
	};
	static std::unordered_map<RE::NiAVObject*, OverlayCache> s_overlayCache;

	static bool SameTransform(const RE::NiTransform& a, const RE::NiTransform& b)
	{
		if (a.translate.x != b.translate.x || a.translate.y != b.translate.y || a.translate.z != b.translate.z || a.scale != b.scale) {
			return false;
		}
		for (int i = 0; i < 3; ++i) {
			for (int j = 0; j < 3; ++j) {
				if (a.rotate.entry[i].pt[j] != b.rotate.entry[i].pt[j]) return false;
			}
		}
		return true;
	}

	// Shader property at BSGeometry+0x138, flag bit 15 = refraction (as read by the engine's SetRefractionRecurse).
	static bool IsRefractionGeometry(const RE::NiAVObject* a_geom)
	{
		const auto* prop = *reinterpret_cast<RE::BSShaderProperty* const*>(reinterpret_cast<std::uintptr_t>(a_geom) + 0x138);
		return prop && (prop->flags & 0x8000);
	}

	static void ProcessOverlaysRecursive(RE::NiAVObject* a_obj, const RE::NiMatrix3& a_camR, const RE::NiPoint3& a_camT, const RE::NiMatrix3& a_origCamRT, const RE::NiPoint3& a_origCamT, float a_zoomFactor, bool a_isOverlayAncestor, bool a_isGunsAreHeavyVignette)
	{
		if (!a_obj) return;

		bool isOverlay = a_isOverlayAncestor;
		bool isVig = a_isGunsAreHeavyVignette;

		if (!isOverlay) {
			isOverlay = IsOverlayNode(a_obj);
		}

		const char* name = a_obj->name.c_str();
		if (name && CaseInsensitiveContains(name, "AnimInertia_Vignette")) {
			isVig = true;
		}

		if (isOverlay && a_obj->IsGeometry()) {
			auto& cache = s_overlayCache[a_obj];
			const bool untouched = cache.valid && SameTransform(a_obj->world, cache.written);
			if (!untouched) {
				const RE::NiPoint3 rel = {
					a_obj->world.translate.x - a_origCamT.x,
					a_obj->world.translate.y - a_origCamT.y,
					a_obj->world.translate.z - a_origCamT.z
				};
				cache.localOffset = MathUtils::VecMatMul(rel, a_origCamRT);
				cache.localRot    = MathUtils::MatMul(a_obj->world.rotate, a_origCamRT);
				cache.localScale  = a_obj->world.scale;
			}

			RE::NiPoint3 localOffset = cache.localOffset;
			RE::NiMatrix3 localRot   = cache.localRot;
			float localScale         = cache.localScale;

			// Zoom applies only to our own vignette — modded overlays (GMOTW) excluded.
			const float activeZoom = isVig ? a_zoomFactor : 1.0f;

			// Distance-compensated zoom keeps screen coverage constant as the node moves
			// forward/back during ADS/CQB — see ARCHITECTURE.md#CameraHooks.
			float scaleZoom = activeZoom;
			if (isVig && localOffset.x > 0.001f) {
				static float s_prevVigForwardDist  = -1.0f;
				static int   s_vigDistStableStreak = 0;
				const bool trueNotAiming = !RaiseSuppression::IsADSActive();
				const bool frameStable   = s_prevVigForwardDist >= 0.0f
					&& std::abs(localOffset.x - s_prevVigForwardDist) < 0.25f;
				s_prevVigForwardDist = localOffset.x;

				if (trueNotAiming && frameStable) {
					++s_vigDistStableStreak;
				} else {
					s_vigDistStableStreak = 0;
				}

				constexpr int kRequiredStableFrames = 10; // ~0.15s at 60fps
				if (a_zoomFactor >= 0.95f && s_fovStable && s_vigDistStableStreak >= kRequiredStableFrames) {
					s_lockBaseForwardDist = localOffset.x;
				}

				// Gated to ADS/CQB — applying elsewhere would drag localOffset.x toward zero.
				const bool applyDistanceCompensation = RaiseSuppression::IsADSActive() || CQBAiming::IsActive();
				if (applyDistanceCompensation && s_lockBaseForwardDist > 0.001f) {
					scaleZoom = activeZoom * (localOffset.x / s_lockBaseForwardDist);
				} else if (s_lockBaseForwardDist > 0.001f) {
					localOffset.x = s_lockBaseForwardDist;
				}
			}

			localOffset.y *= scaleZoom;
			localOffset.z *= scaleZoom;

			const RE::NiPoint3 w = MathUtils::VecMatMul(localOffset, a_camR);
			// Refraction is drawn with the new camera rotation but the unmodified position. See ARCHITECTURE.md#CameraHooks.
			const RE::NiPoint3& anchor = IsRefractionGeometry(a_obj) ? a_origCamT : a_camT;
			a_obj->world.translate = { anchor.x + w.x, anchor.y + w.y, anchor.z + w.z };
			a_obj->world.rotate    = MathUtils::MatMul(localRot, a_camR);
			a_obj->world.scale     = localScale * scaleZoom;

			cache.written = a_obj->world;
			cache.valid   = true;
		}

		if (auto* node = a_obj->IsNode()) {
			for (auto& childPtr : node->children) {
				if (auto* child = childPtr.get()) {
					ProcessOverlaysRecursive(child, a_camR, a_camT, a_origCamRT, a_origCamT, a_zoomFactor, isOverlay, isVig);
				}
			}
		}
	}

	static void ApplyScreenLock(RE::PlayerCharacter* a_player)
	{
		if (!a_player || !a_player->firstPerson3D) return;
		auto* root = a_player->firstPerson3D.get();
		if (!root) return;

		auto* cam = *s_ptr_1stPersonCamera;
		if (!cam) return;

		if (s_origCamT.x == FLT_MAX) return;

		// A rebuilt skeleton invalidates every cached geom pointer.
		static RE::NiAVObject* s_overlayRoot = nullptr;
		if (root != s_overlayRoot) {
			s_overlayRoot = root;
			s_overlayCache.clear();
		}

		const RE::NiMatrix3& camR = cam->world.rotate;
		const RE::NiPoint3&  camT = cam->world.translate;

		auto* niCam = reinterpret_cast<RE::NiCamera*>(cam);

		float zoomFactor = 1.0f;
		float currentTanHalfFOV = 0.577f;
		if (niCam && niCam->frustum.fNear > 0.001f && s_lockBaseTanHalfFOV > 0.001f) {
			currentTanHalfFOV = niCam->frustum.fTop / niCam->frustum.fNear;
			zoomFactor = currentTanHalfFOV / s_lockBaseTanHalfFOV;
			s_currentZoomMagnification = (currentTanHalfFOV > 0.001f) ? (s_lockBaseTanHalfFOV / currentTanHalfFOV) : 1.0f;
			zoomFactor = std::clamp(zoomFactor, 0.001f, 2.0f);
		}

		RE::NiMatrix3 origCamRT = MathUtils::MatTranspose(s_engineCamR);

		ProcessOverlaysRecursive(root, camR, camT, origCamRT, s_origCamT, zoomFactor, false, false);
	}

	// Where a camera-relative world point shows up once other mods have moved and rotated the viewmodel camera.
	static RE::NiPoint3 ApplyExternalCamera(const RE::NiPoint3& a_rel)
	{
		return MathUtils::VecMatMul(MathUtils::MatVecMul(s_origCamR, a_rel + s_externalCamShift), s_engineCamR);
	}

	// Gun Mover shifts fireNode to approximate its own adjustment, keeping the original offset on a child node.
	static RE::NiPoint3 GetUnshiftedMuzzleWorld(RE::NiNode* a_fireNode)
	{
		static const RE::BSFixedString kGunMoverOriginal{ "_GM_ORIGPROJ" };
		const auto* original = a_fireNode->GetObjectByName(kGunMoverOriginal);
		const auto* parent = a_fireNode->parent;
		if (!original || !parent) {
			return a_fireNode->world.translate;
		}
		const RE::NiPoint3 local = original->local.translate;
		const float scale = parent->world.scale;
		return parent->world.translate +
		       MathUtils::VecMatMul(RE::NiPoint3{ local.x * scale, local.y * scale, local.z * scale }, parent->world.rotate);
	}

	void HookedSet1stPersonCameraLocation(RE::NiPoint3& a_loc)
	{
		s_origCamT = a_loc; // read by ApplyScreenLock

		// s_procTranslate deliberately not applied here — see ARCHITECTURE.md#CameraHooks
		// (s_procTranslate timing).
		if (s_origSet1stPersonCameraLocation)
			s_origSet1stPersonCameraLocation(a_loc);

		// The engine only reads a_loc, so any change to it is another mod moving the viewmodel camera.
		s_externalCamShift = s_origCamT - a_loc;
		if (!PoseGuard::IsSane(s_externalCamShift, MotionLimits::kMaxPoseOffset)) {
			s_externalCamShift = { 0.f, 0.f, 0.f };
		}
	}

	// Runs from MainAccum, before the viewmodel is culled; the scope override must land here, since
	// Move1stPersonToOrigin (MainRenderSetup) is too late for the flags to affect culling.
	using Add1stPersonGeomToCullerFn = void (*)();
	static Add1stPersonGeomToCullerFn s_origAdd1stPersonGeomToCuller = nullptr;
	void HookedAdd1stPersonGeomToCuller()
	{
		ScopeBranchOverride::Tick();
		ReloadBlurOverride::Tick();
		if (s_origAdd1stPersonGeomToCuller)
			s_origAdd1stPersonGeomToCuller();
	}

	// Puts the engine's own pose back if the mod's composition produced a broken one.
	static void GuardViewmodelCamera(const RE::NiPoint3& a_enginePos, const RE::NiMatrix3& a_engineRot)
	{
		auto& world = (*s_ptr_1stPersonCamera)->world;
		if (!PoseGuard::IsSane(a_enginePos, FLT_MAX) || !PoseGuard::IsSane(a_engineRot)) {
			PoseGuard::Report(PoseGuard::Source::kEngineCamera, fmt::format(
				"pos={} rot={}", PoseGuard::Format(a_enginePos), PoseGuard::Format(a_engineRot)));
			return;
		}
		const RE::NiPoint3 offset = world.translate - a_enginePos;
		if (PoseGuard::IsSane(offset, MotionLimits::kMaxPoseOffset) && PoseGuard::IsSane(world.rotate)) {
			return;
		}
		PoseGuard::Report(PoseGuard::Source::kCamera, fmt::format("offset={} rot={} procTranslate={} dt={}",
			PoseGuard::Format(offset), PoseGuard::Format(world.rotate), PoseGuard::Format(s_procTranslate), GetEngineDeltaTime()));
		world.translate = a_enginePos;
		world.rotate    = a_engineRot;
	}

	void HookedMove1stPersonToOrigin()
	{
		if (s_origMove1stPersonToOrigin)
			s_origMove1stPersonToOrigin();

		if (!Misc::kModEnabled) {
			// The camera stays the engine's; re-running the screen lock against it puts the overlays back.
			if (*s_ptr_1stPersonCamera) {
				s_origCamR = (*s_ptr_1stPersonCamera)->world.rotate;
				s_engineCamR = s_origCamR;
				s_externalCamRot.MakeIdentity();
				ApplyScreenLock(RE::PlayerCharacter::GetSingleton());
			}
			return;
		}

		FovSmoothing::Tick(GetEngineDeltaTime());

		if (*s_ptr_1stPersonCamera) {
			s_origCamR = (*s_ptr_1stPersonCamera)->world.rotate;
			const RE::NiPoint3 engineCamPos = (*s_ptr_1stPersonCamera)->world.translate;

			const auto* sourceCam = *s_ptr_sourceCamera;
			s_engineCamR = sourceCam && PoseGuard::IsSane(sourceCam->world.rotate) ? sourceCam->world.rotate : s_origCamR;
			s_externalCamRot = MathUtils::MatMul(s_origCamR, MathUtils::MatTranspose(s_engineCamR));
			if (!PoseGuard::IsSane(s_externalCamRot)) {
				s_externalCamRot.MakeIdentity();
			}

			RE::NiPoint3 adsTrans{ 0.f, 0.f, 0.f };
			RE::NiPoint3 adsRot{ 0.f, 0.f, 0.f };
			InertiaUpdate::GetADSSpringOffset(adsTrans, adsRot);

			RE::NiPoint3 relaxedTrans{ 0.f, 0.f, 0.f };
			RE::NiMatrix3 relaxedRot;
			relaxedRot.MakeIdentity();
			RelaxedLower::GetNodeContribution(relaxedTrans, relaxedRot);

			RE::NiPoint3 combinedTrans = adsTrans + relaxedTrans + s_procTranslate;

			// cqbRot prepended onto a LOCAL copy of s_origCamR to match what actually renders —
			// s_origCamR itself must stay un-rolled for the composition below. See ARCHITECTURE.md#CameraHooks.
			RE::NiPoint3  cqbTransUnused{ 0.f, 0.f, 0.f };
			RE::NiMatrix3 cqbRot;
			cqbRot.MakeIdentity();
			CQBAiming::GetNodeContribution(cqbTransUnused, cqbRot);
			const RE::NiMatrix3 camRotForTrans = MathUtils::MatMul(cqbRot, s_origCamR);

			if (MathUtils::LenSq(combinedTrans) > 1e-6f && !AnimEventHook::IsIncapacitated()) {
				RE::NiPoint3 transTranslateGame = { combinedTrans.y, combinedTrans.z, combinedTrans.x };
				RE::NiPoint3 transAdjustWorld = MathUtils::VecMatMul(transTranslateGame, camRotForTrans);

				(*s_ptr_1stPersonCamera)->world.translate.x -= transAdjustWorld.x;
				(*s_ptr_1stPersonCamera)->world.translate.y -= transAdjustWorld.y;
				(*s_ptr_1stPersonCamera)->world.translate.z -= transAdjustWorld.z;
			}

			// Legacy camera-pivot rotation: Sprint, ADS, Stance, RelaxedLower, ReloadADSHold, StrafeRoll's ADS share —
			// everything else orbits (CQB is folded into the orbit's reference frame below).
			RE::NiMatrix3 origRot = (*s_ptr_1stPersonCamera)->world.rotate;

			RE::NiMatrix3 finalProc = s_procRotate;
			if (SprintTransition::IsTracking() || SprintTransition::IsExiting()) {
				RE::NiMatrix3 S;
				InertiaUpdate::GetSprintRotation(S);
				finalProc = MathUtils::MatMul(S, finalProc);
			}
			RE::NiPoint3 reloadHoldPosDelta{ 0.f, 0.f, 0.f };
			if (ReloadADSHold::IsActive() || ReloadADSHold::IsExiting()) {
				RE::NiMatrix3 R;
				InertiaUpdate::GetReloadHoldRotation(R);
				finalProc = MathUtils::MatMul(R, finalProc);

				// camComp lever-arm compensation — see ARCHITECTURE.md#CameraHooks.
				RE::NiPoint3 camCompWorldOffset;
				ReloadADSHold::GetCamCompWorldOffset(camCompWorldOffset);
				const float camCompMagSq = MathUtils::LenSq(camCompWorldOffset);
				if (camCompMagSq > 1e-6f) {
					const RE::NiPoint3 camPos = (*s_ptr_1stPersonCamera)->world.translate;
					const RE::NiPoint3 pivot  = camPos - camCompWorldOffset; // sign confirmed empirically in-game
					RE::NiPoint3  reloadNewPos;
					RE::NiMatrix3 reloadNewRotUnused;
					MathUtils::OrbitAroundPivot(camPos, origRot, R, pivot, reloadNewPos, reloadNewRotUnused);
					reloadHoldPosDelta = reloadNewPos - camPos;
				}
			}

			// Orbits around the weapon (see GetOrbitPivot), not the camera's eye (see MathUtils::OrbitAroundPivot).
			// See ARCHITECTURE.md#CameraHooks for why it uses origRot (pre-legacy).
			RE::NiMatrix3 orbitedRot;
			InertiaUpdate::GetOrbitedRotation(orbitedRot);

			// CQB folded into the reference frame, not conjugated around the result — see
			// ARCHITECTURE.md#CameraHooks. cqbTransUnused discarded on purpose (flows via combinedTrans).
			const RE::NiMatrix3 origRotWithCqb = MathUtils::MatMul(cqbRot, origRot);

			const RE::NiPoint3 weaponPivot = s_currentWeaponNode
				? GetOrbitPivot(s_currentWeaponNode)
				: (*s_ptr_1stPersonCamera)->world.translate;
			RE::NiPoint3 newCamPos;
			RE::NiMatrix3 newCamRot;
			MathUtils::OrbitAroundPivot(
				(*s_ptr_1stPersonCamera)->world.translate,
				origRotWithCqb,
				orbitedRot, weaponPivot,
				newCamPos, newCamRot);

			// Legacy applied last, on top of the orbit result. Do not conjugate CQB's rotation
			// around newCamRot here — tried, confirmed worse. See ARCHITECTURE.md#CameraHooks.
			(*s_ptr_1stPersonCamera)->world.translate = newCamPos + reloadHoldPosDelta;
			(*s_ptr_1stPersonCamera)->world.rotate    = MathUtils::MatMul(finalProc, newCamRot);

			GuardViewmodelCamera(engineCamPos, s_origCamR);
		}

		// Natural-FOV base tracking — see ARCHITECTURE.md#CameraHooks.
		if (*s_ptr_1stPersonCamera) {
			auto* niCam = reinterpret_cast<RE::NiCamera*>(*s_ptr_1stPersonCamera);
			if (niCam && niCam->frustum.fNear > 0.001f) {
				const float newFOV = niCam->frustum.fTop / niCam->frustum.fNear;

				static float s_prevFrameFOV = 0.f;
				const float fovDelta = std::abs(newFOV - s_prevFrameFOV);
				s_prevFrameFOV = newFOV;

				const bool stable   = fovDelta < 0.004f; // 0.008 let early scope frames slip through
				s_fovStable = stable;

				const bool notAiming = !RaiseSuppression::IsADSActive()
					|| (CQBAiming::IsActive() && FovSmoothing::IsHipfireFovValid());

				static float s_fovStableElapsed = 0.f;
				static bool  s_fovBaseCaptured   = false;
				if (stable && notAiming) {
					s_fovStableElapsed += GetEngineDeltaTime();
				} else {
					s_fovStableElapsed = 0.f;
				}
				if (!notAiming) {
					s_fovBaseCaptured = false; // re-arm for the next rest period once aiming resumes
				}

				constexpr float kRequiredFovStableSeconds = 1.0f; // comfortably past the FOV spring's real settle time
				if (!s_fovBaseCaptured && s_fovStableElapsed >= kRequiredFovStableSeconds) {
					s_lockBaseTanHalfFOV = newFOV;
					s_fovBaseCaptured = true;
				}
			}
		}

		ApplyScreenLock(RE::PlayerCharacter::GetSingleton());
	}

	// STANCE COMPONENT ISOLATION — see ARCHITECTURE.md#CameraHooks.
	static RE::NiNode*   s_camInserted3P = nullptr;
	static RE::NiPoint3  s_bodyLeanOffset{ 0.f, 0.f, 0.f };

	static RE::NiPoint3  s_stanceRestPos{ 0.f, 0.f, 0.f };
	static bool          s_stanceRestValid = false;

	static RE::NiPoint3  s_leanRestT{ 0.f, 0.f, 0.f };
	static RE::NiMatrix3 s_leanRestR;
	static bool          s_leanRestValid = false;

	static RE::NiPoint3  s_crouchNeg{ 0.f, 0.f, 0.f };
	static RE::NiPoint3  s_crouchVec{ 0.f, 0.f, 0.f };
	static bool          s_crouchVecValid = false;

	static bool          s_crouchWindowOpen = false;
	static float         s_crouchWindowTimer = 0.f;
	static std::uint32_t s_prevStance = 0;
	static bool          s_prevStanceValid = false;
	static RE::NiPoint3  s_prevNoLeanPos{ 0.f, 0.f, 0.f };
	static bool          s_prevNoLeanValid = false;

	static RE::NiPoint3  s_prevNegTrans{ 0.f, 0.f, 0.f };
	static RE::NiPoint3  s_prevNegEuler{ 0.f, 0.f, 0.f };
	static bool          s_prevNegValid = false;

	// Smoothed stance displacement, world space — read by ReloadADSHold's anchor-swap
	// compensation. See ARCHITECTURE.md#CameraHooks.
	static RE::NiPoint3  s_camStanceDispWorld{ 0.f, 0.f, 0.f };
	static RE::NiPoint3  s_lastStanceDispWorld{ 0.f, 0.f, 0.f }; // previous frame's, for the jump checks
	static bool          s_lastStanceDispValid = false;

	// MatVecMul(R,v) is the INVERSE node-composition map (world direction -> parent frame) — not
	// valid for composing a transform. See ARCHITECTURE.md#CameraHooks.
	inline RE::NiPoint3 ApplyNodeRot(const RE::NiMatrix3& a_rot, const RE::NiPoint3& a_v)
	{
		return MathUtils::VecMatMul(a_v, a_rot);
	}

	struct NodePose
	{
		RE::NiPoint3  pos{ 0.f, 0.f, 0.f };
		RE::NiMatrix3 rot;
	};

	// Pose of a_from in a_stopAt's local frame, composed up the parent chain; never reads world.* (stale within this hook).
	// a_override substitutes a_ovT/a_ovR for that node's local, which is how the stance lean separation works.
	NodePose ComposeUpTo(RE::NiAVObject* a_from, RE::NiAVObject* a_stopAt,
		RE::NiAVObject* a_override = nullptr,
		const RE::NiPoint3* a_ovT = nullptr, const RE::NiMatrix3* a_ovR = nullptr)
	{
		NodePose p;
		p.pos = a_from->local.translate;
		p.rot = a_from->local.rotate;

		RE::NiAVObject* cur = a_from->parent;
		int depth = 0;
		while (cur && cur != a_stopAt && depth < 32) {
			const bool useOv = (a_override && cur == a_override && a_ovT && a_ovR);
			const RE::NiPoint3&  lt = useOv ? *a_ovT : cur->local.translate;
			const RE::NiMatrix3& lr = useOv ? *a_ovR : cur->local.rotate;

			p.pos = lt + ApplyNodeRot(lr, p.pos);
			p.rot = MathUtils::MatMul(p.rot, lr);
			cur = cur->parent;
			++depth;
		}
		return p;
	}

	// Clears what the stance negation learned from the skeleton; a rebuilt rig must re-learn its rest pose and crouch
	// vector before negation runs again.
	void ResetStanceNegation()
	{
		s_stanceRestValid  = false;

		s_leanRestValid    = false;
		s_crouchNeg        = { 0.f, 0.f, 0.f };
		s_crouchVecValid   = false;
		s_crouchWindowOpen = false;
		s_prevStanceValid  = false;
		s_prevNoLeanValid  = false;
		s_prevNegValid     = false;

		// Until rest is re-learned the stance block won't recompute this; zero it so ReloadADSHold
		// falls back to the raw Camera position (v1) rather than a stale displacement from the old rig.
		s_camStanceDispWorld = { 0.f, 0.f, 0.f };
	}

	void HookedRunActorUpdates(void* a_list, float a_dt, bool a_instant)
	{
		++s_frameCounter;

		auto* player = RE::PlayerCharacter::GetSingleton();

		static RE::NiAVObject* s_neutralizedRoot = nullptr;
		if (!Misc::kModEnabled) {
			// Zero the inserted stance bone once, then leave the skeleton alone.
			auto* root1P = player ? player->firstPerson3D.get() : nullptr;
			if (root1P && root1P != s_neutralizedRoot) {
				if (auto* proxy = root1P->GetObjectByName(RE::BSFixedString(kStanceProxyName))) {
					proxy->local.rotate.MakeIdentity();
					proxy->local.translate = { 0.f, 0.f, 0.f };
				}
				s_neutralizedRoot = root1P;
			}
			if (s_origRunActorUpdates)
				s_origRunActorUpdates(a_list, a_dt, a_instant);
			return;
		}
		s_neutralizedRoot = nullptr;
		RE::NiNode* cameraNode = nullptr;
		RE::NiNode* weaponNode = nullptr;
		RE::NiNode* leanNode = nullptr;
		RE::NiNode* stanceProxy = nullptr;

		if (player && player->firstPerson3D) {
			auto* root1P = player->firstPerson3D.get();
			
			static RE::NiAVObject* s_lastFirstPerson3D = nullptr;
			static RE::NiNode* s_cachedCameraNode = nullptr;
			static RE::NiNode* s_cachedWeaponNode = nullptr;
			static RE::NiNode* s_cachedLeanNode = nullptr;
			static RE::NiNode* s_cachedStanceProxy = nullptr;

			if (root1P != s_lastFirstPerson3D) {
				s_lastFirstPerson3D = root1P;
				s_cachedCameraNode = static_cast<RE::NiNode*>(root1P->GetObjectByName(RE::BSFixedString("Camera")));
				s_cachedWeaponNode = static_cast<RE::NiNode*>(root1P->GetObjectByName(RE::BSFixedString("Weapon")));
				s_cachedLeanNode = static_cast<RE::NiNode*>(root1P->GetObjectByName(RE::BSFixedString("CameraInserted1st")));
				s_cachedComNode  = static_cast<RE::NiNode*>(root1P->GetObjectByName(RE::BSFixedString("COMInserted1st")));

				s_neutralWeaponRelRotValid = false;

				if (s_cachedCameraNode) {
					RE::NiNode* viewmodelRoot = nullptr;
					RE::NiAVObject* biped = root1P->GetObjectByName(RE::BSFixedString("Biped"));
					if (biped && biped->IsNode()) {
						viewmodelRoot = static_cast<RE::NiNode*>(biped);
					}
					else {
						RE::NiAVObject* rootNode = root1P->GetObjectByName(RE::BSFixedString("ROOT"));
						if (rootNode && rootNode->IsNode()) {
							viewmodelRoot = static_cast<RE::NiNode*>(rootNode);
						}
					}

					if (!viewmodelRoot) viewmodelRoot = s_cachedCameraNode;

					s_cachedStanceProxy = SkeletonUtils::InsertBone(root1P, viewmodelRoot, kStanceProxyName);
					InertiaUpdate::ResetStanceFollower();
					ResetStanceNegation();
					SprintTransition::Reset();
					SprintSpeedModulation::Reset();
				}
				else {
					s_cachedStanceProxy = nullptr;
				}
			}

			cameraNode = s_cachedCameraNode;
			weaponNode = s_cachedWeaponNode;
			leanNode = s_cachedLeanNode;
			stanceProxy = s_cachedStanceProxy;
		}

		s_currentWeaponNode = weaponNode;

#ifdef GUNSAREHEAVY_OVERLAY
		// Runs before the node guards below (which skip the whole follower block when null) so a
		// stuck-null node during an active ADS is still caught.
		{
			static bool s_prevNodesValid = true;
			static bool s_prevAdsActiveForNodeCheck = false;
			const bool nodesValid = (cameraNode != nullptr) && (stanceProxy != nullptr) && (weaponNode != nullptr);
			const bool adsActiveNow = RaiseSuppression::IsADSActive();
			if (CameraHooks::kDiagLoggingEnabled &&
				(nodesValid != s_prevNodesValid || adsActiveNow != s_prevAdsActiveForNodeCheck)) {
				F4SE::log::info(
					"[ADSFOLLOW/NODES] cameraNode={} stanceProxy={} weaponNode={} (nodesValid={}) adsActive={}{}",
					cameraNode != nullptr, stanceProxy != nullptr, weaponNode != nullptr, nodesValid, adsActiveNow,
					(!nodesValid && adsActiveNow) ?
						" <<< FOLLOWER BLOCKED: ADS active but node(s) unresolved this frame" : "");
			}
			s_prevNodesValid = nodesValid;
			s_prevAdsActiveForNodeCheck = adsActiveNow;
		}
#endif

		if (s_origRunActorUpdates)
			s_origRunActorUpdates(a_list, a_dt, a_instant);

		s_bodyLeanOffset = { 0.f, 0.f, 0.f };
		if (player) {
			static RE::NiAVObject* s_lastThirdPerson3D = nullptr;
			auto* tp3D = player->Get3D(false);
			if (tp3D != s_lastThirdPerson3D) {
				s_lastThirdPerson3D = tp3D;
				s_camInserted3P = tp3D ? static_cast<RE::NiNode*>(tp3D->GetObjectByName(RE::BSFixedString("CameraInserted"))) : nullptr;
			}
			if (s_camInserted3P) {
				s_bodyLeanOffset = s_camInserted3P->local.translate;
			}
		}

		if (cameraNode && stanceProxy) {
			const NodePose raw = ComposeUpTo(cameraNode, stanceProxy);

			// Rest-pose capture — see ARCHITECTURE.md#CameraHooks.
			const bool neutral =
				(!leanNode ||
					(MathUtils::LenSq(leanNode->local.translate) < 1e-4f &&
						std::abs(leanNode->local.rotate.entry[0].pt[2]) < 1e-3f)) &&
				MathUtils::LenSq(s_bodyLeanOffset) < 1e-4f &&
				player->stance != 1u;

			if (neutral && !s_crouchWindowOpen) {
				if (leanNode && !s_leanRestValid) {
					s_leanRestT     = leanNode->local.translate;
					s_leanRestR     = leanNode->local.rotate;
					s_leanRestValid = true;
				}

				const bool healUpward = s_stanceRestValid && raw.pos.z > s_stanceRestPos.z + 0.001f; // float-noise floor
				if (!s_stanceRestValid || healUpward) {
					s_stanceRestPos   = raw.pos;
					s_stanceRestValid = true;
				}
			}
		}

		// Read absolute lean yaw from COMInserted1st (written by US each frame).
		// Using the yaw channel (z) — US's rotation maps to yaw in our Rz·Rx·Ry convention.
		if (s_cachedComNode) {
			RE::NiPoint3 comRot;
			MathUtils::GetEulerAngles(s_cachedComNode->local.rotate, comRot.x, comRot.y, comRot.z);
			s_currentLeanRollRad = comRot.z;
		} else {
			s_currentLeanRollRad = 0.f;
		}
		s_smoothedLeanRollRad = s_currentLeanRollRad;

		if (cameraNode && stanceProxy) {
			const float dt = GetEngineDeltaTime();
			const bool incapacitated = AnimEventHook::IsIncapacitated();

			// Reads the skeleton's "Camera" bone directly, NOT s_ptr_1stPersonCamera — see
			// ARCHITECTURE.md#CameraHooks (Camera identity).
			{
				const RE::NiMatrix3 camRenderRot = GetRenderRotationFromNode(cameraNode->world.rotate);
				s_renderCamPos   = cameraNode->world.translate;
				s_renderCamFwd   = MathUtils::VecMatMul(RE::NiPoint3{ 1.f, 0.f, 0.f }, camRenderRot); // screen Fwd=(0,1,0) -> gameTriple(1,0,0)
				s_renderCamUp    = MathUtils::VecMatMul(RE::NiPoint3{ 0.f, 1.f, 0.f }, camRenderRot); // screen Up=(0,0,1)  -> gameTriple(0,1,0)
				s_renderCamRight = MathUtils::VecMatMul(RE::NiPoint3{ 0.f, 0.f, 1.f }, camRenderRot); // screen Right=(1,0,0) -> gameTriple(0,0,1)

				s_weaponNodeCamRelRenderPos = s_currentWeaponNode
					? (s_currentWeaponNode->world.translate - cameraNode->world.translate)
					: RE::NiPoint3{ FLT_MAX, FLT_MAX, FLT_MAX };
			}

			// Stance negation — runs before the weaponNode block so s_camStanceDispWorld is
			// published this frame before ReloadADSHold reads it. See ARCHITECTURE.md#CameraHooks.
			if (s_stanceRestValid) {
				// rawNoLean: same bone with UES's lean forced to rest (lean alone as the difference).
				const NodePose raw = ComposeUpTo(cameraNode, stanceProxy);
				const NodePose rawNoLean = (leanNode && s_leanRestValid)
					? ComposeUpTo(cameraNode, stanceProxy, leanNode, &s_leanRestT, &s_leanRestR)
					: raw;

				// Crouch window: opens on a stance flip, lasts kCrouchTransitionSec; frozen outside it.
				const std::uint32_t stance = player->stance;
				if (s_prevStanceValid && stance != s_prevStance) {
					s_crouchWindowOpen  = true;
					s_crouchWindowTimer = 0.f;
				}
				s_prevStance      = stance;
				s_prevStanceValid = true;

				if (s_crouchWindowOpen && s_prevNoLeanValid) {
					// Animation-time, not wall-clock — see ARCHITECTURE.md#CameraHooks. animationMult
					// is percent-scaled (100 == 1.0x).
					auto* avs = RE::ActorValue::GetSingleton();
					const float animMult = avs && avs->animationMult
						? player->GetActorValue(*avs->animationMult) / 100.0f
						: 1.0f;
					s_crouchWindowTimer += dt * animMult;

					s_crouchNeg = s_crouchNeg - (rawNoLean.pos - s_prevNoLeanPos);

					if (s_crouchWindowTimer >= TransitionTuning::Stance::kCrouchTransitionSec) {
						s_crouchWindowOpen = false;

						if (stance == 1u && !s_crouchVecValid && MathUtils::LenSq(s_crouchNeg) > 1.f) {
							s_crouchVec      = s_crouchNeg * -1.f;
							s_crouchVecValid = true;
						}

						if (s_crouchVecValid) {
							const RE::NiPoint3 snapTo = (stance == 1u) ? (s_crouchVec * -1.f) : RE::NiPoint3{ 0.f, 0.f, 0.f };
							s_crouchNeg = snapTo; // exact 0/-crouchVec — see ARCHITECTURE.md#CameraHooks
						} else if (stance != 1u) {
							s_crouchNeg = { 0.f, 0.f, 0.f };
						}
					}
				}
				s_prevNoLeanPos   = rawNoLean.pos;
				s_prevNoLeanValid = true;

				// Full negation: rotation = rawNoLean.rot (lean removed), translation = bone minus
				// lean minus crouch minus body displacement.
				const RE::NiPoint3 negTarget = rawNoLean.pos + s_crouchNeg + s_bodyLeanOffset;

				const RE::NiMatrix3 negRotFull = MathUtils::MatMul(MathUtils::MatTranspose(raw.rot), rawNoLean.rot);
				const RE::NiPoint3  negTransFull = negTarget - raw.pos;

				RE::NiPoint3 negEulerFull{ 0.f, 0.f, 0.f };
				MathUtils::GetEulerAngles(negRotFull, negEulerFull.x, negEulerFull.y, negEulerFull.z);

				RE::NiPoint3 stanceTransDelta{ 0.f, 0.f, 0.f };
				RE::NiPoint3 stanceRotDelta{ 0.f, 0.f, 0.f };
				if (s_prevNegValid) {
					stanceTransDelta = s_prevNegTrans - negTransFull;
					stanceRotDelta   = s_prevNegEuler - negEulerFull;
				}
				s_prevNegTrans = negTransFull;
				s_prevNegEuler = negEulerFull;
				s_prevNegValid = true;

				RE::NiPoint3 smoothTrans, smoothRot;
				InertiaUpdate::UpdateStanceFollower(stanceTransDelta, stanceRotDelta, dt, smoothTrans, smoothRot);

				// Measured directly, not additively reconstructed — see ARCHITECTURE.md#CameraHooks.
				const RE::NiPoint3  parentWorldPos = stanceProxy->parent ? stanceProxy->parent->world.translate : RE::NiPoint3{ 0.f, 0.f, 0.f };
				const RE::NiMatrix3 parentWorldRot = stanceProxy->parent ? stanceProxy->parent->world.rotate : [] { RE::NiMatrix3 id; id.MakeIdentity(); return id; }();
				const RE::NiPoint3  noStanceCamPos = parentWorldPos + MathUtils::VecMatMul(raw.pos, parentWorldRot);
				s_camStanceDispWorld = {
					cameraNode->world.translate.x - noStanceCamPos.x,
					cameraNode->world.translate.y - noStanceCamPos.y,
					cameraNode->world.translate.z - noStanceCamPos.z
				};

				s_smoothedLeanRollRad = s_currentLeanRollRad + smoothRot.z;

				// The pivot term must follow the rotation actually applied, or the camera swings ~120 units below the eye.
				// Identity once the spring has relaxed.
				const RE::NiMatrix3 easedRot = MathUtils::GetCameraRotationMatrix(smoothRot.x, smoothRot.y, smoothRot.z);

				// Vertical must act along WORLD up, not the proxy's own Z — see ARCHITECTURE.md#CameraHooks.
				const auto& parentRot = stanceProxy->parent ? stanceProxy->parent->world.rotate : cameraNode->world.rotate;
				const RE::NiPoint3 vertical = MathUtils::MatVecMul(parentRot, { 0.f, 0.f, smoothTrans.z });
				const RE::NiPoint3 easedTrans = {
					smoothTrans.x + vertical.x,
					smoothTrans.y + vertical.y,
					vertical.z
				};

				// Bodycam mode: folds LookInertia's lag onto the stance proxy (identity/no-op in
				// Conventional mode) — two basis conjugations, see ARCHITECTURE.md#CameraHooks.
				RE::NiMatrix3 bodycamStanceRotRenderFrame;
				LookInertia::GetStanceLagContribution(bodycamStanceRotRenderFrame);

				static const RE::NiMatrix3 kNodeToRenderP = [] {
					RE::NiMatrix3 id;
					id.MakeIdentity();
					return GetRenderRotationFromNode(id);
				}();
				const RE::NiMatrix3 bodycamStanceRotNodeFrame = MathUtils::MatMul(
					MathUtils::MatTranspose(kNodeToRenderP), MathUtils::MatMul(bodycamStanceRotRenderFrame, kNodeToRenderP));

				const RE::NiMatrix3 bodycamStanceRot = MathUtils::MatMul(
					MathUtils::MatMul(MathUtils::MatTranspose(raw.rot), bodycamStanceRotNodeFrame), raw.rot);
				const RE::NiMatrix3 finalStanceRot = MathUtils::MatMul(bodycamStanceRot, easedRot);

				const RE::NiPoint3 proxyTrans = raw.pos + easedTrans - ApplyNodeRot(finalStanceRot, raw.pos);
				if (PoseGuard::IsSane(proxyTrans, MotionLimits::kMaxPoseOffset) && PoseGuard::IsSane(finalStanceRot)) {
					stanceProxy->local.rotate    = finalStanceRot;
					stanceProxy->local.translate = proxyTrans;
				} else {
					PoseGuard::Report(PoseGuard::Source::kStanceProxy, fmt::format(
						"trans={} rot={} rawPos={} crouchNeg={} restPos={} dt={}",
						PoseGuard::Format(proxyTrans), PoseGuard::Format(finalStanceRot), PoseGuard::Format(raw.pos),
						PoseGuard::Format(s_crouchNeg), PoseGuard::Format(s_stanceRestPos), dt));
					stanceProxy->local.rotate.MakeIdentity();
					stanceProxy->local.translate = { 0.f, 0.f, 0.f };
					ResetStanceNegation(); // re-learn the rest pose; a bad one would fail again every frame
				}
			}

			// Does NOT propagate to descendants (confirmed via diagnostics) — nothing below should
			// rely on world.* being current within this hook.
			{
				RE::NiUpdateData updateData;
				updateData.time = 0.0f;
				updateData.flags = 0;
				stanceProxy->UpdateWorldData(&updateData);
			}

			if (weaponNode) {
				RE::NiMatrix3 curCamRenderRot = GetRenderRotationFromNode(cameraNode->world.rotate);

				RE::NiPoint3 relPosWorld = {
					weaponNode->world.translate.x - cameraNode->world.translate.x,
					weaponNode->world.translate.y - cameraNode->world.translate.y,
					weaponNode->world.translate.z - cameraNode->world.translate.z
				};
				RE::NiPoint3 relPosScreenGame = MathUtils::VecMatMul(relPosWorld, MathUtils::MatTranspose(curCamRenderRot));
				RE::NiPoint3 relPosScreen = { relPosScreenGame.z, relPosScreenGame.x, relPosScreenGame.y }; // (Z,X,Y) -> (X,Y,Z)

				RE::NiMatrix3 relRotMatrix = MathUtils::MatMul(weaponNode->world.rotate, MathUtils::MatTranspose(curCamRenderRot));

				// This frame's change in the mod's own stance displacement (in relPosScreen's frame), added back by the trackers'
				// jump checks so configurable stance motion can't trip them. See ARCHITECTURE.md#MotionRejectionLimits.
				RE::NiPoint3 stanceDeltaScreen{ 0.f, 0.f, 0.f };
				if (s_lastStanceDispValid) {
					const RE::NiPoint3 dWorld = { s_camStanceDispWorld.x - s_lastStanceDispWorld.x, s_camStanceDispWorld.y - s_lastStanceDispWorld.y, s_camStanceDispWorld.z - s_lastStanceDispWorld.z };
					const RE::NiPoint3 dGame = MathUtils::VecMatMul(dWorld, MathUtils::MatTranspose(curCamRenderRot));
					stanceDeltaScreen = { dGame.z, dGame.x, dGame.y };
				}
				s_lastStanceDispWorld = s_camStanceDispWorld;
				s_lastStanceDispValid = true;

				const bool weaponReady = AnimEventHook::IsWeaponDrawn() && !AnimEventHook::IsMeleeEquipped();
				const bool sprinting   = weaponReady && player->sprintToggled;

				// Barrel pose deviation vs. a neutral "ready" reference. ADS excluded — its own aim
				// alignment (s_adsRotState) reads as zero here.
				{
					const bool ads = RaiseSuppression::IsADSActive();

					// weaponReady doesn't mean the draw finished (the arm keeps moving in power armor), so defer to ClipSpeed's
					// equip-clip timer.
					// Invalidated through every draw/holster so each draw completion re-captures. See ARCHITECTURE.md#CameraHooks.
					if (!weaponReady || ClipSpeed::IsDrawActive()) {
						s_neutralWeaponRelRotValid = false;
					}

					if (weaponReady && !ads && !s_neutralWeaponRelRotValid && !ClipSpeed::IsDrawActive()) {
						s_neutralWeaponRelRot = relRotMatrix;
						s_neutralWeaponRelRotValid = true;
					}

					if (s_neutralWeaponRelRotValid && weaponReady && !ads) {
						const RE::NiMatrix3 poseDelta = MathUtils::MatMul(
							MathUtils::MatTranspose(s_neutralWeaponRelRot), relRotMatrix);
						MathUtils::GetEulerAngles(poseDelta,
							s_barrelPoseEuler.x, s_barrelPoseEuler.y, s_barrelPoseEuler.z);
					} else {
						s_barrelPoseEuler = { 0.f, 0.f, 0.f };
					}
				}

				// Edge-triggered, not re-primed every frame — see ARCHITECTURE.md#CameraHooks.
				const bool adsActiveNow = RaiseSuppression::IsADSActive();
				if (adsActiveNow && !s_wasADSActive) {
					s_adsEnterTrackTimer = TransitionTuning::ADS::kEnterTrackWindowSec;
				} else if (!adsActiveNow && s_wasADSActive) {
					s_adsExitTrackTimer = TransitionTuning::ADS::kExitTrackWindowSec;
				}
				if (s_adsEnterTrackTimer > 0.0f) {
					s_adsEnterTrackTimer -= dt;
				}
				if (s_adsExitTrackTimer > 0.0f) {
					s_adsExitTrackTimer -= dt;
				}
				s_wasADSActive = adsActiveNow;

				bool isAirborne = false;
				if (player->currentProcess && player->currentProcess->middleHigh) {
					if (auto* ctrl = player->currentProcess->middleHigh->charController.get()) {
						using StateType = RE::hknpCharacterState::hknpCharacterStateType;
						isAirborne = (ctrl->context.currentState == StateType::kJumping ||
						              ctrl->context.currentState == StateType::kInAir);
					}
				}

				SprintTransition::Update(relPosScreen, relRotMatrix, sprinting, isAirborne, dt, stanceDeltaScreen);

				// Stance displacement removed — see ReloadADSHold's ProjectCamDispToScreen.
				const RE::NiPoint3 camStanceFree = {
					cameraNode->world.translate.x - s_camStanceDispWorld.x,
					cameraNode->world.translate.y - s_camStanceDispWorld.y,
					cameraNode->world.translate.z - s_camStanceDispWorld.z
				};

				// s_lastFrameRelPos/RelRotMatrix still hold LAST frame's pose (this frame's values
				// aren't written until below) — what ReloadADSHold::CaptureExitPose needs.
				if (ReloadADSHold::Update(relPosScreen, relRotMatrix, s_lastFrameRelPos, s_lastFrameRelRotMatrix,
						camStanceFree, s_lastFrameCamPos, curCamRenderRot, dt, stanceDeltaScreen)) {
					AnimEventHook::OnReloadHoldPlayerReleased();
				}

				CQBAiming::UpdateCamComp(camStanceFree, curCamRenderRot, RaiseSuppression::IsADSActive(), dt);

				RelaxedLower::Update(relPosScreen, relRotMatrix, dt, stanceDeltaScreen);

				const RE::NiPoint3 worldDownGame     = { 0.f, 0.f, -1.f };
				const RE::NiPoint3 downInCamGame     = MathUtils::VecMatMul(worldDownGame, MathUtils::MatTranspose(curCamRenderRot));
				const RE::NiPoint3 worldDownInScreen = { downInCamGame.z, downInCamGame.x, downInCamGame.y };
				JumpImpulse::UpdateCameraInfo(relPosScreen.y, relPosScreen.z, worldDownInScreen);

				// ADS follower — see ARCHITECTURE.md#CameraHooks.
#ifdef GUNSAREHEAVY_OVERLAY
				// Duplicates IsADSTracking()'s sub-checks (not refactored to share) so this
				// diagnostics snapshot can never affect the real gating path below.
				s_adsFollowerLogClock += dt;
				s_adsFollowerDebug.gatePipboyActive       = InertiaUpdate::IsPipboyActive();
				s_adsFollowerDebug.gateRelaxedLowerGating = RelaxedLower::IsGatingADS();
				s_adsFollowerDebug.gateWeaponDrawn        = player->weaponState == RE::WEAPON_STATE::kDrawn;
				s_adsFollowerDebug.gateMeleeEquipped      = AnimEventHook::IsMeleeEquipped();
				s_adsFollowerDebug.gateADSActive           = RaiseSuppression::IsADSActive();
				s_adsFollowerDebug.adsEnterTimer           = s_adsEnterTrackTimer;
				s_adsFollowerDebug.adsExitTimer            = s_adsExitTrackTimer;
				s_adsFollowerDebug.isADSTrackingResult     = CameraHooks::IsADSTracking();
				s_adsFollowerDebug.gateSprintTracking      = SprintTransition::IsTracking();
				s_adsFollowerDebug.gateReloadHoldActive    = ReloadADSHold::IsActive();
				s_adsFollowerDebug.gateReloadHoldLingering = ReloadADSHold::IsLingering();
				s_adsFollowerDebug.gateIncapacitated       = incapacitated;
				s_adsFollowerDebug.followerEngaged         = false;
				s_adsFollowerDebug.lastRejectReason        = CameraHooks::DebugData::RejectReason::kNone;

				InertiaUpdate::GetADSSpringOffset(s_adsFollowerDebug.springOffsetTrans, s_adsFollowerDebug.springOffsetRot);
				s_adsFollowerDebug.kScale = InertiaUpdate::GetADSKScale();
				s_adsFollowerDebug.pipboyFader = InertiaUpdate::GetPipboyFader();
				s_adsFollowerDebug.outputSuppressed = s_adsFollowerDebug.pipboyFader < 0.999f;
#endif

				if (!SprintTransition::IsTracking() && !ReloadADSHold::IsActive() && !ReloadADSHold::IsLingering() &&
					!ReloadADSHold::IsBypassingADSFollower()) {
					if (CameraHooks::IsADSTracking() && !incapacitated) {
						if (s_oldADSRelPos.x == FLT_MAX) {
							// Reuses LAST frame's pose — see ARCHITECTURE.md#CameraHooks.
							s_oldADSRelPos = (s_lastFrameRelPos.x != FLT_MAX) ? s_lastFrameRelPos : relPosScreen;
							s_oldADSRelRotMatrix = s_lastFrameRelRotValid ? s_lastFrameRelRotMatrix : relRotMatrix;
							s_lastADSRelRotEuler = { 0.f, 0.f, 0.f };
#ifdef GUNSAREHEAVY_OVERLAY
							s_adsFollowerDebug.lastRejectReason = CameraHooks::DebugData::RejectReason::kBaselineRecapture;
#endif
						}

						RE::NiPoint3 adsDelta = {
							relPosScreen.x - s_oldADSRelPos.x,
							relPosScreen.y - s_oldADSRelPos.y,
							relPosScreen.z - s_oldADSRelPos.z
						};

						// Rotation delta from baseline — same construction as RelaxedLower::Update.
						RE::NiMatrix3 relRot = MathUtils::MatMul(MathUtils::MatTranspose(s_oldADSRelRotMatrix), relRotMatrix);
						RE::NiPoint3 relRotEuler;
						MathUtils::GetEulerAngles(relRot, relRotEuler.x, relRotEuler.y, relRotEuler.z);
						const RE::NiPoint3 adsRotDelta = MathUtils::GetAngleDelta(relRotEuler, s_lastADSRelRotEuler);

						const bool transOk = MathUtils::LenSq(RE::NiPoint3{ adsDelta.x + stanceDeltaScreen.x, adsDelta.y + stanceDeltaScreen.y, adsDelta.z + stanceDeltaScreen.z }) < MotionLimits::kTeleportDistSq;
						const float adsRotLimit = MotionLimits::RotSpikeRad(MotionLimits::kAdsRotSpikeRad);
						const bool rotOk = std::abs(adsRotDelta.x) < adsRotLimit &&
						                    std::abs(adsRotDelta.y) < adsRotLimit &&
						                    std::abs(adsRotDelta.z) < adsRotLimit;

						if (transOk && rotOk) {
							InertiaUpdate::AccumulateAnimationDelta(adsDelta, adsRotDelta, InertiaUpdate::SpringType::kADS);
							s_lastADSRelRotEuler = relRotEuler;
#ifdef GUNSAREHEAVY_OVERLAY
							s_adsFollowerDebug.followerEngaged  = true;
							s_adsFollowerDebug.lastAdsDelta     = adsDelta;
							s_adsFollowerDebug.lastAdsRotDelta  = adsRotDelta;
#endif
						} else {
							// Spike — reset the baseline; spring offsets left alone (zeroing pops).
							s_oldADSRelPos = { FLT_MAX, FLT_MAX, FLT_MAX };
#ifdef GUNSAREHEAVY_OVERLAY
							s_adsFollowerDebug.lastRejectReason = !transOk
								? CameraHooks::DebugData::RejectReason::kTeleport
								: CameraHooks::DebugData::RejectReason::kRotSpike;
#endif
						}

						if (s_oldADSRelPos.x != FLT_MAX) {
							s_oldADSRelPos = relPosScreen;
						}
					} else {
						s_oldADSRelPos = { FLT_MAX, FLT_MAX, FLT_MAX };
#ifdef GUNSAREHEAVY_OVERLAY
						s_adsFollowerDebug.lastRejectReason = CameraHooks::DebugData::RejectReason::kGateClosed;
#endif
					}
				} else {
					s_oldADSRelPos = { FLT_MAX, FLT_MAX, FLT_MAX };
#ifdef GUNSAREHEAVY_OVERLAY
					s_adsFollowerDebug.lastRejectReason = CameraHooks::DebugData::RejectReason::kGateClosed;
#endif
				}

#ifdef GUNSAREHEAVY_OVERLAY
				s_adsFollowerDebug.baselineValid = (s_oldADSRelPos.x != FLT_MAX);

				if (CameraHooks::kDiagLoggingEnabled) {
					s_adsFollowerHeartbeatTimer += dt;
					if (s_adsFollowerHeartbeatTimer >= kADSFollowerHeartbeatIntervalSec) {
						s_adsFollowerHeartbeatTimer = 0.f;
						const auto& cur = s_adsFollowerDebug;
						const auto rh     = ReloadADSHold::GetDebugData();
						F4SE::log::info(
							"[ADSFOLLOW/HEARTBEAT] pipboy={} relaxedLower={} weaponDrawn={} melee={} adsActive={} "
							"enterT={:.2f} exitT={:.2f} isTracking={} | sprint={} reloadActive={} reloadLinger={} "
							"incap={} | engaged={} baseline={} | outputSuppressed={} pipboyFader={:.2f} "
							"springOffsetTrans=({:.2f},{:.2f},{:.2f}) | rh(active={},exiting={},suppressed={})",
							cur.gatePipboyActive, cur.gateRelaxedLowerGating, cur.gateWeaponDrawn, cur.gateMeleeEquipped,
							cur.gateADSActive, cur.adsEnterTimer, cur.adsExitTimer, cur.isADSTrackingResult,
							cur.gateSprintTracking, cur.gateReloadHoldActive, cur.gateReloadHoldLingering, cur.gateIncapacitated,
							cur.followerEngaged, cur.baselineValid, cur.outputSuppressed, cur.pipboyFader,
							cur.springOffsetTrans.x, cur.springOffsetTrans.y, cur.springOffsetTrans.z,
							rh.active, rh.exiting, rh.suppressedThisReload);
					}
				}

				if (s_adsFollowerDebugPrevValid) {
					const auto& cur  = s_adsFollowerDebug;
					const auto& prev = s_adsFollowerDebugPrev;

					if (CameraHooks::kDiagLoggingEnabled) {
						const auto rh     = ReloadADSHold::GetDebugData();
						const auto flinch = Flinch::GetDebugData();

						auto logGateFlip = [&](const char* a_name, bool a_prevVal, bool a_curVal) {
							if (a_prevVal == a_curVal || !ShouldLogADSFollowerEvent()) return;
							F4SE::log::info(
								"[ADSFOLLOW/GATE:{}] {}->{} | pipboy={} relaxedLower={} weaponDrawn={} melee={} "
								"adsActive={} enterT={:.2f} exitT={:.2f} isTracking={} | sprint={} reloadActive={} "
								"reloadLinger={} incap={} | engaged={} baseline={} | rh(active={},exiting={},"
								"suppressed={},exitT={:.2f}) flinch(sprintBlock={:.2f})",
								a_name, a_prevVal, a_curVal,
								cur.gatePipboyActive, cur.gateRelaxedLowerGating, cur.gateWeaponDrawn, cur.gateMeleeEquipped,
								cur.gateADSActive, cur.adsEnterTimer, cur.adsExitTimer, cur.isADSTrackingResult,
								cur.gateSprintTracking, cur.gateReloadHoldActive, cur.gateReloadHoldLingering, cur.gateIncapacitated,
								cur.followerEngaged, cur.baselineValid,
								rh.active, rh.exiting, rh.suppressedThisReload, rh.exitTimer,
								flinch.sprintBlockTimer);
						};

						logGateFlip("PipboyActive",       prev.gatePipboyActive,       cur.gatePipboyActive);
						logGateFlip("RelaxedLowerGating",  prev.gateRelaxedLowerGating, cur.gateRelaxedLowerGating);
						logGateFlip("WeaponDrawn",         prev.gateWeaponDrawn,        cur.gateWeaponDrawn);
						logGateFlip("MeleeEquipped",       prev.gateMeleeEquipped,      cur.gateMeleeEquipped);
						logGateFlip("ADSActive",           prev.gateADSActive,          cur.gateADSActive);
						logGateFlip("IsADSTracking",       prev.isADSTrackingResult,    cur.isADSTrackingResult);
						logGateFlip("SprintTracking",      prev.gateSprintTracking,     cur.gateSprintTracking);
						logGateFlip("ReloadHoldActive",    prev.gateReloadHoldActive,   cur.gateReloadHoldActive);
						logGateFlip("ReloadHoldLingering", prev.gateReloadHoldLingering, cur.gateReloadHoldLingering);
						logGateFlip("Incapacitated",       prev.gateIncapacitated,      cur.gateIncapacitated);

						if (prev.baselineValid != cur.baselineValid) {
							const char* reasonStr =
								cur.lastRejectReason == CameraHooks::DebugData::RejectReason::kTeleport ? "teleport" :
								cur.lastRejectReason == CameraHooks::DebugData::RejectReason::kRotSpike ? "rotspike" :
								cur.lastRejectReason == CameraHooks::DebugData::RejectReason::kGateClosed ? "gateclosed" :
								cur.lastRejectReason == CameraHooks::DebugData::RejectReason::kBaselineRecapture ? "recapture" : "none";
							const bool isSpike = cur.lastRejectReason == CameraHooks::DebugData::RejectReason::kTeleport ||
							                     cur.lastRejectReason == CameraHooks::DebugData::RejectReason::kRotSpike;
							if (ShouldLogADSFollowerEvent()) {
								if (isSpike) {
									F4SE::log::info(
										"[ADSFOLLOW/SPIKE] reason={} delta=({:.2f},{:.2f},{:.2f}) rotDelta=({:.3f},{:.3f},{:.3f}) "
										"transThreshold={:.2f} rotThreshold={:.2f}",
										reasonStr, cur.lastAdsDelta.x, cur.lastAdsDelta.y, cur.lastAdsDelta.z,
										cur.lastAdsRotDelta.x, cur.lastAdsRotDelta.y, cur.lastAdsRotDelta.z,
										TransitionTuning::ADS::kTrackTeleportDistSq, TransitionTuning::ADS::kRotSpikeThreshold);
								} else {
									F4SE::log::info("[ADSFOLLOW] baseline {} reason={}",
										cur.baselineValid ? "captured" : "cleared", reasonStr);
								}
							}
						}

						if (prev.followerEngaged != cur.followerEngaged && ShouldLogADSFollowerEvent()) {
							F4SE::log::info("[ADSFOLLOW] engaged={}", cur.followerEngaged);
						}

						if (prev.outputSuppressed != cur.outputSuppressed && ShouldLogADSFollowerEvent()) {
							F4SE::log::info(
								"[ADSFOLLOW/SUPPRESSED] outputSuppressed={} pipboyFader={:.2f} "
								"(pipboyActive={}) | springOffsetTrans=({:.2f},{:.2f},{:.2f}) "
								"springOffsetRot=({:.3f},{:.3f},{:.3f}) kScale={:.3f} | engaged={} isTracking={}",
								cur.outputSuppressed, cur.pipboyFader, cur.gatePipboyActive,
								cur.springOffsetTrans.x, cur.springOffsetTrans.y, cur.springOffsetTrans.z,
								cur.springOffsetRot.x, cur.springOffsetRot.y, cur.springOffsetRot.z,
								cur.kScale, cur.followerEngaged, cur.isADSTrackingResult);
						}
					}
				}

				s_adsFollowerDebugPrev      = s_adsFollowerDebug;
				s_adsFollowerDebugPrevValid = true;
#endif

				if (weaponReady) {
					s_lastFrameRelPos = relPosScreen;
					s_lastFrameRelRotMatrix = relRotMatrix;
					s_lastFrameRelRotValid = true;
					s_lastFrameCamPos = camStanceFree;
				} else {
					s_lastFrameRelPos = { FLT_MAX, FLT_MAX, FLT_MAX };
					s_lastFrameRelRotValid = false;
				}
			}

			InertiaUpdate::GetProceduralTransform(s_procTranslate, s_procRotate);
			if (!PoseGuard::IsSane(s_procTranslate, MotionLimits::kMaxPoseOffset) || !PoseGuard::IsSane(s_procRotate)) {
				PoseGuard::Report(PoseGuard::Source::kProceduralPose, fmt::format("trans={} rot={} dt={}",
					PoseGuard::Format(s_procTranslate), PoseGuard::Format(s_procRotate), dt));
				s_procTranslate = { 0.f, 0.f, 0.f };
				s_procRotate.MakeIdentity();
			}

			RE::NiNode* fireNode = nullptr;
			if (player->currentProcess) {
				std::lock_guard lock(player->currentProcess->middleHigh->equippedItemsLock);
				auto& equipped = player->currentProcess->middleHigh->equippedItems;
				if (!equipped.empty() && equipped[0].data) {
					auto* weapData = static_cast<RE::EquippedWeaponData*>(equipped[0].data.get());
					if (weapData->fireNode)
						fireNode = static_cast<RE::NiNode*>(weapData->fireNode);
				}
			}

			if (fireNode) {

				// Advance the ADS origin blend (critically damped) toward the ADS state.
				{
					const float c = 2.f * std::sqrt(TransitionTuning::ADS::kOriginSpringK);
					const float target = RaiseSuppression::IsADSActive() ? 1.f : 0.f;
					MathUtils::ExecuteSubsteps(dt, [&](float stepDt) {
						MathUtils::StepSpring(target, s_adsOriginBlend, s_adsOriginVel, TransitionTuning::ADS::kOriginSpringK, c, stepDt);
					});
					s_adsOriginBlend = std::clamp(s_adsOriginBlend, 0.f, 1.f);
				}

				// Muzzle marker, measured relative to cameraNode (NOT the viewmodel camera — see
				// ARCHITECTURE.md#CameraHooks), rotated by finalProc to follow the rendered barrel.
				const RE::NiMatrix3 fireCamRender = GetRenderRotationFromNode(cameraNode->world.rotate);
				RE::NiMatrix3 fireSprintHold;
				InertiaUpdate::GetSprintRotation(fireSprintHold);
				RE::NiMatrix3 fireOrbitedRot;
				InertiaUpdate::GetOrbitedRotation(fireOrbitedRot);
				const RE::NiMatrix3 fireLegacyRot = MathUtils::MatMul(fireSprintHold, s_procRotate);

				const RE::NiPoint3 fireRelWorld = ApplyExternalCamera(
					GetUnshiftedMuzzleWorld(fireNode) - cameraNode->world.translate);
				// world -> screen (X=Right, Y=Fwd, Z=Up)
				const RE::NiPoint3 relScreenGame = MathUtils::VecMatMul(fireRelWorld, MathUtils::MatTranspose(fireCamRender));
				RE::NiPoint3 relScreen = { relScreenGame.z, relScreenGame.x, relScreenGame.y };

				// Added AFTER the rotation step below (un-rotated) — see ARCHITECTURE.md#CameraHooks.
				RE::NiPoint3 fireAdsTrans{ 0.f, 0.f, 0.f }, fireAdsRot{ 0.f, 0.f, 0.f };
				InertiaUpdate::GetADSSpringOffset(fireAdsTrans, fireAdsRot);
				RE::NiPoint3  fireRelaxedTrans{ 0.f, 0.f, 0.f };
				RE::NiMatrix3 fireRelaxedRot; fireRelaxedRot.MakeIdentity();
				RelaxedLower::GetNodeContribution(fireRelaxedTrans, fireRelaxedRot);

				// Camera minus pivot, both as other mods leave them.
				RE::NiPoint3 firePivotRelWorld{ 0.f, 0.f, 0.f };
				if (s_currentWeaponNode) {
					const RE::NiPoint3 pivotRel = ApplyExternalCamera(
						GetOrbitPivot(s_currentWeaponNode) - cameraNode->world.translate);
					firePivotRelWorld = { -pivotRel.x, -pivotRel.y, -pivotRel.z };
				}
				const RE::NiPoint3 firePivotRelScreenGame = MathUtils::VecMatMul(firePivotRelWorld, MathUtils::MatTranspose(fireCamRender));
				const RE::NiPoint3 firePivotRelScreen = { firePivotRelScreenGame.z, firePivotRelScreenGame.x, firePivotRelScreenGame.y };
				RE::NiPoint3 firePivotRelNode = { firePivotRelScreen.y, firePivotRelScreen.z, firePivotRelScreen.x };

				RE::NiPoint3 relNode = { relScreen.y, relScreen.z, relScreen.x }; // screen -> node

				// Reproduces OrbitAroundPivot's effect on a world-fixed point — see ARCHITECTURE.md#CameraHooks.
				const RE::NiPoint3 orbitedRelNode   = MathUtils::MatVecMul(fireOrbitedRot, relNode);
				const RE::NiPoint3 orbitedPivotNode = MathUtils::MatVecMul(fireOrbitedRot, firePivotRelNode);
				relNode = {
					orbitedRelNode.x + orbitedPivotNode.x - firePivotRelNode.x,
					orbitedRelNode.y + orbitedPivotNode.y - firePivotRelNode.y,
					orbitedRelNode.z + orbitedPivotNode.z - firePivotRelNode.z
				};

				relNode = MathUtils::MatVecMul(fireLegacyRot, relNode); // legacy after orbit

				relScreen = { relNode.z, relNode.x, relNode.y }; // node -> screen

				relScreen.x += s_procTranslate.x + fireAdsTrans.x + fireRelaxedTrans.x;
				relScreen.y += s_procTranslate.y + fireAdsTrans.y + fireRelaxedTrans.y;
				relScreen.z += s_procTranslate.z + fireAdsTrans.z + fireRelaxedTrans.z;

				const RE::NiPoint3 relScreenGame2 = { relScreen.y, relScreen.z, relScreen.x }; // screen -> world
				s_muzzleCamRelRenderPos = MathUtils::VecMatMul(relScreenGame2, fireCamRender);

				const float originScale = Misc::kMuzzleOriginInADS ? 1.f : 1.f - s_adsOriginBlend;
				s_muzzleCamRelRenderPos.x *= originScale;
				s_muzzleCamRelRenderPos.y *= originScale;
				s_muzzleCamRelRenderPos.z *= originScale;
			}
			else {
				s_muzzleCamRelRenderPos = { FLT_MAX, FLT_MAX, FLT_MAX };
			}

			SprintSpeedModulation::Update(dt);
		}
	}


}

namespace CameraHooks
{
	bool IsADSTracking()
	{
		if (InertiaUpdate::IsPipboyActive()) return false;
		if (RelaxedLower::IsGatingADS()) return false;

		auto* player = RE::PlayerCharacter::GetSingleton();
		if (!player) return false;

		if (player->weaponState != RE::WEAPON_STATE::kDrawn) return false;
		if (AnimEventHook::IsMeleeEquipped()) return false;

		// Only within the enter/exit transition windows, not the whole ADS hold — see ARCHITECTURE.md#CameraHooks.
		return (RaiseSuppression::IsADSActive() && s_adsEnterTrackTimer > 0.0f) || s_adsExitTrackTimer > 0.0f;
	}

	bool IsStanceTransitionActive() { return s_crouchWindowOpen; }

#ifdef GUNSAREHEAVY_OVERLAY
	DebugData GetDebugData()
	{
		DebugData d = s_adsFollowerDebug;
		d.pivotHasWeapon = s_pivotModel != nullptr;
		d.pivotHasScope = s_scopeFound;
		d.pivotAtSight = kSightDepthPivot && s_scopeFound && std::abs(s_scopeDepth) <= kSightPivotMaxDepth;
		d.pivotDepth = s_scopeDepth;
		const float trace = s_externalCamRot.entry[0].pt[0] + s_externalCamRot.entry[1].pt[1] + s_externalCamRot.entry[2].pt[2];
		d.externalCamRotDeg = std::acos(std::clamp((trace - 1.0f) * 0.5f, -1.0f, 1.0f)) * 57.29578f;
		return d;
	}
#endif

	RE::NiPoint3  GetMuzzleCamRelRenderPos()    { return s_muzzleCamRelRenderPos; }

	const RE::NiMatrix3& GetExternalCameraRotation() { return s_externalCamRot; }

	RE::NiPoint3  GetWeaponNodeCamRelRenderPos() { return s_weaponNodeCamRelRenderPos; }

	void GetRenderCameraTransform(RE::NiPoint3& outPos, RE::NiPoint3& outFwd, RE::NiPoint3& outRight, RE::NiPoint3& outUp)
	{
		outPos   = s_renderCamPos;
		outFwd   = s_renderCamFwd;
		outRight = s_renderCamRight;
		outUp    = s_renderCamUp;
	}

	void GetBarrelPoseDeviation(float& outRoll, float& outPitch, float& outYaw)
	{
		outRoll  = s_barrelPoseEuler.x;
		outPitch = s_barrelPoseEuler.y;
		outYaw   = s_barrelPoseEuler.z;
	}

	void ResetTrackingState()
	{
		s_neutralWeaponRelRotValid = false;
		s_barrelPoseEuler          = { 0.f, 0.f, 0.f };
		s_oldADSRelPos             = { FLT_MAX, FLT_MAX, FLT_MAX };
		s_lastFrameRelPos          = { FLT_MAX, FLT_MAX, FLT_MAX };
		s_lastFrameRelRotValid     = false;
		s_lastStanceDispValid      = false;
		s_adsOriginBlend           = 0.f;
		s_adsOriginVel             = 0.f;
		s_adsEnterTrackTimer       = 0.f;
		s_adsExitTrackTimer        = 0.f;
		ResetStanceNegation();
	}

	void LogPoseSnapshot()
	{
		using PoseGuard::Format;
		if (auto* cam = *s_ptr_1stPersonCamera) {
			F4SE::log::info("[Snapshot] viewmodel camera pos={} rot={} vfovRad={:.4f}",
				Format(cam->world.translate), Format(cam->world.rotate), GetCurrentVerticalFovRad());
		}
		F4SE::log::info("[Snapshot] engine camera pos={} rot={}", Format(s_origCamT), Format(s_origCamR));
		F4SE::log::info("[Snapshot] procTranslate={} procRotate={}", Format(s_procTranslate), Format(s_procRotate));
		F4SE::log::info("[Snapshot] weaponRel={} muzzleRel={} barrelEuler={}",
			Format(s_weaponNodeCamRelRenderPos), Format(s_muzzleCamRelRenderPos), Format(s_barrelPoseEuler));
		F4SE::log::info("[Snapshot] stance rest={} restValid={} crouchNeg={} crouchVec={} disp={} bodyLean={}",
			Format(s_stanceRestPos), s_stanceRestValid, Format(s_crouchNeg), Format(s_crouchVec),
			Format(s_camStanceDispWorld), Format(s_bodyLeanOffset));
		F4SE::log::info("[Snapshot] adsOriginBlend={:.3f} zoom={:.3f} lockBaseFov={:.4f} lockBaseDist={:.3f} scopeFound={} scopeDepth={:.3f}",
			s_adsOriginBlend, s_currentZoomMagnification, s_lockBaseTanHalfFOV, s_lockBaseForwardDist, s_scopeFound, s_scopeDepth);
	}

	std::uint64_t GetFrameCounter()            { return s_frameCounter; }
	float         GetCurrentZoomMagnification() { return s_currentZoomMagnification; }

	float GetCurrentVerticalFovRad()
	{
		auto* cam = *s_ptr_1stPersonCamera;
		if (!cam) return 0.f;
		auto* niCam = reinterpret_cast<RE::NiCamera*>(cam);
		if (!niCam || niCam->frustum.fNear <= 0.001f) return 0.f;
		// NiFrustum is symmetric top/bottom around the view axis, so half-angle = atan(fTop / fNear).
		return 2.0f * std::atan(niCam->frustum.fTop / niCam->frustum.fNear);
	}
	float         GetCurrentLeanRollRad()       { return s_currentLeanRollRad; }
	float         GetSmoothedLeanRollRad()      { return s_smoothedLeanRollRad; }

	bool GetViewmodelCameraFrustum(float& outNear, float& outFar)
	{
		auto* cam = *s_ptr_1stPersonCamera;
		if (!cam) return false;
		auto* niCam = reinterpret_cast<RE::NiCamera*>(cam);
		if (!niCam || niCam->frustum.fNear <= 0.001f) return false;
		outNear = niCam->frustum.fNear;
		outFar  = niCam->frustum.fFar;
		return true;
	}

	void Install()
	{
		static bool installed = false;
		if (installed) return;
		installed = true;

		s_procRotate.MakeIdentity();
		s_origCamR.MakeIdentity();
		s_engineCamR.MakeIdentity();
		s_externalCamRot.MakeIdentity();

		const MH_STATUS initStatus = MH_Initialize();
		if (initStatus != MH_OK && initStatus != MH_ERROR_ALREADY_INITIALIZED) {
			F4SE::log::error("CameraHooks::Install - MH_Initialize failed ({})", MH_StatusToString(initStatus));
			return;
		}

		auto installHook = [](const char* a_name, void* a_target, void* a_hook, void** a_orig) {
			const MH_STATUS createStatus = MH_CreateHook(a_target, a_hook, a_orig);
			if (createStatus != MH_OK) {
				F4SE::log::error("CameraHooks::Install - MH_CreateHook failed for {} ({})", a_name, MH_StatusToString(createStatus));
				return;
			}
			const MH_STATUS enableStatus = MH_EnableHook(a_target);
			if (enableStatus != MH_OK) {
				F4SE::log::error("CameraHooks::Install - MH_EnableHook failed for {} ({})", a_name, MH_StatusToString(enableStatus));
			}
		};

		REL::Relocation<uintptr_t> locCamLoc{ REL::ID(598404) };
		installHook("Set1stPersonCameraLocation", reinterpret_cast<void*>(locCamLoc.address()),
			reinterpret_cast<void*>(&HookedSet1stPersonCameraLocation), reinterpret_cast<void**>(&s_origSet1stPersonCameraLocation));

		REL::Relocation<uintptr_t> locCamRot{ REL::ID(76526) };
		installHook("Move1stPersonToOrigin", reinterpret_cast<void*>(locCamRot.address()),
			reinterpret_cast<void*>(&HookedMove1stPersonToOrigin), reinterpret_cast<void**>(&s_origMove1stPersonToOrigin));

		REL::Relocation<uintptr_t> locCuller{ REL::ID(414086) };
		installHook("Add1stPersonGeomToCuller", reinterpret_cast<void*>(locCuller.address()),
			reinterpret_cast<void*>(&HookedAdd1stPersonGeomToCuller), reinterpret_cast<void**>(&s_origAdd1stPersonGeomToCuller));

		REL::Relocation<uintptr_t> locUpdates{ REL::ID(556439) };
		installHook("RunActorUpdates", reinterpret_cast<void*>(locUpdates.address()),
			reinterpret_cast<void*>(&HookedRunActorUpdates), reinterpret_cast<void**>(&s_origRunActorUpdates));

		F4SE::log::info("CameraHooks::Install - ready");
	}
}
