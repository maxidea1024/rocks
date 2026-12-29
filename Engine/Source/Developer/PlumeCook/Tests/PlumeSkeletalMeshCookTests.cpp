#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "PlumeSystemCookLoadRig.h"

#include <AssetRuntime/PackageReader.h>
#include <Base/InitializerList.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/Quaternion.h>
#include <Core/Math/Transform.h>
#include <Core/Math/Vector3.h>
#include <EnginePlume/PlumeSkeletalMeshSourceMode.h>
#include <EnginePlume/SkeletalMeshPort.generated.h>
#include <EnginePlume/SkeletalMeshPort.h>
#include <EnginePlume/Tests/EnginePlumeSkeletalMeshPackages.h>
#include <Mesh/SkeletalMesh/SkinnedAsset.h>
#include <World/Actor.h>
#include <World/SceneComponent.h>
#include <WorldIntegration/Actors/SkeletalMeshActor.generated.h>
#include <WorldIntegration/Actors/SkeletalMeshActor.h>
#include <WorldIntegration/Components/BoneSpace.h>
#include <WorldIntegration/Components/PoseableMeshComponent.generated.h>
#include <WorldIntegration/Components/PoseableMeshComponent.h>
#include <WorldIntegration/Components/SkeletalMeshComponent.generated.h>
#include <WorldIntegration/Components/SkeletalMeshComponent.h>
#include <WorldIntegration/Components/SkinnedMeshComponent.generated.h>
#include <WorldIntegration/Components/SkinnedMeshComponent.h>

// PU8g4c SkeletalMesh 포트 쿠킹·끝에서 끝 시험이다(Docs/Design/Plume/09-DataPorts/
// 09.21.9-Pu8g4EditorTestsDecisions.ko.md 9.21.10·9.21.12절 "쿠킹·끝에서 끝"·"컴포넌트 API 넷").
// 쿠킹 의존(모드 다섯 — PUD347과 같은 규칙), 쿠킹한 시스템(User.SK, 입자 갱신이 RandomTriCoord →
// GetSkinnedTriangleDataWS 위치와 GetSkinnedBoneDataWS(leg) 위치를 씀)을 효과 컴포넌트로 돌린 입자
// 값(기본 메시 — 기준 pose, 붙은 부모 SkeletalMeshActor — 스키닝한 표면), 효과 컴포넌트 API 넷을
// 본다. 메시 정점은 모두 leg(Z 90° 회전·(0, 0, −10))에 붙어 있고 inverse bind가 항등이라, 스키닝한
// 표면은 bind 사각형을 leg 변환으로 옮긴 것이다(skeletal_mesh_package_test).
namespace rocks::plume_skeletal_mesh_cook_test {

using namespace rocks::plume_system_cook_load_test;
using Mode = PlumeSkeletalMeshSourceMode;

namespace {

// User 포트 이름(User. 뒤)이다: 장면의 User.SK, 포트 시스템의 User.Px(시험 포트), 없는 이름.
constexpr StringView MeshPortName = "SK";
constexpr StringView FixturePortName = "Px";
constexpr StringView MissingPortName = "Nothing";
// 스킨 메시 사각형 수별 정점 수다(LOD 0 — 사각형마다 꼭짓점 넷).
constexpr int32 OneQuadVertices = 4;
constexpr int32 TwoQuadVertices = 8;
// 입자 값이 기대 위치·표면 위인지 보는 거리(cm — 9.21.12절)다.
constexpr double SurfaceTolerance = 1.0e-3;
constexpr StringView ComponentNullWarning =
    "SkeletalMeshComponent in \"Set Skeletal Mesh Port Component\" is NULL, OverrideName "
    "\"{Name}\", skipping.";
constexpr StringView ComponentClassWarning =
    "Component in \"Set Skeletal Mesh Port Component\" is not a skinned mesh component, "
    "OverrideName \"{Name}\", skipping.";
// 패키지 메시의 뼈도 소켓도 아닌 이름이다(필터 소켓 못 찾음 Warning).
constexpr StringView NowhereSocketName = "NoSuchSocket";
constexpr StringView MissingSocketsWarning =
    "Plume port SkeletalMeshPort of system {System} could not find filtered sockets {Sockets} on "
    "mesh {Mesh}";
constexpr StringView MissingRegionWarning =
    "Plume port SkeletalMeshPort of system {System} is trying to use region {Region} on mesh "
    "{Mesh}, which does not provide this region";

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

// 스킨 메시 id(아래 값) 참조다.
SoftObjectRef<SkinnedAsset> MeshRef(Allocator& allocator, uint64 low) noexcept {
    SoftObjectRef<SkinnedAsset> reference(allocator);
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

// SkeletalMesh 시스템·스켈레톤·스킨 메시와 포트 시스템을 쓰고 게임 World를 시작한다.
void Start(CookLoadRig& rig) noexcept {
    rig.skeletalMeshes = true;
    Need(rig.StartAssets(true) && rig.StartWorld(), "skeletal mesh cook rig did not start");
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

// 입자 값 검사 결과다: 본 행 수(MeshCount가 count인 행), 표면 밖 행, 뼈 위치가 다른 행.
struct ParticleCheck {
    int32 rows = 0;
    int32 offSurface = 0;
    int32 offBone = 0;
    bool read = false;
};

// MeshCount가 count인 행마다 MeshPos를 toWorld·skin 역변환으로 bind 공간에 옮겨 사각형 quads개(z =
// 0 평면 — skeletal_mesh_package_test::WriteSkeletalPackages) 위인지, BonePos가 bone(world)인지
// 본다.
ParticleCheck CheckParticles(CookLoadRig& rig, ObjectHandle component, int32 count, uint32 quads,
                             const Transform& toWorld, const Transform& skin,
                             const Vec3d& bone) noexcept {
    using skeletal_mesh_package_test::PackageQuadSize;
    ParticleCheck check;
    rig.On(component, [&](EffectComponent& effect) noexcept {
        const PlumeSystemInstance* instance = effect.Instance();
        const PlumeSystemRuntimeData* data = effect.SystemData().Get();
        if (instance == nullptr || data == nullptr) {
            return;
        }

        const PlumeDataSetLayout& layout = data->compiled.emitters[0].particleLayout;
        auto counts = layout.FindVariable(SystemCookMeshCountName);
        auto positions = layout.FindVariable(SystemCookMeshPositionName);
        auto bones = layout.FindVariable(SystemCookBonePositionName);
        const ParticleBuffer* buffer = instance->Emitter(0).Particles().CurrentData();
        if (!counts || !positions || !bones || buffer == nullptr) {
            return;
        }

        check.read = true;
        const int32* countColumn =
            buffer->Int32Component(layout.Variable(counts.Value()).int32Start);
        const uint32 surface = layout.Variable(positions.Value()).floatStart;
        const uint32 boneStart = layout.Variable(bones.Value()).floatStart;
        const double size = static_cast<double>(PackageQuadSize);
        for (int32 row = 0; row < instance->Emitter(0).NumParticles(); ++row) {
            if (countColumn[row] != count) {
                continue;
            }

            ++check.rows;
            const Vec3d at(buffer->FloatComponent(surface)[row],
                           buffer->FloatComponent(surface + 1)[row],
                           buffer->FloatComponent(surface + 2)[row]);
            auto local = toWorld.TryInverseTransformPoint(at);
            bool inside = false;
            auto bind = local ? skin.TryInverseTransformPoint(local.Value())
                              : Result<Vec3d>::Failure(local.Error());
            if (bind) {
                const Vec3d point = bind.Value();
                for (uint32 quad = 0; quad < quads; ++quad) {
                    const double left = static_cast<double>(quad) * 2.0 * size;
                    inside = inside ||
                             (point.x >= left - SurfaceTolerance &&
                              point.x <= left + size + SurfaceTolerance &&
                              point.y >= -SurfaceTolerance && point.y <= size + SurfaceTolerance);
                }

                inside = inside && math::Abs(point.z) <= SurfaceTolerance;
            }

            check.offSurface += inside ? 0 : 1;
            const Vec3d bonePosition(buffer->FloatComponent(boneStart)[row],
                                     buffer->FloatComponent(boneStart + 1)[row],
                                     buffer->FloatComponent(boneStart + 2)[row]);
            const bool same = math::Abs(bonePosition.x - bone.x) <= SurfaceTolerance &&
                              math::Abs(bonePosition.y - bone.y) <= SurfaceTolerance &&
                              math::Abs(bonePosition.z - bone.z) <= SurfaceTolerance;
            check.offBone += same ? 0 : 1;
        }
    });
    return check;
}

// 쿠킹 장면에 User.SK 기본 객체(모드 mode, 기본 메시 defaultLow·미리보기 메시 previewLow)를 두고
// 의존 열기에 메시 패키지를 넣는다.
void AddMeshPort(EnginePlumeCookScene& scene, SystemCookOpener& opener,
                 RootRef<Package> (&packages)[2], Mode mode, uint64 defaultLow,
                 uint64 previewLow) noexcept {
    const ObjectHandle port = scene.NewInner<SkeletalMeshPort>(scene.system, "UserSkinned");
    SkeletalMeshPort& value = scene.At<SkeletalMeshPort>(port);
    value.sourceMode = mode;
    Need(value.defaultMesh.TryAssign(SystemCookId(defaultLow), StringView()).IsOk() &&
             value.previewMesh.TryAssign(SystemCookId(previewLow), StringView()).IsOk(),
         "port meshes were not set");
    const uint64 lows[2] = {defaultLow, previewLow};
    usize made = 0;
    for (usize index = 0; index < 2; ++index) {
        if (index == 1 && previewLow == defaultLow) {
            break;
        }

        const AssetId mesh = SystemCookId(lows[index]);
        (void)scene.NewRepresentative(mesh, TypeIdOf<SkeletalMesh>(), packages[made]);
        opener.Add(mesh, packages[made].Handle());
        ++made;
    }

    scene.WithOwner<PlumeSystem>(scene.system, [&](PlumeSystem& system) noexcept {
        const ObjectHandle targets[1] = {port};
        return scene.Objects()
            .AssignReferences(scene.Access(), scene.system, system.userParameterObjects,
                              Span<const ObjectHandle>(targets))
            .IsOk();
    });
}

// 지연 Spawn한 actor(CookLoadActor)에 메시 mesh인 스켈레탈 메시 컴포넌트를 root로 두고 끝낸다.
ObjectHandle SpawnMeshComponent(CookLoadRig& rig, uint64 mesh) noexcept {
    auto actor = rig.world->SpawnActorDeferred<CookLoadActor>();
    Need(static_cast<bool>(actor), "mesh actor was not spawned");
    auto added = rig.world->AddComponent<SkeletalMeshComponent>(actor.Value());
    Need(static_cast<bool>(added), "mesh component was not added");
    const SoftObjectRef<SkinnedAsset> reference = MeshRef(rig.allocator, mesh);
    auto set = rig.world->With<SkeletalMeshComponent>(
        added.Value(), [&](SkeletalMeshComponent& component) noexcept {
            return component.SetSkinnedAsset(reference).IsOk();
        });
    Need(set && set.Value(), "component mesh was not set");
    Need(rig.world->FinishSpawning(actor.Value()).IsOk(), "mesh actor did not finish spawning");
    return added.Value();
}

// SkeletalMeshActor(root 메시 mesh, 변환 at)를 지연 Spawn하고 root 아래에 효과 컴포넌트(system)를
// 붙여 끝낸다(root는 선언 subobject다). rootOut이 있으면 root handle을 둔다.
ObjectHandle SpawnOnMeshActor(CookLoadRig& rig, uint64 system, uint64 mesh, const Transform& at,
                              ObjectHandle* rootOut = nullptr) noexcept {
    auto actor = rig.world->SpawnActorDeferred<SkeletalMeshActor>();
    Need(static_cast<bool>(actor), "skeletal mesh actor was not spawned");
    auto root =
        rig.world->With<SkeletalMeshActor>(actor.Value(), [](SkeletalMeshActor& value) noexcept {
            return value.SkeletalMeshComponentHandle();
        });
    Need(root && !root.Value().IsNull(), "skeletal mesh actor root was not made");
    const SoftObjectRef<SkinnedAsset> reference = MeshRef(rig.allocator, mesh);
    auto placed = rig.world->With<SkeletalMeshComponent>(
        root.Value(), [&](SkeletalMeshComponent& component) noexcept {
            return component.SetSkinnedAsset(reference).IsOk() &&
                   component.SetRelativeTransform(at).IsOk();
        });
    Need(placed && placed.Value(), "skeletal mesh actor root failed");
    auto effect = rig.world->AddComponent<EffectComponent>(actor.Value());
    Need(static_cast<bool>(effect), "effect component was not added");
    SoftObjectRef<PlumeSystem> systemRef(rig.allocator);
    Need(systemRef.TryAssign(SystemCookId(system), StringView()).IsOk(), "system reference failed");
    auto attached =
        rig.world->With<EffectComponent>(effect.Value(), [&](EffectComponent& value) noexcept {
            return value.AttachTo(root.Value()).IsOk() && value.SetSystem(systemRef).IsOk();
        });
    Need(attached && attached.Value(), "effect component was not attached");
    Need(rig.world->FinishSpawning(actor.Value()).IsOk(), "skeletal mesh actor did not finish");
    if (rootOut != nullptr) {
        *rootOut = root.Value();
    }

    return effect.Value();
}

// 지연 Spawn한 actor(CookLoadActor)에 메시 mesh인 Poseable 메시 컴포넌트를 더하고 끝낸다(leader
// pose 원천 — 뼈 값을 직접 쓴다).
ObjectHandle SpawnPoseable(CookLoadRig& rig, uint64 mesh) noexcept {
    auto actor = rig.world->SpawnActorDeferred<CookLoadActor>();
    Need(static_cast<bool>(actor), "poseable actor was not spawned");
    auto added = rig.world->AddComponent<PoseableMeshComponent>(actor.Value());
    Need(static_cast<bool>(added), "poseable component was not added");
    const SoftObjectRef<SkinnedAsset> reference = MeshRef(rig.allocator, mesh);
    auto set = rig.world->With<PoseableMeshComponent>(
        added.Value(), [&](PoseableMeshComponent& component) noexcept {
            return component.SetSkinnedAsset(reference).IsOk();
        });
    Need(set && set.Value(), "poseable mesh was not set");
    Need(rig.world->FinishSpawning(actor.Value()).IsOk(), "poseable actor did not finish spawning");
    return added.Value();
}

// 효과 컴포넌트의 User 포트 name override 사본에서 field 목록을 읽는다(읽지 못하면 빈 목록 — ok
// 거짓).
bool OverrideNames(CookLoadRig& rig, ObjectHandle component, StringView name,
                   Array<Name> SkeletalMeshPort::* field, Array<Name>& out) noexcept {
    ObjectHandle port;
    rig.On(component, [&](EffectComponent& effect) noexcept {
        auto made = effect.UserPortOverride(name);
        port = made ? made.Value() : ObjectHandle{};
    });
    if (port.IsNull()) {
        return false;
    }

    bool copied = false;
    rig.EditPort<SkeletalMeshPort>(port, [&](SkeletalMeshPort& value) noexcept {
        out.Clear();
        copied = out.TryAppend((value.*field).View()).IsOk();
    });
    return copied;
}

} // namespace

// 쿠킹 의존(9.21.4절 — PUD347과 같은 규칙): 기본 메시는 모드 Default·DefaultMeshOnly에서만 쿠킹
// 시스템의 Hard 의존이고 다른 세 모드면 빠진다. 미리보기 메시는 늘 빠지고, 기본 메시와 같은
// 메시여도 의존은 하나다. 에디터 시스템은 되돌아온다(portLoadDependencies 빔).
TEST(PlumeSkeletalMeshCook_LoadDependencies) {
    struct Case {
        Mode mode;
        bool samePreview;
        usize defaultCount;
    };
    const Case cases[] = {
        {Mode::Default, false, 1},      {Mode::Source, false, 0},
        {Mode::AttachParent, false, 0}, {Mode::DefaultMeshOnly, false, 1},
        {Mode::ChildrenOnly, false, 0}, {Mode::Default, true, 1},
    };
    const AssetId defaultMesh = SystemCookId(LoadSkinnedOneQuad);
    const AssetId previewMesh = SystemCookId(LoadSkinnedTwoQuads);
    for (const Case& item : cases) {
        EnginePlumeCookScene scene;
        REQUIRE(scene.ready);
        SystemCookShape shape;
        shape.callScript = false;
        shape.userSkeletalMesh = true;
        shape.spawnCount = LoadArraySpawnCount;
        scene.Build(shape);
        SystemCookOpener opener;
        RootRef<Package> packages[2];
        AddMeshPort(scene, opener, packages, item.mode, LoadSkinnedOneQuad,
                    item.samePreview ? LoadSkinnedOneQuad : LoadSkinnedTwoQuads);
        SystemCookOut out(scene.env.allocator);
        REQUIRE(scene.Cook(out, &opener));
        CHECK(HardCount(scene.env.allocator, out.sink.Bytes(), defaultMesh) == item.defaultCount);
        CHECK(HardCount(scene.env.allocator, out.sink.Bytes(), previewMesh) == 0);
        CHECK(scene.At<PlumeSystem>(scene.system).portLoadDependencies.Size() == 0);
    }
}

// 끝에서 끝(기본 메시): 모드 Default 시스템을 회전(Z 90°)·비균등 scale (2, 1, 1)·이동한 효과
// 컴포넌트로 돌리면 갱신한 입자마다 MeshCount가 기본 메시 정점 수이고, 컴포넌트가 없어 skinning이
// 없으므로 MeshPos는 효과 변환의 bind 표면 위, BonePos는 leg 기준 component pose 위치의 world
// 값이다(9.21.6절 — 기준 pose).
TEST(PlumeSkeletalMeshCook_SurfaceDefaultMesh) {
    CookLoadRig rig;
    Start(rig);
    const Transform at(Quatd::FromUnitAxisAngle(Vec3d(0.0, 0.0, 1.0), math::Pi<double> * 0.5),
                       Vec3d(100.0, 200.0, 300.0), Vec3d(2.0, 1.0, 1.0));
    const ObjectHandle component = rig.SpawnWith(
        SystemCookId(LoadSkeletalMeshLow), StringView(), [&](EffectComponent& effect) noexcept {
            Need(effect.SetRelativeTransform(at).IsOk(), "effect was not placed");
        });
    Run(rig);
    REQUIRE(rig.IsActive(component));
    const Vec3d bone =
        at.TransformPoint(skeletal_mesh_package_test::PackageLegComponent().translation);
    const ParticleCheck check =
        CheckParticles(rig, component, OneQuadVertices, 1, at, Transform::Identity(), bone);
    REQUIRE(check.read);
    CHECK(check.rows > 0);
    CHECK(check.offSurface == 0);
    CHECK(check.offBone == 0);
    // 나머지 행은 이번 프레임에 생겨 아직 갱신하지 않은 행(MeshCount 0)뿐이다.
    CHECK(CountRows(rig, component, OneQuadVertices) + CountRows(rig, component, 0) ==
          ParticleRows(rig, component));
}

// 끝에서 끝(붙은 부모): 모드 AttachParent 시스템의 효과 컴포넌트를 SkeletalMeshActor root(회전 X
// 90°·이동) 아래에 두면 입자가 root 메시(사각형 둘)를 leg 기준 pose로 스키닝한 표면의 그 변환 위에
// 있고, BonePos는 leg 위치의 world 값이다(효과의 상대 변환과 무관하게 메시 컴포넌트 변환).
TEST(PlumeSkeletalMeshCook_SurfaceAttachParent) {
    CookLoadRig rig;
    Start(rig);
    const Transform at(Quatd::FromUnitAxisAngle(Vec3d(1.0, 0.0, 0.0), math::Pi<double> * 0.5),
                       Vec3d(-50.0, 30.0, 10.0), Vec3d(1.0, 1.0, 1.0));
    const ObjectHandle component =
        SpawnOnMeshActor(rig, LoadSkeletalMeshParentLow, LoadSkinnedTwoQuads, at);
    Run(rig);
    REQUIRE(rig.IsActive(component));
    const Transform leg = skeletal_mesh_package_test::PackageLegComponent();
    const ParticleCheck check = CheckParticles(rig, component, TwoQuadVertices, 2, at, leg,
                                               at.TransformPoint(leg.translation));
    REQUIRE(check.read);
    CHECK(check.rows > 0);
    CHECK(check.offSurface == 0);
    CHECK(check.offBone == 0);
    CHECK(CountRows(rig, component, OneQuadVertices) == 0);
}

// solo 효과(9.21.5절 tick 3 — 9.21.12절 "tick 차례"): forceSolo 효과는 묶음 phase가 아니라 소유
// 컴포넌트 보조 tick에서 돌고, 그 앞 tick이 공유 skinning 항목 tick을 부탁한다. 붙은 부모
// SkeletalMeshActor root가 Poseable leader의 pose를 따르게 하고 leader의 leg를 옮긴 프레임에, 그
// 프레임에 갱신한 입자가 옮긴 leg로 스키닝한 표면 위에 있고 BonePos가 옮긴 leg의 world 위치다(지난
// 프레임 값이 아님).
TEST(PlumeSkeletalMeshCook_SoloCurrentFrame) {
    CookLoadRig rig;
    Start(rig);
    const Transform at(Quatd::FromUnitAxisAngle(Vec3d(1.0, 0.0, 0.0), math::Pi<double> * 0.5),
                       Vec3d(-50.0, 30.0, 10.0), Vec3d(1.0, 1.0, 1.0));
    ObjectHandle root;
    const ObjectHandle component =
        SpawnOnMeshActor(rig, LoadSkeletalMeshParentLow, LoadSkinnedTwoQuads, at, &root);
    const ObjectHandle leader = SpawnPoseable(rig, LoadSkinnedTwoQuads);
    PlumeEffectHandle effect;
    rig.On(component,
           [&](EffectComponent& value) noexcept { CHECK(value.SetForceSolo(true).IsOk()); });
    Run(rig);
    REQUIRE(rig.IsActive(component));
    rig.On(component, [&](EffectComponent& value) noexcept { effect = value.Effect(); });
    PlumeWorldSubsystem* plume = rig.world->GetSubsystem<PlumeWorldSubsystem>();
    REQUIRE(plume != nullptr);
    REQUIRE(plume->IsEffectSolo(effect));
    bool forced = false;
    rig.On(component, [&](EffectComponent& value) noexcept {
        forced = value.Instance() != nullptr && value.Instance()->IsForcedSolo();
    });
    REQUIRE(forced);
    auto led =
        rig.world->With<SkinnedMeshComponent>(root, [&](SkinnedMeshComponent& mesh) noexcept {
            return mesh.SetLeaderPoseComponent(leader).IsOk();
        });
    REQUIRE((led && led.Value()));
    REQUIRE(rig.Tick());

    const Transform leg = skeletal_mesh_package_test::PackageLegComponent();
    const Vec3d moved(0.0, 0.0, -30.0);
    auto legName = rig.names.TryIntern(skeletal_mesh_package_test::PackageLegBone);
    REQUIRE(legName);
    auto posed =
        rig.world->With<PoseableMeshComponent>(leader, [&](PoseableMeshComponent& mesh) noexcept {
            return mesh.SetBoneLocationByName(legName.Value(), moved, BoneSpace::Component).IsOk();
        });
    REQUIRE((posed && posed.Value()));
    REQUIRE(rig.Tick());
    const Transform skin(leg.rotation, moved, leg.scale);
    const ParticleCheck check =
        CheckParticles(rig, component, TwoQuadVertices, 2, at, skin, at.TransformPoint(moved));
    REQUIRE(check.read);
    CHECK(check.rows > 0);
    CHECK(check.offSurface == 0);
    CHECK(check.offBone == 0);
}

// SetSkeletalMeshPortComponent(9.21.10절): 빈 handle은 InvalidArgument와 Warning, 스킨 메시
// 컴포넌트가 아닌 객체는 TypeMismatch와 Warning, 없는 이름은 UserPortOverride의 NotFound,
// SkeletalMeshPort가 아닌 User 포트는 TypeMismatch다. 다른 Actor의 스켈레탈 메시 컴포넌트를 주면
// 그 메시를 읽고, 그 컴포넌트를 지우면 다음 tick에 다시 찾아 기본 메시로 돌아간다.
TEST(PlumeSkeletalMeshCook_SetComponent) {
    PlumeCompilerTestLogs logs;
    LogInstallScope installed(logs.logs);
    CookLoadRig rig;
    Start(rig);
    const ObjectHandle component = rig.Spawn(SystemCookId(LoadSkeletalMeshLow));
    const ObjectHandle fixture = rig.Spawn(SystemCookId(LoadPortLow));
    const ObjectHandle source = SpawnMeshComponent(rig, LoadSkinnedTwoQuads);
    Run(rig);
    REQUIRE(CountRows(rig, component, OneQuadVertices) > 0);

    rig.On(component, [&](EffectComponent& effect) noexcept {
        auto empty = effect.SetSkeletalMeshPortComponent(MeshPortName, ObjectHandle{});
        REQUIRE(!empty);
        CHECK(empty.Error() == ErrorCode::InvalidArgument);
        auto wrong = effect.SetSkeletalMeshPortComponent(MeshPortName, component);
        REQUIRE(!wrong);
        CHECK(wrong.Error() == ErrorCode::TypeMismatch);
        auto missing = effect.SetSkeletalMeshPortComponent(MissingPortName, source);
        REQUIRE(!missing);
        CHECK(missing.Error() == ErrorCode::NotFound);
    });
    CHECK(logs.Count(LogLevel::Warning, ComponentNullWarning) == 1);
    CHECK(logs.Count(LogLevel::Warning, ComponentClassWarning) == 1);
    rig.On(fixture, [&](EffectComponent& effect) noexcept {
        auto mismatched = effect.SetSkeletalMeshPortComponent(FixturePortName, source);
        REQUIRE(!mismatched);
        CHECK(mismatched.Error() == ErrorCode::TypeMismatch);
    });

    rig.On(component, [&](EffectComponent& effect) noexcept {
        CHECK(effect.SetSkeletalMeshPortComponent(MeshPortName, source));
    });
    Run(rig);
    CHECK(CountRows(rig, component, TwoQuadVertices) > 0);
    CHECK(CountRows(rig, component, OneQuadVertices) == 0);

    REQUIRE(rig.world->DestroyComponent(source));
    Run(rig);
    CHECK(rig.IsActive(component));
    CHECK(CountRows(rig, component, OneQuadVertices) > 0);
    CHECK(CountRows(rig, component, TwoQuadVertices) == 0);
}

// 이름 목록 셋(9.21.10절 — SetSkeletalMeshPortSamplingRegions·FilteredBones·FilteredSockets):
// override 사본 칸을 그 목록으로 바꾸고(같은 값이면 바꾼 것이 없어 다시 만들지 않음 — 성공), 빈
// 목록은 비운다. 없는 포트 이름은 NotFound, SkeletalMeshPort가 아닌 User 포트는 TypeMismatch다.
// 패키지 메시에 있는 영역 Body·뼈 leg를 넣으면 다시 초기화한 효과가 계속 돈다. 패키지 메시엔
// 소켓이 없다: 컴포넌트 없는 메시라 소켓 leg는 같은 이름 뼈로 찾아 Warning이 없고(UE
// GetComposedRefPoseMatrix의 뼈 이름 우선 — 9.21.9절), 뼈도 소켓도 아닌 이름은 Warning 한 번만
// 남기고 효과는 계속 돈다(영역과 달리 초기화 실패가 아니다). 비운 뒤에도 효과는 계속 돈다.
TEST(PlumeSkeletalMeshCook_SetNameLists) {
    PlumeCompilerTestLogs logs;
    LogInstallScope installed(logs.logs);
    CookLoadRig rig;
    Start(rig);
    const ObjectHandle component = rig.Spawn(SystemCookId(LoadSkeletalMeshLow));
    const ObjectHandle fixture = rig.Spawn(SystemCookId(LoadPortLow));
    Run(rig);
    REQUIRE(CountRows(rig, component, OneQuadVertices) > 0);
    auto region = rig.names.TryIntern(skeletal_mesh_package_test::PackageBodyRegion);
    auto leg = rig.names.TryIntern(skeletal_mesh_package_test::PackageLegBone);
    auto nowhere = rig.names.TryIntern(NowhereSocketName);
    REQUIRE(region);
    REQUIRE(leg);
    REQUIRE(nowhere);
    using Setter = Result<void> (EffectComponent::*)(StringView, Span<const Name>) noexcept;
    const struct {
        Setter setter;
        Array<Name> SkeletalMeshPort::* field;
        Name name;
        uint32 socketWarnings;
    } cases[] = {
        {&EffectComponent::SetSkeletalMeshPortSamplingRegions, &SkeletalMeshPort::samplingRegions,
         region.Value(), 0},
        {&EffectComponent::SetSkeletalMeshPortFilteredBones, &SkeletalMeshPort::filteredBones,
         leg.Value(), 0},
        {&EffectComponent::SetSkeletalMeshPortFilteredSockets, &SkeletalMeshPort::filteredSockets,
         leg.Value(), 0},
        {&EffectComponent::SetSkeletalMeshPortFilteredSockets, &SkeletalMeshPort::filteredSockets,
         nowhere.Value(), 1},
    };
    for (const auto& item : cases) {
        const Name values[1] = {item.name};
        rig.On(component, [&](EffectComponent& effect) noexcept {
            CHECK((effect.*item.setter)(MeshPortName, Span<const Name>(values)));
            CHECK((effect.*item.setter)(MeshPortName, Span<const Name>(values)));
            auto missing = (effect.*item.setter)(MissingPortName, Span<const Name>(values));
            REQUIRE(!missing);
            CHECK(missing.Error() == ErrorCode::NotFound);
        });
        Array<Name> stored(rig.allocator);
        REQUIRE(OverrideNames(rig, component, MeshPortName, item.field, stored));
        REQUIRE(stored.Size() == 1);
        CHECK(stored[0] == values[0]);
        Run(rig);
        CHECK(rig.IsActive(component));
        CHECK(CountRows(rig, component, OneQuadVertices) > 0);
        CHECK(logs.Count(LogLevel::Warning, MissingSocketsWarning) == item.socketWarnings);
        rig.On(fixture, [&](EffectComponent& effect) noexcept {
            auto mismatched = (effect.*item.setter)(FixturePortName, Span<const Name>(values));
            REQUIRE(!mismatched);
            CHECK(mismatched.Error() == ErrorCode::TypeMismatch);
        });
        rig.On(component, [&](EffectComponent& effect) noexcept {
            CHECK((effect.*item.setter)(MeshPortName, Span<const Name>()));
        });
        REQUIRE(OverrideNames(rig, component, MeshPortName, item.field, stored));
        CHECK(stored.IsEmpty());
    }

    Run(rig);
    CHECK(rig.IsActive(component));
    CHECK(CountRows(rig, component, OneQuadVertices) > 0);
    CHECK(logs.Count(LogLevel::Warning, MissingRegionWarning) == 0);
}

} // namespace rocks::plume_skeletal_mesh_cook_test

#endif
