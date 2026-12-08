// Jolt Physics Library (https://github.com/jrouwe/JoltPhysics)
// SPDX-FileCopyrightText: 2021 Jorrit Rouwe
// SPDX-License-Identifier: MIT

#pragma once

#include <Jolt/Geometry/Ellipse.h>
#include <Jolt/Physics/Constraints/ConstraintPart/RotationEulerConstraintPart.h>
#include <Jolt/Physics/Constraints/ConstraintPart/AngleConstraintPart.h>

JPH_NAMESPACE_BEGIN

/// How the swing limit behaves
enum class ESwingType : uint8
{
	Cone,						///< Swing is limited by a cone shape, note that this cone starts to deform for larger swing angles. Cone limits only support limits that are symmetric around 0.
	Pyramid,					///< Swing is limited by a pyramid shape, note that this pyramid starts to deform for larger swing angles.
};

/// Quaternion based constraint that decomposes the rotation in constraint space in swing and twist: q = q_swing * q_twist
/// where q_swing.x = 0 and where q_twist.y = q_twist.z = 0
///
/// - Rotation around the twist (x-axis) is within [inTwistMinAngle, inTwistMaxAngle].
/// - Rotation around the swing axis (y and z axis) are limited to an ellipsoid in quaternion space formed by the equation:
///
/// (q_swing.y / sin(inSwingYHalfAngle / 2))^2 + (q_swing.z / sin(inSwingZHalfAngle / 2))^2 <= 1
///
/// Which roughly corresponds to an elliptic cone shape with major axis (inSwingYHalfAngle, inSwingZHalfAngle).
///
/// In case inSwingYHalfAngle = 0, the rotation around Y will be constrained to 0 and the rotation around Z
/// will be constrained between [-inSwingZHalfAngle, inSwingZHalfAngle]. Vice versa if inSwingZHalfAngle = 0.
class SwingTwistConstraintPart
{
public:
	/// Override the swing type
	void						SetSwingType(ESwingType inSwingType)
	{
		mSwingType = inSwingType;
	}

	/// Get the swing type for this part
	ESwingType					GetSwingType() const
	{
		return mSwingType;
	}

	/// Set limits for this constraint (see description above for parameters)
	void						SetLimits(float inTwistMinAngle, float inTwistMaxAngle, float inSwingYMinAngle, float inSwingYMaxAngle, float inSwingZMinAngle, float inSwingZMaxAngle)
	{
		constexpr float cLockedAngle = DegreesToRadians(0.5f);
		constexpr float cFreeAngle = DegreesToRadians(179.5f);

		// Assume sane input
		JPH_ASSERT(inTwistMinAngle <= inTwistMaxAngle);
		JPH_ASSERT(inSwingYMinAngle <= inSwingYMaxAngle);
		JPH_ASSERT(inSwingZMinAngle <= inSwingZMaxAngle);
		JPH_ASSERT(inSwingYMinAngle >= -JPH_PI && inSwingYMaxAngle <= JPH_PI);
		JPH_ASSERT(inSwingZMinAngle >= -JPH_PI && inSwingZMaxAngle <= JPH_PI);

		// Calculate the sine and cosine of the half angles
		Vec4 half_twist = 0.5f * Vec4(inTwistMinAngle, inTwistMaxAngle, 0, 0);
		Vec4 twist_s, twist_c;
		half_twist.SinCos(twist_s, twist_c);
		Vec4 half_swing = 0.5f * Vec4(inSwingYMinAngle, inSwingYMaxAngle, inSwingZMinAngle, inSwingZMaxAngle);
		Vec4 swing_s, swing_c;
		half_swing.SinCos(swing_s, swing_c);

		// Rocks modification: store the twist limits for the soft limit spring
		mTwistMinAngle = inTwistMinAngle;
		mTwistMaxAngle = inTwistMaxAngle;

		// Store half angles for pyramid limit
		mSwingYHalfMinAngle = half_swing.GetX();
		mSwingYHalfMaxAngle = half_swing.GetY();
		mSwingZHalfMinAngle = half_swing.GetZ();
		mSwingZHalfMaxAngle = half_swing.GetW();

		// Store axis flags which are used at runtime to quickly decided which constraints to apply
		mRotationFlags = 0;
		if (inTwistMinAngle > -cLockedAngle && inTwistMaxAngle < cLockedAngle)
		{
			mRotationFlags |= TwistXLocked;
			mSinTwistHalfMinAngle = 0.0f;
			mSinTwistHalfMaxAngle = 0.0f;
			mCosTwistHalfMinAngle = 1.0f;
			mCosTwistHalfMaxAngle = 1.0f;
		}
		else if (inTwistMinAngle < -cFreeAngle && inTwistMaxAngle > cFreeAngle)
		{
			mRotationFlags |= TwistXFree;
			mSinTwistHalfMinAngle = -1.0f;
			mSinTwistHalfMaxAngle = 1.0f;
			mCosTwistHalfMinAngle = 0.0f;
			mCosTwistHalfMaxAngle = 0.0f;
		}
		else
		{
			mSinTwistHalfMinAngle = twist_s.GetX();
			mSinTwistHalfMaxAngle = twist_s.GetY();
			mCosTwistHalfMinAngle = twist_c.GetX();
			mCosTwistHalfMaxAngle = twist_c.GetY();
		}

		if (inSwingYMinAngle > -cLockedAngle && inSwingYMaxAngle < cLockedAngle)
		{
			mRotationFlags |= SwingYLocked;
			mSinSwingYHalfMinAngle = 0.0f;
			mSinSwingYHalfMaxAngle = 0.0f;
			mCosSwingYHalfMinAngle = 1.0f;
			mCosSwingYHalfMaxAngle = 1.0f;
		}
		else if (inSwingYMinAngle < -cFreeAngle && inSwingYMaxAngle > cFreeAngle)
		{
			mRotationFlags |= SwingYFree;
			mSinSwingYHalfMinAngle = -1.0f;
			mSinSwingYHalfMaxAngle = 1.0f;
			mCosSwingYHalfMinAngle = 0.0f;
			mCosSwingYHalfMaxAngle = 0.0f;
		}
		else
		{
			mSinSwingYHalfMinAngle = swing_s.GetX();
			mSinSwingYHalfMaxAngle = swing_s.GetY();
			mCosSwingYHalfMinAngle = swing_c.GetX();
			mCosSwingYHalfMaxAngle = swing_c.GetY();
			JPH_ASSERT(mSinSwingYHalfMinAngle <= mSinSwingYHalfMaxAngle);
		}

		if (inSwingZMinAngle > -cLockedAngle && inSwingZMaxAngle < cLockedAngle)
		{
			mRotationFlags |= SwingZLocked;
			mSinSwingZHalfMinAngle = 0.0f;
			mSinSwingZHalfMaxAngle = 0.0f;
			mCosSwingZHalfMinAngle = 1.0f;
			mCosSwingZHalfMaxAngle = 1.0f;
		}
		else if (inSwingZMinAngle < -cFreeAngle && inSwingZMaxAngle > cFreeAngle)
		{
			mRotationFlags |= SwingZFree;
			mSinSwingZHalfMinAngle = -1.0f;
			mSinSwingZHalfMaxAngle = 1.0f;
			mCosSwingZHalfMinAngle = 0.0f;
			mCosSwingZHalfMaxAngle = 0.0f;
		}
		else
		{
			mSinSwingZHalfMinAngle = swing_s.GetZ();
			mSinSwingZHalfMaxAngle = swing_s.GetW();
			mCosSwingZHalfMinAngle = swing_c.GetZ();
			mCosSwingZHalfMaxAngle = swing_c.GetW();
			JPH_ASSERT(mSinSwingZHalfMinAngle <= mSinSwingZHalfMaxAngle);
		}
	}

	/// Rocks modification: spring settings that turn the swing (Y and Z) and twist (X) limits into soft limits (no stiffness and no damping = hard limit, damping only = damper beyond the limit).
	/// Locked axis stay hard. Only used when CalculateConstraintProperties gets a delta time, see IsSoftLimit for springs that are too stiff for the time step.
	/// The oscillation frequency must not depend on the mass (FrequencyAndDamping or MassNormalizedStiffnessAndDamping).
	void						SetLimitsSpringSettings(const SpringSettings &inSwingSpringSettings, const SpringSettings &inTwistSpringSettings)
	{
		JPH_ASSERT(inSwingSpringSettings.mMode != ESpringMode::StiffnessAndDamping && inTwistSpringSettings.mMode != ESpringMode::StiffnessAndDamping);
		mSwingLimitsSpringSettings = inSwingSpringSettings;
		mTwistLimitsSpringSettings = inTwistSpringSettings;
	}

	/// Rocks modification: restitution of the hard (not locked, not soft) swing and twist limits and the angular velocity threshold (rad/s), see ApplyLimitsRestitution
	void						SetLimitsRestitution(float inSwingRestitution, float inTwistRestitution, float inVelocityThreshold)
	{
		JPH_ASSERT(inSwingRestitution >= 0.0f && inTwistRestitution >= 0.0f && inVelocityThreshold >= 0.0f);
		mSwingRestitution = inSwingRestitution;
		mTwistRestitution = inTwistRestitution;
		mRestitutionVelocityThreshold = inVelocityThreshold;
	}

	float						GetSwingRestitution() const									{ return mSwingRestitution; }
	float						GetTwistRestitution() const									{ return mTwistRestitution; }

	/// Rocks modification: give the active hard limit parts the target velocity -restitution * approach velocity when the bodies move beyond the limit faster than the threshold (UE joint limit restitution).
	/// Call it after CalculateConstraintProperties and before WarmStart, the velocities must include this step's gravity and forces.
	inline void					ApplyLimitsRestitution(const Body &inBody1, const Body &inBody2)
	{
		if (mSwingRestitution <= 0.0f && mTwistRestitution <= 0.0f)
			return;

		Vec3 relative_velocity = inBody2.GetAngularVelocity() - inBody1.GetAngularVelocity();
		if (mHardSwingY)
			sApplyRestitution(mSwingLimitYConstraintPart, mWorldSpaceSwingLimitYRotationAxis.Dot(relative_velocity), mSwingRestitution, mRestitutionVelocityThreshold);
		if (mHardSwingZ)
			sApplyRestitution(mSwingLimitZConstraintPart, mWorldSpaceSwingLimitZRotationAxis.Dot(relative_velocity), mSwingRestitution, mRestitutionVelocityThreshold);
		if (mHardTwist)
			sApplyRestitution(mTwistLimitConstraintPart, mWorldSpaceTwistLimitRotationAxis.Dot(relative_velocity), mTwistRestitution, mRestitutionVelocityThreshold);
	}

	/// Rocks modification: get the swing and twist limit spring settings
	const SpringSettings &		GetSwingLimitsSpringSettings() const
	{
		return mSwingLimitsSpringSettings;
	}

	const SpringSettings &		GetTwistLimitsSpringSettings() const
	{
		return mTwistLimitsSpringSettings;
	}

	/// Rocks modification: if a limit with spring inSpringSettings is soft for the time step of the last CalculateConstraintProperties call.
	/// It needs stiffness or damping and an oscillation that the time step can resolve (omega * dt < pi). A stiffer spring would oscillate faster than
	/// the step, its velocity bias then over corrects when the Gauss-Seidel iterations don't converge (e.g. coupled with a point constraint far from
	/// the center of mass) and it bounces, so it is solved as a hard limit (its static deflection, load acceleration / omega^2, is below load acceleration * dt^2 / pi^2).
	inline bool					IsSoftLimit(const SpringSettings &inSpringSettings) const
	{
		if (mDeltaTime <= 0.0f || !inSpringSettings.HasStiffnessOrDamping())
			return false;
		float omega_squared = inSpringSettings.mMode == ESpringMode::FrequencyAndDamping? Square(2.0f * JPH_PI * inSpringSettings.mFrequency) : inSpringSettings.mStiffness;
		return omega_squared * Square(mDeltaTime) < Square(JPH_PI);
	}

	/// Flags to indicate which axis got clamped by ClampSwingTwist
	static constexpr uint		cClampedTwistMin = 1 << 0;
	static constexpr uint		cClampedTwistMax = 1 << 1;
	static constexpr uint		cClampedSwingYMin = 1 << 2;
	static constexpr uint		cClampedSwingYMax = 1 << 3;
	static constexpr uint		cClampedSwingZMin = 1 << 4;
	static constexpr uint		cClampedSwingZMax = 1 << 5;

	/// Helper function to determine if we're clamped against the min or max limit
	static JPH_INLINE bool		sDistanceToMinShorter(float inDeltaMin, float inDeltaMax)
	{
		// We're outside of the limits, get actual delta to min/max range
		// Note that a swing/twist of -1 and 1 represent the same angle, so if the difference is bigger than 1, the shortest angle is the other way around (2 - difference)
		// We should actually be working with angles rather than sin(angle / 2). When the difference is small the approximation is accurate, but
		// when working with extreme values the calculation is off and e.g. when the limit is between 0 and 180 a value of approx -60 will clamp
		// to 180 rather than 0 (you'd expect anything > -90 to go to 0).
		inDeltaMin = abs(inDeltaMin);
		if (inDeltaMin > 1.0f) inDeltaMin = 2.0f - inDeltaMin;
		inDeltaMax = abs(inDeltaMax);
		if (inDeltaMax > 1.0f) inDeltaMax = 2.0f - inDeltaMax;
		return inDeltaMin < inDeltaMax;
	}

	/// Clamp twist and swing against the constraint limits, returns which parts were clamped (everything assumed in constraint space)
	inline void					ClampSwingTwist(Quat &ioSwing, Quat &ioTwist, uint &outClampedAxis) const
	{
		// Start with not clamped
		outClampedAxis = 0;

		// Check that swing and twist quaternions don't contain rotations around the wrong axis
		JPH_ASSERT(ioSwing.GetX() == 0.0f);
		JPH_ASSERT(ioTwist.GetY() == 0.0f);
		JPH_ASSERT(ioTwist.GetZ() == 0.0f);

		// Ensure quaternions have w > 0
		bool negate_swing = ioSwing.GetW() < 0.0f;
		if (negate_swing)
			ioSwing = -ioSwing;
		bool negate_twist = ioTwist.GetW() < 0.0f;
		if (negate_twist)
			ioTwist = -ioTwist;

		if (mRotationFlags & TwistXLocked)
		{
			// Twist axis is locked, clamp whenever twist is not identity
			outClampedAxis |= ioTwist.GetX() != 0.0f? (cClampedTwistMin | cClampedTwistMax) : 0;
			ioTwist = Quat::sIdentity();
		}
		else if ((mRotationFlags & TwistXFree) == 0)
		{
			// Twist axis has limit, clamp whenever out of range
			float delta_min = mSinTwistHalfMinAngle - ioTwist.GetX();
			float delta_max = ioTwist.GetX() - mSinTwistHalfMaxAngle;
			if (delta_min > 0.0f || delta_max > 0.0f)
			{
				// Pick the twist that corresponds to the smallest delta
				if (sDistanceToMinShorter(delta_min, delta_max))
				{
					ioTwist = Quat(mSinTwistHalfMinAngle, 0, 0, mCosTwistHalfMinAngle);
					outClampedAxis |= cClampedTwistMin;
				}
				else
				{
					ioTwist = Quat(mSinTwistHalfMaxAngle, 0, 0, mCosTwistHalfMaxAngle);
					outClampedAxis |= cClampedTwistMax;
				}
			}
		}

		// Clamp swing
		if (mRotationFlags & SwingYLocked)
		{
			if (mRotationFlags & SwingZLocked)
			{
				// Both swing Y and Z are disabled, no degrees of freedom in swing
				outClampedAxis |= ioSwing.GetY() != 0.0f? (cClampedSwingYMin | cClampedSwingYMax) : 0;
				outClampedAxis |= ioSwing.GetZ() != 0.0f? (cClampedSwingZMin | cClampedSwingZMax) : 0;
				ioSwing = Quat::sIdentity();
			}
			else
			{
				// Swing Y angle disabled, only 1 degree of freedom in swing
				outClampedAxis |= ioSwing.GetY() != 0.0f? (cClampedSwingYMin | cClampedSwingYMax) : 0;
				float delta_min = mSinSwingZHalfMinAngle - ioSwing.GetZ();
				float delta_max = ioSwing.GetZ() - mSinSwingZHalfMaxAngle;
				if (delta_min > 0.0f || delta_max > 0.0f)
				{
					// Pick the swing that corresponds to the smallest delta
					if (sDistanceToMinShorter(delta_min, delta_max))
					{
						ioSwing = Quat(0, 0, mSinSwingZHalfMinAngle, mCosSwingZHalfMinAngle);
						outClampedAxis |= cClampedSwingZMin;
					}
					else
					{
						ioSwing = Quat(0, 0, mSinSwingZHalfMaxAngle, mCosSwingZHalfMaxAngle);
						outClampedAxis |= cClampedSwingZMax;
					}
				}
				else if ((outClampedAxis & cClampedSwingYMin) != 0)
				{
					float z = ioSwing.GetZ();
					ioSwing = Quat(0, 0, z, Sqrt(1.0f - Square(z)));
				}
			}
		}
		else if (mRotationFlags & SwingZLocked)
		{
			// Swing Z angle disabled, only 1 degree of freedom in swing
			outClampedAxis |= ioSwing.GetZ() != 0.0f? (cClampedSwingZMin | cClampedSwingZMax) : 0;
			float delta_min = mSinSwingYHalfMinAngle - ioSwing.GetY();
			float delta_max = ioSwing.GetY() - mSinSwingYHalfMaxAngle;
			if (delta_min > 0.0f || delta_max > 0.0f)
			{
				// Pick the swing that corresponds to the smallest delta
				if (sDistanceToMinShorter(delta_min, delta_max))
				{
					ioSwing = Quat(0, mSinSwingYHalfMinAngle, 0, mCosSwingYHalfMinAngle);
					outClampedAxis |= cClampedSwingYMin;
				}
				else
				{
					ioSwing = Quat(0, mSinSwingYHalfMaxAngle, 0, mCosSwingYHalfMaxAngle);
					outClampedAxis |= cClampedSwingYMax;
				}
			}
			else if ((outClampedAxis & cClampedSwingZMin) != 0)
			{
				float y = ioSwing.GetY();
				ioSwing = Quat(0, y, 0, Sqrt(1.0f - Square(y)));
			}
		}
		else
		{
			// Two degrees of freedom
			if (mSwingType == ESwingType::Cone)
			{
				// Use ellipse to solve limits
				Ellipse ellipse(mSinSwingYHalfMaxAngle, mSinSwingZHalfMaxAngle);
				Float2 point(ioSwing.GetY(), ioSwing.GetZ());
				if (!ellipse.IsInside(point))
				{
					Float2 closest = ellipse.GetClosestPoint(point);
					ioSwing = Quat(0, closest.x, closest.y, Sqrt(max(0.0f, 1.0f - Square(closest.x) - Square(closest.y))));
					outClampedAxis |= cClampedSwingYMin | cClampedSwingYMax | cClampedSwingZMin | cClampedSwingZMax; // We're not using the flags on which side we got clamped here
				}
			}
			else
			{
				// Use pyramid to solve limits
				// The quaternion rotating by angle y around the Y axis then rotating by angle z around the Z axis is:
				// q = Quat::sRotation(Vec3::sAxisZ(), z) * Quat::sRotation(Vec3::sAxisY(), y)
				// [q.x, q.y, q.z, q.w] = [-sin(y / 2) * sin(z / 2), sin(y / 2) * cos(z / 2), cos(y / 2) * sin(z / 2), cos(y / 2) * cos(z / 2)]
				// So we can calculate y / 2 = atan2(q.y, q.w) and z / 2 = atan2(q.z, q.w)
				Vec4 half_angle = Vec4::sATan2(ioSwing.GetXYZW().Swizzle<SWIZZLE_Y, SWIZZLE_Y, SWIZZLE_Z, SWIZZLE_Z>(), ioSwing.GetXYZW().SplatW());
				Vec4 min_half_angle(mSwingYHalfMinAngle, mSwingYHalfMinAngle, mSwingZHalfMinAngle, mSwingZHalfMinAngle);
				Vec4 max_half_angle(mSwingYHalfMaxAngle, mSwingYHalfMaxAngle, mSwingZHalfMaxAngle, mSwingZHalfMaxAngle);
				Vec4 clamped_half_angle = Vec4::sMin(Vec4::sMax(half_angle, min_half_angle), max_half_angle);
				UVec4 unclamped = Vec4::sEquals(half_angle, clamped_half_angle);
				if (!unclamped.TestAllTrue())
				{
					// We now calculate the quaternion again using the formula for q above,
					// but we leave out the x component in order to not introduce twist
					Vec4 s, c;
					clamped_half_angle.SinCos(s, c);
					ioSwing = Quat(0, s.GetY() * c.GetZ(), c.GetY() * s.GetZ(), c.GetY() * c.GetZ()).Normalized();
					outClampedAxis |= cClampedSwingYMin | cClampedSwingYMax | cClampedSwingZMin | cClampedSwingZMax; // We're not using the flags on which side we got clamped here
				}
			}
		}

		// Flip sign back
		if (negate_swing)
			ioSwing = -ioSwing;
		if (negate_twist)
			ioTwist = -ioTwist;

		JPH_ASSERT(ioSwing.IsNormalized());
		JPH_ASSERT(ioTwist.IsNormalized());
	}

	/// Calculate properties used during the functions below
	/// @param inBody1 The first body that this constraint is attached to
	/// @param inBody2 The second body that this constraint is attached to
	/// @param inConstraintRotation The current rotation of the constraint in constraint space
	/// @param inConstraintToWorld Rotates from constraint space into world space
	/// @param inDeltaTime Rocks modification: time step for the soft limit springs (0 = all limits hard)
	inline void					CalculateConstraintProperties(const Body &inBody1, const Body &inBody2, QuatArg inConstraintRotation, QuatArg inConstraintToWorld, float inDeltaTime = 0.0f)
	{
		// Rocks modification: soft limits need the angle beyond the limit (C), it is positive on the clamped side because the axis is flipped at the min limit.
		// They use the motor setup because the limit setup turns a damping only spring into a hard limit.
		mDeltaTime = inDeltaTime;
		bool soft_swing = IsSoftLimit(mSwingLimitsSpringSettings);
		bool soft_twist = IsSoftLimit(mTwistLimitsSpringSettings);
		mSoftSwingY = false;
		mSoftSwingZ = false;
		mSoftTwist = false;
		mHardSwingY = false;
		mHardSwingZ = false;
		mHardTwist = false;

		// Decompose into swing and twist
		Quat q_swing, q_twist;
		inConstraintRotation.GetSwingTwist(q_swing, q_twist);

		// Clamp against joint limits
		Quat q_clamped_swing = q_swing, q_clamped_twist = q_twist;
		uint clamped_axis;
		ClampSwingTwist(q_clamped_swing, q_clamped_twist, clamped_axis);

		if (mRotationFlags & SwingYLocked)
		{
			Quat twist_to_world = inConstraintToWorld * q_swing;
			mWorldSpaceSwingLimitYRotationAxis = twist_to_world.RotateAxisY();
			mWorldSpaceSwingLimitZRotationAxis = twist_to_world.RotateAxisZ();

			if (mRotationFlags & SwingZLocked)
			{
				// Swing fully locked
				mSwingLimitYConstraintPart.CalculateConstraintProperties(inBody1, inBody2, mWorldSpaceSwingLimitYRotationAxis);
				mSwingLimitZConstraintPart.CalculateConstraintProperties(inBody1, inBody2, mWorldSpaceSwingLimitZRotationAxis);
			}
			else
			{
				// Swing only locked around Y
				mSwingLimitYConstraintPart.CalculateConstraintProperties(inBody1, inBody2, mWorldSpaceSwingLimitYRotationAxis);
				if ((clamped_axis & (cClampedSwingZMin | cClampedSwingZMax)) != 0)
				{
					bool min_side = (clamped_axis & cClampedSwingZMin) != 0;
					if (min_side)
						mWorldSpaceSwingLimitZRotationAxis = -mWorldSpaceSwingLimitZRotationAxis; // Flip axis if hitting min limit because the impulse limit is going to be between [-FLT_MAX, 0]
					mSoftSwingZ = soft_swing;
					if (soft_swing) // Rocks modification: soft limit
						mSwingLimitZConstraintPart.CalculateConstraintPropertiesWithSettingsForMotor(inDeltaTime, inBody1, inBody2, mWorldSpaceSwingLimitZRotationAxis, 0.0f, sSwingAngleBeyondLimit(q_swing, q_swing.GetZ(), mSwingZHalfMinAngle, mSwingZHalfMaxAngle, min_side), mSwingLimitsSpringSettings);
					else
					{
						mSwingLimitZConstraintPart.CalculateConstraintProperties(inBody1, inBody2, mWorldSpaceSwingLimitZRotationAxis);
						mHardSwingZ = mSwingLimitZConstraintPart.IsActive(); // Rocks modification: restitution
					}
				}
				else
					mSwingLimitZConstraintPart.Deactivate();
			}
		}
		else if (mRotationFlags & SwingZLocked)
		{
			// Swing only locked around Z
			Quat twist_to_world = inConstraintToWorld * q_swing;
			mWorldSpaceSwingLimitYRotationAxis = twist_to_world.RotateAxisY();
			mWorldSpaceSwingLimitZRotationAxis = twist_to_world.RotateAxisZ();

			if ((clamped_axis & (cClampedSwingYMin | cClampedSwingYMax)) != 0)
			{
				bool min_side = (clamped_axis & cClampedSwingYMin) != 0;
				if (min_side)
					mWorldSpaceSwingLimitYRotationAxis = -mWorldSpaceSwingLimitYRotationAxis; // Flip axis if hitting min limit because the impulse limit is going to be between [-FLT_MAX, 0]
				mSoftSwingY = soft_swing;
				if (soft_swing) // Rocks modification: soft limit
					mSwingLimitYConstraintPart.CalculateConstraintPropertiesWithSettingsForMotor(inDeltaTime, inBody1, inBody2, mWorldSpaceSwingLimitYRotationAxis, 0.0f, sSwingAngleBeyondLimit(q_swing, q_swing.GetY(), mSwingYHalfMinAngle, mSwingYHalfMaxAngle, min_side), mSwingLimitsSpringSettings);
				else
				{
					mSwingLimitYConstraintPart.CalculateConstraintProperties(inBody1, inBody2, mWorldSpaceSwingLimitYRotationAxis);
					mHardSwingY = mSwingLimitYConstraintPart.IsActive(); // Rocks modification: restitution
				}
			}
			else
				mSwingLimitYConstraintPart.Deactivate();
			mSwingLimitZConstraintPart.CalculateConstraintProperties(inBody1, inBody2, mWorldSpaceSwingLimitZRotationAxis);
		}
		else if ((mRotationFlags & SwingYZFree) != SwingYZFree)
		{
			// Swing has limits around Y and Z
			if ((clamped_axis & (cClampedSwingYMin | cClampedSwingYMax | cClampedSwingZMin | cClampedSwingZMax)) != 0)
			{
				// Calculate axis of rotation from clamped swing to swing
				Vec3 current = (inConstraintToWorld * q_swing).RotateAxisX();
				Vec3 desired = (inConstraintToWorld * q_clamped_swing).RotateAxisX();
				mWorldSpaceSwingLimitYRotationAxis = desired.Cross(current);
				float len = mWorldSpaceSwingLimitYRotationAxis.Length();
				if (len != 0.0f)
				{
					mWorldSpaceSwingLimitYRotationAxis /= len;
					mSoftSwingY = soft_swing;
					if (soft_swing) // Rocks modification: soft limit, C is the angle between the clamped and the current twist axis
						mSwingLimitYConstraintPart.CalculateConstraintPropertiesWithSettingsForMotor(inDeltaTime, inBody1, inBody2, mWorldSpaceSwingLimitYRotationAxis, 0.0f, ATan2(len, desired.Dot(current)), mSwingLimitsSpringSettings);
					else
					{
						mSwingLimitYConstraintPart.CalculateConstraintProperties(inBody1, inBody2, mWorldSpaceSwingLimitYRotationAxis);
						mHardSwingY = mSwingLimitYConstraintPart.IsActive(); // Rocks modification: restitution
					}
				}
				else
					mSwingLimitYConstraintPart.Deactivate();
			}
			else
				mSwingLimitYConstraintPart.Deactivate();
			mSwingLimitZConstraintPart.Deactivate();
		}
		else
		{
			// No swing limits
			mSwingLimitYConstraintPart.Deactivate();
			mSwingLimitZConstraintPart.Deactivate();
		}

		if (mRotationFlags & TwistXLocked)
		{
			// Twist locked, always activate constraint
			mWorldSpaceTwistLimitRotationAxis = (inConstraintToWorld * q_swing).RotateAxisX();
			mTwistLimitConstraintPart.CalculateConstraintProperties(inBody1, inBody2, mWorldSpaceTwistLimitRotationAxis);
		}
		else if ((mRotationFlags & TwistXFree) == 0)
		{
			// Twist has limits
			if ((clamped_axis & (cClampedTwistMin | cClampedTwistMax)) != 0)
			{
				mWorldSpaceTwistLimitRotationAxis = (inConstraintToWorld * q_swing).RotateAxisX();
				bool min_side = (clamped_axis & cClampedTwistMin) != 0;
				if (min_side)
					mWorldSpaceTwistLimitRotationAxis = -mWorldSpaceTwistLimitRotationAxis; // Flip axis if hitting min limit because the impulse limit is going to be between [-FLT_MAX, 0]
				mSoftTwist = soft_twist;
				if (soft_twist) // Rocks modification: soft limit
				{
					Quat twist = q_twist.GetW() < 0.0f? -q_twist : q_twist;
					float angle = 2.0f * ATan2(twist.GetX(), twist.GetW());
					float beyond = CenterAngleAroundZero(min_side? mTwistMinAngle - angle : angle - mTwistMaxAngle);
					mTwistLimitConstraintPart.CalculateConstraintPropertiesWithSettingsForMotor(inDeltaTime, inBody1, inBody2, mWorldSpaceTwistLimitRotationAxis, 0.0f, beyond, mTwistLimitsSpringSettings);
				}
				else
				{
					mTwistLimitConstraintPart.CalculateConstraintProperties(inBody1, inBody2, mWorldSpaceTwistLimitRotationAxis);
					mHardTwist = mTwistLimitConstraintPart.IsActive(); // Rocks modification: restitution
				}
			}
			else
				mTwistLimitConstraintPart.Deactivate();
		}
		else
		{
			// No twist limits
			mTwistLimitConstraintPart.Deactivate();
		}
	}

	/// Deactivate this constraint
	void						Deactivate()
	{
		mSwingLimitYConstraintPart.Deactivate();
		mSwingLimitZConstraintPart.Deactivate();
		mTwistLimitConstraintPart.Deactivate();
	}

	/// Check if constraint is active
	inline bool					IsActive() const
	{
		return mSwingLimitYConstraintPart.IsActive() || mSwingLimitZConstraintPart.IsActive() || mTwistLimitConstraintPart.IsActive();
	}

	/// Must be called from the WarmStartVelocityConstraint call to apply the previous frame's impulses
	inline void					WarmStart(Body &ioBody1, Body &ioBody2, float inWarmStartImpulseRatio)
	{
		mSwingLimitYConstraintPart.WarmStart(ioBody1, ioBody2, inWarmStartImpulseRatio);
		mSwingLimitZConstraintPart.WarmStart(ioBody1, ioBody2, inWarmStartImpulseRatio);
		mTwistLimitConstraintPart.WarmStart(ioBody1, ioBody2, inWarmStartImpulseRatio);
	}

	/// Iteratively update the velocity constraint. Makes sure d/dt C(...) = 0, where C is the constraint equation.
	inline bool					SolveVelocityConstraint(Body &ioBody1, Body &ioBody2)
	{
		bool impulse = false;

		// Rocks modification: a soft limit can also pull while it is beyond the limit (spring and damper both ways, like the UE soft limit that doesn't clamp its lambda)

		// Solve swing constraint
		if (mSwingLimitYConstraintPart.IsActive())
			impulse |= mSwingLimitYConstraintPart.SolveVelocityConstraint(ioBody1, ioBody2, mWorldSpaceSwingLimitYRotationAxis, -FLT_MAX, mSoftSwingY || mSinSwingYHalfMinAngle == mSinSwingYHalfMaxAngle? FLT_MAX : 0.0f);

		if (mSwingLimitZConstraintPart.IsActive())
			impulse |= mSwingLimitZConstraintPart.SolveVelocityConstraint(ioBody1, ioBody2, mWorldSpaceSwingLimitZRotationAxis, -FLT_MAX, mSoftSwingZ || mSinSwingZHalfMinAngle == mSinSwingZHalfMaxAngle? FLT_MAX : 0.0f);

		// Solve twist constraint
		if (mTwistLimitConstraintPart.IsActive())
			impulse |= mTwistLimitConstraintPart.SolveVelocityConstraint(ioBody1, ioBody2, mWorldSpaceTwistLimitRotationAxis, -FLT_MAX, mSoftTwist || mSinTwistHalfMinAngle == mSinTwistHalfMaxAngle? FLT_MAX : 0.0f);

		return impulse;
	}

	/// Iteratively update the position constraint. Makes sure C(...) = 0.
	/// @param ioBody1 The first body that this constraint is attached to
	/// @param ioBody2 The second body that this constraint is attached to
	/// @param inConstraintRotation The current rotation of the constraint in constraint space
	/// @param inConstraintToBody1 , inConstraintToBody2 Rotates from constraint space to body 1/2 space
	/// @param inBaumgarte Baumgarte constant (fraction of the error to correct)
	inline bool					SolvePositionConstraint(Body &ioBody1, Body &ioBody2, QuatArg inConstraintRotation, QuatArg inConstraintToBody1, QuatArg inConstraintToBody2, float inBaumgarte) const
	{
		Quat q_swing, q_twist;
		inConstraintRotation.GetSwingTwist(q_swing, q_twist);

		uint clamped_axis;
		Quat q_unclamped_swing = q_swing, q_unclamped_twist = q_twist;
		ClampSwingTwist(q_swing, q_twist, clamped_axis);

		// Rocks modification: soft limits are handled by their spring in the velocity step, don't correct them here
		KeepSoftLimitAxis(q_unclamped_swing, q_unclamped_twist, q_swing, q_twist, clamped_axis);

		// Solve rotation violations
		if (clamped_axis != 0)
		{
			RotationEulerConstraintPart part;
			Quat inv_initial_orientation = inConstraintToBody2 * (inConstraintToBody1 * q_swing * q_twist).Conjugated();
			part.CalculateConstraintProperties(ioBody1, Mat44::sRotation(ioBody1.GetRotation()), ioBody2, Mat44::sRotation(ioBody2.GetRotation()));
			return part.SolvePositionConstraint(ioBody1, ioBody2, inv_initial_orientation, inBaumgarte);
		}

		return false;
	}

	/// Rocks modification: target velocity -restitution * approach velocity for a hard limit part (the axis points beyond the limit, so a positive J v moves further beyond)
	static inline void			sApplyRestitution(AngleConstraintPart &ioPart, float inApproachVelocity, float inRestitution, float inVelocityThreshold)
	{
		if (inRestitution > 0.0f && inApproachVelocity > inVelocityThreshold)
			ioPart.SetVelocityBias(inRestitution * inApproachVelocity);
	}

	/// Rocks modification: angle (radians) by which a single axis swing is beyond its limit on the clamped side (inHalfAngleComponent is the y or z component of inSwing)
	static JPH_INLINE float		sSwingAngleBeyondLimit(QuatArg inSwing, float inHalfAngleComponent, float inHalfMinAngle, float inHalfMaxAngle, bool inMinSide)
	{
		// The quaternion is a rotation around a single axis, so half the angle is atan2(component, w) (with w > 0)
		float half_angle = inSwing.GetW() < 0.0f? ATan2(-inHalfAngleComponent, -inSwing.GetW()) : ATan2(inHalfAngleComponent, inSwing.GetW());
		return CenterAngleAroundZero(2.0f * (inMinSide? inHalfMinAngle - half_angle : half_angle - inHalfMaxAngle));
	}

	/// Rocks modification: undo the clamping of ClampSwingTwist for axis that have a soft limit (locked axis stay clamped)
	inline void					KeepSoftLimitAxis(QuatArg inSwing, QuatArg inTwist, Quat &ioClampedSwing, Quat &ioClampedTwist, uint &ioClampedAxis) const
	{
		constexpr uint clamped_twist = cClampedTwistMin | cClampedTwistMax;
		constexpr uint clamped_swing_y = cClampedSwingYMin | cClampedSwingYMax;
		constexpr uint clamped_swing_z = cClampedSwingZMin | cClampedSwingZMax;

		if (IsSoftLimit(mTwistLimitsSpringSettings) && (mRotationFlags & TwistXLocked) == 0 && (ioClampedAxis & clamped_twist) != 0)
		{
			ioClampedTwist = inTwist;
			ioClampedAxis &= ~clamped_twist;
		}

		if (!IsSoftLimit(mSwingLimitsSpringSettings))
			return;

		Quat swing = inSwing.GetW() < 0.0f? -inSwing : inSwing;
		if ((mRotationFlags & (SwingYLocked | SwingZLocked)) == 0)
		{
			// Both swing axis limited or free
			if ((ioClampedAxis & (clamped_swing_y | clamped_swing_z)) != 0)
			{
				ioClampedSwing = inSwing;
				ioClampedAxis &= ~(clamped_swing_y | clamped_swing_z);
			}
		}
		else if ((mRotationFlags & SwingZLocked) == 0 && (ioClampedAxis & clamped_swing_z) != 0)
		{
			// Y locked: keep the soft Z swing, Y stays clamped at 0
			float z = swing.GetZ();
			ioClampedSwing = Quat(0, 0, z, Sqrt(max(0.0f, 1.0f - Square(z))));
			ioClampedAxis &= ~clamped_swing_z;
		}
		else if ((mRotationFlags & SwingYLocked) == 0 && (ioClampedAxis & clamped_swing_y) != 0)
		{
			// Z locked: keep the soft Y swing, Z stays clamped at 0
			float y = swing.GetY();
			ioClampedSwing = Quat(0, y, 0, Sqrt(max(0.0f, 1.0f - Square(y))));
			ioClampedAxis &= ~clamped_swing_y;
		}
	}

	/// Return lagrange multiplier for swing
	inline float				GetTotalSwingYLambda() const
	{
		return mSwingLimitYConstraintPart.GetTotalLambda();
	}

	inline float				GetTotalSwingZLambda() const
	{
		return mSwingLimitZConstraintPart.GetTotalLambda();
	}

	/// Return lagrange multiplier for twist
	inline float				GetTotalTwistLambda() const
	{
		return mTwistLimitConstraintPart.GetTotalLambda();
	}

	/// Rocks modification: world space angular impulse applied to body 2 during the last physics update (sum of the active swing and twist limit parts, body 1 receives the opposite)
	inline Vec3					GetTotalWorldSpaceImpulse() const
	{
		Vec3 impulse = Vec3::sZero();
		if (mSwingLimitYConstraintPart.IsActive())
			impulse += mSwingLimitYConstraintPart.GetTotalLambda() * mWorldSpaceSwingLimitYRotationAxis;
		if (mSwingLimitZConstraintPart.IsActive())
			impulse += mSwingLimitZConstraintPart.GetTotalLambda() * mWorldSpaceSwingLimitZRotationAxis;
		if (mTwistLimitConstraintPart.IsActive())
			impulse += mTwistLimitConstraintPart.GetTotalLambda() * mWorldSpaceTwistLimitRotationAxis;
		return impulse;
	}

	/// Save state of this constraint part
	void						SaveState(StateRecorder &inStream) const
	{
		mSwingLimitYConstraintPart.SaveState(inStream);
		mSwingLimitZConstraintPart.SaveState(inStream);
		mTwistLimitConstraintPart.SaveState(inStream);
	}

	/// Restore state of this constraint part
	void						RestoreState(StateRecorder &inStream)
	{
		mSwingLimitYConstraintPart.RestoreState(inStream);
		mSwingLimitZConstraintPart.RestoreState(inStream);
		mTwistLimitConstraintPart.RestoreState(inStream);
	}

private:
	// CONFIGURATION PROPERTIES FOLLOW

	enum ERotationFlags
	{
		/// Indicates that axis is completely locked (cannot rotate around this axis)
		TwistXLocked			= 1 << 0,
		SwingYLocked			= 1 << 1,
		SwingZLocked			= 1 << 2,

		/// Indicates that axis is completely free (can rotate around without limits)
		TwistXFree				= 1 << 3,
		SwingYFree				= 1 << 4,
		SwingZFree				= 1 << 5,
		SwingYZFree				= SwingYFree | SwingZFree
	};

	uint8						mRotationFlags;

	// Constants
	ESwingType					mSwingType = ESwingType::Cone;
	float						mSinTwistHalfMinAngle;
	float						mSinTwistHalfMaxAngle;
	float						mCosTwistHalfMinAngle;
	float						mCosTwistHalfMaxAngle;
	float						mSwingYHalfMinAngle;
	float						mSwingYHalfMaxAngle;
	float						mSwingZHalfMinAngle;
	float						mSwingZHalfMaxAngle;
	float						mSinSwingYHalfMinAngle;
	float						mSinSwingYHalfMaxAngle;
	float						mSinSwingZHalfMinAngle;
	float						mSinSwingZHalfMaxAngle;
	float						mCosSwingYHalfMinAngle;
	float						mCosSwingYHalfMaxAngle;
	float						mCosSwingZHalfMinAngle;
	float						mCosSwingZHalfMaxAngle;

	// Rocks modification: twist limits and the soft limit springs
	float						mTwistMinAngle = 0.0f;
	float						mTwistMaxAngle = 0.0f;
	SpringSettings				mSwingLimitsSpringSettings;
	SpringSettings				mTwistLimitsSpringSettings;

	// Rocks modification: restitution of the hard limits and the angular velocity threshold (rad/s)
	float						mSwingRestitution = 0.0f;
	float						mTwistRestitution = 0.0f;
	float						mRestitutionVelocityThreshold = 0.0f;

	// RUN TIME PROPERTIES FOLLOW

	/// Rocks modification: time step of the last CalculateConstraintProperties call (0 = hard limits) and which limit parts are soft this step
	float						mDeltaTime = 0.0f;
	bool						mSoftSwingY = false;
	bool						mSoftSwingZ = false;
	bool						mSoftTwist = false;

	/// Rocks modification: which limit parts are active hard limits (not locked, not soft) this step, they can bounce
	bool						mHardSwingY = false;
	bool						mHardSwingZ = false;
	bool						mHardTwist = false;

	/// Rotation axis for the angle constraint parts
	Vec3						mWorldSpaceSwingLimitYRotationAxis;
	Vec3						mWorldSpaceSwingLimitZRotationAxis;
	Vec3						mWorldSpaceTwistLimitRotationAxis;

	/// The constraint parts
	AngleConstraintPart			mSwingLimitYConstraintPart;
	AngleConstraintPart			mSwingLimitZConstraintPart;
	AngleConstraintPart			mTwistLimitConstraintPart;
};

JPH_NAMESPACE_END
