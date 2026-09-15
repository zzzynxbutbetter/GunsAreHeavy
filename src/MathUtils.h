#pragma once

#include <algorithm>
#include <cmath>

// _PenaltyFrac/_BonusFrac classify by gameplay outcome, not formula sign. See ARCHITECTURE.md#MathUtils.

namespace MathUtils
{
	template<typename F>
	inline void ExecuteSubsteps(float a_dt, F&& a_func) noexcept
	{
		constexpr float kMaxSubstep = 1.f / 60.f;
		const int numSteps = std::clamp(static_cast<int>(std::ceil(a_dt / kMaxSubstep)), 1, 4);
		const float stepDt = a_dt / static_cast<float>(numSteps);
		for (int i = 0; i < numSteps; ++i) {
			a_func(stepDt);
		}
	}

	static constexpr float PI = 3.14159265358979323846f;

	static constexpr float DEG_TO_RAD = PI / 180.0f;
	static constexpr float RAD_TO_DEG = 180.0f / PI;

	inline constexpr float DegToRad(float deg) noexcept { return deg * DEG_TO_RAD; }
	inline constexpr float RadToDeg(float rad) noexcept { return rad * RAD_TO_DEG; }

	// C = 2 * ratio * sqrt(k). ratio == 1 critically damped, > 1 over-damped, < 1 bouncy.
	inline float CriticalDamping(float k, float ratio) noexcept
	{
		return 2.0f * ratio * std::sqrt(k);
	}

	// Shared scalar critically-damped spring step. See ARCHITECTURE.md#MathUtils.
	inline void StepSpring(float target, float& pos, float& vel, float k, float c, float stepDt) noexcept
	{
		const float accel = k * (target - pos) - c * vel;
		vel += accel * stepDt;
		pos += vel * stepDt;
	}

	// Shared 3-axis spring, split velocity/position so callers can clamp between steps.
	// See ARCHITECTURE.md#MathUtils.
	inline void SpringVelocityStep(const RE::NiPoint3& offset, RE::NiPoint3& velocity, float k, float c, float stepDt, float dragCoeff = 0.0f) noexcept
	{
		float ax = -k * offset.x - c * velocity.x;
		float ay = -k * offset.y - c * velocity.y;
		float az = -k * offset.z - c * velocity.z;

		if (dragCoeff > 0.0f) {
			ax -= dragCoeff * velocity.x * std::abs(velocity.x);
			ay -= dragCoeff * velocity.y * std::abs(velocity.y);
			az -= dragCoeff * velocity.z * std::abs(velocity.z);
		}

		velocity.x += ax * stepDt;
		velocity.y += ay * stepDt;
		velocity.z += az * stepDt;
	}

	// Call after clamping velocity from SpringVelocityStep.
	inline void SpringPositionStep(RE::NiPoint3& offset, const RE::NiPoint3& velocity, float stepDt) noexcept
	{
		offset.x += velocity.x * stepDt;
		offset.y += velocity.y * stepDt;
		offset.z += velocity.z * stepDt;
	}

	inline RE::NiMatrix3 GetCameraRotationMatrix(float roll, float pitch, float yaw) noexcept
	{
		const float cx = std::cos(roll), sx = std::sin(roll);
		const float cy = std::cos(yaw),  sy = std::sin(yaw);
		const float cz = std::cos(pitch),   sz = std::sin(pitch);

		RE::NiMatrix3 m;
		// R = Rz(pitch) * Rx(roll) * Ry(yaw)
		m.entry[0].pt[0] = cz * cy - sz * sx * sy;
		m.entry[0].pt[1] = -sz * cx;
		m.entry[0].pt[2] = cz * sy + sz * sx * cy;

		m.entry[1].pt[0] = sz * cy + cz * sx * sy;
		m.entry[1].pt[1] = cz * cx;
		m.entry[1].pt[2] = sz * sy - cz * sx * cy;

		m.entry[2].pt[0] = -cx * sy;
		m.entry[2].pt[1] = sx;
		m.entry[2].pt[2] = cx * cy;
		return m;
	}

	inline void GetEulerAngles(const RE::NiMatrix3& m, float& roll, float& pitch, float& yaw) noexcept
	{
		// Decompose matrix R = Rz(pitch) * Rx(roll) * Ry(yaw)
		// m21 = sin(roll)
		roll = std::asin(std::clamp(m.entry[2].pt[1], -1.0f, 1.0f));

		if (std::abs(m.entry[2].pt[1]) < 0.99999f) {
			// m01 = -sz * cx,  m11 = cz * cx
			pitch = std::atan2(-m.entry[0].pt[1], m.entry[1].pt[1]);
			// m20 = -cx * sy,  m22 = cx * cy
			yaw = std::atan2(-m.entry[2].pt[0], m.entry[2].pt[2]);
		}
		else {
			// Gimbal lock
			pitch = 0.f;
			yaw = std::atan2(m.entry[0].pt[2], m.entry[0].pt[0]);
		}
	}

	// NiMatrix3 has no operator* — multiply manually (row-major, 3×3, pt[3] is padding).
	inline RE::NiMatrix3 MatMul(const RE::NiMatrix3& a, const RE::NiMatrix3& b) noexcept
	{
		RE::NiMatrix3 c;
		for (int i = 0; i < 3; ++i)
			for (int j = 0; j < 3; ++j)
				c.entry[i].pt[j] =
					a.entry[i].pt[0] * b.entry[0].pt[j] +
					a.entry[i].pt[1] * b.entry[1].pt[j] +
					a.entry[i].pt[2] * b.entry[2].pt[j];
		return c;
	}

	inline RE::NiMatrix3 MatTranspose(const RE::NiMatrix3& a) noexcept
	{
		RE::NiMatrix3 c;
		for (int i = 0; i < 3; ++i)
			for (int j = 0; j < 3; ++j)
				c.entry[i].pt[j] = a.entry[j].pt[i];
		return c;
	}

	inline RE::NiPoint3 MatVecMul(const RE::NiMatrix3& a, const RE::NiPoint3& v) noexcept
	{
		return {
			a.entry[0].pt[0] * v.x + a.entry[0].pt[1] * v.y + a.entry[0].pt[2] * v.z,
			a.entry[1].pt[0] * v.x + a.entry[1].pt[1] * v.y + a.entry[1].pt[2] * v.z,
			a.entry[2].pt[0] * v.x + a.entry[2].pt[1] * v.y + a.entry[2].pt[2] * v.z
		};
	}

	inline RE::NiPoint3 VecMatMul(const RE::NiPoint3& v, const RE::NiMatrix3& a) noexcept
	{
		return {
			v.x * a.entry[0].pt[0] + v.y * a.entry[1].pt[0] + v.z * a.entry[2].pt[0],
			v.x * a.entry[0].pt[1] + v.y * a.entry[1].pt[1] + v.z * a.entry[2].pt[1],
			v.x * a.entry[0].pt[2] + v.y * a.entry[1].pt[2] + v.z * a.entry[2].pt[2]
		};
	}

	inline float Dot(const RE::NiPoint3& a, const RE::NiPoint3& b) noexcept
	{
		return a.x * b.x + a.y * b.y + a.z * b.z;
	}

	// localDeviation: node convention X=Fwd/Y=Up/Z=Right (GetCameraRotationMatrix's output).
	// baseXAngle/baseZAngle: Bethesda convention (pitch/elevation, yaw/azimuth). Do not replace this
	// with a naive decomposed-angle add near vertical pitch — see ARCHITECTURE.md#MathUtils.
	inline void ComposeWorldAimAngles(float baseXAngle, float baseZAngle, const RE::NiMatrix3& localDeviation,
		float& outXAngle, float& outZAngle) noexcept
	{
		const float cx = std::cos(baseXAngle), sx = std::sin(baseXAngle);
		const float cz = std::cos(baseZAngle), sz = std::sin(baseZAngle);

		// Camera's local axes in world coords; no roll term (matches the engine's actor-angle convention).
		const RE::NiPoint3 fwd0{ sz * cx, cz * cx, -sx };
		const RE::NiPoint3 right0{ cz, -sz, 0.f };
		const RE::NiPoint3 up0{ sz * sx, cz * sx, cx };

		const RE::NiPoint3 barrelLocal = MatVecMul(localDeviation, RE::NiPoint3{ 1.f, 0.f, 0.f });

		const RE::NiPoint3 barrelWorld{
			barrelLocal.x * fwd0.x + barrelLocal.y * up0.x + barrelLocal.z * right0.x,
			barrelLocal.x * fwd0.y + barrelLocal.y * up0.y + barrelLocal.z * right0.y,
			barrelLocal.x * fwd0.z + barrelLocal.y * up0.z + barrelLocal.z * right0.z
		};

		const float horiz = std::sqrt(barrelWorld.x * barrelWorld.x + barrelWorld.y * barrelWorld.y);
		outXAngle = std::atan2(-barrelWorld.z, horiz);
		outZAngle = std::atan2(barrelWorld.x, barrelWorld.y);
	}

	inline float DistSq(const RE::NiPoint3& a, const RE::NiPoint3& b) noexcept
	{
		float dx = a.x - b.x;
		float dy = a.y - b.y;
		float dz = a.z - b.z;
		return dx * dx + dy * dy + dz * dz;
	}

	inline float LenSq(const RE::NiPoint3& v) noexcept
	{
		return v.x * v.x + v.y * v.y + v.z * v.z;
	}

	inline RE::NiPoint3 ClampLen(const RE::NiPoint3& v, float maxLen) noexcept
	{
		const float lsq = LenSq(v);
		if (lsq <= maxLen * maxLen || lsq == 0.f)
			return v;
		const float inv = maxLen / std::sqrt(lsq);
		return { v.x * inv, v.y * inv, v.z * inv };
	}

	inline float NormalizeAngle(float a) noexcept
	{
		while (a > PI) a -= 2.0f * PI;
		while (a < -PI) a += 2.0f * PI;
		return a;
	}

	inline RE::NiPoint3 GetAngleDelta(const RE::NiPoint3& a_current, const RE::NiPoint3& a_old) noexcept
	{
		return {
			NormalizeAngle(a_current.x - a_old.x),
			NormalizeAngle(a_current.y - a_old.y),
			NormalizeAngle(a_current.z - a_old.z)
		};
	}

	inline float Lerp(float a, float b, float t) noexcept
	{
		return a + t * (b - a);
	}

	inline float InverseLerp(float a, float b, float v) noexcept
	{
		return (std::abs(b - a) < 1e-6f) ? 0.0f : std::clamp((v - a) / (b - a), 0.0f, 1.0f);
	}

	inline float SmoothStep01(float x) noexcept
	{
		x = std::clamp(x, 0.0f, 1.0f);
		return x * x * (3.0f - 2.0f * x);
	}

	// Perlin's "smootherstep" — zero 1st AND 2nd derivative at both endpoints (SmoothStep01 only
	// zeroes the 1st). Use when the eased segment stitches onto a flat plateau on either side —
	// SmoothStep01 still leaves a visible curvature kink there.
	inline float SmootherStep01(float x) noexcept
	{
		x = std::clamp(x, 0.0f, 1.0f);
		return x * x * x * (x * (x * 6.0f - 15.0f) + 10.0f);
	}

	// result = max(floor, 1.0f - frac * x); deliberately linear, not hyperbolic.
	inline float LinearPenaltyKMult(float x, float a_penaltyFracAtX1, float a_floor = 0.10f) noexcept
	{
		return (std::max)(a_floor, 1.0f - a_penaltyFracAtX1 * x);
	}

	// Shared contextual spring-K multiplier shapes — see ARCHITECTURE.md#MathUtils.
	inline float PenaltyMult(float a_frac, float a_x) noexcept { return 1.0f - a_frac * a_x; }
	inline float BonusMult(float a_frac, float a_x) noexcept { return 1.0f + a_frac * a_x; }
	inline float ConditionalBonusMult(bool a_cond, float a_frac) noexcept { return a_cond ? (1.0f + a_frac) : 1.0f; }

	// Delta rotation + Euler angles from a_startRelRotMatrix, and the axis-reordered cumulative
	// translation deviation from a_startRelPos. See ARCHITECTURE.md#MathUtils.
	struct PoseReprojection
	{
		RE::NiMatrix3 relRot;
		RE::NiPoint3  relRotEuler;
		RE::NiPoint3  transDev;
	};

	inline PoseReprojection ReprojectRelativePose(const RE::NiPoint3& a_startRelPos, const RE::NiMatrix3& a_startRelRotMatrix,
		const RE::NiPoint3& a_relPosScreen, const RE::NiMatrix3& a_relRotMatrix) noexcept
	{
		PoseReprojection out{};
		out.relRot = MatMul(MatTranspose(a_startRelRotMatrix), a_relRotMatrix);
		GetEulerAngles(out.relRot, out.relRotEuler.x, out.relRotEuler.y, out.relRotEuler.z);

		const RE::NiPoint3 initialRelPosGame = { a_startRelPos.y, a_startRelPos.z, a_startRelPos.x };
		const RE::NiPoint3 relPosScreenGame  = { a_relPosScreen.y, a_relPosScreen.z, a_relPosScreen.x };
		const RE::NiPoint3 projected = VecMatMul(initialRelPosGame, out.relRot);
		const RE::NiPoint3 transDevGame = { relPosScreenGame.x - projected.x, relPosScreenGame.y - projected.y, relPosScreenGame.z - projected.z };
		out.transDev = { transDevGame.z, transDevGame.x, transDevGame.y };
		return out;
	}

	// Resolves this plugin's own light (ESL) or full FormID from a local ID. Returns 0 if
	// a_espFilename isn't in the load order. See ARCHITECTURE.md#MathUtils.
	inline std::uint32_t ResolveModFormID(const char* a_espFilename, std::uint32_t a_localID) noexcept
	{
		auto* dh = RE::TESDataHandler::GetSingleton();
		if (!dh) return 0;

		RE::TESFile* foundFile = nullptr;
		bool isSmall = false;

		// Iterate through smallFiles first (for ESL-flagged ESPs)
		for (auto* file : dh->compiledFileCollection.smallFiles) {
			if (file && _stricmp(file->GetFilename().data(), a_espFilename) == 0) {
				foundFile = file;
				isSmall = true;
				break;
			}
		}

		// Fallback to standard files if not found in smallFiles
		if (!foundFile) {
			for (auto* file : dh->compiledFileCollection.files) {
				if (file && _stricmp(file->GetFilename().data(), a_espFilename) == 0) {
					foundFile = file;
					isSmall = false;
					break;
				}
			}
		}

		if (!foundFile) return 0;

		if (isSmall) {
			const auto compileIndex = std::uint32_t(foundFile->GetSmallFileCompileIndex()) << 12;
			return 0xFE000000 | compileIndex | a_localID;
		}
		const auto compileIndex = std::uint32_t(foundFile->GetCompileIndex()) << 24;
		return compileIndex | a_localID;
	}

	// |value - lastValue| / dt, updated each tick. See ARCHITECTURE.md#FidgetSound.
	struct NumericVelocityTracker
	{
		float lastValue = 0.f;

		float Update(float value, float dt) noexcept
		{
			const float speed = dt > 1e-5f ? std::fabs(value - lastValue) / dt : 0.f;
			lastValue = value;
			return speed;
		}

		void Reset(float value = 0.f) noexcept { lastValue = value; }
	};

	// Orbits a camera around a world-space pivot so a fixed world point spins about itself instead
	// of arcing across the screen. Full derivation: ARCHITECTURE.md#MathUtils.
	// LOAD-BEARING: rotDelta is untransposed for the rotation term but transposed for the position
	// term — intentional, not a bug; do not "fix" this to match without re-reading the derivation.
	// camRot must be the engine's world.rotate (WORLD->LOCAL via MatVecMul), not a self-built matrix.
	inline void OrbitAroundPivot(const RE::NiPoint3& camPos, const RE::NiMatrix3& camRot,
		const RE::NiMatrix3& rotDelta, const RE::NiPoint3& pivot,
		RE::NiPoint3& outCamPos, RE::NiMatrix3& outCamRot) noexcept
	{
		outCamRot = MatMul(rotDelta, camRot);

		const RE::NiPoint3 rel = { camPos.x - pivot.x, camPos.y - pivot.y, camPos.z - pivot.z };
		const RE::NiPoint3 relLocal        = MatVecMul(camRot, rel);    // world -> local (engine convention)
		const RE::NiPoint3 rotatedRelLocal = MatVecMul(MatTranspose(rotDelta), relLocal);
		const RE::NiPoint3 rotatedRelWorld = MatVecMul(MatTranspose(camRot), rotatedRelLocal); // local -> world
		outCamPos = { pivot.x + rotatedRelWorld.x, pivot.y + rotatedRelWorld.y, pivot.z + rotatedRelWorld.z };
	}
}

namespace RE
{
	inline NiPoint3 operator+(const NiPoint3& a, const NiPoint3& b) noexcept { return { a.x + b.x, a.y + b.y, a.z + b.z }; }
	inline NiPoint3 operator-(const NiPoint3& a, const NiPoint3& b) noexcept { return { a.x - b.x, a.y - b.y, a.z - b.z }; }
	inline NiPoint3 operator*(const NiPoint3& a, float b) noexcept { return { a.x * b, a.y * b, a.z * b }; }
}
