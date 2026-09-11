#pragma once

namespace WaterRaise
{
    inline bool kEnabled = true;

    // Game units of clearance kept above the water surface. See ARCHITECTURE.md#WaterRaise.
    inline constexpr float kMuzzleClearanceTarget = 15.0f;

    inline constexpr float kRaiseZFullPoseRange = 10.0f; // raiseZ (units) at which the pose factor reaches 1.0

    inline constexpr float kRaiseRollAngleDeg  = -20.0f;
    inline constexpr float kRaisePitchAngleDeg = 0.0f;
    inline constexpr float kRaiseYawAngleDeg   = 0.0f;
    inline constexpr float kRaiseTranslateX   = 0.0f;
    inline constexpr float kRaiseTranslateY   = 2.0f;

    inline constexpr float kSpringK        = 80.0f; // shared by both spring channels — see ARCHITECTURE.md#WaterRaise
    inline constexpr float kDampingRatio   = 1.2f;

    inline constexpr float kLevelFactorGain = 0.05f; // [0,1] factor gained per game-unit of muzzle deficit

    inline constexpr float kInputBlockThreshold = 0.02f; // see ARCHITECTURE.md#WaterRaise

    void Install();
    void Tick(float dt);
    void Reset();

    void GetNodeContribution(RE::NiPoint3& outTranslate, RE::NiMatrix3& outRotate);

    bool IsActive();

    // Raw trigger, independent of spring catch-up (IsActive() lags this). ProximityLower reads
    // this every Tick() to suppress its own raycast hits.
    bool IsMuzzleUnderClearance();

    float GetRaiseFactor();

    // Active look-down counter-rotation magnitude (rad), isolated from the raise-pose tilt.
    float GetLevelCorrectionRad();

    // Used by InputBlockHooks to gate ADS, unlike Sprint blocking which uses GetRaiseFactor().
    float GetRaiseZ();

    float GetInputBlockThreshold();

#ifdef GUNSAREHEAVY_OVERLAY
	struct DebugData
	{
		float raiseFactor = 0.f;

		float raiseZ = 0.f;
		float raiseZVelocity = 0.f;
		float zTarget = 0.f;

		bool  haveMuzzle = false;
		bool  haveWater = false;
		float muzzleWorldZ = 0.f;
		float waterHeightGame = 0.f;
		float clearance = 0.f;

		bool  haveNode = false;
		float nodeWorldZ = 0.f;
		float nodeClearance = 0.f;
		float nodeMuzzleHorizDist = 0.f;

		float stiffnessK = 0.f;
		float dampingC = 0.f;

		float levelFactor         = 0.f;
		float levelFactorVelocity = 0.f;
		float levelFactorTarget   = 0.f;

		float maxRollAngle  = 0.f;
		float maxPitchAngle = 0.f;
		float maxYawAngle   = 0.f;
		float maxTranslateX = 0.f;
		float maxTranslateY = 0.f;

		float downPitch  = 0.f;
	};

	DebugData GetDebugData();
#endif
}
