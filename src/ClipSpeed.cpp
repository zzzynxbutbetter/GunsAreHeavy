#include "pch.h"
#include "ClipSpeed.h"
#include "AnimGraphRE.h"
#include "WeightScaling.h"
#include "AttachmentScaling.h"
#include "MathUtils.h"
#include "SpecialScaling.h"
#include "FatigueSystem.h"
#include "MovementScaling.h"
#include "AnimEventHook.h"
#include "CameraHooks.h"
#include "Flinch.h"
#include "ReloadADSHold.h"
#include "SharedTuning.h"

#include <atomic>
#include <cctype>
#include <string>
#include <unordered_map>

namespace ClipSpeed
{
	// Forward-declared: defined below, but TickTrackedClip (in the anonymous namespace above it)
	// needs to call it directly for the "clip lost after being found" case.
	void RestoreAllOriginals(RE::hkbBehaviorGraph* a_graph);
}

namespace
{
	using namespace ClipSpeed;  // tuning constants + TuningParams now live in ClipSpeed.h

	// ---- driver state -------------------------------------------------------
	// The find -> duration-probe -> ramp/apply -> terminate state machine below (TickTrackedClip)
	// is identical in shape across draw/sheathe/chamber/reload; only which clip it looks for, its
	// find-grace threshold, and its speed/termination behavior differ per instance.
	struct TrackedClip
	{
		bool  active{ false };
		bool  foundOnce{ false };
		float timer{ 0.0f };
		float lostTimer{ 0.0f };
		float duration{ -1.0f };
	};

	TrackedClip s_draw{};
	TrackedClip s_sheathe{};
	TrackedClip s_chamber{};
	TrackedClip s_reload{};

	std::unordered_map<RE::hkbClipGenerator*, float> s_originalSpeeds;

	std::unordered_map<RE::hkbClipGenerator*, RE::hkbVariableBindingSet*> s_originalBindings;

	// Dynamic transition window (Hill midpoint K)
	float s_rampWindow{ 0.1f };


	const char* Safe(const char* a_str) { return a_str ? a_str : "<null>"; }

	bool LooksLikePtr(std::uintptr_t p)
	{
		return p >= 0x10000 && p < 0x00007FFFFFFFFFFFull && (p & 0x7) == 0;
	}

	bool ContainsCI(const char* a_hay, const char* a_needle)
	{
		if (!a_hay || !a_needle) {
			return false;
		}
		std::string h{ a_hay };
		std::string n{ a_needle };
		for (auto& c : h) { c = static_cast<char>(std::tolower(static_cast<unsigned char>(c))); }
		for (auto& c : n) { c = static_cast<char>(std::tolower(static_cast<unsigned char>(c))); }
		return h.find(n) != std::string::npos;
	}

	bool ShouldExcludeClip(const char* a_name)
	{
		if (!a_name) return true;
		return ContainsCI(a_name, "Idle") || 
		       ContainsCI(a_name, "Wobble") || 
		       ContainsCI(a_name, "Motion") || 
		       ContainsCI(a_name, "Sway") || 
		       ContainsCI(a_name, "Jump") || 
		       ContainsCI(a_name, "Fall") || 
		       ContainsCI(a_name, "Land") || 
		       ContainsCI(a_name, "Attack") || 
		       ContainsCI(a_name, "Bash");
	}

	// Visit every active clip generator on a behavior graph. activeNodes[i] is an
	// hkbNodeInfo*; the live node is m_nodeClone @ +0x08. Read-only traversal;
	// the callback may write to the clip. Main-thread only.
	template <class Fn>
	void ForEachActiveClip(RE::hkbBehaviorGraph* a_graph, Fn&& a_fn)
	{
		if (!a_graph || !a_graph->activeNodes) {
			return;
		}
		struct HkArrayRaw
		{
			void**       data;
			std::int32_t size;
			std::int32_t capacityAndFlags;
		};
		auto& arr = *reinterpret_cast<HkArrayRaw*>(a_graph->activeNodes);
		if (!arr.data || arr.size <= 0) {
			return;
		}

		const auto clipVtbl = RE::VTABLE::hkbClipGenerator[0].address();
		constexpr std::uintptr_t kNodeCloneOffset = 0x08;

		for (std::int32_t i = 0; i < arr.size; ++i) {
			auto* info = reinterpret_cast<std::uint8_t*>(arr.data[i]);
			if (!info) {
				continue;
			}
			const auto clone = *reinterpret_cast<std::uintptr_t*>(info + kNodeCloneOffset);
			if (!LooksLikePtr(clone)) {
				continue;
			}
			if (*reinterpret_cast<std::uintptr_t*>(clone) != clipVtbl) {
				continue;
			}
			a_fn(reinterpret_cast<RE::hkbClipGenerator*>(clone), i);
		}
	}

	RE::hkbBehaviorGraph* GetPlayerActiveBehaviorGraph()
	{
		auto* player = RE::PlayerCharacter::GetSingleton();
		if (!player) {
			return nullptr;
		}
		RE::BSTSmartPointer<RE::BSAnimationGraphManager> manager;
		auto* holder = static_cast<RE::IAnimationGraphManagerHolder*>(player);
		if (!holder->GetAnimationGraphManagerImpl(manager) || !manager) {
			return nullptr;
		}
		auto* bshkb = manager->GetActiveGraph();
		return bshkb ? bshkb->GetBehaviorGraph() : nullptr;
	}

	// First active single-play clip whose animation is a weapon equip/draw.
	RE::hkbClipGenerator* FindEquipClip(RE::hkbBehaviorGraph* a_graph)
	{
		RE::hkbClipGenerator* found = nullptr;
		ForEachActiveClip(a_graph, [&](RE::hkbClipGenerator* clip, std::int32_t) {
			if (found) {
				return;
			}
			if (clip->mode == 0 && ContainsCI(clip->animationName.data(), "Equip")) {
				found = clip;
			}
		});
		return found;
	}

	// First active single-play clip whose animation is a weapon sheathe/unequip.
	RE::hkbClipGenerator* FindSheatheClip(RE::hkbBehaviorGraph* a_graph)
	{
		RE::hkbClipGenerator* found = nullptr;
		ForEachActiveClip(a_graph, [&](RE::hkbClipGenerator* clip, std::int32_t) {
			if (found) {
				return;
			}
			if (clip->mode == 0 && ContainsCI(clip->animationName.data(), "Unequip")) {
				found = clip;
			}
		});
		return found;
	}

	bool IsChamberClip(const char* a_name)
	{
		if (!a_name) return false;
		// Excludes "Reload" on purpose — chamber and reload are unrelated clips (see IsReloadClip).
		return ContainsCI(a_name, "Bolt") && !ContainsCI(a_name, "Reload");
	}

	// First active single-play clip whose animation is a weapon chamber/cycle.
	RE::hkbClipGenerator* FindChamberClip(RE::hkbBehaviorGraph* a_graph)
	{
		RE::hkbClipGenerator* found = nullptr;
		ForEachActiveClip(a_graph, [&](RE::hkbClipGenerator* clip, std::int32_t) {
			if (found) {
				return;
			}
			if (clip->mode == 0 && IsChamberClip(clip->animationName.data())) {
				found = clip;
			}
		});
		return found;
	}

	bool IsReloadClip(const char* a_name)
	{
		if (!a_name) return false;
		return ContainsCI(a_name, "Reload"); // confirmed in-game named e.g. "WPNReloadTactical.hkt"
	}

	// First active single-play clip whose animation is a magazine reload.
	RE::hkbClipGenerator* FindReloadClip(RE::hkbBehaviorGraph* a_graph)
	{
		RE::hkbClipGenerator* found = nullptr;
		ForEachActiveClip(a_graph, [&](RE::hkbClipGenerator* clip, std::int32_t) {
			if (found) {
				return;
			}
			if (clip->mode == 0 && IsReloadClip(clip->animationName.data())) {
				found = clip;
			}
		});
		return found;
	}

	// Sigmoid (Hill Equation) ramp with emergent window (K).
	// speed = MinSpeed + (1.0 - MinSpeed) * (p^3 / (K^3 + p^3))
	float ComputeSpeed(float p, const TuningParams& t)
	{
		if (p <= 0.0f) return t.minSpeed;

		const float p3 = p * p * p;
		const float k3 = s_rampWindow * s_rampWindow * s_rampWindow;
		
		// The Hill Equation naturally plateaus as p >> K. 
		// No normalization needed; it reaches ~1.0 speed at roughly p=3K.
		const float s = p3 / (k3 + p3);

		return std::clamp(t.minSpeed + (1.0f - t.minSpeed) * s, t.minSpeed, 1.0f);
	}

	// clip+0xD0 -> +0x38 -> +0x18 -> hkaAnimation+0x14. Every hop guarded; -1 on anything unexpected.
	float ReadClipDuration(RE::hkbClipGenerator* a_clip)
	{
		const auto base = reinterpret_cast<std::uintptr_t>(a_clip);
		const auto ctrl = *reinterpret_cast<std::uintptr_t*>(base + 0xD0);
		if (!LooksLikePtr(ctrl)) return -1.0f;
		const auto bind = *reinterpret_cast<std::uintptr_t*>(ctrl + 0x38);
		if (!LooksLikePtr(bind)) return -1.0f;
		const auto anim = *reinterpret_cast<std::uintptr_t*>(bind + 0x18);
		if (!LooksLikePtr(anim)) return -1.0f;
		const float dur = *reinterpret_cast<float*>(anim + 0x14);
		return (dur > 0.01f && dur < 30.0f) ? dur : -1.0f;
	}

	// Calculates the dynamic physical window (K) based on weight, stats, and live state.
	void UpdateRampWindow(const TuningParams& t)
	{
		const float weaponLerp = std::clamp(WeightScaling::GetWeaponWeightLerp(), 0.0f, 1.0f);
		const float armLerp    = std::clamp(WeightScaling::GetArmArmorWeightLerp(), 0.0f, 1.0f);
		const float strBonus   = SpecialScaling::GetStrengthLerp(); // [0..1]
		const float apRatio    = FatigueSystem::GetAPRatio();       // [0..1]
		const float armCond    = FatigueSystem::GetArmConditionFactor(); // [0..1]
		const float speedFactor = std::clamp(MovementScaling::GetSpeedFactor(), 0.0f, 1.0f);
		const float crouchBonus = MovementScaling::IsCrouching() ? t.crouchWindowBonus : 0.0f;
		const float powerArmorBonus = SpecialScaling::IsInPowerArmor() ? t.powerArmorWindowBonus : 0.0f;

		// The "Window" (K) emerges naturally from the sum of physical factors.
		s_rampWindow = t.baseWindow
		             + (weaponLerp * t.weightWindowPenalty)
		             + (armLerp * t.armWeightWindowPenalty)
		             + (speedFactor * t.moveWindowPenalty)
		             + ((1.0f - apRatio) * t.fatigueWindowPenalty)
		             + ((1.0f - armCond) * t.armConditionWindowPenalty)
		             - (strBonus * t.strengthWindowBonus)
		             - crouchBonus
		             - powerArmorBonus
		             + (Flinch::GetCombatPressure() * t.combatPressureWindowPenalty);

		s_rampWindow = std::max(0.001f, s_rampWindow); // reload never calls this — flat penalty instead
	}

	// kADSReloadSpeedPenalty + zoom-scaled kADSReloadZoomSpeedPenalty, summed (not multiplied).
	float ComputeADSReloadSpeedMult()
	{
		const float mag = (std::max)(CameraHooks::GetCurrentZoomMagnification(), 1.0f);
		const float zoomBlend = (std::clamp)(
			(mag - 1.0f) / (SharedTuning::kMaxZoomMagnification - 1.0f), 0.0f, 1.0f);
		const float totalPenalty = kADSReloadSpeedPenalty + kADSReloadZoomSpeedPenalty * zoomBlend;
		return (std::max)(0.0f, 1.0f - totalPenalty);
	}

	// Drives one tracked clip's find -> duration-probe -> ramp/apply -> terminate state machine
	// for a single Tick. a_incrementTimerAlways/a_findGraceSec capture chamber/reload's looser,
	// unconditionally-ticking probe grace (self-started off FindXClip, not an animation event —
	// see ARCHITECTURE.md#ClipSpeed) vs. draw/sheathe's tight kFindGrace that only accumulates
	// while still waiting on the first-ever find. a_applySpeed(p) returns the playbackSpeed
	// multiplier once the clip is confirmed driving at progress p (and may itself call
	// UpdateRampWindow first). a_onEnd(graph) is called instead of a bare "active = false" when
	// giving up before ever finding the clip, when the clip is lost past kLostGrace after being
	// found, and when progress reaches 1.0 — pass each caller's own End*Active (which also calls
	// RestoreAllOriginals + AnimEventHook::SetReloading(false)) for chamber/reload, or a bare
	// RestoreAllOriginals for draw/sheathe (which don't use that reloading flag).
	template <class FindFn, class ApplySpeedFn, class OnEndFn>
	void TickTrackedClip(TrackedClip& a_c, RE::hkbBehaviorGraph* a_graph, float a_dt,
		bool a_incrementTimerAlways, float a_findGraceSec,
		FindFn&& a_findClip, ApplySpeedFn&& a_applySpeed, OnEndFn&& a_onEnd)
	{
		if (a_incrementTimerAlways) {
			a_c.timer += a_dt;
		}

		auto* clip = a_findClip(a_graph);

		if (!clip && !a_c.foundOnce) {
			if (!a_incrementTimerAlways) {
				a_c.timer += a_dt;
			}
			if (a_c.timer > a_findGraceSec) {
				a_onEnd(a_graph);
				a_c.active = false;
			}
			return;
		}

		if (clip && a_c.duration <= 0.0f) {
			const float d = ReadClipDuration(clip);
			if (d > 0.01f) {
				a_c.duration = d;
				a_c.foundOnce = true;
			} else {
				a_onEnd(a_graph);
				a_c.active = false;
				return;
			}
		}

		if (!a_c.active) {
			return;
		}

		if (!clip && a_c.foundOnce) {
			if (a_graph) {
				RestoreAllOriginals(a_graph);
			}
			a_c.lostTimer += a_dt;
			if (a_c.lostTimer > kLostGrace) {
				a_onEnd(a_graph);
				a_c.active = false;
			}
			return;
		}

		a_c.lostTimer = 0.0f;
		const float p = std::clamp(clip->GetLocalTimeRaw_0x140() / a_c.duration, 0.0f, 1.0f);
		const float speed = a_applySpeed(p);

		ForEachActiveClip(a_graph, [&](RE::hkbClipGenerator* a_node, std::int32_t) {
			if (!ShouldExcludeClip(a_node->animationName.data())) {
				if (s_originalSpeeds.find(a_node) == s_originalSpeeds.end()) {
					s_originalSpeeds[a_node] = a_node->playbackSpeed;
					s_originalBindings[a_node] = a_node->variableBindingSet._ptr;
					a_node->variableBindingSet._ptr = nullptr;
				}
				a_node->playbackSpeed = s_originalSpeeds[a_node] * speed;
			}
		});

		if (p >= 1.0f) {
			a_onEnd(a_graph);
			a_c.active = false;
		}
	}
}

namespace ClipSpeed
{
	void RestoreAllOriginals(RE::hkbBehaviorGraph* a_graph)
	{
		if (a_graph) {
			ForEachActiveClip(a_graph, [&](RE::hkbClipGenerator* a_node, std::int32_t) {
				if (s_originalSpeeds.find(a_node) != s_originalSpeeds.end()) {
					a_node->playbackSpeed = s_originalSpeeds[a_node];
				}
				if (s_originalBindings.find(a_node) != s_originalBindings.end()) {
					a_node->variableBindingSet._ptr = s_originalBindings[a_node];
				}
			});
		}
		s_originalSpeeds.clear();
		s_originalBindings.clear();
	}

	void EndChamberActive(RE::hkbBehaviorGraph* a_graph)
	{
		if (a_graph) {
			RestoreAllOriginals(a_graph);
		}
		s_chamber.active = false;
		AnimEventHook::SetReloading(false);
	}

	void EndReloadActive(RE::hkbBehaviorGraph* a_graph)
	{
		if (a_graph) {
			RestoreAllOriginals(a_graph);
		}
		s_reload.active = false;
		AnimEventHook::SetReloading(false);
	}

	void OnBeginDraw()
	{
		if (!kEnabled) {
			return;
		}

		OnSheatheInterrupt();
		OnChamberInterrupt();

		WeightScaling::ForceRefresh();
		AttachmentScaling::ForceRefresh();
		UpdateRampWindow(kDrawTuning);

		s_draw = TrackedClip{};
		s_draw.active = true;
	}

	void OnDrawInterrupt()
	{
		if (!s_draw.active) {
			return;
		}
		RestoreAllOriginals(GetPlayerActiveBehaviorGraph());
		s_draw.active = false;
	}

	void OnBeginSheathe()
	{
		if (!kEnabled) {
			return;
		}

		OnDrawInterrupt();
		OnChamberInterrupt();

		WeightScaling::ForceRefresh();
		AttachmentScaling::ForceRefresh();
		UpdateRampWindow(kDrawTuning);

		s_sheathe = TrackedClip{};
		s_sheathe.active = true;
	}

	void OnSheatheInterrupt()
	{
		if (!s_sheathe.active) {
			return;
		}
		RestoreAllOriginals(GetPlayerActiveBehaviorGraph());
		s_sheathe.active = false;
	}

	void OnBeginChamber()
	{
		if (!kEnabled) {
			return;
		}

		OnDrawInterrupt();
		OnSheatheInterrupt();

		WeightScaling::ForceRefresh();
		AttachmentScaling::ForceRefresh();
		UpdateRampWindow(kChamberTuning);

		s_chamber = TrackedClip{};
		s_chamber.active = true;
	}

	void OnChamberInterrupt()
	{
		if (!s_chamber.active) {
			return;
		}
		EndChamberActive(GetPlayerActiveBehaviorGraph());
	}

	bool IsChamberActive() { return s_chamber.active; }
	bool IsDrawActive() { return s_draw.active; }
	bool IsSheatheActive() { return s_sheathe.active; }

	void OnBeginReload()
	{
		if (!kEnabled) {
			return;
		}

		OnDrawInterrupt();
		OnSheatheInterrupt();
		// Deliberately does not touch chamber tracking (unrelated, may run independently) or call
		// UpdateRampWindow (reload uses a flat penalty, not the sigmoid ramp).

		s_reload = TrackedClip{};
		s_reload.active = true;
	}

	void OnReloadInterrupt()
	{
		if (!s_reload.active) {
			return;
		}
		EndReloadActive(GetPlayerActiveBehaviorGraph());
	}

	bool IsReloadActive() { return s_reload.active; }

	void Tick(float a_dt)
	{
		if (!kEnabled) {
			return;
		}

		// Self-start detection (draw + chamber) — probes for a live clip directly instead of
		// trusting an animation event; see ARCHITECTURE.md#ClipSpeed for why. Only runs while fully
		// idle (all four trackers off), so it can't re-trigger mid-draw/mid-chamber.
		auto* graph = GetPlayerActiveBehaviorGraph();
		if (!s_draw.active && !s_sheathe.active && !s_chamber.active && !s_reload.active) {
			if (!graph) {
				return;
			}
			if (FindEquipClip(graph)) {
				OnBeginDraw();
			} else if (FindChamberClip(graph)) {
				OnBeginChamber();
			} else {
				return;
			}
		}

		if (!graph) {
			s_draw.active = false;
			s_sheathe.active = false;
			if (s_chamber.active) {
				EndChamberActive(nullptr);
			}
			if (s_reload.active) {
				EndReloadActive(nullptr);
			}
			return;
		}

		if (s_draw.active) {
			TickTrackedClip(s_draw, graph, a_dt,
				/*incrementTimerAlways=*/false, kFindGrace,
				FindEquipClip,
				[&](float p) {
					UpdateRampWindow(kDrawTuning);
					return ComputeSpeed(p, kDrawTuning);
				},
				[](RE::hkbBehaviorGraph* a_g) { RestoreAllOriginals(a_g); });
		}

		if (s_sheathe.active) {
			// Sheathe deliberately shares the draw tuning/ramp — same physical motion, opposite direction.
			TickTrackedClip(s_sheathe, graph, a_dt,
				/*incrementTimerAlways=*/false, kFindGrace,
				FindSheatheClip,
				[&](float p) {
					UpdateRampWindow(kDrawTuning);
					return ComputeSpeed(p, kDrawTuning);
				},
				[](RE::hkbBehaviorGraph* a_g) { RestoreAllOriginals(a_g); });
		}

		if (s_chamber.active) {
			TickTrackedClip(s_chamber, graph, a_dt,
				/*incrementTimerAlways=*/true, 0.50f,
				FindChamberClip,
				[&](float p) {
					UpdateRampWindow(kChamberTuning);
					return ComputeSpeed(p, kChamberTuning);
				},
				[](RE::hkbBehaviorGraph* a_g) { EndChamberActive(a_g); });
		}

		if (s_reload.active) {
			TickTrackedClip(s_reload, graph, a_dt,
				/*incrementTimerAlways=*/true, 0.50f,
				FindReloadClip,
				// localTime only drives termination/overlay display — reload does not ramp.
				[](float) { return ReloadADSHold::IsActive() ? ComputeADSReloadSpeedMult() : 1.0f; },
				[](RE::hkbBehaviorGraph* a_g) { EndReloadActive(a_g); });
		}
	}

#ifdef GUNSAREHEAVY_OVERLAY
	DebugData GetDebugData()
	{
		float drawP = 0.f;
		float drawMult = 1.f;
		if (s_draw.active && s_draw.duration > 0.01f) {
			auto* graph = GetPlayerActiveBehaviorGraph();
			if (graph) {
				auto* clip = FindEquipClip(graph);
				if (clip) {
					drawP = std::clamp(clip->GetLocalTimeRaw_0x140() / s_draw.duration, 0.f, 1.f);
					drawMult = ComputeSpeed(drawP, kDrawTuning);
				}
			}
		}

		float sheatheP = 0.f;
		float sheatheMult = 1.f;
		if (s_sheathe.active && s_sheathe.duration > 0.01f) {
			auto* graph = GetPlayerActiveBehaviorGraph();
			if (graph) {
				auto* clip = FindSheatheClip(graph);
				if (clip) {
					sheatheP = std::clamp(clip->GetLocalTimeRaw_0x140() / s_sheathe.duration, 0.f, 1.f);
					sheatheMult = ComputeSpeed(sheatheP, kDrawTuning);
				}
			}
		}

		float chamberP = 0.f;
		float chamberMult = 1.f;
		if (s_chamber.active && s_chamber.duration > 0.01f) {
			auto* graph = GetPlayerActiveBehaviorGraph();
			if (graph) {
				auto* clip = FindChamberClip(graph);
				if (clip) {
					chamberP = std::clamp(clip->GetLocalTimeRaw_0x140() / s_chamber.duration, 0.f, 1.f);
					chamberMult = ComputeSpeed(chamberP, kChamberTuning);
				}
			}
		}

		float reloadP = 0.f;
		if (s_reload.active && s_reload.duration > 0.01f) {
			auto* graph = GetPlayerActiveBehaviorGraph();
			if (graph) {
				auto* clip = FindReloadClip(graph);
				if (clip) {
					reloadP = std::clamp(clip->GetLocalTimeRaw_0x140() / s_reload.duration, 0.f, 1.f);
				}
			}
		}
		const float reloadMult = (s_reload.active && ReloadADSHold::IsActive()) ? ComputeADSReloadSpeedMult() : 1.f;

		const float weaponLerp = std::clamp(WeightScaling::GetWeaponWeightLerp(), 0.0f, 1.0f);
		const float armLerp    = std::clamp(WeightScaling::GetArmArmorWeightLerp(), 0.0f, 1.0f);
		const float strBonus   = SpecialScaling::GetStrengthLerp(); // [0..1]
		const float apRatio    = FatigueSystem::GetAPRatio();       // [0..1]
		const float armCond    = FatigueSystem::GetArmConditionFactor(); // [0..1]
		const float speedFactor = std::clamp(MovementScaling::GetSpeedFactor(), 0.0f, 1.0f);
		const bool  crouchActive = MovementScaling::IsCrouching();
		const float combatPressure = Flinch::GetCombatPressure();
		const bool  inPowerArmor = SpecialScaling::IsInPowerArmor();

		const bool adsReloadActive = ReloadADSHold::IsActive() && s_reload.active;
		const float adsReloadSpeedMult = adsReloadActive ? ComputeADSReloadSpeedMult() : 1.0f;

		return DebugData{
			.drawActive = s_draw.active,
			.drawFound = s_draw.foundOnce,
			.drawTimer = s_draw.timer,
			.drawDuration = s_draw.duration,
			.drawProgress = drawP,
			.drawSpeedMult = drawMult,
			.sheatheActive = s_sheathe.active,
			.sheatheFound = s_sheathe.foundOnce,
			.sheatheTimer = s_sheathe.timer,
			.sheatheDuration = s_sheathe.duration,
			.sheatheProgress = sheatheP,
			.sheatheSpeedMult = sheatheMult,
			.chamberActive = s_chamber.active,
			.chamberFound = s_chamber.foundOnce,
			.chamberTimer = s_chamber.timer,
			.chamberDuration = s_chamber.duration,
			.chamberProgress = chamberP,
			.chamberSpeedMult = chamberMult,
			.reloadActive = s_reload.active,
			.reloadFound = s_reload.foundOnce,
			.reloadTimer = s_reload.timer,
			.reloadDuration = s_reload.duration,
			.reloadProgress = reloadP,
			.reloadSpeedMult = reloadMult,
			.rampWindowK = s_rampWindow,
			.weaponWeightLerp = weaponLerp,
			.armArmorWeightLerp = armLerp,
			.strengthBonus = strBonus,
			.apRatio = apRatio,
			.armCondition = armCond,
			.speedFactor = speedFactor,
			.crouchActive = crouchActive,
			.combatPressure = combatPressure,
			.inPowerArmor = inPowerArmor,
			.adsReloadActive = adsReloadActive,
			.adsReloadSpeedMult = adsReloadSpeedMult
		};
	}
#endif
}
