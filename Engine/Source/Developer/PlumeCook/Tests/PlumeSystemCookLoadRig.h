#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../../../Runtime/AssetRuntime/Tests/SavedEntriesPreparer.h"
#include "PlumeSystemCookTestScene.h"

#include <Base/Compiler.h>
#include <Base/InitializerList.h>
#include <AssetRuntime/AssetManager.h>
#include <AssetRuntime/Tests/AssetTestSupport.h>
#include <AssetRuntime/Tests/LoaderTestSupport.h>
#include <Core/Memory/Allocator.h>
#include <Core/Math/Shapes.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Optional.h>
#include <Core/Text/NamePool.h>
#include <Core/Text/StringBuilder.h>
#include <EngineAssets/ComponentAssetLoader.h>
#include <EngineAssets/ComponentAssetSlots.h>
#include <EnginePlume/CollisionQueryPort.generated.h>
#include <EnginePlume/CollisionQueryPort.h>
#include <EnginePlume/EffectComponent.generated.h>
#include <EnginePlume/EffectComponent.h>
#include <EnginePlume/DebugDrawPort.generated.h>
#include <EnginePlume/DebugDrawPort.h>
#include <EnginePlume/EnginePlumeModule.h>
#include <EnginePlume/EnginePlumePorts.h>
#include <EnginePlume/PlumeSkeletalMeshSourceMode.h>
#include <EnginePlume/PlumeStaticMeshSourceMode.h>
#include <EnginePlume/SkeletalMeshPort.generated.h>
#include <EnginePlume/SkeletalMeshPort.h>
#include <EnginePlume/StaticMeshPort.generated.h>
#include <EnginePlume/StaticMeshPort.h>
#include <EnginePlume/Tests/EnginePlumeCollisionQueryBox.h>
#include <EnginePlume/Tests/EnginePlumeSkeletalMeshPackages.h>
#include <EnginePlume/Tests/EnginePlumeStaticMeshPackages.h>
#include <EnginePlume/PlumeWorldSubsystem.h>
#include <Material/MaterialModule.h>
#include <Object/ObjectRegistry.h>
#include <Object/PathTarget.h>
#include <Object/PropertyPath.h>
#include <Object/RuntimeTypeOps.h>
#include <Object/SoftObjectRef.h>
#include <Plume/CurvePort.generated.h>
#include <Plume/CurvePort.h>
#include <Plume/ExportPort.generated.h>
#include <Plume/ExportPort.h>
#include <Plume/FloatArrayPort.generated.h>
#include <Plume/FloatArrayPort.h>
#include <Plume/MatrixArrayPort.generated.h>
#include <Plume/MatrixArrayPort.h>
#include <Plume/PositionArrayPort.generated.h>
#include <Plume/PositionArrayPort.h>
#include <Physics/PhysicsWorldSubsystem.h>
#include <Plume/ParticleBuffer.h>
#include <Plume/PlumeEmitterInstance.h>
#include <Plume/PlumeSystemInstance.h>
#include <PlumeTestFixtures/PlumeCompilerTestLogs.h>
#include <PlumeTestFixtures/PlumeFixturePort.generated.h>
#include <PlumeTestFixtures/PlumeFixturePort.h>
#include <PlumeTestFixtures/PlumeFixturePorts.h>
#include <PlumeTestFixtures/PlumeFixtureTickPort.generated.h>
#include <PlumeTestFixtures/PlumeFixtureTickPort.h>
#include <World/Actor.generated.h>
#include <World/Component.generated.h>
#include <World/SceneComponent.generated.h>
#include <World/Debug/LineBatchSubsystem.h>
#include <WorldIntegration/Materials/ParameterCollectionSubsystem.h>
#include <World/Primitives/BoxComponent.generated.h>
#include <World/Primitives/PrimitiveComponent.generated.h>
#include <World/Primitives/ShapeComponent.generated.h>
#include <World/World.h>

// PU5h3b2 쿠킹 → 로드 왕복 시험 틀이다(Docs/Design/Plume/08-Simulation/
// 08.22-Pu5hWorldAndComponent.ko.md 8.22.12절 PU5h3b2): 쿠킹 시스템 패키지를 매니페스트·손으로
// 돌리는 로더 IO·worker에 넣고 AssetManager와 World(ComponentAssetLoader·PlumeWorldSubsystem)를
// 만든다. PlumeSystemCookLoadTests.cpp와 PU8f2 배열 포트 컴포넌트
// 시험(PlumeEffectArrayPortTests.cpp)이 같이 쓴다.
namespace rocks::plume_system_cook_load_test {

using namespace rocks::asset_test;
using namespace rocks::plume_system_cook_test;

inline constexpr double LoadFrameSeconds = 1.0 / 60.0;
// 두 번째 시스템(손상 compiled) 패키지와 매니페스트에 없는 id의 아래 값이다.
inline constexpr uint64 LoadCorruptLow = 4;
inline constexpr uint64 LoadMissingLow = 98;
// 객체 User 선언 둘을 가진 세 번째 시스템 패키지의 아래 값이다.
inline constexpr uint64 LoadObjectLow = 5;
inline constexpr uint64 LoadManagerContextHigh = 0x504c4c4d47520000ull;
inline constexpr StringView LoadCookedRoot = "cooked";
inline constexpr StringView LoadProfile = "Windows";
// 손상 compiled byte다(형식 머리가 아니다).
inline constexpr uint8 LoadJunk[] = {0xDE, 0xAD, 0xBE, 0xEF};

// 포트 User 선언(User.Px)을 가진 시스템 패키지의 아래 값이다(9.10.7절 시험).
inline constexpr uint64 LoadPortLow = 6;
// 포트 시스템의 기본 User 객체 scale과 override 사본에 쓰는 scale이다(서로 다르다).
inline constexpr float LoadPortDefaultScale = 3.0f;
inline constexpr float LoadPortEditedScale = 7.0f;
inline constexpr StringView LoadPortUserObjectName = "UserPort";

// 포트 tick 그룹 시험(9.10.8절)의 패키지 id·tick 그룹 값이다. 기본 User 포트는 LateUpdate부터
// 요구하고, override 사본은 PostPhysics부터 요구하도록 고친다. 범위 밖 요구는 PreRender로
// clamp된다.
inline constexpr uint64 LoadTickPortLow = 9;
inline constexpr uint64 LoadTickFramelessLow = 11;
inline constexpr uint32 LoadTickOutOfRangeFirst = 7;
inline constexpr int32 LoadTickNoLast = -1;

// PU8f2 배열 포트 시험(9.13.9절)의 패키지 id다: Float 배열 User 포트 하나(User.Px), Float 배열·커브
// User 포트 둘(User.Px·User.Cv CurvePort), Position 배열, Matrix 배열(기본 객체는 빈 배열), 이미터
// 갱신이 프레임마다 Add하는 Float 배열. 기본
// Float 배열 값·프레임마다 생성 수다.
inline constexpr uint64 LoadArrayPortLow = 12;
inline constexpr uint64 LoadArrayCurveLow = 13;
inline constexpr uint64 LoadArrayPositionLow = 14;
inline constexpr uint64 LoadArrayMatrixLow = 15;
inline constexpr uint64 LoadArrayWriteLow = 16;
inline constexpr float LoadArrayDefaults[] = {2.0f, 4.0f, 8.0f};
inline constexpr int32 LoadArraySpawnCount = 2;
inline constexpr StringView LoadArrayCurveObjectName = "UserCurve";
inline constexpr StringView LoadArrayUnusedObjectName = "UnusedPort";

// PU8f4 Export 포트 시험(9.15.11절)의 패키지 id다: User.EX(ExportPort — handler 매개변수 User.H)·
// User.H(object, 기본 객체 없음), 이미터 갱신이 프레임마다 LoadArraySpawnCount개를 만들고 입자
// 갱신이 ExportParticleData를 부른다.
inline constexpr uint64 LoadExportLow = 17;
// 같은 모양에 warmup(LoadExportWarmupTicks tick)을 켠 시스템이다(활성 끝 전달 시험).
inline constexpr uint64 LoadExportWarmupLow = 18;
inline constexpr int32 LoadExportWarmupTicks = 3;
inline constexpr StringView LoadExportObjectName = "UserExport";

// PU8g2 DebugDraw 끝에서 끝 시험(9.19.11절)의 패키지 id다: User.Draw(DebugDrawPort — 기본 객체는
// 시스템 하위 객체), 이미터 갱신이 DrawLinePersistent를 부르고 프레임마다 LoadArraySpawnCount개를
// 만든다.
inline constexpr uint64 LoadDebugDrawLow = 19;
inline constexpr StringView LoadDebugDrawObjectName = "UserDraw";

// PU8g3b StaticMesh 끝에서 끝 시험(09.20.10-Pu8g3EditorTestsDecisions.ko.md 9.20.13절)의 패키지
// id다: User.SM(StaticMeshPort — 기본 객체는 시스템 하위 객체)이 모드 Default·기본 메시 사각형 셋인
// 시스템, 같은 모양에 모드 AttachParent·기본 메시 없음인 시스템, 메시 셋(사각형 셋·하나·둘 — 정점
// 12·4·8, z = 0 평면). 이미터 갱신이 프레임마다 LoadArraySpawnCount개를 만든다.
inline constexpr uint64 LoadStaticMeshLow = 20;
inline constexpr uint64 LoadStaticMeshParentLow = 21;
inline constexpr uint64 LoadMeshThreeQuads = 41;
inline constexpr uint64 LoadMeshOneQuad = 42;
inline constexpr uint64 LoadMeshTwoQuads = 43;
inline constexpr StringView LoadStaticMeshObjectName = "UserMesh";
inline constexpr StringView LoadStaticMeshSecondObjectName = "UserMesh2";
inline constexpr uint64 LoadMeshSourceContextHigh = 0x504c4c4d53524300ull;

// PU8g4c SkeletalMesh 끝에서 끝 시험(09.21.9-Pu8g4EditorTestsDecisions.ko.md 9.21.12절)의 패키지
// id다(StaticMesh 메시 뒤 — 두 묶음을 함께 켜도 id 오름차순): User.SK(SkeletalMeshPort — 기본
// 객체는 시스템 하위 객체)가 모드 Default·기본 메시 사각형 하나인 시스템, 같은 모양에 모드
// AttachParent·기본 메시 없음인 시스템, 스켈레톤(뼈 둘 — skeletal_mesh_package_test), 그
// 스켈레톤을 쓰는 스킨 메시 둘(사각형 하나·둘 — 정점 4·8, 모두 leg에 붙음).
inline constexpr uint64 LoadSkeletalMeshLow = 44;
inline constexpr uint64 LoadSkeletalMeshParentLow = 45;
inline constexpr uint64 LoadSkeletonPackage = 46;
inline constexpr uint64 LoadSkinnedOneQuad = 47;
inline constexpr uint64 LoadSkinnedTwoQuads = 48;
inline constexpr StringView LoadSkeletalMeshObjectName = "UserSkinned";
inline constexpr uint64 LoadSkinnedSourceContextHigh = 0x504c4c534b4e4300ull;

// PU8g5c CollisionQuery 끝에서 끝·흐름 시험(09.22-Pu8g5CollisionQueryPort.ko.md 9.22.8절)의
// 패키지 id다(SkeletalMesh 뒤): User.Col(CollisionQueryPort — 기본 객체는 시스템 하위 객체)의
// 동기·비동기 질의 시스템, 같은 모양에 둘째 갱신 호출·생성 호출을 더한 시스템(번호 시험).
inline constexpr uint64 LoadCollisionLow = 49;
inline constexpr uint64 LoadCollisionNumbersLow = 50;
inline constexpr StringView LoadCollisionObjectName = "UserCollision";

// 스킨 메시 id 아래 값의 사각형 수다(모르는 값은 0).
inline constexpr uint32 LoadSkinnedQuads(uint64 low) noexcept {
    return low == LoadSkinnedOneQuad ? 1u : low == LoadSkinnedTwoQuads ? 2u : 0u;
}

// 메시 id 아래 값의 사각형 수다(모르는 값은 0).
inline constexpr uint32 LoadMeshQuads(uint64 low) noexcept {
    return low == LoadMeshThreeQuads ? 3u
           : low == LoadMeshOneQuad  ? 1u
           : low == LoadMeshTwoQuads ? 2u
                                     : 0u;
}

// EnginePlume 포트(DebugDrawPort)를 PlumeTypeRegistry에 넣는다. 쿠킹 장면의 ScriptEnv보다 먼저
// 만들어진다(기반 클래스 차례 — PortFixtureStart와 같은 틀).
struct EnginePlumePortStart {
    EnginePlumePortStart() noexcept {
        Need(RegisterEnginePlumePorts().IsOk(), "Plume engine ports were not registered");
    }
};

// EnginePlume 포트를 쓰는 쿠킹 장면이다(User DebugDrawPort 기본 객체를 만들 수 있게
// World·EnginePlume 객체 타입도 등록한다).
struct EnginePlumeCookScene : EnginePlumePortStart, PortCookScene {
    EnginePlumeCookScene() noexcept {
        ready = ready && RegisterWorldTypes(env.modules).IsOk() &&
                RegisterEnginePlumeTypes(env.modules).IsOk();
    }
};

class CookLoadActor final : public Actor {
    ROCKS_NATIVE_TYPE(CookLoadActor, Actor, 0x6c1e4a92d7b35f08ull, 0xb2f07d18e94a6c35ull)

public:
    explicit CookLoadActor(Allocator& allocator) noexcept : Actor(allocator) {
    }
};

// Physics 고정 스텝마다 fixed(user, World)를 부르는 시험 actor다(Fixed hook — 효과 채널의 고정 스텝
// 쓰기 시험, Docs/Design/Plume/12-GameplayIntegration/12.14-Pu11b1ChannelCore.ko.md 12.14.12절).
// 콜백은 시험이 두고 끝에 비운다.
class CookLoadFixedActor final : public Actor {
    ROCKS_NATIVE_TYPE(CookLoadFixedActor, Actor, 0x3d8f61a2c94b07e5ull, 0x9a2e5c17b0f43d68ull)

public:
    explicit CookLoadFixedActor(Allocator& allocator) noexcept : Actor(allocator) {
        PrimaryTick().fixedTick = true;
    }

    void OnFixedTick(const TickContext&) noexcept override {
        if (fixed != nullptr) {
            fixed(user, GetWorld());
        }
    }

    static inline void (*fixed)(void* user, World& world) = nullptr;
    static inline void* user = nullptr;
};

// 처리기로 쿠킹한 시스템 패키지(id systemLow) byte다. corrupt면 compiled를 손상 byte로 두고 기본
// 처리기로 쓴다(로드 때 ReadPlumeSystemRuntimeData가 실패한다).
inline Array<uint8> LoadCookedSystem(Allocator& allocator, uint64 systemLow, bool corrupt,
                                     bool objectUsers = false) noexcept {
    SystemCookScene scene;
    Need(scene.ready, "cook scene did not start");
    SystemCookShape shape;
    shape.systemLow = systemLow;
    shape.callScript = false;
    shape.objectUsers = objectUsers;
    scene.Build(shape);
    const PackageWriteOptions cooked = CookedOptions();
    scene.profileSettings = cooked.profileSettings;
    scene.cookerVersion = cooked.cookerVersion;
    SystemCookOut out(scene.env.allocator);
    if (corrupt) {
        auto junk = scene.bulk.AddCopy(Span<const uint8>(LoadJunk));
        Need(static_cast<bool>(junk), "junk bulk failed");
        scene.At<PlumeSystem>(scene.system).compiled = junk.Value();
        DefaultCookProcessor fallback;
        Need(static_cast<bool>(scene.CookWith(fallback, out)), "corrupt cook failed");
    } else {
        SystemCookOpener opener;
        Need(static_cast<bool>(scene.Cook(out, &opener)), "system cook failed");
    }

    Array<uint8> bytes(allocator);
    Need(bytes.TryAppend(out.sink.Bytes()).IsOk(), "copy failed");
    return bytes;
}

// 포트 User 선언(User.Px)을 가진 시스템 패키지(id low) byte다. 기본 User 객체는 시스템 하위 Port
// 객체이고 fill(객체)이 속성을 정한다. tick이면 User.Px가 Tick 시험 포트 타입이고(입자 갱신이
// InitCount를 부른다), 아니면 시험 포트 타입이다(입자 갱신이 Scale을 부른다). currentFrame은 시스템
// requireCurrentFrameData다.
template <class Port, class Fill>
inline Array<uint8> LoadCookedUserPortSystem(Allocator& allocator, uint64 low, bool tick,
                                             bool currentFrame, Fill&& fill) noexcept {
    PortCookScene scene;
    Need(scene.ready, "port cook scene did not start");
    SystemCookShape shape;
    shape.systemLow = low;
    shape.callScript = false;
    shape.userPort = true;
    shape.userTickPort = tick;
    scene.Build(shape);
    scene.At<PlumeSystem>(scene.system).requireCurrentFrameData = currentFrame;
    const ObjectHandle user = scene.NewInner<Port>(scene.system, LoadPortUserObjectName);
    fill(scene.At<Port>(user));
    scene.WithOwner<PlumeSystem>(scene.system, [&](PlumeSystem& value) noexcept {
        const ObjectHandle targets[1] = {user};
        return scene.Objects()
            .AssignReferences(scene.Access(), scene.system, value.userParameterObjects,
                              Span<const ObjectHandle>(targets))
            .IsOk();
    });
    const PackageWriteOptions cooked = CookedOptions();
    scene.profileSettings = cooked.profileSettings;
    scene.cookerVersion = cooked.cookerVersion;
    SystemCookOut out(scene.env.allocator);
    SystemCookOpener opener;
    Need(static_cast<bool>(scene.Cook(out, &opener)), "port system cook failed");
    Array<uint8> bytes(allocator);
    Need(bytes.TryAppend(out.sink.Bytes()).IsOk(), "copy failed");
    return bytes;
}

// 배열 User 포트를 가진 시스템 패키지(id low) byte다(PU8f2 — 9.13.9절). User.Px는 Port(Plume 타입
// type, Get 값 타입 valueType)이고 기본 객체는 시스템 하위 Port 객체(fill이 values를 채운다)다.
// curve면 User.Cv(CurvePort — 기본 객체는 빈 커브)도 두고, emitterAdd면 이미터 갱신이 프레임마다
// Add(기본값)를 부르고(스크립트 수정), unused면 스크립트가 쓰지 않는 배열 선언 User.Unused를
// 둔다. 이미터 갱신이 프레임마다
// LoadArraySpawnCount개를 만들고 입자 갱신이 배열 Get(0)·Length와 커브를 읽는다.
template <class Port, class Fill>
Array<uint8> LoadCookedArrayPortSystem(Allocator& allocator, uint64 low, StringView type,
                                       StringView valueType, bool curve, Fill&& fill,
                                       bool emitterAdd = false, bool unused = false) noexcept {
    PortCookScene scene;
    Need(scene.ready, "array port cook scene did not start");
    SystemCookShape shape;
    shape.systemLow = low;
    shape.callScript = false;
    shape.userPort = true;
    shape.userArrayPort = true;
    shape.userArrayType = type;
    shape.userArrayValue = valueType;
    shape.userCurvePort = curve;
    shape.userArrayEmitterAdd = emitterAdd;
    shape.userArrayUnused = unused;
    shape.spawnCount = LoadArraySpawnCount;
    scene.Build(shape);
    scene.At<PlumeSystem>(scene.system).requireCurrentFrameData = true;
    const ObjectHandle array = scene.NewInner<Port>(scene.system, LoadPortUserObjectName);
    fill(scene.At<Port>(array));
    // 객체 선언 차례(User.Px, User.Cv, User.Unused)대로 객체를 놓는다.
    ObjectHandle targets[3] = {array, ObjectHandle(), ObjectHandle()};
    usize count = 1;
    if (curve) {
        targets[count++] = scene.NewInner<CurvePort>(scene.system, LoadArrayCurveObjectName);
    }

    if (unused) {
        targets[count++] = scene.NewInner<Port>(scene.system, LoadArrayUnusedObjectName);
    }

    scene.WithOwner<PlumeSystem>(scene.system, [&](PlumeSystem& value) noexcept {
        return scene.Objects()
            .AssignReferences(scene.Access(), scene.system, value.userParameterObjects,
                              Span<const ObjectHandle>(targets, count))
            .IsOk();
    });
    const PackageWriteOptions cooked = CookedOptions();
    scene.profileSettings = cooked.profileSettings;
    scene.cookerVersion = cooked.cookerVersion;
    SystemCookOut out(scene.env.allocator);
    SystemCookOpener opener;
    Need(static_cast<bool>(scene.Cook(out, &opener)), "array port system cook failed");
    Array<uint8> bytes(allocator);
    Need(bytes.TryAppend(out.sink.Bytes()).IsOk(), "copy failed");
    return bytes;
}

// Export 포트 시스템 패키지(id low) byte다(PU8f4 — 9.15.11절). User.EX 기본 객체는 시스템 하위
// ExportPort(callbackHandlerParameter = User.H)이고 User.H 기본 객체는 없다. warmupTicks가 0보다
// 크면 시스템 warmup을 그 tick 수(기본 tick 간격)로 켠다.
inline Array<uint8> LoadCookedExportSystem(Allocator& allocator, uint64 low,
                                           int32 warmupTicks = 0) noexcept {
    PortCookScene scene;
    Need(scene.ready, "export port cook scene did not start");
    SystemCookShape shape;
    shape.systemLow = low;
    shape.callScript = false;
    shape.userExportPort = true;
    shape.spawnCount = LoadArraySpawnCount;
    scene.Build(shape);
    if (warmupTicks > 0) {
        PlumeWarmup& warmup = scene.At<PlumeSystem>(scene.system).warmup;
        warmup.tickCount = warmupTicks;
        warmup.time = static_cast<float>(warmupTicks) * warmup.tickDelta;
    }

    const ObjectHandle port = scene.NewInner<ExportPort>(scene.system, LoadExportObjectName);
    scene.At<ExportPort>(port).callbackHandlerParameter.name =
        scene.env.Intern(SystemCookExportHandlerName);
    // 객체 선언 차례(User.EX, User.H)대로 객체를 놓는다.
    scene.WithOwner<PlumeSystem>(scene.system, [&](PlumeSystem& value) noexcept {
        const ObjectHandle targets[2] = {port, ObjectHandle()};
        return scene.Objects()
            .AssignReferences(scene.Access(), scene.system, value.userParameterObjects,
                              Span<const ObjectHandle>(targets))
            .IsOk();
    });
    const PackageWriteOptions cooked = CookedOptions();
    scene.profileSettings = cooked.profileSettings;
    scene.cookerVersion = cooked.cookerVersion;
    SystemCookOut out(scene.env.allocator);
    SystemCookOpener opener;
    Need(static_cast<bool>(scene.Cook(out, &opener)), "export port system cook failed");
    Array<uint8> bytes(allocator);
    Need(bytes.TryAppend(out.sink.Bytes()).IsOk(), "copy failed");
    return bytes;
}

// DebugDraw 시스템 패키지(id low) byte다(PU8g2 — 9.19.11절). User.Draw 기본 객체는 시스템 하위
// DebugDrawPort(선 상한 없음)이다.
inline Array<uint8> LoadCookedDebugDrawSystem(Allocator& allocator, uint64 low) noexcept {
    EnginePlumeCookScene scene;
    Need(scene.ready, "debug draw cook scene did not start");
    SystemCookShape shape;
    shape.systemLow = low;
    shape.callScript = false;
    shape.userDebugDraw = true;
    shape.spawnCount = LoadArraySpawnCount;
    scene.Build(shape);
    const ObjectHandle port = scene.NewInner<DebugDrawPort>(scene.system, LoadDebugDrawObjectName);
    scene.WithOwner<PlumeSystem>(scene.system, [&](PlumeSystem& value) noexcept {
        const ObjectHandle targets[1] = {port};
        return scene.Objects()
            .AssignReferences(scene.Access(), scene.system, value.userParameterObjects,
                              Span<const ObjectHandle>(targets))
            .IsOk();
    });
    const PackageWriteOptions cooked = CookedOptions();
    scene.profileSettings = cooked.profileSettings;
    scene.cookerVersion = cooked.cookerVersion;
    SystemCookOut out(scene.env.allocator);
    SystemCookOpener opener;
    Need(static_cast<bool>(scene.Cook(out, &opener)), "debug draw system cook failed");
    Array<uint8> bytes(allocator);
    Need(bytes.TryAppend(out.sink.Bytes()).IsOk(), "copy failed");
    return bytes;
}

// StaticMesh 시스템 패키지(id low) byte다(PU8g3b — 9.20.13절). User.SM 기본 객체는 시스템 하위
// StaticMeshPort(모드 mode, defaultMeshLow가 0이 아니면 그 메시 — 쿠킹이 Hard 의존으로 적으므로
// 의존 열기에 빈 메시 패키지를 둔다)다.
inline Array<uint8> LoadCookedStaticMeshSystem(Allocator& allocator, uint64 low,
                                               PlumeStaticMeshSourceMode mode,
                                               uint64 defaultMeshLow) noexcept {
    EnginePlumeCookScene scene;
    Need(scene.ready, "static mesh cook scene did not start");
    SystemCookShape shape;
    shape.systemLow = low;
    shape.callScript = false;
    shape.userStaticMesh = true;
    shape.spawnCount = LoadArraySpawnCount;
    scene.Build(shape);
    const ObjectHandle port =
        scene.NewInner<StaticMeshPort>(scene.system, LoadStaticMeshObjectName);
    StaticMeshPort& value = scene.At<StaticMeshPort>(port);
    value.sourceMode = mode;
    SystemCookOpener opener;
    RootRef<Package> meshPackage;
    if (defaultMeshLow != 0) {
        const AssetId mesh = SystemCookId(defaultMeshLow);
        Need(value.defaultMesh.TryAssign(mesh, StringView()).IsOk(), "default mesh was not set");
        (void)scene.NewRepresentative(mesh, TypeIdOf<StaticMesh>(), meshPackage);
        opener.Add(mesh, meshPackage.Handle());
    }

    scene.WithOwner<PlumeSystem>(scene.system, [&](PlumeSystem& system) noexcept {
        const ObjectHandle targets[1] = {port};
        return scene.Objects()
            .AssignReferences(scene.Access(), scene.system, system.userParameterObjects,
                              Span<const ObjectHandle>(targets))
            .IsOk();
    });
    const PackageWriteOptions cooked = CookedOptions();
    scene.profileSettings = cooked.profileSettings;
    scene.cookerVersion = cooked.cookerVersion;
    SystemCookOut out(scene.env.allocator);
    Need(static_cast<bool>(scene.Cook(out, &opener)), "static mesh system cook failed");
    Array<uint8> bytes(allocator);
    Need(bytes.TryAppend(out.sink.Bytes()).IsOk(), "copy failed");
    return bytes;
}

// SkeletalMesh 시스템 패키지(id low) byte다(PU8g4c — 9.21.12절). User.SK 기본 객체는 시스템 하위
// SkeletalMeshPort(모드 mode, defaultMeshLow가 0이 아니면 그 메시 — 쿠킹이 Hard 의존으로 적으므로
// 의존 열기에 빈 메시 패키지를 둔다)다.
inline Array<uint8> LoadCookedSkeletalMeshSystem(Allocator& allocator, uint64 low,
                                                 PlumeSkeletalMeshSourceMode mode,
                                                 uint64 defaultMeshLow) noexcept {
    EnginePlumeCookScene scene;
    Need(scene.ready, "skeletal mesh cook scene did not start");
    SystemCookShape shape;
    shape.systemLow = low;
    shape.callScript = false;
    shape.userSkeletalMesh = true;
    shape.spawnCount = LoadArraySpawnCount;
    scene.Build(shape);
    const ObjectHandle port =
        scene.NewInner<SkeletalMeshPort>(scene.system, LoadSkeletalMeshObjectName);
    SkeletalMeshPort& value = scene.At<SkeletalMeshPort>(port);
    value.sourceMode = mode;
    SystemCookOpener opener;
    RootRef<Package> meshPackage;
    if (defaultMeshLow != 0) {
        const AssetId mesh = SystemCookId(defaultMeshLow);
        Need(value.defaultMesh.TryAssign(mesh, StringView()).IsOk(), "default mesh was not set");
        (void)scene.NewRepresentative(mesh, TypeIdOf<SkeletalMesh>(), meshPackage);
        opener.Add(mesh, meshPackage.Handle());
    }

    scene.WithOwner<PlumeSystem>(scene.system, [&](PlumeSystem& system) noexcept {
        const ObjectHandle targets[1] = {port};
        return scene.Objects()
            .AssignReferences(scene.Access(), scene.system, system.userParameterObjects,
                              Span<const ObjectHandle>(targets))
            .IsOk();
    });
    const PackageWriteOptions cooked = CookedOptions();
    scene.profileSettings = cooked.profileSettings;
    scene.cookerVersion = cooked.cookerVersion;
    SystemCookOut out(scene.env.allocator);
    Need(static_cast<bool>(scene.Cook(out, &opener)), "skeletal mesh system cook failed");
    Array<uint8> bytes(allocator);
    Need(bytes.TryAppend(out.sink.Bytes()).IsOk(), "copy failed");
    return bytes;
}

// CollisionQuery 시스템 패키지(id low) byte다(PU8g5c — 9.22.8절). User.Col 기본 객체는 시스템 하위
// CollisionQueryPort다. numbers면 둘째 갱신 호출과 생성 호출을 더한다(번호 시험).
inline Array<uint8> LoadCookedCollisionSystem(Allocator& allocator, uint64 low,
                                              bool numbers) noexcept {
    EnginePlumeCookScene scene;
    Need(scene.ready, "collision query cook scene did not start");
    SystemCookShape shape;
    shape.systemLow = low;
    shape.callScript = false;
    shape.userCollisionQuery = true;
    shape.collisionSecondCall = numbers;
    shape.collisionSpawnCall = numbers;
    shape.spawnCount = LoadArraySpawnCount;
    scene.Build(shape);
    const ObjectHandle port =
        scene.NewInner<CollisionQueryPort>(scene.system, LoadCollisionObjectName);
    scene.WithOwner<PlumeSystem>(scene.system, [&](PlumeSystem& system) noexcept {
        const ObjectHandle targets[1] = {port};
        return scene.Objects()
            .AssignReferences(scene.Access(), scene.system, system.userParameterObjects,
                              Span<const ObjectHandle>(targets))
            .IsOk();
    });
    const PackageWriteOptions cooked = CookedOptions();
    scene.profileSettings = cooked.profileSettings;
    scene.cookerVersion = cooked.cookerVersion;
    SystemCookOut out(scene.env.allocator);
    SystemCookOpener opener;
    Need(static_cast<bool>(scene.Cook(out, &opener)), "collision query system cook failed");
    Array<uint8> bytes(allocator);
    Need(bytes.TryAppend(out.sink.Bytes()).IsOk(), "copy failed");
    return bytes;
}

// Float 배열 기본 객체 값(LoadArrayDefaults)이다.
inline void FillFloatDefaults(FloatArrayPort& port) noexcept {
    for (const float value : LoadArrayDefaults) {
        Need(port.values.TryPushBack(value).IsOk(), "array port default value failed");
    }
}

// 시험이 켜는 동안 모든 할당을 OutOfMemory로 돌려주는 allocator다(그 밖에는 SystemAllocator에
// 맡긴다). 할당 실패 시험이 한 호출 둘레에서만 켠다.
class CookLoadAllocator final : public Allocator {
public:
    Result<void*> Allocate(usize bytes, usize alignment, uint32 tag = 0) noexcept override {
        if (failing) {
            return Result<void*>::Failure(ErrorCode::OutOfMemory);
        }

        return inner_.Allocate(bytes, alignment, tag);
    }

    Result<void> Deallocate(void* address) noexcept override {
        return inner_.Deallocate(address);
    }

    bool failing = false;

private:
    SystemAllocator inner_;
};

// 쿠킹 시스템 매니페스트·로더·AssetManager·World다. 파괴 순서: World(loader가 항목을 놓는다) →
// AssetManager Shutdown → AssetManager.
struct CookLoadRig {
    CookLoadRig() noexcept
        : types(allocator), modules(types, allocator), names(allocator), manifest(allocator),
          files(allocator), paths(allocator), io(allocator), worker(allocator),
          extraLows(allocator), extraFiles(allocator), preparer(allocator), heldAssets(allocator) {
        ready = RegisterWorldTypes(modules).IsOk() && RegisterEnginePlumeTypes(modules).IsOk() &&
                RegisterMaterialTypes(modules).IsOk() &&
                RegisterPlumeTestFixturesTypes(modules).IsOk() && names.Initialize().IsOk();
        auto token = RegisterNativeClass<CookLoadActor>(types);
        auto fixedToken = RegisterNativeClass<CookLoadFixedActor>(types);
        auto box = RegisterNativeClass<engine_plume_collision_test::CollisionQueryBox>(types);
        ready = ready && token.IsOk() && fixedToken.IsOk() && box.IsOk();
        // 하나만 성공해도 그것은 소멸자가 놓는다.
        if (token) {
            actorToken = token.Value();
            registeredActor = true;
        }

        if (fixedToken) {
            fixedActorToken = fixedToken.Value();
            registeredFixedActor = true;
        }

        if (box) {
            boxToken = box.Value();
            registeredBox = true;
        }

        subsystemTypes[0] = ComponentAssetLoader::Type();
        subsystemTypes[1] = PlumeWorldSubsystem::Type();
    }

    ~CookLoadRig() noexcept {
        if (world) {
            CHECK(world->Shutdown());
            if (afterShutdown != nullptr) {
                afterShutdown(afterShutdownUser, *world);
            }

            world.Reset();
        }

        heldAssets.Clear();
        if (manager) {
            CHECK(manager->Shutdown());
        }

        manager.Reset();
        if (registeredBox) {
            CHECK(types.Unregister(boxToken).IsOk());
        }

        if (registeredActor) {
            CHECK(types.Unregister(actorToken).IsOk());
        }

        if (registeredFixedActor) {
            CHECK(types.Unregister(fixedActorToken).IsOk());
        }

        CHECK(modules.Unregister());
    }

    // 쿠킹 패키지 file을 매니페스트·IO 목록에 더한다(id 오름차순으로 부른다).
    bool AddFile(uint64 low, Array<uint8> file) noexcept {
        auto added = manifest.entries.TryEmplaceBack(allocator);
        if (file.IsEmpty() || !added || !FillLoaderEntry(allocator, *added.Value(), file, low)) {
            return false;
        }

        StringBuilder<128> path(allocator);
        String copy(allocator);
        // 경로는 실제 에셋 id로 만든다(LoaderPackagePath는 FixedId를 쓴다).
        return path.TryAppend(LoadCookedRoot).IsOk() && path.TryAppendAscii('/').IsOk() &&
               AppendCookedPackagePath(path, added.Value()->asset, added.Value()->packageHash)
                   .IsOk() &&
               copy.TryAssign(path.View()).IsOk() && paths.TryPushBack(Move(copy)).IsOk() &&
               files.TryPushBack(Move(file)).IsOk();
    }

    // 정상 시스템과 손상 시스템을 쓰고 AssetManager를 시작한다. ports면 포트 시스템도 쓰고
    // (9.10.7절 시험), tickPorts면 Tick 포트 시스템 둘을, arrayPorts면 배열 포트 시스템 둘을 쓴다
    // (9.13.9절 시험). exportPorts면 Export 포트 시스템을 쓴다(9.15.11절 시험). debugDraw면
    // DebugDraw 시스템을 쓴다(9.19.11절 시험).
    bool StartAssets(bool ports = false, bool tickPorts = false, bool arrayPorts = false,
                     bool exportPorts = false, bool debugDraw = false) noexcept {
        if (!ready ||
            !AddFile(SystemCookSystemLow,
                     LoadCookedSystem(allocator, SystemCookSystemLow, false)) ||
            !AddFile(LoadCorruptLow, LoadCookedSystem(allocator, LoadCorruptLow, true)) ||
            !AddFile(LoadObjectLow, LoadCookedSystem(allocator, LoadObjectLow, false, true))) {
            return false;
        }

        auto scale = [](float value) noexcept {
            return [value](PlumeFixturePort& port) noexcept { port.scale = value; };
        };
        auto tickFirst = [](uint32 first) noexcept {
            return [first](PlumeFixtureTickPort& port) noexcept {
                port.tickFirst = static_cast<int32>(first);
                port.tickLast = LoadTickNoLast;
            };
        };
        if (ports && !AddFile(LoadPortLow, LoadCookedUserPortSystem<PlumeFixturePort>(
                                               allocator, LoadPortLow, false, true,
                                               scale(LoadPortDefaultScale)))) {
            return false;
        }

        if (tickPorts &&
            (!AddFile(LoadTickPortLow, LoadCookedUserPortSystem<PlumeFixtureTickPort>(
                                           allocator, LoadTickPortLow, true, true,
                                           tickFirst(PlumeLateUpdatePhase))) ||
             !AddFile(LoadTickFramelessLow, LoadCookedUserPortSystem<PlumeFixtureTickPort>(
                                                allocator, LoadTickFramelessLow, true, false,
                                                tickFirst(PlumeLateUpdatePhase))))) {
            return false;
        }

        auto empty = [](auto&) noexcept {};
        if (arrayPorts &&
            (!AddFile(LoadArrayPortLow, LoadCookedArrayPortSystem<FloatArrayPort>(
                                            allocator, LoadArrayPortLow, "FloatArrayPort", "float",
                                            false, FillFloatDefaults, false, true)) ||
             !AddFile(LoadArrayCurveLow, LoadCookedArrayPortSystem<FloatArrayPort>(
                                             allocator, LoadArrayCurveLow, "FloatArrayPort",
                                             "float", true, FillFloatDefaults)) ||
             !AddFile(LoadArrayPositionLow, LoadCookedArrayPortSystem<PositionArrayPort>(
                                                allocator, LoadArrayPositionLow,
                                                "PositionArrayPort", "position", false, empty)) ||
             !AddFile(LoadArrayMatrixLow, LoadCookedArrayPortSystem<MatrixArrayPort>(
                                              allocator, LoadArrayMatrixLow, "MatrixArrayPort",
                                              "matrix", false, empty)) ||
             !AddFile(LoadArrayWriteLow, LoadCookedArrayPortSystem<FloatArrayPort>(
                                             allocator, LoadArrayWriteLow, "FloatArrayPort",
                                             "float", false, FillFloatDefaults, true)))) {
            return false;
        }

        if (exportPorts &&
            (!AddFile(LoadExportLow, LoadCookedExportSystem(allocator, LoadExportLow)) ||
             !AddFile(LoadExportWarmupLow, LoadCookedExportSystem(allocator, LoadExportWarmupLow,
                                                                  LoadExportWarmupTicks)))) {
            return false;
        }

        if (debugDraw &&
            !AddFile(LoadDebugDrawLow, LoadCookedDebugDrawSystem(allocator, LoadDebugDrawLow))) {
            return false;
        }

        if (staticMeshes && !AddStaticMeshFiles()) {
            return false;
        }

        if (skeletalMeshes && !AddSkeletalMeshFiles()) {
            return false;
        }

        if (collision &&
            (!AddFile(LoadCollisionLow,
                      LoadCookedCollisionSystem(allocator, LoadCollisionLow, false)) ||
             !AddFile(LoadCollisionNumbersLow,
                      LoadCookedCollisionSystem(allocator, LoadCollisionNumbersLow, true)))) {
            return false;
        }

        // 시험이 더 넣은 패키지다(id 오름차순 — 위 패키지보다 큰 id).
        for (usize index = 0; index < extraLows.Size(); ++index) {
            if (!AddFile(extraLows[index], Move(extraFiles[index]))) {
                return false;
            }
        }

        FillManifestHeader(manifest);
        if (!ValidateCookedManifest(manifest, allocator)) {
            return false;
        }

        for (usize index = 0; index < files.Size(); ++index) {
            if (!io.Add(paths[index].View(), files[index].View())) {
                return false;
            }
        }

        AssetManagerConfig config;
        // 다시 저장하는 시험(자산 새 판)은 준비자가 있는 관리자다(에디터와 같다).
        if (refreshable) {
            for (const CookedManifestEntry& entry : manifest.entries) {
                if (!preparer.Save(entry)) {
                    return false;
                }
            }

            config.preparer = &preparer;
        }

        config.loader.allocator = &allocator;
        config.loader.types = &types;
        config.loader.manifest = &manifest;
        config.loader.cookedRoot = LoadCookedRoot;
        config.loader.runtimeProfile = LoadProfile;
        config.loader.io = &io;
        config.loader.worker = &worker;
        config.registryContext = ContextId{LoadManagerContextHigh, 1};
        config.registryOptions.names = &names;
        auto made = UniquePtr<AssetManager>::TryMake(allocator, config);
        if (!made) {
            return false;
        }

        manager = Move(made.Value());
        return manager->Initialize().IsOk();
    }

    // StaticMesh 시스템 둘과 메시 셋을 쓴다(staticMeshes — id 오름차순).
    bool AddStaticMeshFiles() noexcept {
        using namespace rocks::static_mesh_package_test;
        UniquePtr<ObjectRegistry> source = MakeMeshSourceRegistry(
            allocator, types, names, ContextId{LoadMeshSourceContextHigh, 1});
        if (!source ||
            !AddFile(LoadStaticMeshLow,
                     LoadCookedStaticMeshSystem(allocator, LoadStaticMeshLow,
                                                PlumeStaticMeshSourceMode::Default,
                                                LoadMeshThreeQuads)) ||
            !AddFile(LoadStaticMeshParentLow,
                     LoadCookedStaticMeshSystem(allocator, LoadStaticMeshParentLow,
                                                PlumeStaticMeshSourceMode::AttachParent, 0))) {
            return false;
        }

        for (const uint64 low : {LoadMeshThreeQuads, LoadMeshOneQuad, LoadMeshTwoQuads}) {
            auto fill = [&](StaticMesh& mesh, MemoryBulkSource& bulk) noexcept {
                mesh.renderData.box =
                    Box<double>(Vec3d(-100.0, -100.0, -100.0), Vec3d(100.0, 100.0, 100.0));
                mesh.renderData.sphereRadius = 200.0;
                return AddQuadLod(mesh, bulk, allocator, LoadMeshQuads(low));
            };
            if (!AddFile(low,
                         WriteStaticMeshPackage(allocator, *source, SystemCookId(low), fill))) {
                return false;
            }
        }

        return true;
    }

    // SkeletalMesh 시스템 둘, 스켈레톤, 스킨 메시 둘을 쓴다(skeletalMeshes — id 오름차순).
    bool AddSkeletalMeshFiles() noexcept {
        using namespace rocks::skeletal_mesh_package_test;
        UniquePtr<ObjectRegistry> source = static_mesh_package_test::MakeMeshSourceRegistry(
            allocator, types, names, ContextId{LoadSkinnedSourceContextHigh, 1});
        const AssetId meshes[2] = {SystemCookId(LoadSkinnedOneQuad),
                                   SystemCookId(LoadSkinnedTwoQuads)};
        const uint32 quads[2] = {LoadSkinnedQuads(LoadSkinnedOneQuad),
                                 LoadSkinnedQuads(LoadSkinnedTwoQuads)};
        SkeletalPackageSet packages(allocator);
        if (!source ||
            !WriteSkeletalPackages(allocator, *source, names, SystemCookId(LoadSkeletonPackage),
                                   Span<const AssetId>(meshes), Span<const uint32>(quads),
                                   packages) ||
            !AddFile(LoadSkeletalMeshLow,
                     LoadCookedSkeletalMeshSystem(allocator, LoadSkeletalMeshLow,
                                                  PlumeSkeletalMeshSourceMode::Default,
                                                  LoadSkinnedOneQuad)) ||
            !AddFile(LoadSkeletalMeshParentLow,
                     LoadCookedSkeletalMeshSystem(allocator, LoadSkeletalMeshParentLow,
                                                  PlumeSkeletalMeshSourceMode::AttachParent, 0)) ||
            !AddFile(LoadSkeletonPackage, Move(packages.skeleton))) {
            return false;
        }

        return AddFile(LoadSkinnedOneQuad, Move(packages.meshes[0])) &&
               AddFile(LoadSkinnedTwoQuads, Move(packages.meshes[1]));
    }

    // World를 만들고 시작한다. 편집 World(kind Editor)는 BeginPlay하지 않는다(배열 포트 설정 거절
    // 시험 — 9.13.6절).
    bool StartWorld(WorldKind kind = WorldKind::Game) noexcept {
        WorldDesc desc;
        desc.name = "PlumeCookLoads";
        desc.context = {0x504c4c4f4144ull, 1};
        desc.timeStep = {LoadFrameSeconds, 0.25, 8};
        desc.kind = kind;
        // lineBatch면 LineBatchSubsystem을 Plume 뒤에 더한다(DebugDraw 시험 — 9.19.11절). physics면
        // PhysicsWorldSubsystem을, extraSubsystem이 있으면 그것을 그 뒤에 더한다(CollisionQuery
        // 흐름 시험 — 9.22.8절).
        constexpr usize BaseSubsystems = 2;
        usize count = BaseSubsystems;
        if (lineBatch) {
            subsystemTypes[count++] = LineBatchSubsystem::Type();
        }

        if (physics) {
            subsystemTypes[count++] = PhysicsWorldSubsystem::Type();
        }

        if (extraSubsystem.HasValue()) {
            subsystemTypes[count++] = extraSubsystem.Value();
        }

        if (secondSubsystem.HasValue()) {
            subsystemTypes[count++] = secondSubsystem.Value();
        }

        if (thirdSubsystem.HasValue()) {
            subsystemTypes[count++] = thirdSubsystem.Value();
        }

        if (materialCollections) {
            subsystemTypes[count++] = ParameterCollectionSubsystem::Type();
        }

        desc.subsystems = Span<const WorldSubsystemType>(subsystemTypes, count);
        // override 이름은 World name pool 이름이다(객체 override 시험).
        desc.objects.names = &names;
        desc.outerSubsystems = outerSubsystems;
        auto created = UniquePtr<World>::TryMake(allocator, allocator, types, desc);
        if (!created) {
            return false;
        }

        world = Move(created.Value());
        // 머티리얼 컬렉션 값은 같은 관리자를 묶는다(같은 이름 pool — 12.13.4절).
        return world->Initialize().IsOk() &&
               world->GetSubsystem<ComponentAssetLoader>()->BindManager(*manager).IsOk() &&
               (!materialCollections || world->GetSubsystem<ParameterCollectionSubsystem>()
                                            ->BindManager(*manager)
                                            .IsOk()) &&
               (kind == WorldKind::Editor || world->BeginPlay().IsOk());
    }

    // 패키지 low를 file 내용으로 다시 저장하고 관리자에게 바꾼 것을 알린다(refreshable — 에디터
    // 저장과 같다). 새 판은 그 뒤 요청하는 쪽이 받는다.
    bool Resave(uint64 low, Array<uint8> file) noexcept {
        CookedManifestEntry entry(allocator);
        StringBuilder<128> path(allocator);
        String copy(allocator);
        if (!refreshable || file.IsEmpty() || !FillLoaderEntry(allocator, entry, file, low) ||
            !path.TryAppend(LoadCookedRoot).IsOk() || !path.TryAppendAscii('/').IsOk() ||
            !AppendCookedPackagePath(path, entry.asset, entry.packageHash).IsOk() ||
            !copy.TryAssign(path.View()).IsOk() || !paths.TryPushBack(Move(copy)).IsOk() ||
            !files.TryPushBack(Move(file)).IsOk() ||
            !io.Add(paths[paths.Size() - 1].View(), files[files.Size() - 1].View()) ||
            !preparer.Save(entry)) {
            return false;
        }

        const AssetId asset = entry.asset;
        return manager->RefreshAssets(Span<const AssetId>(&asset, 1)).IsOk();
    }

    // 로더 IO·worker를 내보내며 Pump를 로더 단위가 없어질 때까지 되풀이한다(횟수 상한).
    // 자산 하나를 실어 시험이 끝날 때까지 쥔다(게임 코드가 자산 참조를 쥐는 것과 같다 — 컬렉션
    // subsystem은 실린 자산만 쓴다, 12.12.4절).
    bool Hold(AssetId asset) noexcept {
        AssetRequest request;
        request.id = asset;
        auto lease = manager->LoadBlocking(request, "PlumeCook.Hold");
        return lease && heldAssets.TryPushBack(Move(lease.Value())).IsOk();
    }

    bool Settle() noexcept {
        constexpr uint32 SettleRounds = 1000;
        for (uint32 round = 0; round < SettleRounds; ++round) {
            io.Complete();
            worker.RunAll();
            if (!manager->Pump()) {
                return false;
            }

            AssetManagerSnapshot snapshot(allocator);
            if (!manager->Describe(snapshot)) {
                return false;
            }

            if (snapshot.loader.units.IsEmpty() && io.held.IsEmpty() && worker.pending.IsEmpty() &&
                io.active == 0) {
                return true;
            }
        }

        return false;
    }

    // 지연 Spawn한 actor에 효과 컴포넌트를 붙여 시스템(id와 하위 객체 경로)을 정하고
    // FinishSpawning한다(등록이 요청한다).
    ObjectHandle Spawn(AssetId system, StringView objectPath = StringView()) noexcept {
        return SpawnWith(system, objectPath, [](EffectComponent&) noexcept {});
    }

    // Spawn과 같고 등록 전(FinishSpawning 앞)에 before(효과)를 부른다.
    template <class Before>
    ObjectHandle SpawnWith(AssetId system, StringView objectPath, Before&& before) noexcept {
        auto spawned = world->SpawnActorDeferred<CookLoadActor>();
        Need(static_cast<bool>(spawned), "actor was not spawned");
        auto added = world->AddComponent<EffectComponent>(spawned.Value());
        Need(static_cast<bool>(added), "effect component was not added");
        bool set = false;
        Need(world->With<EffectComponent>(added.Value(),
                                          [&](EffectComponent& effect) noexcept {
                                              SoftObjectRef<PlumeSystem> reference(allocator);
                                              set =
                                                  reference.TryAssign(system, objectPath).IsOk() &&
                                                  effect.SetSystem(reference).IsOk();
                                              before(effect);
                                              return Result<void>::Success();
                                          })
                     .IsOk() &&
                 set,
             "system was not set");
        Need(world->FinishSpawning(spawned.Value()).IsOk(), "actor did not finish spawning");
        return added.Value();
    }

    template <class Function>
    void On(ObjectHandle component, Function&& function) noexcept {
        Need(world
                 ->With<EffectComponent>(component,
                                         [&](EffectComponent& effect) noexcept {
                                             function(effect);
                                             return Result<void>::Success();
                                         })
                 .IsOk(),
             "effect component was not reached");
    }

    // 효과 컴포넌트의 리플렉션 배열 원소를 지운다(Details·undo와 같은 길 — Apply가 다시 맞춘다).
    Result<void> RemovePath(ObjectHandle component, const char* text) noexcept {
        auto lease = types.Acquire(ObjectTypeIdOf<EffectComponent>());
        if (!lease) {
            return Result<void>::Failure(lease.Error());
        }

        PropertyPathBuffer path;
        if (auto parsed = ParsePropertyPath(lease.Value(), text, path); !parsed) {
            return parsed;
        }

        return PathRemoveElement(world->Objects(), world->Access(), component, path.View());
    }

    // World Registry 포트 객체(override 사본)를 Port&로 고친다.
    template <class Port, class Function>
    void EditPort(ObjectHandle port, Function&& function) noexcept {
        Need(world
                 ->With<Port>(port,
                              [&](Port& value) noexcept {
                                  function(value);
                                  return Result<void>::Success();
                              })
                 .IsOk(),
             "port object was not reached");
    }

    bool IsActive(ObjectHandle component) noexcept {
        bool active = false;
        On(component, [&](EffectComponent& effect) noexcept {
            active = effect.IsActive() && !effect.Effect().IsNull();
        });
        return active;
    }

    const PlumeSystemRuntimeData* DataOf(ObjectHandle component) noexcept {
        const PlumeSystemRuntimeData* data = nullptr;
        On(component, [&](EffectComponent& effect) noexcept { data = effect.SystemData().Get(); });
        return data;
    }

    bool Tick() noexcept {
        return world->Tick(LoadFrameSeconds).IsOk();
    }

    ComponentAssetLoader& Loader() noexcept {
        return *world->GetSubsystem<ComponentAssetLoader>();
    }

    // id 패키지 파일의 IO 완료 오류를 둔다.
    bool FailIo(uint64 low, ErrorCode error) noexcept {
        for (usize index = 0; index < manifest.entries.Size(); ++index) {
            if (manifest.entries[index].asset == SystemCookId(low)) {
                TestPackageIo::File* file = io.FindFile(paths[index].View());
                if (file == nullptr) {
                    return false;
                }

                file->completeError = error;
                return true;
            }
        }

        return false;
    }

    CookLoadAllocator allocator;
    TypeRegistry types;
    ModuleRegistration modules;
    TypeRegistrationToken actorToken{};
    TypeRegistrationToken fixedActorToken{};
    TypeRegistrationToken boxToken{};
    bool registeredActor = false;
    bool registeredFixedActor = false;
    bool registeredBox = false;
    NamePool names;
    CookedManifest manifest;
    Array<Array<uint8>> files;
    Array<String> paths;
    TestPackageIo io;
    TestLoaderWorker worker;
    UniquePtr<AssetManager> manager;
    WorldSubsystemType subsystemTypes[8];
    UniquePtr<World> world;
    bool ready = false;
    // StartWorld 전에 고른다: World에 LineBatchSubsystem을 넣는가다.
    bool lineBatch = false;
    // StartAssets 전에 고른다: StaticMesh 시스템·메시 패키지를 쓰는가다(PU8g3b — 9.20.13절).
    bool staticMeshes = false;
    // StartAssets 전에 고른다: SkeletalMesh 시스템·스켈레톤·스킨 메시 패키지를 쓰는가다(PU8g4c —
    // 9.21.12절).
    bool skeletalMeshes = false;
    // StartAssets 전에 고른다: CollisionQuery 시스템 셋을 쓰는가다(PU8g5c — 9.22.8절).
    bool collision = false;
    // StartWorld 전에 고른다: World에 PhysicsWorldSubsystem을 넣는가와 더할 시험 Subsystem이다.
    bool physics = false;
    Optional<WorldSubsystemType> extraSubsystem;
    // StartWorld 전에 고른다: extraSubsystem 뒤에 더할 두 번째 시험 Subsystem이다(채널 시험의 단계
    // 탐침 — 12.14.12절).
    Optional<WorldSubsystemType> secondSubsystem;
    // StartWorld 전에 고른다: secondSubsystem 뒤에 더할 세 번째 Subsystem과 World의 바깥 계층
    // 창이다 (채널 Sparks 시험이 ScriptWorldSubsystem과 그 session을 준다 — 12.14.9절).
    Optional<WorldSubsystemType> thirdSubsystem;
    OuterSubsystemLookup outerSubsystems;
    // World::Shutdown 뒤 World를 지우기 전에 부른다(Sparks session의 EndWorld — 12.14.9절).
    void (*afterShutdown)(void* user, World& world) = nullptr;
    void* afterShutdownUser = nullptr;
    // StartWorld 전에 고른다: World에 머티리얼 컬렉션 값(ParameterCollectionSubsystem)을 넣고 같은
    // 관리자를 묶는가다(PU11a3 — 12.13.9절).
    bool materialCollections = false;
    // StartAssets 전에 고른다: 더 쓸 쿠킹 패키지(id 아래 값과 byte — 컬렉션 로드 시험, 12.12.12절).
    Array<uint64> extraLows;
    Array<Array<uint8>> extraFiles;
    // StartAssets 전에 고른다: Resave로 패키지를 다시 저장하는가다(준비자가 있는 관리자).
    bool refreshable = false;
    asset_test::SavedEntriesPreparer preparer;
    // Hold가 쥔 자산이다(World를 끝낸 뒤·관리자 Shutdown 전에 놓는다).
    Array<AssetLease> heldAssets;
};

// 슬롯 0 이미터 입자 중 float 속성 name이 value인 수다.
inline int32 FloatRows(CookLoadRig& rig, ObjectHandle component, StringView name,
                       float value) noexcept {
    int32 count = 0;
    rig.On(component, [&](EffectComponent& effect) noexcept {
        const PlumeSystemInstance* instance = effect.Instance();
        const PlumeSystemRuntimeData* data = effect.SystemData().Get();
        if (instance == nullptr || data == nullptr) {
            return;
        }

        const PlumeDataSetLayout& layout = data->compiled.emitters[0].particleLayout;
        auto found = layout.FindVariable(name);
        const ParticleBuffer* buffer = instance->Emitter(0).Particles().CurrentData();
        if (!found || buffer == nullptr) {
            return;
        }

        const float* column = buffer->FloatComponent(layout.Variable(found.Value()).floatStart);
        for (int32 row = 0; row < instance->Emitter(0).NumParticles(); ++row) {
            count += column[row] == value ? 1 : 0;
        }
    });
    return count;
}

// 슬롯 0 이미터 입자 중 int 속성 name이 value인 수다.
inline int32 IntRows(CookLoadRig& rig, ObjectHandle component, StringView name,
                     int32 value) noexcept {
    int32 count = 0;
    rig.On(component, [&](EffectComponent& effect) noexcept {
        const PlumeSystemInstance* instance = effect.Instance();
        const PlumeSystemRuntimeData* data = effect.SystemData().Get();
        if (instance == nullptr || data == nullptr) {
            return;
        }

        const PlumeDataSetLayout& layout = data->compiled.emitters[0].particleLayout;
        auto found = layout.FindVariable(name);
        const ParticleBuffer* buffer = instance->Emitter(0).Particles().CurrentData();
        if (!found || buffer == nullptr) {
            return;
        }

        const int32* column = buffer->Int32Component(layout.Variable(found.Value()).int32Start);
        for (int32 row = 0; row < instance->Emitter(0).NumParticles(); ++row) {
            count += column[row] == value ? 1 : 0;
        }
    });
    return count;
}

} // namespace rocks::plume_system_cook_load_test

#endif
