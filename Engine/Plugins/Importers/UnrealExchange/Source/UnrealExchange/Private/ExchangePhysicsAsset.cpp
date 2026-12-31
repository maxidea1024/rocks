#include "ExchangePhysicsAsset.h"

#include <AssetRuntime/AssetDiagnosticCode.h>
#include <Collision/BodySettings.generated.h>
#include <Core/Math/Matrix4.h>
#include <UnrealExchange/ExchangePhysicsAssetSettings.h>

#include "ExchangeCollision.h"

// 교환 물리 에셋 변환이다(Docs/Design/UnrealExchange 22.2절). UE 덤프 모양은 USkeletalBodySetup·
// UPhysicsConstraintTemplate·FConstraintInstance·FConstraintProfileProperties UPROPERTY
// 그대로다(11.5절).

namespace rocks {

namespace exchange_physics_asset {

using namespace exchange_detail;

constexpr StringView PhysicsTypeNames[] = {"PhysType_Default", "PhysType_Kinematic",
                                           "PhysType_Simulated"};
constexpr StringView CollisionResponseNames[] = {"BodyCollision_Enabled", "BodyCollision_Disabled"};
constexpr StringView LinearMotionNames[] = {"LCM_Free", "LCM_Limited", "LCM_Locked"};
constexpr StringView AngularMotionNames[] = {"ACM_Free", "ACM_Limited", "ACM_Locked"};
constexpr StringView AngularDriveNames[] = {"SLERP", "TwistAndSwing"};
// 두 축이 나란한지 보는 길이다(단위 축에서 다른 축 성분을 뺀 나머지 — 약 0.06도).
constexpr double MinSecondaryAxis = 1.0e-3;
constexpr usize PairSize = 2;

constexpr uint64 RowDetail(ExchangePhysicsAssetSettingRow row) noexcept {
    return static_cast<uint64>(row);
}

// 없는 키는 그대로 두고 참, 있으면 names의 이름이어야 참이다(Value 값 = names 번호).
template <class Value, usize Count>
bool OptName(JsonValue value, const StringView (&names)[Count], Value& out) noexcept {
    if (!value.IsValid()) {
        return true;
    }

    const usize index = value.IsString() ? FindName(names, value.GetString()) : Count;
    if (index == Count) {
        return false;
    }

    out = static_cast<Value>(index);
    return true;
}

// 없는 키는 참, 있으면 객체여야 참이다.
bool OptObject(JsonValue value) noexcept {
    return !value.IsValid() || value.IsObject();
}

// UE FConstraintBaseParams다.
bool ReadSoftLimit(JsonValue value, ConstraintSoftLimit& out) noexcept {
    return OptBool(Member(value, "bSoftConstraint"), out.soft) &&
           OptNumber(Member(value, "Stiffness"), out.stiffness) &&
           OptNumber(Member(value, "Damping"), out.damping) &&
           OptNumber(Member(value, "Restitution"), out.restitution);
}

// UE FConstraintDrive다.
bool ReadDrive(JsonValue value, ConstraintDrive& out) noexcept {
    return OptObject(value) && OptNumber(Member(value, "Stiffness"), out.stiffness) &&
           OptNumber(Member(value, "Damping"), out.damping) &&
           OptNumber(Member(value, "MaxForce"), out.maxForce) &&
           OptBool(Member(value, "bEnablePositionDrive"), out.positionDrive) &&
           OptBool(Member(value, "bEnableVelocityDrive"), out.velocityDrive);
}

bool ReadLimits(JsonValue profile, ConstraintLimits& out) noexcept {
    const JsonValue linear = Member(profile, "LinearLimit");
    const JsonValue cone = Member(profile, "ConeLimit");
    const JsonValue twist = Member(profile, "TwistLimit");
    return OptObject(linear) && OptObject(cone) && OptObject(twist) &&
           OptName(Member(linear, "XMotion"), LinearMotionNames, out.linearX) &&
           OptName(Member(linear, "YMotion"), LinearMotionNames, out.linearY) &&
           OptName(Member(linear, "ZMotion"), LinearMotionNames, out.linearZ) &&
           OptNumber(Member(linear, "Limit"), out.linearLimit) &&
           ReadSoftLimit(linear, out.linearSoft) &&
           OptName(Member(cone, "Swing1Motion"), AngularMotionNames, out.swing1) &&
           OptName(Member(cone, "Swing2Motion"), AngularMotionNames, out.swing2) &&
           OptNumber(Member(cone, "Swing1LimitDegrees"), out.swing1LimitDegrees) &&
           OptNumber(Member(cone, "Swing2LimitDegrees"), out.swing2LimitDegrees) &&
           ReadSoftLimit(cone, out.swingSoft) &&
           OptName(Member(twist, "TwistMotion"), AngularMotionNames, out.twist) &&
           OptNumber(Member(twist, "TwistLimitDegrees"), out.twistLimitDegrees) &&
           ReadSoftLimit(twist, out.twistSoft);
}

// 각속도 목표는 UE도 Rocks도 초당 회전 수다(ConstraintDrives.h).
bool ReadDrives(JsonValue profile, ConstraintDrives& out) noexcept {
    const JsonValue linear = Member(profile, "LinearDrive");
    const JsonValue angular = Member(profile, "AngularDrive");
    return OptObject(linear) && OptObject(angular) &&
           OptVector(Member(linear, "PositionTarget"), out.positionTarget) &&
           OptVector(Member(linear, "VelocityTarget"), out.velocityTarget) &&
           ReadDrive(Member(linear, "XDrive"), out.linearX) &&
           ReadDrive(Member(linear, "YDrive"), out.linearY) &&
           ReadDrive(Member(linear, "ZDrive"), out.linearZ) &&
           OptBool(Member(linear, "bAccelerationMode"), out.linearAccelerationMode) &&
           ReadDrive(Member(angular, "TwistDrive"), out.twist) &&
           ReadDrive(Member(angular, "SwingDrive"), out.swing) &&
           ReadDrive(Member(angular, "SlerpDrive"), out.slerp) &&
           OptRotator(Member(angular, "OrientationTarget"), out.orientationTarget) &&
           OptVector(Member(angular, "AngularVelocityTarget"), out.angularVelocityTarget) &&
           OptName(Member(angular, "AngularDriveMode"), AngularDriveNames, out.angularMode) &&
           OptBool(Member(angular, "bAccelerationMode"), out.angularAccelerationMode);
}

// UE FConstraintProfileProperties다.
bool ReadProfileValues(JsonValue profile, ConstraintProfileValues& out) noexcept {
    return profile.IsObject() && ReadLimits(profile, out.limits) &&
           ReadDrives(profile, out.drives) &&
           OptBool(Member(profile, "bLinearBreakable"), out.breaking.linearBreakable) &&
           OptNumber(Member(profile, "LinearBreakThreshold"), out.breaking.linearThreshold) &&
           OptBool(Member(profile, "bAngularBreakable"), out.breaking.angularBreakable) &&
           OptNumber(Member(profile, "AngularBreakThreshold"), out.breaking.angularThreshold) &&
           OptBool(Member(profile, "bDisableCollision"), out.disableCollision);
}

// UE FConstraintInstance::GetRefFrame(ConstraintInstance.cpp) — X = 주축, Y = 부축, Z = 둘의
// 외적이다. 저장된 축은 반올림으로 단위·직교에서 조금 벗어나므로 다시 맞춘다(Rocks frame은 scale
// 1이다). 축을 정할 수 없으면(길이 0·나란함·비유한) 거짓이다.
bool ReadFrame(JsonValue instance, StringView positionKey, StringView primaryKey,
               StringView secondaryKey, Transform& out) noexcept {
    Vec3d primary(1.0, 0.0, 0.0);
    Vec3d secondary(0.0, 1.0, 0.0);
    if (!OptVector(Member(instance, positionKey), out.translation) ||
        !OptVector(Member(instance, primaryKey), primary) ||
        !OptVector(Member(instance, secondaryKey), secondary)) {
        return false;
    }

    const auto x = primary.TryNormalize();
    const auto side = secondary.TryNormalize();
    if (!x || !side) {
        return false;
    }

    const auto y =
        (side.Value() - x.Value() * Dot(side.Value(), x.Value())).TryNormalize(MinSecondaryAxis);
    if (!y) {
        return false;
    }

    const Vec3d z = Cross(x.Value(), y.Value());
    const auto rotation = Quatd::TryFromRotationMatrix(
        Matrix4<double>::FromRows(Vec4d(x.Value().x, x.Value().y, x.Value().z, 0.0),
                                  Vec4d(y.Value().x, y.Value().y, y.Value().z, 0.0),
                                  Vec4d(z.x, z.y, z.z, 0.0), Vec4d(0.0, 0.0, 0.0, 1.0)));
    if (!rotation) {
        return false;
    }

    out.rotation = rotation.Value();
    return true;
}

struct PhysicsAssetReader {
    ExchangeMeshContext& context;
    ExchangePhysicsAsset& out;

    Result<void> Intern(JsonValue value, Name& name, uint64 detail) noexcept {
        StringView text;
        if (!OptString(value, text)) {
            return context.Corrupt(detail);
        }

        const StringView plain = WithoutNone(text);
        if (plain.IsEmpty()) {
            name = Name{};
            return Result<void>::Success();
        }

        auto interned = context.names.TryIntern(plain);
        if (!interned) {
            return context.Fail(AssetDiagnosticCode::CorruptBundle, interned.Error(), detail);
        }

        name = interned.Value();
        return Result<void>::Success();
    }

    // first부터의 경고를 정리한다: 하위 표의 행 번호를 최상위 행 row로 바꾸고, 앞에 이미 있는 것과
    // 같은 경고는 버린다(에셋 하나에 body가 수십 개라 같은 칸이 반복된다).
    Result<void> MergeWarnings(usize first, ExchangePhysicsAssetSettingRow row) noexcept {
        Array<ExchangeSettingWarning>& warnings = context.warnings;
        usize kept = first;
        for (usize index = first; index < warnings.Size(); ++index) {
            ExchangeSettingWarning warning = warnings[index];
            if (warning.code == AssetDiagnosticCode::UnsupportedSetting) {
                warning.detail = RowDetail(row);
            }

            bool known = false;
            for (usize earlier = 0; earlier < kept && !known; ++earlier) {
                known = warnings[earlier].code == warning.code &&
                        warnings[earlier].detail == warning.detail &&
                        warnings[earlier].key == warning.key;
            }

            if (!known) {
                warnings[kept++] = warning;
            }
        }

        return warnings.TryResize(kept);
    }

    // object의 키를 rows와 대조해 경고만 낸다(값은 코드가 읽는다). 번역 거부의 detail은 number다.
    Result<void> WarnUnsupported(JsonValue object, Span<const ExchangeSettingRow> rows,
                                 uint64 number) noexcept {
        JsonDocument ignored(context.allocator);
        return Translate(object, rows, ignored, number);
    }

    Result<void> Translate(JsonValue object, Span<const ExchangeSettingRow> rows,
                           JsonDocument& translated, uint64 number) noexcept {
        auto done = context.Translate(object, rows, ExchangeClass::PhysicsAsset, translated);
        if (!done) {
            context.failure.detail = number;
        }

        return done;
    }

    // UE FBodyInstance → BodySettings다.
    Result<void> ReadInstance(JsonValue instance, BodySettings& settings, uint64 number) noexcept {
        if (!OptObject(instance)) {
            return context.Corrupt(number);
        }

        if (!instance.IsValid()) {
            return Result<void>::Success();
        }

        JsonDocument translated(context.allocator);
        if (auto done = Translate(instance, ExchangeBodyInstanceRows(), translated, number);
            !done) {
            return done;
        }

        if (auto read = context.ImportValue(translated.Root(), settings, number); !read) {
            return read;
        }

        if (!OptCollisionEnabled(Member(instance, "CollisionEnabled"), settings.collisionEnabled) ||
            !OptCollisionChannel(Member(instance, "ObjectType"), settings.objectType)) {
            return context.Corrupt(number);
        }

        if (auto read = ReadChannelResponses(context, Member(instance, "CollisionResponses"),
                                             number, settings.customResponses);
            !read) {
            return read;
        }

        AssetId material{};
        bool present = false;
        if (auto read = context.DumpReference(Member(instance, "PhysMaterialOverride"), material,
                                              present, number);
            !read) {
            return read;
        }

        return settings.physMaterialOverride.TryAssign(material, StringView());
    }

    // UE FPhysicalAnimationProfile 목록이다.
    Result<void> ReadAnimationProfiles(JsonValue items, Array<PhysicalAnimationProfile>& profiles,
                                       uint64 number) noexcept {
        if (!OptArray(items)) {
            return context.Corrupt(number);
        }

        for (usize index = 0; items.IsArray() && index < items.Size(); ++index) {
            const JsonValue item = items.At(index);
            const JsonValue data = Member(item, "PhysicalAnimationData");
            PhysicalAnimationProfile profile;
            PhysicalAnimationData& values = profile.data;
            if (!item.IsObject() || !OptObject(data) ||
                !OptBool(Member(data, "bIsLocalSimulation"), values.isLocalSimulation) ||
                !OptFloat(Member(data, "OrientationStrength"), values.orientationStrength) ||
                !OptFloat(Member(data, "AngularVelocityStrength"),
                          values.angularVelocityStrength) ||
                !OptFloat(Member(data, "PositionStrength"), values.positionStrength) ||
                !OptFloat(Member(data, "VelocityStrength"), values.velocityStrength) ||
                !OptFloat(Member(data, "MaxLinearForce"), values.maxLinearForce) ||
                !OptFloat(Member(data, "MaxAngularForce"), values.maxAngularForce)) {
                return context.Corrupt(number);
            }

            if (auto named = Intern(Member(item, "ProfileName"), profile.profileName, number);
                !named) {
                return named;
            }

            if (auto named = Intern(Member(data, "BodyName"), values.bodyName, number); !named) {
                return named;
            }

            if (auto pushed = profiles.TryPushBack(profile); !pushed) {
                return pushed;
            }
        }

        return Result<void>::Success();
    }

    // SkeletalBodySetups 원소 `{subobject, class, properties}` 하나다.
    Result<void> ReadBody(JsonValue item, uint64 number) noexcept {
        auto added = out.bodies.TryEmplaceBack(context.allocator);
        if (!added) {
            return Result<void>::Failure(added.Error());
        }

        ExchangePhysicsBody& body = *added.Value();
        const JsonValue setup = Member(item, "properties");
        if (!setup.IsObject()) {
            return context.Corrupt(number);
        }

        if (auto warned = WarnUnsupported(setup, ExchangePhysicsBodyRows(), number); !warned) {
            return warned;
        }

        if (!OptName(Member(setup, "PhysicsType"), PhysicsTypeNames, body.physicsType) ||
            !OptName(Member(setup, "CollisionReponse"), CollisionResponseNames,
                     body.collisionResponse) ||
            !OptBool(Member(setup, "bConsiderForBounds"), body.considerForBounds) ||
            !OptBool(Member(setup, "bSkipScaleFromAnimation"), body.skipScaleFromAnimation)) {
            return context.Corrupt(number);
        }

        if (auto named = Intern(Member(setup, "BoneName"), body.boneName, number); !named) {
            return named;
        }

        if (auto read = ReadCollisionShapes(context, Member(setup, "AggGeom"), number,
                                            body.geometry, body.convexes);
            !read) {
            return read;
        }

        bool present = false;
        if (auto read = context.DumpReference(Member(setup, "PhysMaterial"), body.physicalMaterial,
                                              present, number);
            !read) {
            return read;
        }

        if (auto read = ReadInstance(Member(setup, "DefaultInstance"), body.settings, number);
            !read) {
            return read;
        }

        return ReadAnimationProfiles(Member(setup, "PhysicalAnimationData"), body.profiles, number);
    }

    // 프로필 값 하나를 읽고 옮기지 않는 칸을 알린다.
    Result<void> ReadProfile(JsonValue profile, ConstraintProfileValues& values,
                             uint64 number) noexcept {
        if (!ReadProfileValues(profile, values)) {
            return context.Corrupt(number);
        }

        return WarnUnsupported(profile, ExchangeConstraintProfileRows(), number);
    }

    // ConstraintSetup 원소 하나와 그 기본 프로필(data.constraintDefaults)이다.
    Result<void> ReadConstraint(JsonValue item, JsonValue defaults, uint64 number) noexcept {
        auto added = out.constraints.TryEmplaceBack(context.allocator);
        if (!added) {
            return Result<void>::Failure(added.Error());
        }

        PhysicsAssetConstraint& constraint = *added.Value();
        const JsonValue properties = Member(item, "properties");
        const JsonValue instance = Member(properties, "DefaultInstance");
        const JsonValue handles = Member(properties, "ProfileHandles");
        if (!properties.IsObject() || !instance.IsObject() || !OptArray(handles)) {
            return context.Corrupt(number);
        }

        if (auto warned = WarnUnsupported(properties, ExchangePhysicsConstraintRows(), number);
            !warned) {
            return warned;
        }

        if (auto warned = WarnUnsupported(instance, ExchangeConstraintInstanceRows(), number);
            !warned) {
            return warned;
        }

        if (auto named = Intern(Member(instance, "JointName"), constraint.jointName, number);
            !named) {
            return named;
        }

        if (auto named = Intern(Member(instance, "ConstraintBone1"), constraint.childBone, number);
            !named) {
            return named;
        }

        if (auto named = Intern(Member(instance, "ConstraintBone2"), constraint.parentBone, number);
            !named) {
            return named;
        }

        if (!ReadFrame(instance, "Pos1", "PriAxis1", "SecAxis1", constraint.childFrame) ||
            !ReadFrame(instance, "Pos2", "PriAxis2", "SecAxis2", constraint.parentFrame) ||
            !OptBool(Member(instance, "bScaleLinearLimits"), constraint.scaleLinearLimits)) {
            return context.Corrupt(number);
        }

        if (auto read = ReadProfile(defaults, constraint.defaults, number); !read) {
            return read;
        }

        for (usize index = 0; handles.IsArray() && index < handles.Size(); ++index) {
            const JsonValue handle = handles.At(index);
            ConstraintProfile profile;
            if (auto named = Intern(Member(handle, "ProfileName"), profile.profileName, number);
                !named) {
                return named;
            }

            if (auto read =
                    ReadProfile(Member(handle, "ProfileProperties"), profile.values, number);
                !read) {
                return read;
            }

            if (auto pushed = constraint.profiles.TryPushBack(profile); !pushed) {
                return pushed;
            }
        }

        return Result<void>::Success();
    }

    // data.collisionDisabledPairs `[[first, second], …]`다(범위·순서는 ValidatePhysicsAsset이
    // 본다).
    Result<void> ReadPairs(JsonValue items) noexcept {
        if (!items.IsArray()) {
            return context.Corrupt(0);
        }

        for (usize index = 0; index < items.Size(); ++index) {
            const JsonValue item = items.At(index);
            PhysicsAssetBodyPair pair;
            if (!item.IsArray() || item.Size() != PairSize || !ReadInt32(item.At(0), pair.first) ||
                !ReadInt32(item.At(1), pair.second)) {
                return context.Corrupt(index);
            }

            if (auto pushed = out.disabledPairs.TryPushBack(pair); !pushed) {
                return pushed;
            }
        }

        return Result<void>::Success();
    }

    Result<void> Read(const ExchangeAsset& asset) noexcept {
        using enum ExchangePhysicsAssetSettingRow;
        if (auto warned = WarnUnsupported(asset.settings, ExchangePhysicsAssetSettingRows(), 0);
            !warned) {
            return warned;
        }

        const JsonValue bodies = Member(asset.settings, "SkeletalBodySetups");
        const JsonValue constraints = Member(asset.settings, "ConstraintSetup");
        const JsonValue defaults = Member(asset.data, "constraintDefaults");
        if (!bodies.IsArray()) {
            return context.Corrupt(RowDetail(SkeletalBodySetups));
        }

        if (!constraints.IsArray() || !defaults.IsArray() ||
            defaults.Size() != constraints.Size()) {
            return context.Corrupt(RowDetail(ConstraintSetup));
        }

        if (!OptBool(Member(asset.settings, "bNotForDedicatedServer"), out.notForDedicatedServer)) {
            return context.Corrupt(RowDetail(NotForDedicatedServer));
        }

        for (usize index = 0; index < bodies.Size(); ++index) {
            const usize first = context.warnings.Size();
            if (auto read = ReadBody(bodies.At(index), index); !read) {
                return read;
            }

            if (auto merged = MergeWarnings(first, SkeletalBodySetups); !merged) {
                return merged;
            }
        }

        for (usize index = 0; index < constraints.Size(); ++index) {
            const usize first = context.warnings.Size();
            if (auto read = ReadConstraint(constraints.At(index), defaults.At(index), index);
                !read) {
                return read;
            }

            if (auto merged = MergeWarnings(first, ConstraintSetup); !merged) {
                return merged;
            }
        }

        return ReadPairs(Member(asset.data, "collisionDisabledPairs"));
    }
};

} // namespace exchange_physics_asset

Result<void> ReadExchangePhysicsAsset(exchange_detail::ExchangeMeshContext& context,
                                      const ExchangeAsset& asset,
                                      ExchangePhysicsAsset& out) noexcept {
    exchange_physics_asset::PhysicsAssetReader reader{context, out};
    return reader.Read(asset);
}

} // namespace rocks
