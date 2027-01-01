#include "ExchangeMeshTestSupport.h"
#include "ExchangePhysicsAssetTestSupport.h"

#include "../Private/ExchangePhysicsAsset.h"

#include <AssetRuntime/AssetDiagnosticCode.h>
#include <Core/Memory/SystemAllocator.h>
#include <TestSupport/NFailAllocator.h>
#include <UnrealExchange/ExchangePhysicsAssetSettings.h>
#include <stdio.h>

// 교환 물리 에셋 → 값 변환 시험이다(Docs/Design/UnrealExchange 22.4절): body(종류·응답·형상·
// BodySettings·physical animation 프로필), constraint(이름·frame 되맞춤·한계·drive·끊김·프로필),
// 충돌 끔 쌍, 옮기지 않는 칸의 경고(하위 객체의 칸은 최상위 행으로, 같은 칸은 한 번), 형식 거부의
// detail, 할당 실패.
using namespace rocks;
using namespace rocks::exchange_test;
namespace exchange_physics_asset_tests_file {

namespace {

constexpr StringView GoldenPhysicsPath =
    "/Game/RxGoldenCloth/SK_GoldenCloth/SkeletalMeshes/SK_GoldenCloth_PhysicsAsset."
    "SK_GoldenCloth_PhysicsAsset";
constexpr double HalfRoot = 0.70710678118654752;

// 덤프 하나를 바꿔 읽은 결과다.
struct Attempt {
    explicit Attempt(Allocator& allocator) noexcept
        : document(allocator), warnings(allocator), values(allocator) {
    }

    JsonDocument document;
    Array<ExchangeSettingWarning> warnings;
    ExchangePhysicsAsset values;
    ExchangeMeshFailure failure;
    ErrorCode error = ErrorCode::InvalidArgument;
};

// PhysicsAssetDump에 edits를 더해 out에 읽는다(문서를 못 만들면 거짓).
bool Run(MeshEnv& env, Allocator& allocator, Span<const JsonEdit> edits, Attempt& out,
         const OrderedMap<String, AssetId>* references = nullptr) noexcept {
    JsonDocument base(allocator);
    StringBuilder<> text(allocator);
    if (!base.Parse(PhysicsAssetDump).Succeeded() || !ToText(base.Root(), edits, allocator, text) ||
        !out.document.Parse(text.View()).Succeeded()) {
        return false;
    }

    ExchangeAsset asset(allocator);
    asset.exchangeClass = ExchangeClass::PhysicsAsset;
    asset.settings = out.document.Root().Find("settings");
    asset.data = out.document.Root().Find("data");
    exchange_detail::ExchangeMeshContext context{out.failure, allocator, env.objects, env.access,
                                                 references,  env.names, out.warnings};
    auto read = ReadExchangePhysicsAsset(context, asset, out.values);
    out.error = read ? ErrorCode::None : read.Error();
    return true;
}

usize CountWarnings(const Attempt& attempt, ExchangePhysicsAssetSettingRow row,
                    StringView key) noexcept {
    usize count = 0;
    for (const ExchangeSettingWarning& warning : attempt.warnings) {
        count += warning.code == AssetDiagnosticCode::UnsupportedSetting &&
                         warning.detail == static_cast<uint64>(row) && warning.key == key
                     ? 1
                     : 0;
    }

    return count;
}

bool IsNamed(MeshEnv& env, Name name, StringView text) noexcept {
    auto interned = env.names.TryIntern(text);
    return interned && interned.Value() == name;
}

bool NearVector(const Vec3d& left, double x, double y, double z) noexcept {
    return Near(left.x, x) && Near(left.y, y) && Near(left.z, z);
}

} // namespace

// 모든 칸의 값이 그대로 옮겨지고, 버리는 에디터 값은 경고하지 않는다.
TEST(UnrealExchange_PhysicsAssetValues) {
    SystemAllocator allocator;
    {
        MeshEnv env(allocator);
        REQUIRE(env.registered);
        OrderedMap<String, AssetId> references(allocator);
        const AssetId materialId{Guid{0x77, 1}};
        String path(allocator);
        REQUIRE(path.TryAssign(PhysicsAssetDumpMaterial));
        REQUIRE(references.Insert(Move(path), materialId));
        Attempt attempt(allocator);
        REQUIRE(Run(env, allocator, {}, attempt, &references));
        REQUIRE(attempt.error == ErrorCode::None);
        for (const ExchangeSettingWarning& warning : attempt.warnings) {
            printf("    warning detail %llu key %.*s\n",
                   static_cast<unsigned long long>(warning.detail),
                   static_cast<int>(warning.key.ByteCount()), warning.key.Data());
        }

        CHECK(attempt.warnings.IsEmpty());
        const ExchangePhysicsAsset& values = attempt.values;
        CHECK(values.notForDedicatedServer);
        REQUIRE(values.bodies.Size() == 2 && values.constraints.Size() == 1 &&
                values.disabledPairs.Size() == 1);
        CHECK(values.disabledPairs[0].first == 0 && values.disabledPairs[0].second == 1);

        const ExchangePhysicsBody& root = values.bodies[0];
        CHECK(
            IsNamed(env, root.boneName, "Root") && root.physicsType == BodyPhysicsType::Kinematic &&
            root.collisionResponse == BodyCollisionResponse::Disabled && !root.considerForBounds &&
            root.skipScaleFromAnimation && root.physicalMaterial == materialId);
        REQUIRE(root.geometry.spheres.Size() == 1 && root.geometry.capsules.Size() == 1 &&
                root.geometry.convexes.Size() == 1 && root.convexes.Size() == 1);
        CHECK(Near(root.geometry.spheres[0].radius, 5.0) &&
              IsNamed(env, root.geometry.spheres[0].name, "Ball") &&
              Near(root.geometry.capsules[0].length, 10.0) &&
              root.convexes[0].vertices.Size() == 4 && root.convexes[0].indices.Size() == 12);
        const BodySettings& settings = root.settings;
        CHECK(settings.positionIterations == 12 && settings.dofMode == DofMode::SixDOF &&
              settings.continuousCollision && settings.lockXTranslation &&
              !settings.lockYTranslation && settings.overrideMass &&
              Near(settings.massInKgOverride, 25.0) && Near(settings.linearDamping, 0.25) &&
              NearVector(settings.centerOfMassOffset, 1.0, 2.0, 3.0) && !settings.enableGravity &&
              settings.gyroscopicTorque &&
              NearVector(settings.customDofPlaneNormal, 0.0, 0.0, 1.0));
        CHECK(settings.walkableSlope.behavior == WalkableSlopeBehavior::Increase &&
              Near(settings.walkableSlope.angleDegrees, 30.0));
        CHECK(settings.objectType == CollisionChannel::PhysicsBody &&
              settings.collisionEnabled == CollisionEnabled::PhysicsOnly &&
              settings.customResponses.Size() == 1 &&
              settings.physMaterialOverride.asset == materialId);
        REQUIRE(root.profiles.Size() == 1);
        CHECK(IsNamed(env, root.profiles[0].profileName, "Follow") &&
              root.profiles[0].data.bodyName.IsNone() && !root.profiles[0].data.isLocalSimulation &&
              Near(root.profiles[0].data.orientationStrength, 100.0) &&
              Near(root.profiles[0].data.maxAngularForce, 50.0));

        // 없는 칸은 기본값이다.
        const ExchangePhysicsBody& tip = values.bodies[1];
        CHECK(IsNamed(env, tip.boneName, "Tip") && tip.physicsType == BodyPhysicsType::Default &&
              tip.collisionResponse == BodyCollisionResponse::Enabled && tip.considerForBounds &&
              !tip.skipScaleFromAnimation && tip.physicalMaterial.IsNull() &&
              tip.profiles.IsEmpty() && tip.geometry.boxes.Size() == 1);
    }

    CHECK(allocator.Stats().liveAllocations == 0);
}

// constraint 값이다. 축은 단위·직교로 되맞춘다(UE GetRefFrame — X = 주축, Y = 부축).
TEST(UnrealExchange_PhysicsAssetConstraint) {
    SystemAllocator allocator;
    {
        MeshEnv env(allocator);
        REQUIRE(env.registered);
        Attempt attempt(allocator);
        REQUIRE(Run(env, allocator, {}, attempt));
        REQUIRE(attempt.error == ErrorCode::None && attempt.values.constraints.Size() == 1);
        // 참조 표가 없으면 재질을 비운다.
        CHECK(attempt.values.bodies[0].physicalMaterial.IsNull() &&
              attempt.values.bodies[0].settings.physMaterialOverride.IsNull());
        const PhysicsAssetConstraint& constraint = attempt.values.constraints[0];
        CHECK(IsNamed(env, constraint.jointName, "Tip") &&
              IsNamed(env, constraint.childBone, "Tip") &&
              IsNamed(env, constraint.parentBone, "Root") && !constraint.scaleLinearLimits);
        // 주축 +Y, 부축 -X → Z축 90도 회전이다.
        CHECK(NearVector(constraint.childFrame.translation, 1.0, 2.0, 3.0) &&
              NearVector(constraint.childFrame.scale, 1.0, 1.0, 1.0) &&
              Near(constraint.childFrame.rotation.x, 0.0) &&
              Near(constraint.childFrame.rotation.y, 0.0) &&
              Near(constraint.childFrame.rotation.z, HalfRoot) &&
              Near(constraint.childFrame.rotation.w, HalfRoot));
        CHECK(NearVector(constraint.parentFrame.translation, 0.0, 0.0, 100.0) &&
              Near(constraint.parentFrame.rotation.w, 1.0));

        const ConstraintLimits& limits = constraint.defaults.limits;
        CHECK(limits.linearX == ConstraintMotion::Limited &&
              limits.linearY == ConstraintMotion::Free &&
              limits.linearZ == ConstraintMotion::Locked && Near(limits.linearLimit, 4.0) &&
              limits.linearSoft.soft && Near(limits.linearSoft.stiffness, 7.0) &&
              Near(limits.linearSoft.damping, 8.0) && Near(limits.linearSoft.restitution, 0.5));
        CHECK(limits.swing1 == ConstraintMotion::Limited &&
              limits.swing2 == ConstraintMotion::Locked && Near(limits.swing1LimitDegrees, 30.0) &&
              Near(limits.swing2LimitDegrees, 20.0) && !limits.swingSoft.soft &&
              limits.twist == ConstraintMotion::Limited && Near(limits.twistLimitDegrees, 15.0));
        const ConstraintDrives& drives = constraint.defaults.drives;
        CHECK(NearVector(drives.positionTarget, 1.0, 0.0, 0.0) &&
              NearVector(drives.velocityTarget, 0.0, 2.0, 0.0) &&
              Near(drives.linearX.stiffness, 10.0) && Near(drives.linearX.damping, 11.0) &&
              Near(drives.linearX.maxForce, 12.0) && drives.linearX.positionDrive &&
              drives.linearX.velocityDrive && !drives.linearY.positionDrive &&
              !drives.linearAccelerationMode);
        CHECK(Near(drives.slerp.stiffness, 20.0) && drives.slerp.positionDrive &&
              Near(drives.orientationTarget.yaw, 90.0) &&
              NearVector(drives.angularVelocityTarget, 0.5, 0.0, 0.0) &&
              drives.angularMode == AngularDriveMode::TwistAndSwing &&
              !drives.angularAccelerationMode && !drives.solverValues);
        const ConstraintBreakSettings& breaking = constraint.defaults.breaking;
        CHECK(constraint.defaults.disableCollision && breaking.linearBreakable &&
              Near(breaking.linearThreshold, 300.0) && breaking.angularBreakable &&
              Near(breaking.angularThreshold, 750.0));
        REQUIRE(constraint.profiles.Size() == 1);
        CHECK(IsNamed(env, constraint.profiles[0].profileName, "Loose") &&
              constraint.profiles[0].values.limits.swing1 == ConstraintMotion::Free &&
              !constraint.profiles[0].values.disableCollision);
    }

    CHECK(allocator.Stats().liveAllocations == 0);
}

// 옮기지 않는 칸은 기본값이 아닐 때만 알린다. 하위 객체의 칸은 그 배열의 행 번호이고, body·
// constraint 여러 개의 같은 칸은 경고 하나다.
TEST(UnrealExchange_PhysicsAssetWarnings) {
    SystemAllocator allocator;
    {
        MeshEnv env(allocator);
        REQUIRE(env.registered);
        const JsonEdit edits[] = {
            {"settings.AssetUserData", "[1]"},
            {"settings.SkeletalBodySetups.0.properties.DefaultInstance.SleepFamily",
             R"("Sensitive")"},
            {"settings.SkeletalBodySetups.1.properties.DefaultInstance",
             R"({"SleepFamily": "Sensitive", "bUseMACD": true, "GravityGroupIndex": 0})"},
            {"settings.SkeletalBodySetups.1.properties.WalkableSlopeOverride",
             R"({"WalkableSlopeBehavior": "WalkableSlope_Unwalkable", "WalkableSlopeAngle": 0})"},
            {"settings.SkeletalBodySetups.0.properties.AggGeom.LevelSetElems", "[{}]"},
            {"settings.SkeletalBodySetups.1.properties.AggGeom.LevelSetElems", "[{}, {}]"},
            {"data.constraintDefaults.0.bEnableProjection", "false"},
            {"data.constraintDefaults.0.LinearLimit.ContactDistance", "2"},
            {"settings.ConstraintSetup.0.properties.ProfileHandles.0.ProfileProperties."
             "bEnableProjection",
             "false"},
            {"settings.ConstraintSetup.0.properties.DefaultInstance.Extra", "1"},
        };
        Attempt attempt(allocator);
        REQUIRE(Run(env, allocator, edits, attempt));
        REQUIRE(attempt.error == ErrorCode::None);
        using enum ExchangePhysicsAssetSettingRow;
        CHECK(CountWarnings(attempt, SkeletalBodySetups, "SleepFamily") == 1 &&
              CountWarnings(attempt, SkeletalBodySetups, "bUseMACD") == 1 &&
              CountWarnings(attempt, SkeletalBodySetups, "GravityGroupIndex") == 0 &&
              CountWarnings(attempt, SkeletalBodySetups, "WalkableSlopeOverride") == 1);
        CHECK(CountWarnings(attempt, ConstraintSetup, "bEnableProjection") == 1 &&
              CountWarnings(attempt, ConstraintSetup, "ContactDistance") == 1 &&
              CountWarnings(attempt, ConstraintSetup, "Extra") == 1);
        usize shapes = 0;
        usize userData = 0;
        for (const ExchangeSettingWarning& warning : attempt.warnings) {
            printf("    warning %s detail %llu key %.*s\n", AssetDiagnosticName(warning.code),
                   static_cast<unsigned long long>(warning.detail),
                   static_cast<int>(warning.key.ByteCount()), warning.key.Data());
            shapes += warning.code == AssetDiagnosticCode::UnsupportedCollisionShape ? 1 : 0;
            userData += warning.key == "AssetUserData" ? 1 : 0;
        }

        CHECK(shapes == 1 && userData == 1 && attempt.warnings.Size() == 8);
    }

    CHECK(allocator.Stats().liveAllocations == 0);
}

// 형식 거부: 코드와 detail(body·constraint·쌍 번호, 최상위 값은 행 번호)이다.
TEST(UnrealExchange_PhysicsAssetRejects) {
    SystemAllocator allocator;
    {
        MeshEnv env(allocator);
        REQUIRE(env.registered);
        struct Case {
            JsonEdit edit;
            AssetDiagnosticCode code;
            uint64 detail;
        };

        constexpr AssetDiagnosticCode Bundle = AssetDiagnosticCode::CorruptBundle;
        constexpr AssetDiagnosticCode Source = AssetDiagnosticCode::InvalidSource;
        const Case cases[] = {
            {{"settings.SkeletalBodySetups", "null"}, Bundle, 0},
            {{"settings.ConstraintSetup", "{}"}, Bundle, 1},
            {{"settings.bNotForDedicatedServer", "1"}, Bundle, 2},
            {{"settings.SkeletalBodySetups.1", R"({"subobject": "PA.B1"})"}, Bundle, 1},
            // 비어 있는 원소다(22.2절 6번 — 번호가 어긋나지 않게 건너뛰지 않고 거부한다).
            {{"settings.SkeletalBodySetups.1", "null"}, Bundle, 1},
            {{"settings.ConstraintSetup.0", "null"}, Bundle, 0},
            {{"settings.SkeletalBodySetups.0.properties.PhysicsType", R"("PhysType_Other")"},
             Bundle,
             0},
            {{"settings.SkeletalBodySetups.0.properties.CollisionReponse", "1"}, Bundle, 0},
            {{"settings.SkeletalBodySetups.1.properties.BoneName", "3"}, Bundle, 1},
            // 형상 안 번호가 아니라 body 번호다.
            {{"settings.SkeletalBodySetups.1.properties.AggGeom.BoxElems",
              R"([{"X": 1}, {"X": 1}, {"X": "wide"}])"},
             Bundle,
             1},
            {{"settings.SkeletalBodySetups.0.properties.PhysMaterial", "3"}, Bundle, 0},
            {{"settings.SkeletalBodySetups.0.properties.DefaultInstance", "[]"}, Bundle, 0},
            {{"settings.SkeletalBodySetups.1.properties.DefaultInstance",
              R"({"LinearDamping": "x"})"},
             Source,
             1},
            {{"settings.SkeletalBodySetups.1.properties.DefaultInstance",
              R"({"WalkableSlopeOverride": {"WalkableSlopeBehavior": "Other"}})"},
             Source,
             1},
            {{"settings.SkeletalBodySetups.1.properties.DefaultInstance",
              R"({"ObjectType": "ECC_Nothing"})"},
             Bundle,
             1},
            {{"settings.SkeletalBodySetups.1.properties.PhysicalAnimationData", "[1]"}, Bundle, 1},
            {{"settings.ConstraintSetup.0.properties.DefaultInstance", ""}, Bundle, 0},
            {{"settings.ConstraintSetup.0.properties.ProfileHandles", "1"}, Bundle, 0},
            // 축을 정할 수 없는 frame(길이 0·나란함)이다.
            {{"settings.ConstraintSetup.0.properties.DefaultInstance.PriAxis1",
              R"({"X": 0, "Y": 0, "Z": 0})"},
             Bundle,
             0},
            {{"settings.ConstraintSetup.0.properties.DefaultInstance.SecAxis2",
              R"({"X": -3, "Y": 0, "Z": 0})"},
             Bundle,
             0},
            {{"data.constraintDefaults", ""}, Bundle, 1},
            {{"data.constraintDefaults", "[]"}, Bundle, 1},
            // 템플릿이 null인 constraint의 기본 프로필이다.
            {{"data.constraintDefaults.0", "null"}, Bundle, 0},
            {{"data.constraintDefaults.0.LinearLimit.XMotion", R"("Limited")"}, Bundle, 0},
            {{"data.constraintDefaults.0.AngularDrive.AngularDriveMode", R"("Slerp")"}, Bundle, 0},
            {{"data.collisionDisabledPairs", ""}, Bundle, 0},
            {{"data.collisionDisabledPairs", "[[0, 1], [0]]"}, Bundle, 1},
            {{"data.collisionDisabledPairs", "[[0, 1], [0, 1], [0, 1.5]]"}, Bundle, 2},
        };
        for (const Case& item : cases) {
            Attempt attempt(allocator);
            REQUIRE(Run(env, allocator, Span<const JsonEdit>(&item.edit, 1), attempt));
            const bool rejected = attempt.error == ErrorCode::CorruptData &&
                                  attempt.failure.code == item.code &&
                                  attempt.failure.detail == item.detail;
            if (!rejected) {
                printf("    %.*s = %.*s: error %u code %s detail %llu\n",
                       static_cast<int>(item.edit.path.ByteCount()), item.edit.path.Data(),
                       static_cast<int>(item.edit.json.ByteCount()), item.edit.json.Data(),
                       static_cast<unsigned>(attempt.error),
                       AssetDiagnosticName(attempt.failure.code),
                       static_cast<unsigned long long>(attempt.failure.detail));
            }

            CHECK(rejected);
        }
    }

    CHECK(allocator.Stats().liveAllocations == 0);
}

// golden 천 묶음의 물리 에셋(UE가 쓴 실제 덤프)이다: 생성 스크립트(make_golden_content.py)가 넣은
// 값이 그대로 오고, 나머지 칸은 UE 기본값이라 경고가 없다(설정 표의 기본값이 UE와 같다).
TEST(UnrealExchange_PhysicsAssetGolden) {
    SystemAllocator allocator;
    {
        MeshEnv env(allocator);
        REQUIRE(env.registered);
        StringBuilder<512> directory(allocator);
        REQUIRE(FixtureSourcePath("GoldenCloth.rxbundle", directory));
        ExchangeBundle bundle(allocator);
        ExchangeDiagnostics diagnostics(allocator);
        REQUIRE(ReadExchangeBundle(platform::PhysicalFileSystem(), directory.View(), {}, bundle,
                                   diagnostics));
        const uint32 index = FindAsset(bundle, GoldenPhysicsPath);
        REQUIRE(index != ExchangeNoIndex);
        const ExchangeAsset& asset = bundle.Assets()[index];
        REQUIRE(asset.exchangeClass == ExchangeClass::PhysicsAsset);
        Attempt attempt(allocator);
        exchange_detail::ExchangeMeshContext context{attempt.failure, allocator, env.objects,
                                                     env.access,      nullptr,   env.names,
                                                     attempt.warnings};
        const bool read =
            static_cast<bool>(ReadExchangePhysicsAsset(context, asset, attempt.values));
        if (!read) {
            printf("    golden physics asset: code %s detail %llu\n",
                   AssetDiagnosticName(attempt.failure.code),
                   static_cast<unsigned long long>(attempt.failure.detail));
        }

        REQUIRE(read);
        for (const ExchangeSettingWarning& warning : attempt.warnings) {
            printf("    warning %s detail %llu key %.*s\n", AssetDiagnosticName(warning.code),
                   static_cast<unsigned long long>(warning.detail),
                   static_cast<int>(warning.key.ByteCount()), warning.key.Data());
        }

        CHECK(attempt.warnings.IsEmpty());
        const ExchangePhysicsAsset& values = attempt.values;
        REQUIRE(values.bodies.Size() == 2 && values.constraints.Size() == 1 &&
                values.disabledPairs.Size() == 1);
        CHECK(values.notForDedicatedServer && values.disabledPairs[0].first == 0 &&
              values.disabledPairs[0].second == 1);
        const ExchangePhysicsBody& first = values.bodies[0];
        const ExchangePhysicsBody& second = values.bodies[1];
        CHECK(!first.boneName.IsNone() && !second.boneName.IsNone() &&
              first.boneName != second.boneName && first.geometry.ElementCount() != 0 &&
              second.geometry.ElementCount() != 0);
        CHECK(first.physicsType == BodyPhysicsType::Kinematic && !first.considerForBounds &&
              first.profiles.Size() == 1);
        CHECK(IsNamed(env, first.profiles[0].profileName, "Follow") &&
              !first.profiles[0].data.isLocalSimulation &&
              Near(first.profiles[0].data.orientationStrength, 100.0) &&
              Near(first.profiles[0].data.maxAngularForce, 50.0));
        CHECK(second.skipScaleFromAnimation && Near(second.settings.linearDamping, 0.25) &&
              !second.settings.enableGravity && second.settings.positionIterations == 12 &&
              NearVector(second.settings.centerOfMassOffset, 1.0, 2.0, 3.0));

        const PhysicsAssetConstraint& constraint = values.constraints[0];
        const ConstraintLimits& limits = constraint.defaults.limits;
        CHECK(
            (constraint.childBone == first.boneName && constraint.parentBone == second.boneName) ||
            (constraint.childBone == second.boneName && constraint.parentBone == first.boneName));
        CHECK(limits.linearX == ConstraintMotion::Limited && Near(limits.linearLimit, 4.0) &&
              limits.swing1 == ConstraintMotion::Limited && Near(limits.swing1LimitDegrees, 30.0) &&
              limits.twist == ConstraintMotion::Locked);
        CHECK(constraint.defaults.disableCollision &&
              constraint.defaults.breaking.angularBreakable &&
              Near(constraint.defaults.breaking.angularThreshold, 750.0));
        REQUIRE(constraint.profiles.Size() == 1);
        CHECK(IsNamed(env, constraint.profiles[0].profileName, "Loose") &&
              constraint.profiles[0].values.limits.swing1 == ConstraintMotion::Free &&
              constraint.profiles[0].values.limits.swing2 == ConstraintMotion::Free);
    }

    CHECK(allocator.Stats().liveAllocations == 0);
}

// 할당이 몇 번째에서 실패해도 OutOfMemory이고(진단 코드 없음) 남는 할당이 없다.
TEST(UnrealExchange_PhysicsAssetAllocationFailure) {
    SystemAllocator allocator;
    {
        MeshEnv env(allocator);
        REQUIRE(env.registered);
        JsonDocument document(allocator);
        REQUIRE(document.Parse(PhysicsAssetDump).Succeeded());
        constexpr uint64 MaxAttempts = 4096;
        bool completed = false;
        for (uint64 fail = 1; fail <= MaxAttempts && !completed; ++fail) {
            SystemAllocator counted;
            test::NFailAllocator failing(counted);
            {
                ExchangeAsset asset(allocator);
                asset.exchangeClass = ExchangeClass::PhysicsAsset;
                asset.settings = document.Root().Find("settings");
                asset.data = document.Root().Find("data");
                Array<ExchangeSettingWarning> warnings(failing);
                ExchangePhysicsAsset values(failing);
                ExchangeMeshFailure failure;
                exchange_detail::ExchangeMeshContext context{
                    failure, failing, env.objects, env.access, nullptr, env.names, warnings};
                failing.FailOnAttempt(fail);
                auto read = ReadExchangePhysicsAsset(context, asset, values);
                failing.DisableFailure();
                completed = static_cast<bool>(read);
                CHECK(completed || (read.Error() == ErrorCode::OutOfMemory &&
                                    failure.code == AssetDiagnosticCode::None));
            }

            CHECK(counted.Stats().liveAllocations == 0);
        }

        CHECK(completed);
    }

    CHECK(allocator.Stats().liveAllocations == 0);
}

} // namespace exchange_physics_asset_tests_file
