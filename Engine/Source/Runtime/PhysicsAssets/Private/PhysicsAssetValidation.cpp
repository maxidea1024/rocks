#include <Collision/ConstraintValidation.h>
#include <Core/Math/MathUtility.h>
#include <PhysicsAssets/PhysicsAsset/PhysicsAssetValidation.h>

// physics asset 검증이다(Docs/Design/PhysicsModule 9.3절).
namespace rocks {

namespace {

Result<void> Fail(PhysicsAssetDiagnostic* failure, PhysicsAssetIssue issue, usize index,
                  uint32 related = PhysicsAssetNoIndex,
                  ErrorCode error = ErrorCode::CorruptData) noexcept {
    if (failure != nullptr) {
        PhysicsAssetDiagnostic value;
        value.error = error;
        value.issue = issue;
        value.index = static_cast<uint32>(index);
        value.related = related;
        *failure = value;
    }

    return Result<void>::Failure(error);
}

bool IsNonNegativeFinite(float value) noexcept {
    return math::IsFinite(value) && value >= 0.0f;
}

bool IsValidAnimationData(const PhysicalAnimationData& data) noexcept {
    return IsNonNegativeFinite(data.orientationStrength) &&
           IsNonNegativeFinite(data.angularVelocityStrength) &&
           IsNonNegativeFinite(data.positionStrength) &&
           IsNonNegativeFinite(data.velocityStrength) && IsNonNegativeFinite(data.maxLinearForce) &&
           IsNonNegativeFinite(data.maxAngularForce);
}

bool IsValidProfileValues(const ConstraintProfileValues& values) noexcept {
    return IsValidConstraintLimits(values.limits) && IsValidConstraintDrives(values.drives) &&
           IsValidConstraintBreakSettings(values.breaking);
}

// 형상 검증 실패를 진단에 옮긴다. 값·bulk 위반은 손상(CorruptData)이고 할당 실패만 그대로다.
Result<void> FailGeometry(PhysicsAssetDiagnostic* failure, usize body,
                          const CollisionDiagnostic& collision, ErrorCode error) noexcept {
    const ErrorCode code = error == ErrorCode::OutOfMemory ? error : ErrorCode::CorruptData;
    if (failure != nullptr) {
        PhysicsAssetDiagnostic value;
        value.error = code;
        value.issue = PhysicsAssetIssue::BodyGeometry;
        value.index = static_cast<uint32>(body);
        value.collision = collision;
        *failure = value;
    }

    return Result<void>::Failure(code);
}

Result<void> ValidateBodies(const PhysicsAsset& asset, const Package& package, Allocator& scratch,
                            PhysicsAssetDiagnostic* failure) noexcept {
    if (asset.bodies.Size() > PhysicsAssetMaxBodies) {
        return Fail(failure, PhysicsAssetIssue::TooManyBodies, PhysicsAssetNoIndex);
    }

    for (usize index = 0; index < asset.bodies.Size(); ++index) {
        const PhysicsAssetBody& body = asset.bodies[index];
        if (body.boneName.IsNone()) {
            return Fail(failure, PhysicsAssetIssue::EmptyBoneName, index);
        }

        for (usize earlier = 0; earlier < index; ++earlier) {
            if (asset.bodies[earlier].boneName == body.boneName) {
                return Fail(failure, PhysicsAssetIssue::DuplicateBone, index,
                            static_cast<uint32>(earlier));
            }
        }

        const bool typeKnown = body.physicsType == BodyPhysicsType::Default ||
                               body.physicsType == BodyPhysicsType::Kinematic ||
                               body.physicsType == BodyPhysicsType::Simulated;
        const bool responseKnown = body.collisionResponse == BodyCollisionResponse::Enabled ||
                                   body.collisionResponse == BodyCollisionResponse::Disabled;
        if (!typeKnown || !responseKnown) {
            return Fail(failure, PhysicsAssetIssue::BodyEnumValue, index);
        }

        CollisionDiagnostic collision;
        if (auto valid = ValidateSimpleCollision(body.geometry, &collision); !valid) {
            return FailGeometry(failure, index, collision, valid.Error());
        }

        if (auto bulk = ValidateSimpleCollisionBulk(body.geometry, package, scratch, &collision);
            !bulk) {
            return FailGeometry(failure, index, collision, bulk.Error());
        }

        // 쿠킹 hull은 형식이 있을 때 convex마다 하나, 없으면 비었다(9.9.3절 PH9e4).
        const usize cooked = body.cookedConvexes.Size();
        const usize expected = asset.HasCookedCollision() ? body.geometry.convexes.Size() : 0;
        if (cooked != expected) {
            return Fail(failure, PhysicsAssetIssue::CookedCollision, index);
        }

        const Array<PhysicalAnimationProfile>& profiles = body.physicalAnimationProfiles;
        for (usize profile = 0; profile < profiles.Size(); ++profile) {
            if (!IsValidAnimationData(profiles[profile].data)) {
                return Fail(failure, PhysicsAssetIssue::AnimationValue, index,
                            static_cast<uint32>(profile));
            }

            for (usize earlier = 0; earlier < profile; ++earlier) {
                if (profiles[earlier].profileName == profiles[profile].profileName) {
                    return Fail(failure, PhysicsAssetIssue::DuplicateBodyProfile, index,
                                static_cast<uint32>(profile));
                }
            }
        }
    }

    return Result<void>::Success();
}

Result<void> ValidateConstraints(const PhysicsAsset& asset,
                                 PhysicsAssetDiagnostic* failure) noexcept {
    if (asset.constraints.Size() > PhysicsAssetMaxConstraints) {
        return Fail(failure, PhysicsAssetIssue::TooManyConstraints, PhysicsAssetNoIndex);
    }

    for (usize index = 0; index < asset.constraints.Size(); ++index) {
        const PhysicsAssetConstraint& constraint = asset.constraints[index];
        if (constraint.jointName.IsNone()) {
            return Fail(failure, PhysicsAssetIssue::EmptyJointName, index);
        }

        if (constraint.childBone.IsNone() || constraint.parentBone.IsNone()) {
            return Fail(failure, PhysicsAssetIssue::EmptyConstraintBone, index);
        }

        for (usize earlier = 0; earlier < index; ++earlier) {
            if (asset.constraints[earlier].jointName == constraint.jointName) {
                return Fail(failure, PhysicsAssetIssue::DuplicateJoint, index,
                            static_cast<uint32>(earlier));
            }
        }

        if (!IsValidConstraintFrame(constraint.childFrame) ||
            !IsValidConstraintFrame(constraint.parentFrame)) {
            return Fail(failure, PhysicsAssetIssue::ConstraintFrame, index);
        }

        if (!IsValidProfileValues(constraint.defaults)) {
            return Fail(failure, PhysicsAssetIssue::ConstraintValue, index);
        }

        const Array<ConstraintProfile>& profiles = constraint.profiles;
        for (usize profile = 0; profile < profiles.Size(); ++profile) {
            if (!IsValidProfileValues(profiles[profile].values)) {
                return Fail(failure, PhysicsAssetIssue::ConstraintValue, index,
                            static_cast<uint32>(profile));
            }

            for (usize earlier = 0; earlier < profile; ++earlier) {
                if (profiles[earlier].profileName == profiles[profile].profileName) {
                    return Fail(failure, PhysicsAssetIssue::DuplicateConstraintProfile, index,
                                static_cast<uint32>(profile));
                }
            }
        }
    }

    return Result<void>::Success();
}

Result<void> ValidatePairs(const PhysicsAsset& asset, PhysicsAssetDiagnostic* failure) noexcept {
    const int32 bodies = static_cast<int32>(asset.bodies.Size());
    const Array<PhysicsAssetBodyPair>& pairs = asset.collisionDisabledPairs;
    for (usize index = 0; index < pairs.Size(); ++index) {
        const PhysicsAssetBodyPair& pair = pairs[index];
        if (pair.first < 0 || pair.first >= pair.second || pair.second >= bodies) {
            return Fail(failure, PhysicsAssetIssue::PairRange, index);
        }

        if (index > 0) {
            const PhysicsAssetBodyPair& previous = pairs[index - 1];
            const bool ascending = previous.first < pair.first ||
                                   (previous.first == pair.first && previous.second < pair.second);
            if (!ascending) {
                return Fail(failure, PhysicsAssetIssue::PairOrder, index,
                            static_cast<uint32>(index - 1));
            }
        }
    }

    return Result<void>::Success();
}

} // namespace

const char* PhysicsAssetIssueName(PhysicsAssetIssue issue) noexcept {
    switch (issue) {
    case PhysicsAssetIssue::None:
        return "None";
    case PhysicsAssetIssue::TooManyBodies:
        return "TooManyBodies";
    case PhysicsAssetIssue::EmptyBoneName:
        return "EmptyBoneName";
    case PhysicsAssetIssue::DuplicateBone:
        return "DuplicateBone";
    case PhysicsAssetIssue::BodyEnumValue:
        return "BodyEnumValue";
    case PhysicsAssetIssue::BodyGeometry:
        return "BodyGeometry";
    case PhysicsAssetIssue::AnimationValue:
        return "AnimationValue";
    case PhysicsAssetIssue::DuplicateBodyProfile:
        return "DuplicateBodyProfile";
    case PhysicsAssetIssue::TooManyConstraints:
        return "TooManyConstraints";
    case PhysicsAssetIssue::EmptyJointName:
        return "EmptyJointName";
    case PhysicsAssetIssue::EmptyConstraintBone:
        return "EmptyConstraintBone";
    case PhysicsAssetIssue::DuplicateJoint:
        return "DuplicateJoint";
    case PhysicsAssetIssue::ConstraintFrame:
        return "ConstraintFrame";
    case PhysicsAssetIssue::ConstraintValue:
        return "ConstraintValue";
    case PhysicsAssetIssue::DuplicateConstraintProfile:
        return "DuplicateConstraintProfile";
    case PhysicsAssetIssue::PairRange:
        return "PairRange";
    case PhysicsAssetIssue::PairOrder:
        return "PairOrder";
    case PhysicsAssetIssue::CookedCollision:
        return "CookedCollision";
    }

    return "Unknown";
}

Result<void> ValidatePhysicsAsset(const PhysicsAsset& asset, const Package& package,
                                  Allocator& scratch, PhysicsAssetDiagnostic* failure) noexcept {
    if (auto bodies = ValidateBodies(asset, package, scratch, failure); !bodies) {
        return bodies;
    }

    if (auto constraints = ValidateConstraints(asset, failure); !constraints) {
        return constraints;
    }

    return ValidatePairs(asset, failure);
}

} // namespace rocks
