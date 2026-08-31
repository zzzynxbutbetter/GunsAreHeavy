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

namespace
{
	using namespace ClipSpeed;  // tuning constants + TuningParams now live in ClipSpeed.h

	// ---- diagnostics state --------------------------------------------------
	std::atomic<bool> s_armed{ false };

	// ---- driver state -------------------------------------------------------
	bool  s_drawActive{ false };
	bool  s_foundOnce{ false };
	float s_drawTimer{ 0.0f };
	float s_drawLostTimer{ 0.0f };
	float s_duration{ -1.0f };

	bool  s_sheatheActive{ false };
	bool  s_sheatheFoundOnce{ false };
	float s_sheatheTimer{ 0.0f };
	float s_sheatheLostTimer{ 0.0f };
	float s_sheatheDuration{ -1.0f };

	bool  s_chamberActive{ false };
	bool  s_chamberFoundOnce{ false };
	float s_chamberTimer{ 0.0f };
	float s_chamberLostTimer{ 0.0f };
	float s_chamberDuration{ -1.0f };

	bool  s_reloadActive{ false };
	bool  s_reloadFoundOnce{ false };
	float s_reloadTimer{ 0.0f };
	float s_reloadLostTimer{ 0.0f };
	float s_reloadDuration{ -1.0f };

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
		// Bolt-action per-shot cycling ONLY — excludes "Reload" on purpose. Confirmed in-game
		// (adsdiag2.txt) that the actual magazine reload clip is named e.g.
		// "WPNReloadTactical.hkt"; that belongs to IsReloadClip below, not here. Chamber and
		// reload are unrelated systems and must not match each other's clips.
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
		// Magazine reload clip — confirmed in-game named e.g. "WPNReloadTactical.hkt".
		return ContainsCI(a_name, "Reload");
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

	// Read the clip's content duration via the runtime animation-control chain
	// (clip+0xD0 -> +0x38 -> +0x18 -> hkaAnimation+0x14). Every hop is guarded;
	// returns -1 if anything looks wrong so the caller can fall back to nominal.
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

		// Note: the magazine reload clip (OnBeginReload/Tick's s_reloadActive block) does NOT
		// call this function at all — it uses a flat constant penalty (kADSReloadSpeedPenalty),
		// not the sigmoid/Hill-equation ramp. Only draw/sheathe/chamber use this window system.
		s_rampWindow = std::max(0.001f, s_rampWindow);
	}

	// kADSReloadSpeedPenalty stacked with a zoom-scaled extra penalty fraction
	// (kADSReloadZoomSpeedPenalty) — a bigger scope makes fumbling a mag change more punishing.
	// Zero extra penalty at mag=1 (iron sights/no scope unaffected), ramping to the full extra
	// penalty at SharedTuning::kMaxZoomMagnification. Penalties are summed, matching this file's
	// TuningParams convention (weightWindowPenalty, moveWindowPenalty, etc.), not multiplied.
	// Shared by Tick()'s applied speed and both debug-data mirrors of it below.
	float ComputeADSReloadSpeedMult()
	{
		const float mag = (std::max)(CameraHooks::GetCurrentZoomMagnification(), 1.0f);
		const float zoomBlend = (std::clamp)(
			(mag - 1.0f) / (SharedTuning::kMaxZoomMagnification - 1.0f), 0.0f, 1.0f);
		const float totalPenalty = kADSReloadSpeedPenalty + kADSReloadZoomSpeedPenalty * zoomBlend;
		return (std::max)(0.0f, 1.0f - totalPenalty);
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
		s_chamberActive = false;
		AnimEventHook::SetReloading(false);
	}

	void EndReloadActive(RE::hkbBehaviorGraph* a_graph)
	{
		if (a_graph) {
			RestoreAllOriginals(a_graph);
		}
		s_reloadActive = false;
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

		s_duration = -1.0f;
		s_drawTimer = 0.0f;
		s_drawLostTimer = 0.0f;
		s_foundOnce = false;
		s_drawActive = true;
	}

	void OnDrawInterrupt()
	{
		if (!s_drawActive) {
			return;
		}
		RestoreAllOriginals(GetPlayerActiveBehaviorGraph());
		s_drawActive = false;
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

		s_sheatheDuration = -1.0f;
		s_sheatheTimer = 0.0f;
		s_sheatheLostTimer = 0.0f;
		s_sheatheFoundOnce = false;
		s_sheatheActive = true;
	}

	void OnSheatheInterrupt()
	{
		if (!s_sheatheActive) {
			return;
		}
		RestoreAllOriginals(GetPlayerActiveBehaviorGraph());
		s_sheatheActive = false;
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

		s_chamberDuration = -1.0f;
		s_chamberTimer = 0.0f;
		s_chamberLostTimer = 0.0f;
		s_chamberFoundOnce = false;
		s_chamberActive = true;
	}

	void OnChamberInterrupt()
	{
		if (!s_chamberActive) {
			return;
		}
		EndChamberActive(GetPlayerActiveBehaviorGraph());
	}

	bool IsChamberActive() { return s_chamberActive; }
	bool IsDrawActive() { return s_drawActive; }
	bool IsSheatheActive() { return s_sheatheActive; }

	void OnBeginReload()
	{
		if (!kEnabled) {
			return;
		}

		OnDrawInterrupt();
		OnSheatheInterrupt();
		// Deliberately does NOT touch chamber tracking — reload and bolt-cycling are unrelated
		// systems and may run independently. Also deliberately does NOT call UpdateRampWindow —
		// reload uses a flat constant penalty (kADSReloadSpeedPenalty), not the sigmoid ramp.

		s_reloadDuration = -1.0f;
		s_reloadTimer = 0.0f;
		s_reloadLostTimer = 0.0f;
		s_reloadFoundOnce = false;
		s_reloadActive = true;
	}

	void OnReloadInterrupt()
	{
		if (!s_reloadActive) {
			return;
		}
		EndReloadActive(GetPlayerActiveBehaviorGraph());
	}

	bool IsReloadActive() { return s_reloadActive; }

	void Tick(float a_dt)
	{
		if (!kEnabled) {
			return;
		}

		// Self-start (draw): some equip paths (confirmed in-game for the pipboy-exit "quick draw")
		// never fire BeginWeaponDraw at all — only weaponDraw (the completion event) fires,
		// sometimes while the Equip clip is barely 15% through playing. Since OnBeginDraw()
		// is only ever called from the BeginWeaponDraw handler, s_drawActive/IsDrawActive()
		// stayed permanently false for that whole sequence even though a real Equip clip was
		// actively playing in the graph — which meant every OTHER system gating on
		// IsDrawActive() (e.g. CameraHooks' weapon neutral-pose capture) had no way to know
		// the draw was still in motion. Detect the clip directly instead of waiting for the
		// event: if nothing is already being tracked, probe for a live Equip clip and pick it
		// up immediately so IsDrawActive() reflects reality regardless of which event (if any)
		// preceded it.
		//
		// Self-start (chamber): the natural candidate event, initiateBoltStart, was confirmed via
		// in-game logging to ALSO fire on plain semi-auto weapons (10mm pistol) while ADS'd, with
		// no genuine "Bolt"-named clip ever appearing afterward — so calling OnBeginChamber() off
		// that event (as this used to do) reported IsChamberActive()==true for up to 0.5s on
		// every semi-auto ADS shot, a false positive that leaked into every consumer of that
		// signal (InstabilityLayer's oscillation gate, AnimEventHook's s_isReloading bookkeeping).
		// Detecting the clip's actual presence directly, same as the draw case above, sidesteps
		// the unreliable event entirely — this ALSO naturally covers the genuine hip-fire
		// bolt-action case, which previously depended on reloadStateEnter speculatively starting
		// chamber tracking (see AnimEventHook.cpp's now-removed IsChamberStartEvent comment).
		//
		// Both checks only run while fully idle (all four trackers off), so neither can re-trigger
		// mid-draw/mid-chamber and this costs nothing while sheathe/chamber/reload are active.
		auto* graph = GetPlayerActiveBehaviorGraph();
		if (!s_drawActive && !s_sheatheActive && !s_chamberActive && !s_reloadActive) {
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
			s_drawActive = false;
			s_sheatheActive = false;
			if (s_chamberActive) {
				EndChamberActive(nullptr);
			}
			if (s_reloadActive) {
				EndReloadActive(nullptr);
			}
			return;
		}

		if (s_drawActive) {
			auto* clip = FindEquipClip(graph);
			
			// 1. Logic Gate: Wait for the clip to appear.
			if (!clip && !s_foundOnce) {
				s_drawTimer += a_dt;
				if (s_drawTimer > kFindGrace) {
					s_drawActive = false;
				}
			} else {
				// 2. Initialization: Capture duration on first sighting.
				if (clip && s_duration <= 0.0f) {
					const float d = ReadClipDuration(clip);
					if (d > 0.01f) {
						s_duration = d;
						s_foundOnce = true;
					} else {
						s_drawActive = false;
					}
				}

				if (s_drawActive) {
					// 3. Termination: If the clip is gone after being found once, wait for grace period.
					if (!clip && s_foundOnce) {
						RestoreAllOriginals(graph);
						s_drawLostTimer += a_dt;
						if (s_drawLostTimer > kLostGrace) {
							s_drawActive = false;
						}
					} else {
						s_drawLostTimer = 0.0f;
						// 4. Update Scaling: React to real-time changes (movement, AP, etc.)
						UpdateRampWindow(kDrawTuning);

						// 5. Progress Tracking: Use the clip's localTime to drive the ramp.
						float p = std::clamp(clip->GetLocalTimeRaw_0x140() / s_duration, 0.0f, 1.0f);
						const float speed = ComputeSpeed(p, kDrawTuning);

						// 5. Application: modulate only active non-excluded clips.
						ForEachActiveClip(graph, [&](RE::hkbClipGenerator* a_node, std::int32_t) {
							if (!ShouldExcludeClip(a_node->animationName.data())) {
								if (s_originalSpeeds.find(a_node) == s_originalSpeeds.end()) {
									s_originalSpeeds[a_node] = a_node->playbackSpeed;
									s_originalBindings[a_node] = a_node->variableBindingSet._ptr;
									a_node->variableBindingSet._ptr = nullptr;
								}
								a_node->playbackSpeed = s_originalSpeeds[a_node] * speed;
							}
						});

						// 6. Termination: End when progress hits 100%.
						if (p >= 1.0f) {
							RestoreAllOriginals(graph);
							s_drawActive = false;
						}
					}
				}
			}
		}

		if (s_sheatheActive) {
			auto* clip = FindSheatheClip(graph);
			
			// 1. Logic Gate: Wait for the clip to appear.
			if (!clip && !s_sheatheFoundOnce) {
				s_sheatheTimer += a_dt;
				if (s_sheatheTimer > kFindGrace) {
					s_sheatheActive = false;
				}
			} else {
				// 2. Initialization: Capture duration on first sighting.
				if (clip && s_sheatheDuration <= 0.0f) {
					const float d = ReadClipDuration(clip);
					if (d > 0.01f) {
						s_sheatheDuration = d;
						s_sheatheFoundOnce = true;
					} else {
						s_sheatheActive = false;
					}
				}

				if (s_sheatheActive) {
					// 3. Termination: If the clip is gone after being found once, wait for grace period.
					if (!clip && s_sheatheFoundOnce) {
						RestoreAllOriginals(graph);
						s_sheatheLostTimer += a_dt;
						if (s_sheatheLostTimer > kLostGrace) {
							s_sheatheActive = false;
						}
					} else {
						s_sheatheLostTimer = 0.0f;
						// 4. Update Scaling: React to real-time changes (movement, AP, etc.)
						UpdateRampWindow(kDrawTuning);

						// 5. Progress Tracking: Use the clip's localTime to drive the ramp.
						float p = std::clamp(clip->GetLocalTimeRaw_0x140() / s_sheatheDuration, 0.0f, 1.0f);
						const float speed = ComputeSpeed(p, kDrawTuning);

						// 5. Application: modulate only active non-excluded clips.
						ForEachActiveClip(graph, [&](RE::hkbClipGenerator* a_node, std::int32_t) {
							if (!ShouldExcludeClip(a_node->animationName.data())) {
								if (s_originalSpeeds.find(a_node) == s_originalSpeeds.end()) {
									s_originalSpeeds[a_node] = a_node->playbackSpeed;
									s_originalBindings[a_node] = a_node->variableBindingSet._ptr;
									a_node->variableBindingSet._ptr = nullptr;
								}
								a_node->playbackSpeed = s_originalSpeeds[a_node] * speed;
							}
						});

						// 6. Termination: End when progress hits 100%.
						if (p >= 1.0f) {
							RestoreAllOriginals(graph);
							s_sheatheActive = false;
						}
					}
				}
			}
		}

		if (s_chamberActive) {
			s_chamberTimer += a_dt;
			auto* clip = FindChamberClip(graph);

			// 1. Logic Gate: Wait for the clip to appear.
			if (!clip && !s_chamberFoundOnce) {
				if (s_chamberTimer > 0.50f) { // 500 ms grace period
					EndChamberActive(graph);
				}
			} else {
				// 2. Initialization: Capture duration on first sighting.
				if (clip && s_chamberDuration <= 0.0f) {
					const float d = ReadClipDuration(clip);
					if (d > 0.01f) {
						s_chamberDuration = d;
						s_chamberFoundOnce = true;
					} else {
						EndChamberActive(graph);
					}
				}

				if (s_chamberActive) {
					// 3. Termination: If the clip is gone after being found once, wait for grace period.
					if (!clip && s_chamberFoundOnce) {
						if (graph) {
							RestoreAllOriginals(graph);
						}
						s_chamberLostTimer += a_dt;
						if (s_chamberLostTimer > kLostGrace) {
							s_chamberActive = false;
							AnimEventHook::SetReloading(false);
						}
					} else {
						s_chamberLostTimer = 0.0f;
						// 4. Update Scaling: React to real-time changes (movement, AP, etc.)
						UpdateRampWindow(kChamberTuning);

						// 5. Progress Tracking: Use the clip's localTime to drive the ramp.
						float p = std::clamp(clip->GetLocalTimeRaw_0x140() / s_chamberDuration, 0.0f, 1.0f);
						const float speed = ComputeSpeed(p, kChamberTuning);

						// 5. Application: modulate only active non-excluded clips.
						ForEachActiveClip(graph, [&](RE::hkbClipGenerator* a_node, std::int32_t) {
							if (!ShouldExcludeClip(a_node->animationName.data())) {
								if (s_originalSpeeds.find(a_node) == s_originalSpeeds.end()) {
									s_originalSpeeds[a_node] = a_node->playbackSpeed;
									s_originalBindings[a_node] = a_node->variableBindingSet._ptr;
									a_node->variableBindingSet._ptr = nullptr;
								}
								a_node->playbackSpeed = s_originalSpeeds[a_node] * speed;
							}
						});

						// 6. Termination: End when progress hits 100%.
						if (p >= 1.0f) {
							EndChamberActive(graph);
						}
					}
				}
			}
		}

		if (s_reloadActive) {
			s_reloadTimer += a_dt;
			auto* clip = FindReloadClip(graph);

			// 1. Logic Gate: Wait for the clip to appear.
			if (!clip && !s_reloadFoundOnce) {
				if (s_reloadTimer > 0.50f) { // 500 ms grace period
					EndReloadActive(graph);
				}
			} else {
				// 2. Initialization: Capture duration on first sighting.
				if (clip && s_reloadDuration <= 0.0f) {
					const float d = ReadClipDuration(clip);
					if (d > 0.01f) {
						s_reloadDuration = d;
						s_reloadFoundOnce = true;
					} else {
						EndReloadActive(graph);
					}
				}

				if (s_reloadActive) {
					// 3. Termination: If the clip is gone after being found once, wait for grace period.
					if (!clip && s_reloadFoundOnce) {
						if (graph) {
							RestoreAllOriginals(graph);
						}
						s_reloadLostTimer += a_dt;
						if (s_reloadLostTimer > kLostGrace) {
							s_reloadActive = false;
							AnimEventHook::SetReloading(false);
						}
					} else {
						s_reloadLostTimer = 0.0f;

						// 4. Progress Tracking: localTime only drives termination/overlay display here —
						// reload does NOT ramp. Flat constant penalty: native (1.0) speed in hip-fire,
						// 1 - kADSReloadSpeedPenalty while genuinely reloading under aim
						// (ReloadADSHold::IsActive()), stacked with an additional zoom-scaled penalty
						// fraction (kADSReloadZoomSpeedPenalty) — a bigger scope makes fumbling a mag
						// change more punishing. Zero extra penalty at mag=1 (iron sights/no scope
						// unaffected), ramping to the full extra penalty at SharedTuning::kMaxZoomMagnification.
						float p = std::clamp(clip->GetLocalTimeRaw_0x140() / s_reloadDuration, 0.0f, 1.0f);
						const float speed = ReloadADSHold::IsActive() ? ComputeADSReloadSpeedMult() : 1.0f;

						// 5. Application: modulate only active non-excluded clips.
						ForEachActiveClip(graph, [&](RE::hkbClipGenerator* a_node, std::int32_t) {
							if (!ShouldExcludeClip(a_node->animationName.data())) {
								if (s_originalSpeeds.find(a_node) == s_originalSpeeds.end()) {
									s_originalSpeeds[a_node] = a_node->playbackSpeed;
									s_originalBindings[a_node] = a_node->variableBindingSet._ptr;
									a_node->variableBindingSet._ptr = nullptr;
								}
								a_node->playbackSpeed = s_originalSpeeds[a_node] * speed;
							}
						});

						// 7. Termination: End when progress hits 100%.
						if (p >= 1.0f) {
							EndReloadActive(graph);
						}
					}
				}
			}
		}
	}

	// ---- diagnostics --------------------------------------------------------

	void Arm()
	{
		if (!s_armed.exchange(true)) {
			F4SE::log::info("ClipSpeed: armed (diagnostics will run on subsequent draws)");
		}
	}

	void DumpPlayerGraphState(const char* a_tag)
	{
		auto* player = RE::PlayerCharacter::GetSingleton();
		if (!player) {
			return;
		}

		F4SE::log::info("==== ClipSpeed::DumpPlayerGraphState [{}] ====", Safe(a_tag));

		RE::BSTSmartPointer<RE::BSAnimationGraphManager> manager;
		auto* holder = static_cast<RE::IAnimationGraphManagerHolder*>(player);
		if (!holder->GetAnimationGraphManagerImpl(manager) || !manager) {
			F4SE::log::info("  no BSAnimationGraphManager");
			return;
		}

		auto* mgr = manager.get();
		F4SE::log::info("  graphCount={} activeGraph={}", mgr->graphCount, mgr->activeGraph);

		for (std::uint32_t g = 0; g < mgr->graphCount && g < 8; ++g) {
			auto* bshkb = mgr->GetGraph(g);
			if (!bshkb) {
				F4SE::log::info("  [graph {}] null BShkbAnimationGraph", g);
				continue;
			}
			auto* behavior = bshkb->GetBehaviorGraph();
			if (!behavior || !behavior->activeNodes) {
				F4SE::log::info("  [graph {}] null behavior/activeNodes", g);
				continue;
			}
			int clipCount = 0;
			ForEachActiveClip(behavior, [&](RE::hkbClipGenerator* clip, std::int32_t i) {
				F4SE::log::info("  [g{} node {}] CLIP anim='{}' speed={:.3f} mode={} enforced={:.3f}",
					g, i, Safe(clip->animationName.data()), clip->playbackSpeed,
					static_cast<int>(clip->mode), clip->enforcedDuration);
				++clipCount;
			});
			F4SE::log::info("  [graph {}] {} clip generator(s)", g, clipCount);
		}

		F4SE::log::info("==== end DumpPlayerGraphState ====");
	}

#ifdef GUNSAREHEAVY_OVERLAY
	DebugData GetDebugData()
	{
		float drawP = 0.f;
		float drawMult = 1.f;
		if (s_drawActive && s_duration > 0.01f) {
			auto* graph = GetPlayerActiveBehaviorGraph();
			if (graph) {
				auto* clip = FindEquipClip(graph);
				if (clip) {
					drawP = std::clamp(clip->GetLocalTimeRaw_0x140() / s_duration, 0.f, 1.f);
					drawMult = ComputeSpeed(drawP, kDrawTuning);
				}
			}
		}

		float sheatheP = 0.f;
		float sheatheMult = 1.f;
		if (s_sheatheActive && s_sheatheDuration > 0.01f) {
			auto* graph = GetPlayerActiveBehaviorGraph();
			if (graph) {
				auto* clip = FindSheatheClip(graph);
				if (clip) {
					sheatheP = std::clamp(clip->GetLocalTimeRaw_0x140() / s_sheatheDuration, 0.f, 1.f);
					sheatheMult = ComputeSpeed(sheatheP, kDrawTuning);
				}
			}
		}

		float chamberP = 0.f;
		float chamberMult = 1.f;
		if (s_chamberActive && s_chamberDuration > 0.01f) {
			auto* graph = GetPlayerActiveBehaviorGraph();
			if (graph) {
				auto* clip = FindChamberClip(graph);
				if (clip) {
					chamberP = std::clamp(clip->GetLocalTimeRaw_0x140() / s_chamberDuration, 0.f, 1.f);
					chamberMult = ComputeSpeed(chamberP, kChamberTuning);
				}
			}
		}

		float reloadP = 0.f;
		if (s_reloadActive && s_reloadDuration > 0.01f) {
			auto* graph = GetPlayerActiveBehaviorGraph();
			if (graph) {
				auto* clip = FindReloadClip(graph);
				if (clip) {
					reloadP = std::clamp(clip->GetLocalTimeRaw_0x140() / s_reloadDuration, 0.f, 1.f);
				}
			}
		}
		// kADSReloadSpeedPenalty stacked with the zoom-scaled extra penalty — see ComputeADSReloadSpeedMult.
		const float reloadMult = (s_reloadActive && ReloadADSHold::IsActive()) ? ComputeADSReloadSpeedMult() : 1.f;

		const float weaponLerp = std::clamp(WeightScaling::GetWeaponWeightLerp(), 0.0f, 1.0f);
		const float armLerp    = std::clamp(WeightScaling::GetArmArmorWeightLerp(), 0.0f, 1.0f);
		const float strBonus   = SpecialScaling::GetStrengthLerp(); // [0..1]
		const float apRatio    = FatigueSystem::GetAPRatio();       // [0..1]
		const float armCond    = FatigueSystem::GetArmConditionFactor(); // [0..1]
		const float speedFactor = std::clamp(MovementScaling::GetSpeedFactor(), 0.0f, 1.0f);
		const bool  crouchActive = MovementScaling::IsCrouching();
		const float combatPressure = Flinch::GetCombatPressure();
		const bool  inPowerArmor = SpecialScaling::IsInPowerArmor();

		// Only actually applied while a reload clip is being tracked — never affects
		// kChamberTuning/kDrawTuning.
		const bool adsReloadActive = ReloadADSHold::IsActive() && s_reloadActive;
		const float adsReloadSpeedMult = adsReloadActive ? ComputeADSReloadSpeedMult() : 1.0f;

		return DebugData{
			.drawActive = s_drawActive,
			.drawFound = s_foundOnce,
			.drawTimer = s_drawTimer,
			.drawDuration = s_duration,
			.drawProgress = drawP,
			.drawSpeedMult = drawMult,
			.sheatheActive = s_sheatheActive,
			.sheatheFound = s_sheatheFoundOnce,
			.sheatheTimer = s_sheatheTimer,
			.sheatheDuration = s_sheatheDuration,
			.sheatheProgress = sheatheP,
			.sheatheSpeedMult = sheatheMult,
			.chamberActive = s_chamberActive,
			.chamberFound = s_chamberFoundOnce,
			.chamberTimer = s_chamberTimer,
			.chamberDuration = s_chamberDuration,
			.chamberProgress = chamberP,
			.chamberSpeedMult = chamberMult,
			.reloadActive = s_reloadActive,
			.reloadFound = s_reloadFoundOnce,
			.reloadTimer = s_reloadTimer,
			.reloadDuration = s_reloadDuration,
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
