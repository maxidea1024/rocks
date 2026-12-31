#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "PlumeSystemCookLoadRig.h"

#include <AssetRuntime/PackageReader.h>
#include <AssetRuntime/PackageTags.h>
#include <Base/InitializerList.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/Quaternion.h>
#include <Core/Math/Transform.h>
#include <Core/Math/Vector3.h>
#include <Core/Move.h>
#include <Core/Text/StringBuilder.h>
#include <EnginePlume/PlumeStaticMeshSourceMode.h>
#include <EnginePlume/StaticMeshPort.generated.h>
#include <EnginePlume/StaticMeshPort.h>
#include <PlumeSchema/PlumeCookOutTags.h>
#include <World/Actor.h>
#include <World/SceneComponent.h>
#include <WorldIntegration/Actors/StaticMeshActor.generated.h>
#include <WorldIntegration/Actors/StaticMeshActor.h>
#include <WorldIntegration/Components/StaticMeshComponent.generated.h>
#include <WorldIntegration/Components/StaticMeshComponent.h>

// PU8g3b StaticMesh 포트 쿠킹·끝에서 끝 시험이다(Docs/Design/Plume/09-DataPorts/
// 09.20.10-Pu8g3EditorTestsDecisions.ko.md 9.20.11·9.20.13절 "쿠킹·끝에서 끝"·"컴포넌트 API 셋").
// 쿠킹 의존(모드 다섯 — PUD347), 쿠킹한 시스템(User.SM, 입자 갱신이 RandomTriangle →
// GetTriangleWS 위치를 씀)을 효과 컴포넌트로 돌린 입자 위치가 메시 표면 위인지(기본 메시·붙은
// 부모 StaticMeshActor), 효과 컴포넌트 API 셋(SetStaticMeshPortMesh·Component·InstanceIndex)을
// 본다. User 포트 override가 쿠킹 시스템을 요구하므로 이 모듈의 쿠킹 로드 틀을 쓴다.
namespace rocks::plume_static_mesh_cook_test {

using namespace rocks::plume_system_cook_load_test;
using Mode = PlumeStaticMeshSourceMode;

namespace {

// User 포트 이름(User. 뒤)이다: 장면의 User.SM, 포트 시스템의 User.Px(시험 포트), 없는 이름.
constexpr StringView MeshPortName = "SM";
constexpr StringView FixturePortName = "Px";
constexpr StringView MissingPortName = "Nothing";
// 메시 사각형 수별 정점 수다(LOD 0 — 사각형마다 꼭짓점 넷).
constexpr int32 ThreeQuadVertices = 12;
constexpr int32 OneQuadVertices = 4;
constexpr int32 TwoQuadVertices = 8;
// 입자 위치가 메시 표면 위인지 보는 거리(cm — 9.20.13절)다.
constexpr double SurfaceTolerance = 1.0e-3;
constexpr StringView ComponentNullWarning =
    "StaticMeshComponent in \"Set Static Mesh Port Component\" is NULL, OverrideName \"{Name}\", "
    "skipping.";
constexpr StringView MeshNullWarning =
    "StaticMesh in \"Set Static Mesh Port Mesh\" is NULL, OverrideName \"{Name}\", skipping.";
constexpr StringView OverrideWarning = "Effect user port {Name} could not be overridden ({Error})";

// 쿠킹 패키지 bytes의 asset Hard 의존 수다.
usize HardCount(Allocator& allocator, Span<const uint8> bytes, AssetId asset) noexcept {
    PackageReadOptions read;
    read.expectedKind = PackageKind::Cooked;
    auto contents = ReadPackage(allocator, bytes, read);
    Need(static_cast<bool>(contents), "cooked package was not read");
    usize count = 0;
    for (const PackageDependencyEntry& entry : contents.Value().dependencies) {
        count += entry.asset == asset && entry.kind == PackageDependencyKind::Hard ? 1 : 0;
    }

    return count;
}

// 메시 id(아래 값) 참조다.
SoftObjectRef<StaticMesh> MeshRef(Allocator& allocator, uint64 low) noexcept {
    SoftObjectRef<StaticMesh> reference(allocator);
    Need(reference.TryAssign(SystemCookId(low), StringView()).IsOk(), "mesh reference failed");
    return reference;
}

// 로드와 tick을 번갈아 돌린다(메시 로드 요청 → 상주 → 다시 만들기 → 입자 갱신).
void Run(CookLoadRig& rig) noexcept {
    constexpr uint32 Rounds = 3;
    for (uint32 round = 0; round < Rounds; ++round) {
        REQUIRE(rig.Settle());
        REQUIRE(rig.Tick());
    }

    REQUIRE(rig.Settle());
}

// StaticMesh 시스템·메시와 포트 시스템을 쓰고 게임 World를 시작한다.
void Start(CookLoadRig& rig) noexcept {
    rig.staticMeshes = true;
    Need(rig.StartAssets(true) && rig.StartWorld(), "static mesh cook rig did not start");
}

// 슬롯 0 이미터 입자 중 MeshCount가 count인 행이다(새로 생긴 행은 갱신 전이라 0).
int32 CountRows(CookLoadRig& rig, ObjectHandle component, int32 count) noexcept {
    return IntRows(rig, component, SystemCookMeshCountName, count);
}

// 효과의 지금 입자 수다(효과가 없으면 −1).
int32 ParticleRows(CookLoadRig& rig, ObjectHandle component) noexcept {
    int32 rows = -1;
    rig.On(component, [&](EffectComponent& effect) noexcept {
        if (const PlumeSystemInstance* instance = effect.Instance()) {
            rows = instance->Emitter(0).NumParticles();
        }
    });
    return rows;
}

// MeshCount가 count인 행의 MeshPos를 toWorld 역변환으로 메시 공간에 옮겨 사각형 quads개(z = 0
// 평면 — static_mesh_package_test::AddQuadLod) 위인지 본다. 본 행 수이고, 위가 아닌 행이 있으면
// −1이다.
int32 SurfaceRows(CookLoadRig& rig, ObjectHandle component, int32 count, uint32 quads,
                  const Transform& toWorld) noexcept {
    using static_mesh_package_test::QuadSize;
    int32 rows = 0;
    bool off = false;
    rig.On(component, [&](EffectComponent& effect) noexcept {
        const PlumeSystemInstance* instance = effect.Instance();
        const PlumeSystemRuntimeData* data = effect.SystemData().Get();
        if (instance == nullptr || data == nullptr) {
            return;
        }

        const PlumeDataSetLayout& layout = data->compiled.emitters[0].particleLayout;
        auto counts = layout.FindVariable(SystemCookMeshCountName);
        auto positions = layout.FindVariable(SystemCookMeshPositionName);
        const ParticleBuffer* buffer = instance->Emitter(0).Particles().CurrentData();
        if (!counts || !positions || buffer == nullptr) {
            off = true;
            return;
        }

        const int32* countColumn =
            buffer->Int32Component(layout.Variable(counts.Value()).int32Start);
        const uint32 first = layout.Variable(positions.Value()).floatStart;
        const float* xs = buffer->FloatComponent(first);
        const float* ys = buffer->FloatComponent(first + 1);
        const float* zs = buffer->FloatComponent(first + 2);
        const double size = static_cast<double>(QuadSize);
        for (int32 row = 0; row < instance->Emitter(0).NumParticles(); ++row) {
            if (countColumn[row] != count) {
                continue;
            }

            ++rows;
            auto local = toWorld.TryInverseTransformPoint(Vec3d(xs[row], ys[row], zs[row]));
            if (!local) {
                off = true;
                continue;
            }

            const Vec3d at = local.Value();
            bool inside = false;
            for (uint32 quad = 0; quad < quads; ++quad) {
                const double left = static_cast<double>(quad) * 2.0 * size;
                inside = inside || (at.x >= left - SurfaceTolerance &&
                                    at.x <= left + size + SurfaceTolerance &&
                                    at.y >= -SurfaceTolerance && at.y <= size + SurfaceTolerance);
            }

            off = off || !inside || math::Abs(at.z) > SurfaceTolerance;
        }
    });
    return off ? -1 : rows;
}

// 쿠킹 장면에 User.SM 기본 객체(모드 mode, 기본 메시 defaultLow·미리보기 메시 previewLow — 0이면
// 비움)를 두고 의존 열기에 두 메시 패키지를 넣는다.
void AddMeshPort(EnginePlumeCookScene& scene, SystemCookOpener& opener,
                 RootRef<Package> (&packages)[2], Mode mode, uint64 defaultLow, uint64 previewLow,
                 bool second = false) noexcept {
    auto make = [&](StringView name, uint64 preview) noexcept {
        const ObjectHandle made = scene.NewInner<StaticMeshPort>(scene.system, name);
        StaticMeshPort& value = scene.At<StaticMeshPort>(made);
        value.sourceMode = mode;
        Need(value.defaultMesh.TryAssign(SystemCookId(defaultLow), StringView()).IsOk() &&
                 value.previewMesh.TryAssign(SystemCookId(preview), StringView()).IsOk(),
             "port meshes were not set");
        return made;
    };
    const ObjectHandle port = make(LoadStaticMeshObjectName, previewLow);
    // 두 번째 포트(User.SM2)는 같은 기본 메시를 둔다(미리보기도 같은 메시 — 새 대표 없음).
    const ObjectHandle other =
        second ? make(LoadStaticMeshSecondObjectName, defaultLow) : ObjectHandle{};
    const uint64 lows[2] = {defaultLow, previewLow};
    usize made = 0;
    for (usize index = 0; index < 2; ++index) {
        if (index == 1 && previewLow == defaultLow) {
            break;
        }

        const AssetId mesh = SystemCookId(lows[index]);
        (void)scene.NewRepresentative(mesh, TypeIdOf<StaticMesh>(), packages[made]);
        opener.Add(mesh, packages[made].Handle());
        ++made;
    }

    scene.WithOwner<PlumeSystem>(scene.system, [&](PlumeSystem& system) noexcept {
        const ObjectHandle targets[2] = {port, other};
        return scene.Objects()
            .AssignReferences(scene.Access(), scene.system, system.userParameterObjects,
                              Span<const ObjectHandle>(targets, second ? 2 : 1))
            .IsOk();
    });
}

// 지연 Spawn한 actor(CookLoadActor)에 메시 mesh인 정적 메시 컴포넌트를 root로 두고 끝낸다.
ObjectHandle SpawnMeshComponent(CookLoadRig& rig, uint64 mesh) noexcept {
    auto actor = rig.world->SpawnActorDeferred<CookLoadActor>();
    Need(static_cast<bool>(actor), "mesh actor was not spawned");
    auto added = rig.world->AddComponent<StaticMeshComponent>(actor.Value());
    Need(static_cast<bool>(added), "mesh component was not added");
    const SoftObjectRef<StaticMesh> reference = MeshRef(rig.allocator, mesh);
    auto set = rig.world->With<StaticMeshComponent>(
        added.Value(), [&](StaticMeshComponent& component) noexcept {
            return component.SetStaticMesh(reference).IsOk();
        });
    Need(set && set.Value(), "component mesh was not set");
    Need(rig.world->FinishSpawning(actor.Value()).IsOk(), "mesh actor did not finish spawning");
    return added.Value();
}

// StaticMeshActor(root 메시 mesh, 변환 at)를 지연 Spawn하고 root 아래에 효과 컴포넌트(system)를
// 붙여 끝낸다(StaticMeshActor.h 사용 예의 차례 — root는 PreAwake가 재사용한다).
ObjectHandle SpawnOnMeshActor(CookLoadRig& rig, uint64 system, uint64 mesh,
                              const Transform& at) noexcept {
    auto actor = rig.world->SpawnActorDeferred<StaticMeshActor>();
    Need(static_cast<bool>(actor), "static mesh actor was not spawned");
    auto root = rig.world->AddComponent<StaticMeshComponent>(actor.Value());
    Need(static_cast<bool>(root), "static mesh actor root was not added");
    const SoftObjectRef<StaticMesh> reference = MeshRef(rig.allocator, mesh);
    auto placed = rig.world->With<StaticMeshComponent>(
        root.Value(), [&](StaticMeshComponent& component) noexcept {
            return component.SetStaticMesh(reference).IsOk() &&
                   component.SetRelativeTransform(at).IsOk();
        });
    auto rooted = rig.world->With<Actor>(actor.Value(), [&](Actor& value) noexcept {
        return value.SetRootComponent(root.Value()).IsOk();
    });
    Need(placed && placed.Value() && rooted && rooted.Value(), "static mesh actor root failed");
    auto effect = rig.world->AddComponent<EffectComponent>(actor.Value());
    Need(static_cast<bool>(effect), "effect component was not added");
    SoftObjectRef<PlumeSystem> systemRef(rig.allocator);
    Need(systemRef.TryAssign(SystemCookId(system), StringView()).IsOk(), "system reference failed");
    auto attached =
        rig.world->With<EffectComponent>(effect.Value(), [&](EffectComponent& value) noexcept {
            return value.AttachTo(root.Value()).IsOk() && value.SetSystem(systemRef).IsOk();
        });
    Need(attached && attached.Value(), "effect component was not attached");
    Need(rig.world->FinishSpawning(actor.Value()).IsOk(), "static mesh actor did not finish");
    return effect.Value();
}

// 효과 컴포넌트의 User 포트 name override 사본의 instanceIndex다(읽지 못하면 −2).
int32 OverrideInstanceIndex(CookLoadRig& rig, ObjectHandle component, StringView name) noexcept {
    ObjectHandle port;
    rig.On(component, [&](EffectComponent& effect) noexcept {
        auto made = effect.UserPortOverride(name);
        port = made ? made.Value() : ObjectHandle{};
    });
    constexpr int32 Unread = -2;
    int32 index = Unread;
    if (!port.IsNull()) {
        rig.EditPort<StaticMeshPort>(
            port, [&](StaticMeshPort& value) noexcept { index = value.instanceIndex; });
    }

    return index;
}

} // namespace

// 쿠킹 의존(9.20.4절·PUD347): 기본 메시는 모드 Default·DefaultMeshOnly에서만 쿠킹 시스템의 Hard
// 의존이고 다른 세 모드면 빠진다. 미리보기 메시는 늘 빠지고, 기본 메시와 같은 메시여도 의존은
// 하나고, 같은 기본 메시를 둔 User 포트 둘도 의존 하나다(중복 제거). 에디터 시스템은 되돌아온다
// (portLoadDependencies 빔).
TEST(PlumeStaticMeshCook_LoadDependencies) {
    struct Case {
        Mode mode;
        bool samePreview;
        usize defaultCount;
        bool secondPort;
    };
    const Case cases[] = {
        {Mode::Default, false, 1, false},
        {Mode::Source, false, 0, false},
        {Mode::AttachParent, false, 0, false},
        {Mode::DefaultMeshOnly, false, 1, false},
        {Mode::MeshParameterBinding, false, 0, false},
        {Mode::Default, true, 1, false},
        {Mode::Default, false, 1, true},
    };
    const AssetId defaultMesh = SystemCookId(LoadMeshThreeQuads);
    const AssetId previewMesh = SystemCookId(LoadMeshOneQuad);
    for (const Case& item : cases) {
        EnginePlumeCookScene scene;
        REQUIRE(scene.ready);
        SystemCookShape shape;
        shape.callScript = false;
        shape.userStaticMesh = true;
        shape.secondUserStaticMesh = item.secondPort;
        shape.spawnCount = LoadArraySpawnCount;
        scene.Build(shape);
        SystemCookOpener opener;
        RootRef<Package> packages[2];
        AddMeshPort(scene, opener, packages, item.mode, LoadMeshThreeQuads,
                    item.samePreview ? LoadMeshThreeQuads : LoadMeshOneQuad, item.secondPort);
        SystemCookOut out(scene.env.allocator);
        REQUIRE(scene.Cook(out, &opener));
        CHECK(out.warnings.IsEmpty());
        CHECK(HardCount(scene.env.allocator, out.sink.Bytes(), defaultMesh) == item.defaultCount);
        CHECK(HardCount(scene.env.allocator, out.sink.Bytes(), previewMesh) == 0);
        CHECK(scene.At<PlumeSystem>(scene.system).portLoadDependencies.Size() == 0);
    }
}

// 저장 태그 자기 확인(10.19.4.2절): 저장 태그가 뺀다고 한 기본 메시를 포트 로드 의존(9.20.4절)이
// Hard로 올려 쿠킹 패키지에 남아도 낡음이 아니다. 색인 항목에 그 메시의 Soft 간선이 없어도 같다
// (확인은 교환 전 쿠킹 로드 의존을 본다 — 교환 뒤 시스템 칸은 편집 값이다).
TEST(PlumeStaticMeshCook_CookOutTagPortLoad) {
    EnginePlumeCookScene scene;
    REQUIRE(scene.ready);
    SystemCookShape shape;
    shape.callScript = false;
    shape.userStaticMesh = true;
    shape.spawnCount = LoadArraySpawnCount;
    scene.Build(shape);
    SystemCookOpener opener;
    RootRef<Package> packages[2];
    AddMeshPort(scene, opener, packages, Mode::Default, LoadMeshThreeQuads, LoadMeshOneQuad, false);
    const AssetId defaultMesh = SystemCookId(LoadMeshThreeQuads);
    auto text = TryFormat(scene.env.allocator, "{}", defaultMesh);
    REQUIRE(text);
    const StringView tags[][2] = {{PlumeCookOutVersionTagKey, PlumeCookOutVersionValue},
                                  {PlumeCookOutStaticTagKey, text.Value().View()}};
    for (const auto& pair : tags) {
        PackageTag tag(scene.env.allocator);
        REQUIRE(tag.key.TryAssign(pair[0]));
        REQUIRE(tag.value.TryAssign(pair[1]));
        REQUIRE(scene.entry.tags.TryPushBack(Move(tag)));
    }

    REQUIRE(scene.profile.plumeCookOutStaticDisabledRenderers);
    SystemCookOut out(scene.env.allocator);
    REQUIRE(scene.Cook(out, &opener));
    CHECK(HardCount(scene.env.allocator, out.sink.Bytes(), defaultMesh) == 1);
}

// 끝에서 끝(기본 메시): 모드 Default 시스템을 회전(Z 90°)·비균등 scale (2, 1, 1)·이동한 효과
// 컴포넌트로 돌리면 갱신한 입자마다 MeshCount가 기본 메시 정점 수이고 MeshPos가 그 변환의 메시
// 표면 위다(메시 컴포넌트가 없으면 효과 변환 — 9.20.4절).
TEST(PlumeStaticMeshCook_SurfaceDefaultMesh) {
    CookLoadRig rig;
    Start(rig);
    const Transform at(Quatd::FromUnitAxisAngle(Vec3d(0.0, 0.0, 1.0), math::Pi<double> * 0.5),
                       Vec3d(100.0, 200.0, 300.0), Vec3d(2.0, 1.0, 1.0));
    const ObjectHandle component = rig.SpawnWith(
        SystemCookId(LoadStaticMeshLow), StringView(), [&](EffectComponent& effect) noexcept {
            Need(effect.SetRelativeTransform(at).IsOk(), "effect was not placed");
        });
    Run(rig);
    REQUIRE(rig.IsActive(component));
    CHECK(SurfaceRows(rig, component, ThreeQuadVertices, 3, at) > 0);
    // 나머지 행은 이번 프레임에 생겨 아직 갱신하지 않은 행(MeshCount 0)뿐이다.
    CHECK(CountRows(rig, component, ThreeQuadVertices) + CountRows(rig, component, 0) ==
          ParticleRows(rig, component));
}

// 끝에서 끝(붙은 부모): 모드 AttachParent 시스템의 효과 컴포넌트를 StaticMeshActor root(회전 X
// 90°·이동) 아래에 두면 입자가 root 메시(사각형 둘)의 그 변환 표면 위에 있다(효과의 상대 변환과
// 무관하게 메시 컴포넌트 변환).
TEST(PlumeStaticMeshCook_SurfaceAttachParent) {
    CookLoadRig rig;
    Start(rig);
    const Transform at(Quatd::FromUnitAxisAngle(Vec3d(1.0, 0.0, 0.0), math::Pi<double> * 0.5),
                       Vec3d(-50.0, 30.0, 10.0), Vec3d(1.0, 1.0, 1.0));
    const ObjectHandle component =
        SpawnOnMeshActor(rig, LoadStaticMeshParentLow, LoadMeshTwoQuads, at);
    Run(rig);
    REQUIRE(rig.IsActive(component));
    CHECK(SurfaceRows(rig, component, TwoQuadVertices, 2, at) > 0);
    CHECK(CountRows(rig, component, ThreeQuadVertices) == 0);
}

// SetStaticMeshPortMesh(9.20.11절): 빈 참조는 InvalidArgument와 Warning 한 번, 다른 메시로 바꾸면
// 다시 만들어 그 메시를 읽는다(상주하지 않은 메시는 로드 뒤). StaticMeshPort가 아닌 User 포트는
// TypeMismatch, 없는 이름은 UserPortOverride의 NotFound다.
TEST(PlumeStaticMeshCook_SetMesh) {
    PlumeCompilerTestLogs logs;
    LogInstallScope installed(logs.logs);
    CookLoadRig rig;
    Start(rig);
    const ObjectHandle component = rig.Spawn(SystemCookId(LoadStaticMeshLow));
    const ObjectHandle fixture = rig.Spawn(SystemCookId(LoadPortLow));
    Run(rig);
    REQUIRE(CountRows(rig, component, ThreeQuadVertices) > 0);

    const SoftObjectRef<StaticMesh> empty(rig.allocator);
    const SoftObjectRef<StaticMesh> oneQuad = MeshRef(rig.allocator, LoadMeshOneQuad);
    rig.On(component, [&](EffectComponent& effect) noexcept {
        auto rejected = effect.SetStaticMeshPortMesh(MeshPortName, empty);
        REQUIRE(!rejected);
        CHECK(rejected.Error() == ErrorCode::InvalidArgument);
        auto missing = effect.SetStaticMeshPortMesh(MissingPortName, oneQuad);
        REQUIRE(!missing);
        CHECK(missing.Error() == ErrorCode::NotFound);
    });
    CHECK(logs.Count(LogLevel::Warning, MeshNullWarning) == 1);
    CHECK(logs.Count(LogLevel::Warning, OverrideWarning) == 1);
    rig.On(fixture, [&](EffectComponent& effect) noexcept {
        auto mismatched = effect.SetStaticMeshPortMesh(FixturePortName, oneQuad);
        REQUIRE(!mismatched);
        CHECK(mismatched.Error() == ErrorCode::TypeMismatch);
    });

    rig.On(component, [&](EffectComponent& effect) noexcept {
        CHECK(effect.SetStaticMeshPortMesh(MeshPortName, oneQuad));
    });
    Run(rig);
    CHECK(rig.IsActive(component));
    CHECK(CountRows(rig, component, OneQuadVertices) > 0);
    CHECK(CountRows(rig, component, ThreeQuadVertices) == 0);
}

// SetStaticMeshPortComponent(9.20.11절): 빈 handle·정적 메시 컴포넌트가 아닌 컴포넌트는
// InvalidArgument와 Warning, 다른 Actor의 정적 메시 컴포넌트를 주면 그 메시를 읽는다. 그 컴포넌트를
// 지우면 다음 tick에 다시 찾아 기본 메시로 돌아간다(찾기 1번을 건너뜀 — UE OnSourceEndPlay와 같은
// 결과). StaticMeshPort가 아닌 User 포트는 TypeMismatch다.
TEST(PlumeStaticMeshCook_SetComponent) {
    PlumeCompilerTestLogs logs;
    LogInstallScope installed(logs.logs);
    CookLoadRig rig;
    Start(rig);
    const ObjectHandle component = rig.Spawn(SystemCookId(LoadStaticMeshLow));
    const ObjectHandle fixture = rig.Spawn(SystemCookId(LoadPortLow));
    const ObjectHandle source = SpawnMeshComponent(rig, LoadMeshTwoQuads);
    Run(rig);
    REQUIRE(CountRows(rig, component, ThreeQuadVertices) > 0);

    rig.On(component, [&](EffectComponent& effect) noexcept {
        for (const ObjectHandle wrong : {ObjectHandle{}, component}) {
            auto rejected = effect.SetStaticMeshPortComponent(MeshPortName, wrong);
            REQUIRE(!rejected);
            CHECK(rejected.Error() == ErrorCode::InvalidArgument);
        }
    });
    CHECK(logs.Count(LogLevel::Warning, ComponentNullWarning) == 2);
    rig.On(fixture, [&](EffectComponent& effect) noexcept {
        auto mismatched = effect.SetStaticMeshPortComponent(FixturePortName, source);
        REQUIRE(!mismatched);
        CHECK(mismatched.Error() == ErrorCode::TypeMismatch);
    });

    rig.On(component, [&](EffectComponent& effect) noexcept {
        CHECK(effect.SetStaticMeshPortComponent(MeshPortName, source));
    });
    Run(rig);
    CHECK(CountRows(rig, component, TwoQuadVertices) > 0);
    CHECK(CountRows(rig, component, ThreeQuadVertices) == 0);

    REQUIRE(rig.world->DestroyComponent(source));
    Run(rig);
    CHECK(rig.IsActive(component));
    CHECK(CountRows(rig, component, ThreeQuadVertices) > 0);
    CHECK(CountRows(rig, component, TwoQuadVertices) == 0);
}

// SetStaticMeshPortInstanceIndex(9.20.11절): override 사본의 instanceIndex를 바꾸고(같은 값이면
// 바꾼 것이 없어 다시 만들지 않음 — 성공), 효과는 계속 돈다. StaticMeshPort가 아닌 User 포트는
// TypeMismatch, 없는 이름은 NotFound다.
TEST(PlumeStaticMeshCook_SetInstanceIndex) {
    PlumeCompilerTestLogs logs;
    LogInstallScope installed(logs.logs);
    CookLoadRig rig;
    Start(rig);
    const ObjectHandle component = rig.Spawn(SystemCookId(LoadStaticMeshLow));
    const ObjectHandle fixture = rig.Spawn(SystemCookId(LoadPortLow));
    Run(rig);
    constexpr int32 Index = 2;
    rig.On(component, [&](EffectComponent& effect) noexcept {
        CHECK(effect.SetStaticMeshPortInstanceIndex(MeshPortName, Index));
        CHECK(effect.SetStaticMeshPortInstanceIndex(MeshPortName, Index));
        auto missing = effect.SetStaticMeshPortInstanceIndex(MissingPortName, Index);
        REQUIRE(!missing);
        CHECK(missing.Error() == ErrorCode::NotFound);
    });
    CHECK(OverrideInstanceIndex(rig, component, MeshPortName) == Index);
    rig.On(fixture, [&](EffectComponent& effect) noexcept {
        auto mismatched = effect.SetStaticMeshPortInstanceIndex(FixturePortName, Index);
        REQUIRE(!mismatched);
        CHECK(mismatched.Error() == ErrorCode::TypeMismatch);
    });

    // 정적 메시 컴포넌트가 아닌 곳에서 번호는 쓰지 않는다(컴포넌트 변환 — 9.20.4절).
    Run(rig);
    CHECK(rig.IsActive(component));
    CHECK(CountRows(rig, component, ThreeQuadVertices) > 0);
}

} // namespace rocks::plume_static_mesh_cook_test

#endif
