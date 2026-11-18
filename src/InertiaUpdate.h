#pragma once

namespace InertiaUpdate
{
	// One spring state per tunable event category, independently configurable.
	enum class SpringType
	{
		kADS, kADS_Rot,
		kRecoil_Rot, kRecoil_Trans, // Trans: automatic fire only
		kStance, kStance_Rot,
		kFlinch_Rot, kFlinch_Trans,
		kExplosion_Rot, kExplosion_Trans
	};

	struct SpringParams
	{
		float stiffness{ 75.0f };
		float dampingMult{ 1.1f };  // zeta: >1.0 over-damped, <1.0 bouncy
		float maxOffset{ 50.0f };
		float maxSpeed{ 250.0f };
	};

	void Install();
	void SetSpringParams(SpringType type, const SpringParams& params);
	SpringParams GetSpringParams(SpringType type);
	void ApplyImpulse(float x, float y, float z, SpringType type);

	// a_transDelta/a_rotDelta must already have every non-stance contributor removed — see
	// CameraHooks.cpp's stance-component-isolation block.
	void UpdateStanceFollower(const RE::NiPoint3& a_transDelta, const RE::NiPoint3& a_rotDelta, float a_dt, RE::NiPoint3& a_outTrans, RE::NiPoint3& a_outRot);
	void ResetStanceFollower();

	// Direct-assignment — SprintTransition owns the easing, no integration needed here.
	void SetSprintOffset(const RE::NiPoint3& a_transOffset, const RE::NiPoint3& a_rotOffset);
	void ResetSprintFollower();
	void GetSprintRotation(RE::NiMatrix3& a_out); // caller conjugates into the camera world frame
	void GetSprintFollowerState(RE::NiPoint3& a_transOffset, RE::NiPoint3& a_rotOffset,
		RE::NiPoint3& a_transVel, RE::NiPoint3& a_rotVel);

	// Same direct-assignment contract as SetSprintOffset — ReloadADSHold owns the easing.
	void SetReloadHoldOffset(const RE::NiPoint3& a_transOffset, const RE::NiPoint3& a_rotOffset);
	void ResetReloadHoldFollower();
	void GetReloadHoldRotation(RE::NiMatrix3& a_out);
	void GetReloadHoldFollowerState(RE::NiPoint3& a_transOffset, RE::NiPoint3& a_rotOffset,
		RE::NiPoint3& a_transVel, RE::NiPoint3& a_rotVel);

	// a_rotate carries only the legacy camera-local rotation sources (StrafeRoll's legacy share,
	// RelaxedLower, ADS smoother) — everything else is in GetOrbitedRotation. See ARCHITECTURE.md#InertiaUpdate.
	void GetProceduralTransform(RE::NiPoint3& a_translate, RE::NiMatrix3& a_rotate);

	// Combined rotation from every system that orbits the real Weapon node instead of composing
	// camera-local. See ARCHITECTURE.md#InertiaUpdate for full membership/exclusions.
	void GetOrbitedRotation(RE::NiMatrix3& a_rotate);

	void AccumulateAnimationDelta(const RE::NiPoint3& a_transDelta, const RE::NiPoint3& a_rotDelta, SpringType a_type);
	void ResetSpring();
	void ResetWeaponSprings(); // preserves the stance spring

	// Thread-safe: queues a full reset of every mod system (springs, followers, pose baselines, shot cache), run on the
	// next game-thread frame. Tunables are untouched. Backs the Miscellaneous menu's reset button.
	void RequestFullReset();

	// Compose via MathUtils::ComposeWorldAimAngles — do not decompose into two scalars and add
	// onto world xAngle/zAngle directly (breaks down near vertical pitch).
	void GetTotalDeviationMatrix(RE::NiMatrix3& outRotate);

	void SetPipboyActive(bool active);
	bool IsPipboyActive();

	// Output kill-switch (0 = zeroed, 1 = passthrough) — see ARCHITECTURE.md#InertiaUpdate for
	// everything besides SetPipboyActive that drives it.
	float GetPipboyFader();

	void GetADSSpringOffset(RE::NiPoint3& outTrans, RE::NiPoint3& outRot);

	// WeaponDrift's cached Tick() contribution — never call Tick() again just to read this.
	void GetWeaponDriftContribution(RE::NiPoint3& outTrans, RE::NiMatrix3& outRot);

	// kFlinch_Trans/Rot only. outRot re-expressed as (roll, pitch, yaw) to match
	// CameraHooks::GetBarrelPoseDeviation's convention.
	void GetFlinchContribution(RE::NiPoint3& outTrans, RE::NiPoint3& outRot);

	// Same shape, for the separate Explosion channels (kExplosion_Trans/Rot).
	void GetFlinchExplosionContribution(RE::NiPoint3& outTrans, RE::NiPoint3& outRot);

	// Hands ReloadADSHold's exit-residual hold off to the ADS follower — see ARCHITECTURE.md#InertiaUpdate.
	void SeedADSFollower(const RE::NiPoint3& a_transOffset, const RE::NiPoint3& a_rotOffset);

	// Effective K-scale for the kADS channel, exposed so ADS-synchronized effects (e.g.
	// FovSmoothing) can settle on the same timeline without duplicating the formula.
	float GetADSKScale();

#ifdef GUNSAREHEAVY_OVERLAY
	struct SpringDebugState
	{
		RE::NiPoint3 offset{ 0.f, 0.f, 0.f };
		RE::NiPoint3 velocity{ 0.f, 0.f, 0.f };
		float stiffness = 0.f;
		float dampingMult = 0.f;
		float maxOffset = 0.f;
	};

	struct SpringScaleData
	{
		float kScale = 1.0f;
		float weightMult = 1.0f;
		float statMult = 1.0f;
		float fatigueMult = 1.0f;
		float condMult = 1.0f;
		float moveMult = 1.0f;
		float crouchMult = 1.0f;
		float paMult = 1.0f;
		float combatPressureMult = 1.0f;
	};

	struct DebugData
	{
		SpringDebugState adsTrans;
		SpringDebugState adsRot;
		SpringDebugState stanceTrans;
		SpringDebugState stanceRot;
		SpringDebugState recoilRot;
		SpringDebugState recoilTrans;

		SpringScaleData adsScale;
		SpringScaleData stanceScale;
		SpringScaleData recoilScale;
		SpringScaleData flinchScale;
		SpringScaleData explosionScale;
	};

	DebugData GetDebugData();
	void GetSpringState(SpringType type, RE::NiPoint3& outOffset, RE::NiPoint3& outVelocity, SpringParams& outParams);
#endif
}
