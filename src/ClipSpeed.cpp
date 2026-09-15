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

#include <algorithm>
#include <atomic>
#include <cctype>
#include <cmath>
#include <random>
#include <string>
#include <unordered_map>
#include <vector>

namespace ClipSpeed
{
	// Forward-declared for TickTrackedClip below; defined further down.
	void RestoreAllOriginals(RE::hkbBehaviorGraph* a_graph);
}

namespace
{
	using namespace ClipSpeed;  // tuning constants + TuningParams now live in ClipSpeed.h

	// ---- driver state -------------------------------------------------------
	// One instance per draw/sheathe/chamber/reload, driven by TickTrackedClip below.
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

	// Randomized speed dips — see ARCHITECTURE.md#ClipSpeed.
	struct SpeedDip { float center; float width; float depth; };
	struct SpeedDipState { int count{ 0 }; SpeedDip dips[kChamberDipMaxCount]{}; };
	SpeedDipState s_chamberDips{};

	// Shared by draw and sheathe (mutually exclusive, one dip pool) — no reversals here.
	struct DrawDipState { int count{ 0 }; SpeedDip dips[kDrawDipMaxCount]{}; };
	DrawDipState s_drawDips{};

	std::mt19937 s_dipRng{ std::random_device{}() };

	// Chamber reversal ("fumble-and-redo") — see ARCHITECTURE.md#ClipSpeed.
	struct ChamberReversalPoint { float triggerProgress; bool armed; };
	struct ChamberReversalState
	{
		std::vector<ChamberReversalPoint> points;
		bool  rolled{ false };
		bool  active{ false };
		float timer{ 0.0f };
		float duration{ 0.0f };
		float speedMult{ 0.0f };
		bool  hasFired{ false };
	};
	ChamberReversalState s_chamberReversal{};

	// See ClipSpeed::ShouldSuppressCasingEject / ARCHITECTURE.md#ClipSpeed.
	bool s_chamberHasEjected{ false };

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

	// Visits every active clip generator on a_graph — see ARCHITECTURE.md#ClipSpeed.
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
		const float s = p3 / (k3 + p3);

		return std::clamp(t.minSpeed + (1.0f - t.minSpeed) * s, t.minSpeed, 1.0f);
	}

	// Generic dip roll/apply shared by chamber and draw/sheathe — see ARCHITECTURE.md#ClipSpeed.
	template <class State>
	void RollDips(State& a_state, int a_maxCount, float a_baseChance, float a_maxChance,
		float a_minWidth, float a_maxWidth, float a_minDepth, float a_maxDepth,
		float a_edgeMargin, float a_minSpacing)
	{
		a_state = {};
		const float pressure = std::clamp(Flinch::GetCombatPressure(), 0.0f, 1.0f);
		const float width  = std::lerp(a_minWidth, a_maxWidth, pressure);
		const float depth  = std::lerp(a_minDepth, a_maxDepth, pressure);
		const float chance = std::lerp(a_baseChance, a_maxChance, pressure);

		std::uniform_real_distribution<float> chanceDist(0.0f, 1.0f);
		int count = 0;
		for (int i = 0; i < a_maxCount; ++i) {
			if (chanceDist(s_dipRng) >= chance * std::pow(0.5f, static_cast<float>(i))) {
				break;
			}
			++count;
		}
		if (count <= 0) {
			return;
		}

		std::uniform_real_distribution<float> posDist(a_edgeMargin, 1.0f - a_edgeMargin);
		for (int i = 0; i < count; ++i) {
			float center = posDist(s_dipRng);
			for (int attempt = 0; attempt < 8; ++attempt) {
				bool tooClose = false;
				for (int j = 0; j < a_state.count; ++j) {
					if (std::abs(center - a_state.dips[j].center) < a_minSpacing) {
						tooClose = true;
						break;
					}
				}
				if (!tooClose) {
					break;
				}
				center = posDist(s_dipRng);
			}
			a_state.dips[a_state.count++] = { center, width, depth };
		}
	}

	// Depth reduces a nominal 1.0 reference, not a_speed itself, then combines multiplicatively —
	// see ARCHITECTURE.md#ClipSpeed for why subtracting from the already-ramped speed could freeze
	// playback entirely.
	template <class State>
	float ApplyDips(const State& a_state, float a_speed, float a_p)
	{
		if (a_state.count <= 0) {
			return a_speed;
		}
		float dipAmount = 0.0f;
		for (int i = 0; i < a_state.count; ++i) {
			const auto& d = a_state.dips[i];
			const float diff = (a_p - d.center) / d.width;
			dipAmount += d.depth * std::exp(-0.5f * diff * diff);
		}
		return a_speed * std::clamp(1.0f - dipAmount, 0.0f, 1.0f);
	}

	// Rolls this chamber cycle's dip count/positions — see ARCHITECTURE.md#ClipSpeed.
	void RollChamberDips()
	{
		if (!kChamberDipEnabled) {
			s_chamberDips = {};
			return;
		}
		RollDips(s_chamberDips, kChamberDipMaxCount, kChamberDipBaseChance, kChamberDipMaxChance,
			kChamberDipMinWidth, kChamberDipMaxWidth, kChamberDipMinDepth, kChamberDipMaxDepth,
			kChamberDipEdgeMargin, kChamberDipMinSpacing);
	}

	// Rolls draw/sheathe dip count/positions — see ARCHITECTURE.md#ClipSpeed.
	void RollDrawDips()
	{
		if (!kDrawDipEnabled) {
			s_drawDips = {};
			return;
		}
		RollDips(s_drawDips, kDrawDipMaxCount, kDrawDipBaseChance, kDrawDipMaxChance,
			kDrawDipMinWidth, kDrawDipMaxWidth, kDrawDipMinDepth, kDrawDipMaxDepth,
			kDrawDipEdgeMargin, kDrawDipMinSpacing);
	}

	float ApplyChamberDips(float speed, float p) { return ApplyDips(s_chamberDips, speed, p); }
	float ApplyDrawDips(float speed, float p) { return ApplyDips(s_drawDips, speed, p); }

	// Interior annotation progresses for the active chamber clip — see ARCHITECTURE.md#ClipSpeed.
	std::vector<float> ReadChamberInteriorAnnotationProgresses(RE::hkbClipGenerator* a_clip, float a_duration)
	{
		if (!a_clip || a_duration <= 0.01f) {
			return {};
		}
		auto* arr = a_clip->triggers._ptr;
		if (!LooksLikePtr(reinterpret_cast<std::uintptr_t>(arr))) {
			return {};
		}
		auto* data = arr->triggersData;
		const auto count = arr->triggersSize;
		if (!LooksLikePtr(reinterpret_cast<std::uintptr_t>(data)) || count <= 0 || count > 64) {
			return {};
		}

		std::vector<float> times;
		times.reserve(count);
		for (std::int32_t i = 0; i < count; ++i) {
			const auto& trig = data[i];
			if (!trig.isAnnotation) {
				continue;
			}
			float t = trig.relativeToEndOfClip ? (a_duration + trig.localTime) : trig.localTime;
			if (!std::isfinite(t)) {
				continue;
			}
			times.push_back(std::clamp(t, 0.0f, a_duration));
		}
		if (times.size() < 3) {
			return {};
		}

		std::sort(times.begin(), times.end());

		std::vector<float> progresses;
		progresses.reserve(times.size() - 2);
		for (std::size_t i = 1; i + 1 < times.size(); ++i) {
			const float p = std::clamp(times[i] / a_duration, 0.0f, 1.0f);
			// Fixed window, see ARCHITECTURE.md#ClipSpeed.
			if (p < 0.30f || p > 0.70f) {
				continue;
			}
			progresses.push_back(p);
		}
		return progresses;
	}

	// Rolls this cycle's reversal points once the clip/duration are known — see ARCHITECTURE.md#ClipSpeed.
	void EnsureChamberReversalsRolled(RE::hkbBehaviorGraph* a_graph)
	{
		if (s_chamberReversal.rolled) {
			return;
		}
		if (!kChamberDipEnabled) {
			s_chamberReversal.rolled = true;
			return;
		}
		auto* clip = FindChamberClip(a_graph);
		if (!clip || s_chamber.duration <= 0.01f) {
			return;  // retry next tick
		}
		s_chamberReversal.rolled = true;

		auto progresses = ReadChamberInteriorAnnotationProgresses(clip, s_chamber.duration);
		if (progresses.empty()) {
			return;
		}

		const float pressure = std::clamp(Flinch::GetCombatPressure(), 0.0f, 1.0f);
		const float chance = std::lerp(kChamberReversalBaseChance, kChamberReversalMaxChance, pressure);
		s_chamberReversal.duration = std::lerp(kChamberReversalMinDuration, kChamberReversalMaxDuration, pressure);
		s_chamberReversal.speedMult = std::lerp(kChamberReversalMinSpeedMult, kChamberReversalMaxSpeedMult, pressure);

		std::uniform_real_distribution<float> chanceDist(0.0f, 1.0f);
		s_chamberReversal.points.reserve(progresses.size());
		for (float p : progresses) {
			const bool armed = chanceDist(s_dipRng) < chance;
			s_chamberReversal.points.push_back({ p, armed });
		}
	}

	// Overrides a_speed with a brief backward-playing multiplier once an armed point's trigger
	// progress is crossed. At most one reversal fires per cycle — see ARCHITECTURE.md#ClipSpeed.
	float ApplyChamberReversal(float a_speed, float a_p, float a_dt)
	{
		if (!s_chamberReversal.active && !s_chamberReversal.hasFired) {
			for (auto& pt : s_chamberReversal.points) {
				if (pt.armed && a_p >= pt.triggerProgress) {
					pt.armed = false;
					s_chamberReversal.active = true;
					s_chamberReversal.timer = 0.0f;
					s_chamberReversal.hasFired = true;
					for (auto& other : s_chamberReversal.points) {
						other.armed = false;
					}
					break;
				}
			}
		}
		if (s_chamberReversal.active) {
			s_chamberReversal.timer += a_dt;
			if (s_chamberReversal.timer >= s_chamberReversal.duration) {
				s_chamberReversal.active = false;
				return a_speed;
			}
			return s_chamberReversal.speedMult;
		}
		return a_speed;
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

	// True unless a_clip's local time is already parked at/near its own end — see ARCHITECTURE.md#ClipSpeed.
	bool IsFreshClipActivation(RE::hkbClipGenerator* a_clip)
	{
		if (!a_clip) {
			return false;
		}
		const float duration = ReadClipDuration(a_clip);
		if (duration <= 0.01f) {
			return false;
		}
		return a_clip->GetLocalTimeRaw_0x140() < duration * 0.95f;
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

	// Drives one tracked clip's find -> duration-probe -> ramp/apply -> terminate state machine for
	// a single Tick. See ARCHITECTURE.md#ClipSpeed for what each parameter captures per instance.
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
			if (a_c.lostTimer > 0.01f) {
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
		s_chamberDips = {};
		s_chamberReversal = {};
		s_chamberHasEjected = false;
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
		RollDrawDips();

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
		s_drawDips = {};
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
		RollDrawDips();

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
		s_drawDips = {};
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
		RollChamberDips();
		s_chamberReversal = ChamberReversalState{};
		// s_chamberHasEjected intentionally not reset here — see ShouldSuppressCasingEject.

		s_chamber = TrackedClip{};
		s_chamber.active = true;
	}

	void OnChamberInterrupt()
	{
		if (!s_chamber.active) {
			return;
		}
		// Ignored if the chamber clip is still actually playing — see ARCHITECTURE.md#ClipSpeed.
		auto* graph = GetPlayerActiveBehaviorGraph();
		if (graph && FindChamberClip(graph)) {
			return;
		}
		EndChamberActive(graph);
	}

	bool IsChamberActive() { return s_chamber.active; }

	bool ShouldSuppressCasingEject()
	{
		// Live probe, not s_chamber.active — see ARCHITECTURE.md#ClipSpeed.
		if (!kEnabled) {
			s_chamberHasEjected = false;
			return false;
		}
		auto* graph = GetPlayerActiveBehaviorGraph();
		auto* clip = graph ? FindChamberClip(graph) : nullptr;

		bool result;
		if (!clip) {
			result = false;
		} else if (s_chamberHasEjected) {
			result = true;
		} else {
			s_chamberHasEjected = true;
			result = false;
		}
		return result;
	}
	bool IsDrawActive() { return s_draw.active; }
	bool IsSheatheActive() { return s_sheathe.active; }

	void OnBeginReload()
	{
		if (!kEnabled) {
			return;
		}

		OnDrawInterrupt();
		OnSheatheInterrupt();
		// Doesn't touch chamber tracking — reload uses a flat penalty, not the ramp.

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
			// Restores any modified playback speed and clears tracking left over from being
			// disabled mid-cycle, so Is*Active() callers never see a stale "still active" signal.
			if (s_draw.active || s_sheathe.active || s_chamber.active || s_reload.active) {
				auto* g = GetPlayerActiveBehaviorGraph();
				RestoreAllOriginals(g);
				s_draw.active = false;
				s_sheathe.active = false;
				s_drawDips = {};
				if (s_chamber.active) {
					EndChamberActive(g);
				}
				if (s_reload.active) {
					EndReloadActive(g);
				}
			}
			return;
		}

		// Self-start detection — probes for a live clip directly instead of trusting an event; see
		// ARCHITECTURE.md#ClipSpeed. Only runs while fully idle, so it can't retrigger mid-cycle.
		auto* graph = GetPlayerActiveBehaviorGraph();
		if (!s_draw.active && !s_sheathe.active && !s_chamber.active && !s_reload.active) {
			if (!graph) {
				return;
			}
			// Skips a clip already parked at its own end — see IsFreshClipActivation.
			if (auto* eq = FindEquipClip(graph); eq && IsFreshClipActivation(eq)) {
				OnBeginDraw();
			} else if (auto* ch = FindChamberClip(graph); ch && IsFreshClipActivation(ch)) {
				OnBeginChamber();
			} else {
				return;
			}
		}

		if (!graph) {
			s_draw.active = false;
			s_sheathe.active = false;
			s_drawDips = {};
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
				/*incrementTimerAlways=*/false, 0.01f,
				FindEquipClip,
				[&](float p) {
					UpdateRampWindow(kDrawTuning);
					return ApplyDrawDips(ComputeSpeed(p, kDrawTuning), p);
				},
				[](RE::hkbBehaviorGraph* a_g) { RestoreAllOriginals(a_g); s_drawDips = {}; });
		}

		if (s_sheathe.active) {
			// Sheathe deliberately shares the draw tuning/ramp — same physical motion, opposite direction.
			TickTrackedClip(s_sheathe, graph, a_dt,
				/*incrementTimerAlways=*/false, 0.01f,
				FindSheatheClip,
				[&](float p) {
					UpdateRampWindow(kDrawTuning);
					return ApplyDrawDips(ComputeSpeed(p, kDrawTuning), p);
				},
				[](RE::hkbBehaviorGraph* a_g) { RestoreAllOriginals(a_g); s_drawDips = {}; });
		}

		if (s_chamber.active) {
			TickTrackedClip(s_chamber, graph, a_dt,
				/*incrementTimerAlways=*/true, 0.50f,
				FindChamberClip,
				[&](float p) {
					UpdateRampWindow(kChamberTuning);
					EnsureChamberReversalsRolled(graph);
					const float speed = ApplyChamberDips(ComputeSpeed(p, kChamberTuning), p);
					return ApplyChamberReversal(speed, p, a_dt);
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
					drawMult = ApplyDrawDips(ComputeSpeed(drawP, kDrawTuning), drawP);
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
					sheatheMult = ApplyDrawDips(ComputeSpeed(sheatheP, kDrawTuning), sheatheP);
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
					chamberMult = ApplyChamberDips(ComputeSpeed(chamberP, kChamberTuning), chamberP);
					// Read-only — must not call ApplyChamberReversal (mutates the shared timer).
					if (s_chamberReversal.active) {
						chamberMult = s_chamberReversal.speedMult;
					}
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

		DebugData d{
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
			.drawDipCount = s_drawDips.count,
			.chamberActive = s_chamber.active,
			.chamberFound = s_chamber.foundOnce,
			.chamberTimer = s_chamber.timer,
			.chamberDuration = s_chamber.duration,
			.chamberProgress = chamberP,
			.chamberSpeedMult = chamberMult,
			.chamberDipCount = s_chamberDips.count,
			.chamberReversalActive = s_chamberReversal.active,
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
		for (int i = 0; i < s_chamberDips.count; ++i) {
			d.chamberDipCenter[i] = s_chamberDips.dips[i].center;
			d.chamberDipWidth[i]  = s_chamberDips.dips[i].width;
			d.chamberDipDepth[i]  = s_chamberDips.dips[i].depth;
		}
		for (int i = 0; i < s_drawDips.count; ++i) {
			d.drawDipCenter[i] = s_drawDips.dips[i].center;
			d.drawDipWidth[i]  = s_drawDips.dips[i].width;
			d.drawDipDepth[i]  = s_drawDips.dips[i].depth;
		}
		d.chamberReversalPointProgress.reserve(s_chamberReversal.points.size());
		d.chamberReversalPointArmed.reserve(s_chamberReversal.points.size());
		for (const auto& pt : s_chamberReversal.points) {
			d.chamberReversalPointProgress.push_back(pt.triggerProgress);
			d.chamberReversalPointArmed.push_back(pt.armed);
		}
		return d;
	}
#endif
}
