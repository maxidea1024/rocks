#include <Animation/Skeleton.generated.h>
#include <Animation/Skeleton.h>
#include <Config/ConfigContext.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Text/NamePool.h>
#include <Core/Math/Rotator.h>
#include <Core/Memory/UniquePtr.h>
#include <Mesh/SkeletalMesh/SkeletalMesh.generated.h>
#include <Mesh/SkeletalMesh/SkeletalMesh.h>
#include <Mesh/SkeletalMesh/SkinnedAsset.generated.h>
#include <Meta/TypeSchema.h>
#include <ObjectSerialization/ObjectGraph.h>
#include <TestSupport/Test.h>
#include <World/Actor.generated.h>
#include <World/Component.generated.h>
#include <World/Level.generated.h>
#include <World/Primitives/PrimitiveComponent.generated.h>
#include <World/SceneComponent.generated.h>
#include <World/World.h>
#include <Animation/AnimationClip.generated.h>
#include <WorldIntegration/Actors/SkeletalMeshActor.generated.h>
#include <WorldIntegration/Actors/SkeletalMeshActor.h>
#include <WorldIntegration/Components/AnimationClipShared.h>
#include <WorldIntegration/Components/AnimationMode.generated.h>
#include <WorldIntegration/Components/ClipEventPhase.generated.h>
#include <WorldIntegration/Components/KinematicBonesUpdateToPhysics.generated.h>
#include <WorldIntegration/Components/LodSyncComponent.generated.h>
#include <WorldIntegration/Components/LodSyncComponent.h>
#include <WorldIntegration/Components/LodSyncMapping.generated.h>
#include <WorldIntegration/Components/LodSyncOption.generated.h>
#include <WorldIntegration/Components/LodSyncTarget.generated.h>
#include <WorldIntegration/Components/MeshComponent.generated.h>
#include <WorldIntegration/Components/PhysicsTransformUpdateMode.generated.h>
#include <WorldIntegration/Components/PoseableMeshComponent.generated.h>
#include <WorldIntegration/Components/PoseableMeshComponent.h>
#include <WorldIntegration/Components/SkeletalMeshClipEvent.generated.h>
#include <WorldIntegration/Components/SkeletalMeshComponent.generated.h>
#include <WorldIntegration/Components/SkeletalMeshComponent.h>
#include <WorldIntegration/Components/SkinnedMeshComponent.generated.h>
#include <WorldIntegration/Components/VisibilityBasedPoseTick.generated.h>
#include <WorldIntegration/Components/SkinnedMeshShared.h>
#include <WorldIntegration/WorldIntegrationSettings.h>
#include <WorldIntegration/WorldIntegrationTypes.h>
#include <math.h>
#include <string.h>

// skinned 메시 컴포넌트 CM7a·CM7b 시험이다(Docs/Design/EngineRuntime 38.14절 1·2): 기본값, setter
// 검증, 리플렉션 형태와 저장 왕복, 공유 로드 사본·넣기·bounds·슬롯 머티리얼.
namespace rocks::test {
namespace skinned_mesh_component_tests_file {

namespace {

constexpr rocks::AssetId HeroAsset{rocks::Guid{0x4845524f00000000ull, 1}};
constexpr rocks::AssetId VillainAsset{rocks::Guid{0x4845524f00000000ull, 2}};
constexpr rocks::AssetId ClipAsset{rocks::Guid{0x434c495000000000ull, 1}};
constexpr rocks::AssetId OtherClipAsset{rocks::Guid{0x434c495000000000ull, 2}};
constexpr rocks::AssetId ThirdClipAsset{rocks::Guid{0x434c495000000000ull, 3}};
constexpr rocks::AssetId SkeletonAsset{rocks::Guid{0x534b454c00000000ull, 1}};
constexpr rocks::AssetId OtherSkeletonAsset{rocks::Guid{0x534b454c00000000ull, 2}};
constexpr int32 TooManyLods = static_cast<int32>(rocks::SkeletalMeshMaxLods);

template <typename T>
ErrorCode ErrorOf(const Result<T>& result) noexcept {
    return result ? ErrorCode::None : result.Error();
}

template <class T>
T* Get(rocks::Borrow<T>& borrow) noexcept {
    auto pointer = borrow.Get();
    return pointer ? pointer.Value() : nullptr;
}

class EmptyActor final : public rocks::Actor {
    ROCKS_NATIVE_TYPE(EmptyActor, rocks::Actor, 0x6b1d27e94c3a5f80ull, 0x2f9e4b7c1a6d3e58ull)

public:
    explicit EmptyActor(rocks::Allocator& allocator) noexcept : rocks::Actor(allocator) {
    }
};

struct Fixture {
    explicit Fixture(rocks::WorldKind kind = rocks::WorldKind::Game) noexcept
        : types(allocator), modules(types, allocator) {
        registered = rocks::RegisterWorldIntegrationTypes(modules).IsOk();
        if (registered) {
            auto token = rocks::RegisterNativeClass<EmptyActor>(types);
            registered = token.IsOk();
            if (token) {
                emptyToken = token.Value();
            }
        }

        rocks::WorldDesc desc;
        desc.name = "Skinned";
        desc.context = {0x534b494eull, 1};
        desc.timeStep = {1.0 / 60.0, 0.25, 8};
        desc.kind = kind;
        auto created = rocks::UniquePtr<rocks::World>::TryMake(allocator, allocator, types, desc);
        if (created) {
            world = rocks::Move(created.Value());
        }
    }

    ~Fixture() {
        world.Reset();
        if (registered) {
            CHECK(types.Unregister(emptyToken).IsOk());
        }

        CHECK(modules.Unregister().IsOk());
    }

    // 새 Actor에 SkeletalMeshComponent를 더한다(level이 있으면 그 level에).
    ObjectHandle AddPoseable() noexcept {
        auto spawned = world->SpawnActor<EmptyActor>(rocks::SpawnParams{});
        if (!spawned) {
            return {};
        }

        auto added = world->AddComponent<rocks::PoseableMeshComponent>(spawned.Value());
        return added ? added.Value() : ObjectHandle{};
    }

    ObjectHandle AddMesh(ObjectHandle level = {}) noexcept {
        rocks::SpawnParams params;
        params.level = level;
        auto spawned = world->SpawnActor<EmptyActor>(params);
        if (!spawned) {
            return {};
        }

        auto added = world->AddComponent<SkeletalMeshComponent>(spawned.Value());
        return added ? added.Value() : ObjectHandle{};
    }

    rocks::SystemAllocator allocator;
    rocks::TypeRegistry types;
    rocks::ModuleRegistration modules;
    rocks::TypeRegistrationToken emptyToken{};
    bool registered = false;
    rocks::UniquePtr<rocks::World> world;
};

constexpr double Tolerance = 1.0e-6;
// 시험 메시 상자 (10, 20, 50) 반 크기의 대각선 길이다.
const double HalfDiagonal = sqrt(3000.0);
constexpr rocks::AssetId OtherAsset{rocks::Guid{0x4f54484552000000ull, 2}};
constexpr rocks::AssetId RedAsset{rocks::Guid{0x5245440000000000ull, 3}};

bool Near(double value, double expected) noexcept {
    return fabs(value - expected) <= Tolerance;
}

// Poseable 시험 허용 오차다(local은 float — 회전 합성의 반올림).
constexpr double PoseTolerance = 1.0e-3;

bool PoseClose(const rocks::Vec3d& value, double x, double y, double z) noexcept {
    return fabs(value.x - x) < PoseTolerance && fabs(value.y - y) < PoseTolerance &&
           fabs(value.z - z) < PoseTolerance;
}

bool NearPoint(const rocks::Vec3d& value, double x, double y, double z) noexcept {
    return Near(value.x, x) && Near(value.y, y) && Near(value.z, z);
}

// 이름 pool을 쓰는 에셋 Registry 선택이다(본·소켓 원문 질의 — 38.6절).
rocks::RegistryOptions NamedRegistry(rocks::NamePool& pool) noexcept {
    rocks::RegistryOptions options;
    options.names = &pool;
    return options;
}

// 에셋 Registry의 SkeletalMesh(슬롯 둘)와 독립 Skeleton이다(38.5절 원본). 본은 root·arm, 소켓
// grip(arm), 스켈레톤 커브는 morph 커브 Smile 하나와 머티리얼 커브 Tint 하나다. 메시 bounds는
// 상자 (−10, −20, 0)–(10, 20, 100)이다(확장 없음 — 반지름은 UE CalculateExtendedBounds처럼 반
// 대각선 √3000).
struct SkinnedAssets {
    explicit SkinnedAssets(Fixture& fixture) noexcept
        : names(fixture.allocator),
          registry(fixture.allocator, fixture.types, {0x534b4153ull, 1}, NamedRegistry(names)),
          skeleton(fixture.allocator) {
        ready = names.Initialize(rocks::NamePoolConfig{}).IsOk();
        auto made = registry.NewObject<rocks::SkeletalMesh>(registry.OwnerAccess(),
                                                            rocks::TypeIdOf<rocks::SkeletalMesh>());
        ready = ready && made.IsOk();
        if (made) {
            handle = made.Value().Handle();
            root = rocks::Move(made.Value());
        }

        auto borrowed = Write();
        rocks::SkeletalMesh* mesh = borrowed ? Get(borrowed.Value()) : nullptr;
        ready = ready && mesh != nullptr && AddBone(*mesh, "root", -1, rocks::Vec3d::Zero()) &&
                AddBone(*mesh, "arm", 0, rocks::Vec3d(10.0, 0.0, 0.0));
        if (!ready) {
            return;
        }

        rocks::BoneSocket grip;
        grip.name = Intern("grip");
        grip.boneName = Intern("arm");
        grip.relativeLocation = rocks::Vec3d(1.0, 0.0, 0.0);
        mesh->renderData.box =
            rocks::Box<double>{rocks::Vec3d(-10.0, -20.0, 0.0), rocks::Vec3d(10.0, 20.0, 100.0)};
        mesh->minLod.defaultValue = 1;
        ready = mesh->sockets.TryPushBack(grip).IsOk() && AddCurve("Smile", true) &&
                AddCurve("Tint", false);
        for (int slot = 0; ready && slot < 2; ++slot) {
            ready = registry.AddElement(registry.OwnerAccess(), handle, mesh->materialSlots).IsOk();
        }
    }

    ~SkinnedAssets() noexcept {
        root.Reset();
        CHECK(registry.Shutdown(registry.OwnerAccess()));
    }

    rocks::Result<rocks::Borrow<rocks::SkeletalMesh>> Write() noexcept {
        return registry.ResolveForWrite<rocks::SkeletalMesh>(registry.OwnerAccess(), handle);
    }

    rocks::Name Intern(rocks::StringView text) noexcept {
        auto name = names.TryIntern(text);
        return name ? name.Value() : rocks::Name{};
    }

    bool AddBone(rocks::SkeletalMesh& mesh, rocks::StringView text, int32 parent,
                 const rocks::Vec3d& offset) noexcept {
        rocks::BoneHierarchy* hierarchies[] = {&mesh.bones, &skeleton.bones};
        for (rocks::BoneHierarchy* hierarchy : hierarchies) {
            rocks::BoneInfo bone(skeleton.curves.GetAllocator());
            bone.name = Intern(text);
            bone.parentIndex = parent;
            if (!hierarchy->bones.TryPushBack(rocks::Move(bone)) ||
                !hierarchy->referencePose.TryPushBack(
                    rocks::Transform(rocks::Quatd::Identity(), offset, rocks::Vec3d::One()))) {
                return false;
            }
        }

        return skeleton.retargetModes.TryPushBack(rocks::BoneTranslationRetarget::Animation).IsOk();
    }

    bool AddCurve(rocks::StringView text, bool morph) noexcept {
        rocks::SkeletonCurveInfo curve(skeleton.curves.GetAllocator());
        curve.name = Intern(text);
        curve.isMorphTarget = morph;
        curve.isMaterial = !morph;
        return skeleton.curves.TryPushBack(rocks::Move(curve)).IsOk();
    }

    // 공유 사본을 읽는다(package는 null — 렌더 몫 bulk 없음).
    rocks::SharedPtr<const rocks::SkinnedMeshShared> Read(rocks::Allocator& allocator) noexcept {
        auto made = rocks::SharedPtr<rocks::SkinnedMeshShared>::TryMake(allocator, allocator);
        if (!made) {
            return {};
        }

        auto borrowed = Write();
        rocks::SkeletalMesh* mesh = borrowed ? Get(borrowed.Value()) : nullptr;
        if (mesh == nullptr ||
            !rocks::ReadSkinnedMeshShared(*mesh, skeleton, nullptr, &registry, *made.Value())) {
            return {};
        }

        return rocks::SharedPtr<const rocks::SkinnedMeshShared>(rocks::Move(made.Value()));
    }

    // 렌더 몫을 붙인 공유 사본이다(시험용 — 쿠킹 bulk 대신 직접 채운다). LOD마다 bone map
    // {root, arm}, morph target (LOD 번호 + 1)개(이름 m0, m1, …), noDataMask 비트 LOD는 데이터
    // 없음, inverse bind는 항등이다. skeletonId는 메시 스켈레톤 id다(단일 클립 대조).
    rocks::SharedPtr<const rocks::SkinnedMeshShared>
    ReadWithLods(rocks::Allocator& allocator, uint32 lodCount, uint32 noDataMask = 0,
                 rocks::AssetId skeletonId = {}, bool rootOnlyLastLod = false) noexcept {
        auto made = rocks::SharedPtr<rocks::SkinnedMeshShared>::TryMake(allocator, allocator);
        if (!made) {
            return {};
        }

        auto borrowed = Write();
        rocks::SkeletalMesh* mesh = borrowed ? Get(borrowed.Value()) : nullptr;
        if (mesh == nullptr ||
            !rocks::ReadSkinnedMeshShared(*mesh, skeleton, nullptr, &registry, *made.Value())) {
            return {};
        }

        rocks::SkinnedMeshShared& shared = *made.Value();
        shared.skeleton = skeletonId;
        for (uint32 lod = 0; lod < lodCount; ++lod) {
            rocks::SkinnedMeshLodInfo info(allocator);
            const uint16 bones[] = {0, 1};
            if (!info.boneMap.TryAppend(rocks::Span<const uint16>(bones, 2)) ||
                !info.requiredBones.TryAppend(rocks::Span<const uint16>(
                    bones, rootOnlyLastLod && lod + 1 == lodCount ? 1 : 2)) ||
                !info.morphTargets.TryResize(lod + 1) || !info.morphDriven.TryResize(lod + 1)) {
                return {};
            }

            const char* const targetNames[] = {"m0", "m1", "m2", "m3", "m4", "m5", "m6", "m7"};
            for (uint32 target = 0; target <= lod && target < 8; ++target) {
                info.morphTargets[target].name = Intern(targetNames[target]);
            }

            for (uint32 target = 0; target <= lod; ++target) {
                info.morphDriven[target] = true;
            }

            info.hasData = ((noDataMask >> lod) & 1u) == 0;
            if (!shared.lods.TryPushBack(rocks::Move(info))) {
                return {};
            }
        }

        const float identity[16] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
        if (!shared.inverseBindMatrices.TryResize(2 * sizeof(identity))) {
            return {};
        }

        memcpy(shared.inverseBindMatrices.Data(), identity, sizeof(identity));
        memcpy(shared.inverseBindMatrices.Data() + sizeof(identity), identity, sizeof(identity));
        return rocks::SharedPtr<const rocks::SkinnedMeshShared>(rocks::Move(made.Value()));
    }

    rocks::NamePool names;
    rocks::ObjectRegistry registry;
    rocks::Skeleton skeleton;
    ObjectHandle handle{};
    rocks::RootRef<rocks::SkeletalMesh> root;
    bool ready = false;
};

// 본 둘(root·arm) 트랙 클립의 공유 사본이다(시험용 — 쿠킹 bulk 대신 직접 채운다, 성분마다 키
// 하나 — 참조 pose와 같은 arm x = 10).
rocks::SharedPtr<const rocks::AnimationClipShared> MakeClip(rocks::Allocator& allocator,
                                                            const rocks::Skeleton& skeleton,
                                                            rocks::AssetId skeletonId,
                                                            bool additive = false) noexcept {
    auto made = rocks::SharedPtr<rocks::AnimationClipShared>::TryMake(allocator, allocator);
    if (!made) {
        return {};
    }

    rocks::AnimationClipShared& clip = *made.Value();
    clip.skeleton = skeletonId;
    clip.additive = additive;
    clip.playLength = 1.0f;
    if (!clip.skeletonReference.TryAppend(skeleton.bones.referencePose.View())) {
        return {};
    }

    clip.playback.sampleCount = 1;
    for (uint16 bone = 0; bone < 2; ++bone) {
        rocks::ClipPlaybackTrack track(allocator);
        if (!track.translation.TryPushBack(rocks::Vec3(bone == 0 ? 0.0f : 10.0f, 0.0f, 0.0f)) ||
            !track.rotation.TryPushBack(rocks::Quat::Identity()) ||
            !track.scale.TryPushBack(rocks::Vec3(1.0f, 1.0f, 1.0f)) ||
            !clip.playback.trackToBone.TryPushBack(bone) ||
            !clip.playback.tracks.TryPushBack(rocks::Move(track))) {
            return {};
        }
    }

    return rocks::SharedPtr<const rocks::AnimationClipShared>(rocks::Move(made.Value()));
}

// 움직이는 클립이다(길이 1초, 30 fps 표본 31개): arm 이동 x = 10 + 30 × 시간(root는 고정), 커브
// m0 = 0.75(상수). stepName이 있으면 일반 이벤트 step(0.3초)·구간 이벤트 swing(0.5–0.7초)을 둔다.
rocks::SharedPtr<const rocks::AnimationClipShared>
MakeAnimatedClip(rocks::Allocator& allocator, const rocks::Skeleton& skeleton,
                 rocks::Name curveName, rocks::Name stepName = {},
                 rocks::Name swingName = {}) noexcept {
    auto made = rocks::SharedPtr<rocks::AnimationClipShared>::TryMake(allocator, allocator);
    if (!made) {
        return {};
    }

    constexpr uint32 Samples = 31;
    rocks::AnimationClipShared& clip = *made.Value();
    clip.skeleton = SkeletonAsset;
    clip.playLength = 1.0f;
    clip.playback.sampleCount = Samples;
    if (!clip.skeletonReference.TryAppend(skeleton.bones.referencePose.View())) {
        return {};
    }

    for (uint16 bone = 0; bone < 2; ++bone) {
        rocks::ClipPlaybackTrack track(allocator);
        const uint32 keys = bone == 0 ? 1 : Samples;
        for (uint32 key = 0; key < keys; ++key) {
            const float x = bone == 0 ? 0.0f : 10.0f + static_cast<float>(key);
            if (!track.translation.TryPushBack(rocks::Vec3(x, 0.0f, 0.0f))) {
                return {};
            }
        }

        if (!track.rotation.TryPushBack(rocks::Quat::Identity()) ||
            !track.scale.TryPushBack(rocks::Vec3(1.0f, 1.0f, 1.0f)) ||
            !clip.playback.trackToBone.TryPushBack(bone) ||
            !clip.playback.tracks.TryPushBack(rocks::Move(track))) {
            return {};
        }
    }

    rocks::ClipCurve curve(allocator);
    curve.name = curveName;
    if (!curve.curve.TryAddKey(0.0f, 0.75f) ||
        !clip.playback.curves.TryPushBack(rocks::Move(curve))) {
        return {};
    }

    if (!stepName.IsNone()) {
        rocks::ClipEvent step;
        step.name = stepName;
        step.time = 0.3f;
        rocks::ClipEvent swing;
        swing.name = swingName;
        swing.time = 0.5f;
        swing.duration = 0.2f;
        if (!clip.events.TryPushBack(step) || !clip.events.TryPushBack(swing)) {
            return {};
        }
    }

    return rocks::SharedPtr<const rocks::AnimationClipShared>(rocks::Move(made.Value()));
}

// 설정 문맥(CVar 읽기 — 이 스레드에 묶인다)과 WorldIntegration CVar 등록이다.
struct SettingsFixture {
    explicit SettingsFixture(Fixture& fixture) noexcept
        : names(fixture.allocator),
          objects(fixture.allocator, fixture.types, {0x534b4346ull, 1}, NamedRegistry(names)) {
        ready = names.Initialize(rocks::NamePoolConfig{}).IsOk();
        rocks::config::ConfigContextOptions options;
        options.releaseRules = false;
        auto made = rocks::UniquePtr<rocks::config::ConfigContext>::TryMake(
            fixture.allocator, fixture.allocator, objects, options);
        ready = ready && made.IsOk();
        if (made) {
            context = rocks::Move(made.Value());
            ready = context->Initialize().IsOk() &&
                    rocks::RegisterWorldIntegrationSettings(*context).IsOk() &&
                    context->Sync().IsOk();
        }
    }

    ~SettingsFixture() noexcept {
        context.Reset();
        CHECK(objects.Shutdown(objects.OwnerAccess()));
    }

    bool Assign(rocks::StringView target, rocks::StringView value) noexcept {
        return context->AddAssignment(rocks::config::ConfigLayer::Session, "test", target, value)
                   .IsOk() &&
               context->Sync().IsOk();
    }

    rocks::NamePool names;
    rocks::ObjectRegistry objects;
    rocks::UniquePtr<rocks::config::ConfigContext> context;
    bool ready = false;
};

bool SameMatrix(const rocks::SkinningMatrix& left, const rocks::SkinningMatrix& right) noexcept {
    return memcmp(&left, &right, sizeof(left)) == 0;
}

} // namespace

// 38.3절 표: UE 생성자(SkinnedMeshComponent.cpp:463–537)·헤더 기본값.
TEST(SkinnedMesh_DefaultsMatchUe) {
    Fixture fixture;
    REQUIRE(fixture.registered);
    rocks::World& world = *fixture.world;
    REQUIRE(world.Initialize());
    const ObjectHandle mesh = fixture.AddMesh();
    REQUIRE(!mesh.IsNull());
    CHECK(world.With<SkeletalMeshComponent>(mesh, [](SkeletalMeshComponent& component) noexcept {
        CHECK(component.CollisionProfileName() == rocks::StringView("NoCollision"));
        CHECK(component.CanCharacterStepUpOn() == rocks::CanBeCharacterBase::Owner);
        CHECK(component.CastsShadow() && component.UsesAsOccluder());
        CHECK(!component.GeneratesOverlapEvents());
        CHECK(component.GetSkinnedAsset().IsNull() && component.NumSkinCacheUsages() == 0);
        CHECK(component.SkinCacheUsageAt(0) == SkinCacheUsage::Auto);
        CHECK(component.ForcedLodModel() == 0 && component.MinLodModel() == 0 &&
              !component.OverridesMinLod());
        CHECK(component.SyncsAttachParentLod() && !component.IgnoresLeaderPoseComponentLod());
        CHECK(component.StreamingDistanceMultiplier() == 1.0f);
        CHECK(component.NanitePixelProgrammableDistance() == 0.0f &&
              component.WorldPositionOffsetDisableDistance() == 0);
        CHECK(component.EvaluatesWorldPositionOffset() && !component.DisallowsNanite() &&
              !component.ForcesDisableNanite());
        CHECK(component.VisibilityBasedPoseTick() ==
              VisibilityBasedPoseTick::AlwaysTickPoseAndRefreshBones);
        CHECK(!component.SkinWeightProfileOnRenderThread() &&
              !component.UsesBoundsFromLeaderPoseComponent() &&
              !component.IncludesComponentLocationIntoBounds());
        CHECK(!component.ForcesWireframe() && !component.DisablesMorphTarget() &&
              !component.HidesSkin() && component.PerBoneMotionBlur());
        CHECK(!component.ComponentUsesFixedSkeletonBounds() &&
              !component.ConsidersAllBodiesForBounds());
        CHECK(!component.CastsCapsuleDirectShadow() && !component.CastsCapsuleIndirectShadow() &&
              component.CapsuleIndirectShadowMinVisibility() == 0.1f);
        CHECK(!component.UsesScreenRenderStateForUpdate() &&
              !component.EnablesUpdateRateOptimizations() &&
              !component.DisplaysDebugUpdateRateOptimizations() && !component.RendersStatic());
        CHECK(!component.SortsTriangles());
#if ROCKS_WITH_EDITOR_DATA
        CHECK(!component.DisplaysBones());
#endif
        CHECK(component.Mobility() == rocks::ComponentMobility::Movable);
    }));
    REQUIRE(world.Shutdown());
}

// 38.3절 setter: 음수·비유한·[0, 1], skin cache lod 범위와 Auto 채움, 같은 값 무동작, 잘못된 soft
// 참조 값 유지. Mobility를 보지 않는다(Static에서도 된다).
TEST(SkinnedMesh_SettersValidate) {
    Fixture fixture;
    REQUIRE(fixture.registered);
    rocks::World& world = *fixture.world;
    REQUIRE(world.Initialize());
    const ObjectHandle mesh = fixture.AddMesh();
    REQUIRE(!mesh.IsNull());
    rocks::Allocator& allocator = fixture.allocator;
    CHECK(world.With<SkeletalMeshComponent>(mesh, [&](SkeletalMeshComponent& component) noexcept {
        const float nan = NAN;
        const float infinity = INFINITY;
        CHECK(ErrorOf(component.SetForcedLodModel(-1)) == ErrorCode::InvalidArgument);
        CHECK(component.SetForcedLodModel(3) && component.ForcedLodModel() == 3);
        CHECK(ErrorOf(component.SetMinLodModel(-1)) == ErrorCode::InvalidArgument);
        // 메시 LOD 수로 자르지 않는다(ERD105).
        CHECK(component.SetMinLodModel(40) && component.MinLodModel() == 40);
        CHECK(ErrorOf(component.SetStreamingDistanceMultiplier(-0.5f)) ==
              ErrorCode::InvalidArgument);
        CHECK(ErrorOf(component.SetStreamingDistanceMultiplier(nan)) == ErrorCode::InvalidArgument);
        CHECK(component.SetStreamingDistanceMultiplier(0.0f) &&
              component.StreamingDistanceMultiplier() == 0.0f);
        CHECK(ErrorOf(component.SetNanitePixelProgrammableDistance(infinity)) ==
              ErrorCode::InvalidArgument);
        CHECK(component.SetNanitePixelProgrammableDistance(250.0f) &&
              component.NanitePixelProgrammableDistance() == 250.0f);
        CHECK(ErrorOf(component.SetWorldPositionOffsetDisableDistance(-1)) ==
              ErrorCode::InvalidArgument);
        CHECK(component.SetWorldPositionOffsetDisableDistance(5000) &&
              component.WorldPositionOffsetDisableDistance() == 5000);
        CHECK(ErrorOf(component.SetCapsuleIndirectShadowMinVisibility(1.5f)) ==
              ErrorCode::InvalidArgument);
        CHECK(ErrorOf(component.SetCapsuleIndirectShadowMinVisibility(-0.1f)) ==
              ErrorCode::InvalidArgument);
        CHECK(ErrorOf(component.SetCapsuleIndirectShadowMinVisibility(nan)) ==
              ErrorCode::InvalidArgument);
        CHECK(component.CapsuleIndirectShadowMinVisibility() == 0.1f);
        CHECK(component.SetCapsuleIndirectShadowMinVisibility(1.0f) &&
              component.CapsuleIndirectShadowMinVisibility() == 1.0f);

        // skin cache: 범위 밖 거부, 늘리면 사이를 Auto로 채운다, 있는 원소는 바꾼다.
        CHECK(ErrorOf(component.SetSkinCacheUsage(-1, SkinCacheUsage::Enabled)) ==
              ErrorCode::InvalidArgument);
        CHECK(ErrorOf(component.SetSkinCacheUsage(TooManyLods, SkinCacheUsage::Enabled)) ==
              ErrorCode::InvalidArgument);
        CHECK(component.NumSkinCacheUsages() == 0);
        CHECK(component.SetSkinCacheUsage(2, SkinCacheUsage::Disabled));
        CHECK(component.NumSkinCacheUsages() == 3 &&
              component.SkinCacheUsageAt(0) == SkinCacheUsage::Auto &&
              component.SkinCacheUsageAt(1) == SkinCacheUsage::Auto &&
              component.SkinCacheUsageAt(2) == SkinCacheUsage::Disabled);
        CHECK(component.SetSkinCacheUsage(0, SkinCacheUsage::Enabled));
        CHECK(component.NumSkinCacheUsages() == 3 &&
              component.SkinCacheUsageAt(0) == SkinCacheUsage::Enabled);
        CHECK(component.SetSkinCacheUsage(TooManyLods - 1, SkinCacheUsage::Enabled));
        CHECK(component.NumSkinCacheUsages() == rocks::SkeletalMeshMaxLods);
        CHECK(component.SkinCacheUsageAt(-1) == SkinCacheUsage::Auto &&
              component.SkinCacheUsageAt(TooManyLods) == SkinCacheUsage::Auto);

        // 메시: 같은 값 무동작, 잘못된 soft 참조 값 유지(null asset + 경로).
        SoftObjectRef<SkinnedAsset> hero(allocator);
        REQUIRE(hero.TryAssign(HeroAsset, {}));
        CHECK(component.SetSkinnedAsset(hero) && component.GetSkinnedAsset().asset == HeroAsset);
        CHECK(component.SetSkinnedAsset(hero));
        SoftObjectRef<SkinnedAsset> broken(allocator);
        REQUIRE(broken.objectPath.TryAssign("Body"));
        CHECK(ErrorOf(component.SetSkinnedAsset(broken)) == ErrorCode::InvalidArgument);
        CHECK(component.GetSkinnedAsset().asset == HeroAsset);
        CHECK(component.SetSkinnedAsset(SoftObjectRef<SkinnedAsset>(allocator)) &&
              component.GetSkinnedAsset().IsNull());

        // Mobility를 보지 않는다(UE SetSkinnedAsset).
        component.SetMobility(rocks::ComponentMobility::Static);
        CHECK(component.SetSkinnedAsset(hero) && component.GetSkinnedAsset().asset == HeroAsset);

        // bool·열거형 setter.
        component.SetVisibilityBasedPoseTick(VisibilityBasedPoseTick::OnlyTickPoseWhenRendered);
        component.SetOverrideMinLod(true);
        component.SetRenderStatic(true);
        component.SetPerBoneMotionBlur(false);
        CHECK(component.VisibilityBasedPoseTick() ==
                  VisibilityBasedPoseTick::OnlyTickPoseWhenRendered &&
              component.OverridesMinLod() && component.RendersStatic() &&
              !component.PerBoneMotionBlur());
    }));
    REQUIRE(world.Shutdown());
}

// 리플렉션 형태(Abstract·base·필드 수)와 저장 왕복(soft 참조, skin cache 배열, 열거형, bool).
TEST(SkinnedMesh_ReflectionAndSaveRoundTrip) {
    Fixture fixture(rocks::WorldKind::Editor);
    REQUIRE(fixture.registered);
    struct Expected {
        rocks::TypeId id;
        rocks::TypeId base;
        usize fields;
        bool abstract;
    };

    // 필드 수는 상속분을 포함한다(MeshComponent 70). SkinnedMeshComponent가 31(에디터 데이터
    // 빌드는 displayBones 하나 더), SkeletalMeshComponent가 27(38.9절)을 더한다.
    constexpr usize SkinnedEditorFields = ROCKS_WITH_EDITOR_DATA ? 1 : 0;
    constexpr usize SkinnedFields = 70 + 31 + SkinnedEditorFields;
    constexpr usize SkeletalFields = SkinnedFields + 28;
    const Expected expected[] = {
        {rocks::ObjectTypeIdOf<rocks::SkinnedMeshComponent>(),
         rocks::ObjectTypeIdOf<rocks::MeshComponent>(), SkinnedFields, true},
        {rocks::ObjectTypeIdOf<SkeletalMeshComponent>(),
         rocks::ObjectTypeIdOf<rocks::SkinnedMeshComponent>(), SkeletalFields, false},
    };
    for (const Expected& entry : expected) {
        auto lease = fixture.types.Acquire(entry.id);
        REQUIRE(lease);
        const rocks::TypeSchema& schema = lease.Value().Schema();
        CHECK(rocks::HasFlag(schema.flags, rocks::TypeFlags::WorldOnly));
        CHECK(rocks::HasFlag(schema.flags, rocks::TypeFlags::Abstract) == entry.abstract);
        CHECK(schema.baseType == entry.base);
        CHECK(schema.fields.Size() == entry.fields);
    }

    rocks::World& world = *fixture.world;
    REQUIRE(world.Initialize());
    auto level = world.CreateLevel("Crowd");
    REQUIRE(level);
    const ObjectHandle mesh = fixture.AddMesh(level.Value());
    REQUIRE(!mesh.IsNull());
    rocks::Allocator& allocator = fixture.allocator;
    REQUIRE(world.With<SkeletalMeshComponent>(mesh, [&](SkeletalMeshComponent& component) noexcept {
        SoftObjectRef<SkinnedAsset> hero(allocator);
        if (auto assigned = hero.TryAssign(HeroAsset, {}); !assigned) {
            return assigned;
        }

        if (auto set = component.SetSkinnedAsset(hero); !set) {
            return set;
        }

        if (auto set = component.SetSkinCacheUsage(1, SkinCacheUsage::Disabled); !set) {
            return set;
        }

        component.SetVisibilityBasedPoseTick(VisibilityBasedPoseTick::AlwaysTickPose);
        component.SetSyncAttachParentLod(false);
        component.SetDisableMorphTarget(true);
        // CM7d 필드(38.9절): soft 애니메이션 참조·열거형 둘·bool·float.
        SoftObjectRef<rocks::AnimationAsset> walk(allocator);
        if (auto assigned = walk.TryAssign(OtherAsset, {}); !assigned) {
            return assigned;
        }

        if (auto set = component.SetAnimationToPlay(walk); !set) {
            return set;
        }

        component.SetAnimationMode(rocks::AnimationMode::AnimationSingleNode);
        component.SetKinematicBonesUpdateType(rocks::KinematicBonesUpdateToPhysics::SkipAllBones);
        component.SetEnableAnimation(false);
        if (auto set = component.SetInitialPlayRate(-2.0f); !set) {
            return set;
        }

        if (auto set = component.SetCapsuleIndirectShadowMinVisibility(0.75f); !set) {
            return set;
        }

        return component.SetForcedLodModel(2);
    }));

    rocks::Array<uint8> saved(allocator);
    {
        auto bytes =
            rocks::SaveObjectGraph(allocator, world.Objects(), world.Access(), level.Value());
        REQUIRE(bytes);
        saved = rocks::Move(bytes.Value());
    }

    {
        rocks::ObjectRegistry restored(allocator, fixture.types, {0x534b4e44ull, 2});
        const auto access = restored.OwnerAccess();
        auto root =
            rocks::LoadObjectGraph(allocator, restored, fixture.types, access, saved.View());
        REQUIRE(root);
        ObjectHandle meshHandle;
        {
            auto borrowed = restored.Resolve<rocks::Level>(access, root.Value().Handle());
            REQUIRE(borrowed);
            rocks::Level* pointer = Get(borrowed.Value());
            REQUIRE(pointer != nullptr && pointer->Actors().Size() == 1);
            auto actor = restored.Resolve<rocks::Actor>(access, pointer->Actors()[0]);
            REQUIRE(actor);
            rocks::Actor* actorPointer = Get(actor.Value());
            REQUIRE(actorPointer != nullptr && actorPointer->Components().Size() == 1);
            meshHandle = actorPointer->Components()[0];
        }

        auto borrowed = restored.Resolve<SkeletalMeshComponent>(access, meshHandle);
        REQUIRE(borrowed);
        SkeletalMeshComponent* component = Get(borrowed.Value());
        REQUIRE(component != nullptr);
        CHECK(component->GetSkinnedAsset().asset == HeroAsset &&
              component->GetSkinnedAsset().objectPath.ByteCount() == 0);
        CHECK(component->NumSkinCacheUsages() == 2 &&
              component->SkinCacheUsageAt(0) == SkinCacheUsage::Auto &&
              component->SkinCacheUsageAt(1) == SkinCacheUsage::Disabled);
        CHECK(component->VisibilityBasedPoseTick() == VisibilityBasedPoseTick::AlwaysTickPose);
        CHECK(!component->SyncsAttachParentLod() && component->DisablesMorphTarget());
        CHECK(component->CapsuleIndirectShadowMinVisibility() == 0.75f &&
              component->ForcedLodModel() == 2);
        CHECK(component->CollisionProfileName() == rocks::StringView("NoCollision"));
        CHECK(component->AnimationToPlay().asset == OtherAsset &&
              component->AnimationMode() == rocks::AnimationMode::AnimationSingleNode &&
              component->KinematicBonesUpdateType() ==
                  rocks::KinematicBonesUpdateToPhysics::SkipAllBones &&
              !component->EnablesAnimation() && component->InitialPlayRate() == -2.0f);
    }

    REQUIRE(world.Shutdown());
}

// CM7a 리뷰: bool setter 짝 전부(이름 바뀐 것 포함)와 displayBones.
TEST(SkinnedMesh_BoolSetters) {
    Fixture fixture;
    REQUIRE(fixture.registered);
    rocks::World& world = *fixture.world;
    REQUIRE(world.Initialize());
    const ObjectHandle mesh = fixture.AddMesh();
    REQUIRE(!mesh.IsNull());
    CHECK(world.With<SkeletalMeshComponent>(mesh, [](SkeletalMeshComponent& c) noexcept {
        c.SetSyncAttachParentLod(false);
        c.SetIgnoreLeaderPoseComponentLod(true);
        c.SetSkinWeightProfileOnRenderThread(true);
        c.SetUseBoundsFromLeaderPoseComponent(true);
        c.SetIncludeComponentLocationIntoBounds(true);
        c.SetDisableMorphTarget(true);
        c.SetHideSkin(true);
        c.SetComponentUseFixedSkeletonBounds(true);
        c.SetConsiderAllBodiesForBounds(true);
        c.SetUseScreenRenderStateForUpdate(true);
        c.SetEnableUpdateRateOptimizations(true);
        c.SetDisplayDebugUpdateRateOptimizations(true);
        c.SetEvaluateWorldPositionOffset(false);
        c.SetDisallowNanite(true);
        c.SetForceDisableNanite(true);
        c.SetForceWireframe(true);
        c.SetCastCapsuleDirectShadow(true);
        c.SetCastCapsuleIndirectShadow(true);
        c.SetSortTriangles(true);
        CHECK(!c.SyncsAttachParentLod() && c.IgnoresLeaderPoseComponentLod() &&
              c.SkinWeightProfileOnRenderThread() && c.UsesBoundsFromLeaderPoseComponent() &&
              c.IncludesComponentLocationIntoBounds() && c.DisablesMorphTarget() && c.HidesSkin());
        CHECK(c.ComponentUsesFixedSkeletonBounds() && c.ConsidersAllBodiesForBounds() &&
              c.UsesScreenRenderStateForUpdate() && c.EnablesUpdateRateOptimizations() &&
              c.DisplaysDebugUpdateRateOptimizations());
        CHECK(!c.EvaluatesWorldPositionOffset() && c.DisallowsNanite() && c.ForcesDisableNanite() &&
              c.ForcesWireframe() && c.CastsCapsuleDirectShadow() &&
              c.CastsCapsuleIndirectShadow() && c.SortsTriangles());
#if ROCKS_WITH_EDITOR_DATA
        c.SetDisplayBones(true);
        CHECK(c.DisplaysBones());
#endif
    }));
    REQUIRE(world.Shutdown());
}

// 38.5절 공유 사본: pose 몫(본·소켓·bounds·최소 LOD·슬롯·morph 커브), 렌더 몫 없음(편집기
// 패키지처럼 LOD 0개), 세대 번호는 만들 때마다 늘어난다.
TEST(SkinnedMesh_SharedLoadCopy) {
    Fixture fixture;
    REQUIRE(fixture.registered);
    SkinnedAssets assets(fixture);
    REQUIRE(assets.ready);
    auto first = assets.Read(fixture.allocator);
    auto second = assets.Read(fixture.allocator);
    REQUIRE(first && second);
    const rocks::SkinnedMeshShared& shared = *first;
    CHECK(shared.bones.RawBoneCount() == 2 && shared.bones.Sockets().Size() == 1);
    CHECK(shared.bones.Sockets()[0].bone == 1);
    CHECK(Near(shared.bounds.origin.z, 50.0) && Near(shared.bounds.boxExtent.x, 10.0) &&
          Near(shared.bounds.boxExtent.y, 20.0) && Near(shared.bounds.boxExtent.z, 50.0) &&
          Near(shared.bounds.sphereRadius, HalfDiagonal));
    CHECK(shared.meshMinLod == 1 && shared.materialSlotCount == 2);
    CHECK(shared.renderSlotMaterials.Size() == 2 && shared.renderSlotMaterials[0].IsNull());
    REQUIRE(shared.morphCurves.Size() == 1);
    CHECK(shared.morphCurves[0] == assets.Intern("Smile"));
    CHECK(!shared.HasRenderData() && shared.inverseBindMatrices.IsEmpty());
    CHECK(shared.generation != 0 && second->generation > shared.generation);
}

// 38.5절: 쿠킹 LOD가 있는데 bulk를 읽을 패키지가 없으면 렌더 몫만 비우고(Warning) pose 몫은
// 남는다.
TEST(SkinnedMesh_RenderDataUnreadableKeepsPose) {
    Fixture fixture;
    REQUIRE(fixture.registered);
    SkinnedAssets assets(fixture);
    REQUIRE(assets.ready);
    {
        auto borrowed = assets.Write();
        rocks::SkeletalMesh* mesh = borrowed ? Get(borrowed.Value()) : nullptr;
        REQUIRE(mesh != nullptr);
        rocks::SkinnedRenderLod lod(fixture.allocator);
        REQUIRE(lod.boneMap.TryPushBack(uint16{0}));
        REQUIRE(mesh->renderData.lods.TryPushBack(rocks::Move(lod)));
    }

    auto shared = assets.Read(fixture.allocator);
    REQUIRE(shared);
    CHECK(!shared->HasRenderData() && shared->inverseBindMatrices.IsEmpty());
    CHECK(shared->bones.RawBoneCount() == 2 && shared->materialSlotCount == 2);
}

// 38.5절 로드 검증: 렌더 몫 손상(bone map 번호 ≥ 본 수)은 렌더 몫만 버리고(Warning) pose 몫은
// 남는다. 본 계층 손상(부모가 자기 자신)은 공유 값을 만들지 않는다.
TEST(SkinnedMesh_LoadValidation) {
    Fixture fixture;
    REQUIRE(fixture.registered);
    SkinnedAssets assets(fixture);
    REQUIRE(assets.ready);
    {
        auto borrowed = assets.Write();
        rocks::SkeletalMesh* mesh = borrowed ? Get(borrowed.Value()) : nullptr;
        REQUIRE(mesh != nullptr);
        rocks::SkinnedRenderLod lod(fixture.allocator);
        REQUIRE(lod.boneMap.TryPushBack(uint16{5}));
        REQUIRE(mesh->renderData.lods.TryPushBack(rocks::Move(lod)));
    }

    auto shared = assets.Read(fixture.allocator);
    REQUIRE(shared);
    CHECK(!shared->HasRenderData() && shared->bones.RawBoneCount() == 2);
    {
        auto borrowed = assets.Write();
        rocks::SkeletalMesh* mesh = borrowed ? Get(borrowed.Value()) : nullptr;
        REQUIRE(mesh != nullptr);
        mesh->bones.bones[1].parentIndex = 1;
    }

    CHECK(!assets.Read(fixture.allocator));
}

// 38.5절 넣기: 요청 참조 대조, null 사본 거부, 두 컴포넌트가 사본 하나를 나눈다, 슬롯 수·overlay
// 상한·렌더 머티리얼 해석, 메시를 바꾸면 사본을 지운다, loader 없는 World는 대기하지 않는다.
TEST(SkinnedMesh_ApplyLoadedMesh) {
    Fixture fixture;
    REQUIRE(fixture.registered);
    SkinnedAssets assets(fixture);
    REQUIRE(assets.ready);
    auto shared = assets.Read(fixture.allocator);
    REQUIRE(shared);
    rocks::World& world = *fixture.world;
    REQUIRE(world.Initialize());
    const ObjectHandle first = fixture.AddMesh();
    const ObjectHandle second = fixture.AddMesh();
    REQUIRE(!first.IsNull() && !second.IsNull());
    rocks::Allocator& allocator = fixture.allocator;
    const ObjectHandle meshes[] = {first, second};
    for (const ObjectHandle mesh : meshes) {
        CHECK(world.With<SkeletalMeshComponent>(mesh, [&](SkeletalMeshComponent& c) noexcept {
            SoftObjectRef<SkinnedAsset> hero(allocator);
            REQUIRE(hero.TryAssign(HeroAsset, {}));
            REQUIRE(c.SetSkinnedAsset(hero));
            CHECK(!c.IsMeshLoadPending() && c.IsReadyToStart());
            CHECK(ErrorOf(c.ApplyLoadedSkinnedMesh(OtherAsset, shared)) ==
                  ErrorCode::InvalidArgument);
            CHECK(ErrorOf(c.ApplyLoadedSkinnedMesh(rocks::AssetId{}, shared)) ==
                  ErrorCode::InvalidArgument);
            CHECK(ErrorOf(c.ApplyLoadedSkinnedMesh(
                      HeroAsset, rocks::SharedPtr<const rocks::SkinnedMeshShared>())) ==
                  ErrorCode::InvalidArgument);
            CHECK(c.LoadedSkinnedMesh() == nullptr && c.NumMaterials() == 0);
            CHECK(c.ApplyLoadedSkinnedMesh(HeroAsset, shared));
            CHECK(c.LoadedSkinnedMesh() == shared.Get() && c.NumMaterials() == 2);
        }));
    }

    CHECK(world.With<SkeletalMeshComponent>(first, [&](SkeletalMeshComponent& c) noexcept {
        // 슬롯 overlay는 사본의 슬롯 수까지만 늘린다(30.2절).
        SoftObjectRef<rocks::MaterialBase> red(allocator);
        REQUIRE(red.TryAssign(RedAsset, {}));
        CHECK(ErrorOf(c.SetSlotOverlayMaterial(2, red)) == ErrorCode::InvalidArgument);
        CHECK(c.SetSlotOverlayMaterial(1, red));
        // 렌더 머티리얼: override → 메시 슬롯(여기서는 null) → null.
        CHECK(c.SetMaterial(1, red));
        CHECK(c.RenderMaterialAsset(1) == RedAsset && c.RenderMaterialAsset(0).IsNull() &&
              c.RenderMaterialAsset(5).IsNull());
        // 메시를 바꾸면 사본을 지운다.
        SoftObjectRef<SkinnedAsset> other(allocator);
        REQUIRE(other.TryAssign(OtherAsset, {}));
        REQUIRE(c.SetSkinnedAsset(other));
        CHECK(c.LoadedSkinnedMesh() == nullptr && c.NumMaterials() == 0);
    }));
    CHECK(world.With<SkeletalMeshComponent>(second, [&](SkeletalMeshComponent& c) noexcept {
        CHECK(c.LoadedSkinnedMesh() == shared.Get());
        c.ClearLoadedSkinnedMesh();
        CHECK(c.LoadedSkinnedMesh() == nullptr);
    }));
    REQUIRE(world.Shutdown());
}

// 38.6절 질의: 본 이름·번호, component·월드 변환(scale 2, 위치 x 100), 소켓 grip(arm (10, 0, 0) 위
// local (1, 0, 0))과 같은 이름 본 대체·없는 이름, 공간 넷(없는 이름 ParentBone = World, 루트 본
// ParentBone = component 값), Actor 공간(root 자신·root 아닌 컴포넌트), 원문 hook, 사본 없음.
TEST(SkinnedMesh_PoseQueries) {
    Fixture fixture;
    REQUIRE(fixture.registered);
    SkinnedAssets assets(fixture);
    REQUIRE(assets.ready);
    auto shared = assets.Read(fixture.allocator);
    REQUIRE(shared);
    CHECK(shared->names == &assets.names);
    rocks::World& world = *fixture.world;
    REQUIRE(world.Initialize());
    const ObjectHandle mesh = fixture.AddMesh();
    REQUIRE(!mesh.IsNull());
    rocks::Allocator& allocator = fixture.allocator;
    const rocks::Name root = assets.Intern("root");
    const rocks::Name arm = assets.Intern("arm");
    const rocks::Name grip = assets.Intern("grip");
    const rocks::Name nope = assets.Intern("nope");
    ObjectHandle owner{};
    CHECK(world.With<SkeletalMeshComponent>(mesh, [&](SkeletalMeshComponent& c) noexcept {
        owner = c.GetOwner();
        CHECK(c.NumBones() == 0 && c.BoneIndex(arm) == -1 &&
              c.ComponentSpaceTransforms().IsEmpty());
        CHECK(!c.DoesSocketExist(grip) && !c.HasSocket("grip"));
        CHECK(ErrorOf(c.BoneComponentTransform(0)) == ErrorCode::InvalidArgument);
        REQUIRE(c.SetRelativeLocation(rocks::Vec3d(100.0, 0.0, 0.0)));
        CHECK(NearPoint(c.SocketTransform(grip, rocks::SocketSpace::World).translation, 100.0, 0.0,
                        0.0));
    }));
    CHECK(world.With<EmptyActor>(
        owner, [&](EmptyActor& actor) noexcept { return actor.SetRootComponent(mesh); }));
    CHECK(world.With<SkeletalMeshComponent>(mesh, [&](SkeletalMeshComponent& c) noexcept {
        SoftObjectRef<SkinnedAsset> hero(allocator);
        REQUIRE(hero.TryAssign(HeroAsset, {}));
        REQUIRE(c.SetSkinnedAsset(hero));
        REQUIRE(c.ApplyLoadedSkinnedMesh(HeroAsset, shared));
        REQUIRE(c.SetRelativeScale(rocks::Vec3d(2.0, 2.0, 2.0)));
        CHECK(c.NumBones() == 2 && c.ComponentSpaceTransforms().Size() == 2);
        CHECK(c.BoneIndex(arm) == 1 && c.BoneIndex(root) == 0 && c.BoneIndex(nope) == -1 &&
              c.BoneIndex(rocks::Name{}) == -1);
        CHECK(c.BoneName(1) == arm && c.BoneName(2).IsNone());
        auto armComponent = c.BoneComponentTransform(1);
        REQUIRE(armComponent);
        CHECK(NearPoint(armComponent.Value().translation, 10.0, 0.0, 0.0));
        auto armWorld = c.BoneWorldTransform(1);
        REQUIRE(armWorld);
        CHECK(NearPoint(armWorld.Value().translation, 120.0, 0.0, 0.0) &&
              Near(armWorld.Value().scale.x, 2.0));
        CHECK(ErrorOf(c.BoneWorldTransform(2)) == ErrorCode::InvalidArgument);
        // 소켓: component (11, 0, 0), 월드 100 + 2 × 11, 붙은 본 기준 local.
        CHECK(c.DoesSocketExist(grip) && c.DoesSocketExist(arm) && !c.DoesSocketExist(nope));
        using rocks::SocketSpace;
        CHECK(
            NearPoint(c.SocketTransform(grip, SocketSpace::Component).translation, 11.0, 0.0, 0.0));
        CHECK(NearPoint(c.SocketTransform(grip, SocketSpace::World).translation, 122.0, 0.0, 0.0));
        CHECK(
            NearPoint(c.SocketTransform(grip, SocketSpace::ParentBone).translation, 1.0, 0.0, 0.0));
        // root 자신이 Actor root라 Actor 공간은 component 값이다.
        CHECK(NearPoint(c.SocketTransform(grip, SocketSpace::Actor).translation, 11.0, 0.0, 0.0));
        // 같은 이름 본 대체: arm의 부모 기준은 (10, 0, 0), 루트 본은 component 값이다.
        CHECK(NearPoint(c.SocketTransform(arm, SocketSpace::World).translation, 120.0, 0.0, 0.0));
        CHECK(
            NearPoint(c.SocketTransform(arm, SocketSpace::ParentBone).translation, 10.0, 0.0, 0.0));
        CHECK(
            NearPoint(c.SocketTransform(root, SocketSpace::ParentBone).translation, 0.0, 0.0, 0.0));
        // 없는 이름: 컴포넌트 자신, ParentBone은 World와 같다(UE).
        CHECK(
            NearPoint(c.SocketTransform(nope, SocketSpace::Component).translation, 0.0, 0.0, 0.0));
        CHECK(NearPoint(c.SocketTransform(nope, SocketSpace::ParentBone).translation, 100.0, 0.0,
                        0.0));
        // 원문 hook(이름 pool TryFind — pool에 없는 원문은 없음).
        CHECK(c.HasSocket("grip") && c.HasSocket("arm") && !c.HasSocket("nope") &&
              !c.HasSocket("missing") && !c.HasSocket(""));
        auto hooked = c.GetSocketTransform("grip", rocks::TransformSpace::Component);
        REQUIRE(hooked);
        CHECK(NearPoint(hooked.Value().translation, 11.0, 0.0, 0.0));
        auto hookedWorld = c.GetSocketTransform("missing", rocks::TransformSpace::World);
        REQUIRE(hookedWorld);
        CHECK(NearPoint(hookedWorld.Value().translation, 100.0, 0.0, 0.0));
    }));

    // root 아닌 컴포넌트의 Actor 공간: 월드 값을 root(위치 x 100, scale 2) 기준으로 본다.
    auto second = world.AddComponent<SkeletalMeshComponent>(owner);
    REQUIRE(second);
    rocks::Vec3d secondWorld{};
    CHECK(world.With<SkeletalMeshComponent>(second.Value(), [&](SkeletalMeshComponent& c) noexcept {
        REQUIRE(c.SetRelativeLocation(rocks::Vec3d(40.0, 0.0, 0.0)));
        secondWorld = c.WorldLocation();
        const rocks::Transform actorSpace = c.SocketTransform(nope, rocks::SocketSpace::Actor);
        CHECK(NearPoint(actorSpace.translation, (secondWorld.x - 100.0) / 2.0, 0.0, 0.0));
        CHECK(Near(actorSpace.scale.x, c.WorldScale3D().x / 2.0));
    }));
    REQUIRE(world.Shutdown());
}

// 38.6절 숨기기: 숨은 부모 아래 자손은 HiddenByParent, 숨은 부모 아래 풀기는 HiddenByParent로
// 남는다, 명시 숨은 자손은 부모를 풀어도 남는다, 범위 밖(가상 본 자리) 거부, 메시 교체가 다시
// 잡는다.
TEST(SkinnedMesh_HideBones) {
    Fixture fixture;
    REQUIRE(fixture.registered);
    SkinnedAssets assets(fixture);
    REQUIRE(assets.ready);
    auto shared = assets.Read(fixture.allocator);
    REQUIRE(shared);
    rocks::World& world = *fixture.world;
    REQUIRE(world.Initialize());
    const ObjectHandle mesh = fixture.AddMesh();
    REQUIRE(!mesh.IsNull());
    rocks::Allocator& allocator = fixture.allocator;
    using rocks::BoneVisibility;
    CHECK(world.With<SkeletalMeshComponent>(mesh, [&](SkeletalMeshComponent& c) noexcept {
        CHECK(ErrorOf(c.HideBone(0)) == ErrorCode::InvalidArgument && !c.IsBoneHidden(0));
        SoftObjectRef<SkinnedAsset> hero(allocator);
        REQUIRE(hero.TryAssign(HeroAsset, {}));
        REQUIRE(c.SetSkinnedAsset(hero));
        REQUIRE(c.ApplyLoadedSkinnedMesh(HeroAsset, shared));
        REQUIRE(c.BoneVisibilityStates().Size() == 2);
        CHECK(c.BoneVisibilityStates()[1] == BoneVisibility::Visible);
        REQUIRE(c.HideBone(0));
        CHECK(c.BoneVisibilityStates()[0] == BoneVisibility::ExplicitlyHidden &&
              c.BoneVisibilityStates()[1] == BoneVisibility::HiddenByParent);
        CHECK(c.IsBoneHidden(1) && c.IsBoneHiddenByName(assets.Intern("arm")));
        REQUIRE(c.UnHideBone(1));
        CHECK(c.BoneVisibilityStates()[1] == BoneVisibility::HiddenByParent);
        REQUIRE(c.HideBone(1));
        REQUIRE(c.UnHideBone(0));
        CHECK(c.BoneVisibilityStates()[0] == BoneVisibility::Visible &&
              c.BoneVisibilityStates()[1] == BoneVisibility::ExplicitlyHidden);
        REQUIRE(c.UnHideBone(1));
        CHECK(!c.IsBoneHidden(1) && !c.IsBoneHidden(7) &&
              !c.IsBoneHiddenByName(assets.Intern("nope")));
        CHECK(ErrorOf(c.HideBone(2)) == ErrorCode::InvalidArgument);
        // 사본을 놓아도 숨김은 남고 본 수가 같은 사본을 다시 넣으면 그대로다(UE
        // AllocateTransformData). 사본이 없으면 숨기기를 거부하고 질의는 비어 있다.
        REQUIRE(c.HideBone(0));
        c.ClearLoadedSkinnedMesh();
        CHECK(c.BoneVisibilityStates().IsEmpty() && c.ComponentSpaceTransforms().IsEmpty());
        CHECK(ErrorOf(c.HideBone(0)) == ErrorCode::InvalidArgument && !c.IsBoneHidden(0));
        REQUIRE(c.ApplyLoadedSkinnedMesh(HeroAsset, shared));
        CHECK(c.BoneVisibilityStates()[0] == BoneVisibility::ExplicitlyHidden &&
              c.BoneVisibilityStates()[1] == BoneVisibility::HiddenByParent);
        CHECK(c.ComponentSpaceTransforms().Size() == 2);
    }));
    REQUIRE(world.Shutdown());
}

// 38.7절 LOD: 최소 LOD(메시 최소 1, override는 낮아지지 않음, 데이터 없는 LOD 건너뜀), 강제 LOD,
// 렌더 값 + bias(CVar), 렌더 값 없음은 옛 값, 부착 부모 동기화, LodSync 자리, 렌더 몫 없음은 0.
TEST(SkinnedMesh_LodSelection) {
    Fixture fixture;
    REQUIRE(fixture.registered);
    SettingsFixture settings(fixture);
    REQUIRE(settings.ready);
    SkinnedAssets assets(fixture);
    REQUIRE(assets.ready);
    auto three = assets.ReadWithLods(fixture.allocator, 3);
    auto gap = assets.ReadWithLods(fixture.allocator, 3, 0b010);
    auto poseOnly = assets.Read(fixture.allocator);
    REQUIRE(three && gap && poseOnly);
    rocks::World& world = *fixture.world;
    REQUIRE(world.Initialize());
    const ObjectHandle mesh = fixture.AddMesh();
    const ObjectHandle child = fixture.AddMesh();
    REQUIRE(!mesh.IsNull() && !child.IsNull());
    rocks::Allocator& allocator = fixture.allocator;
    auto apply = [&](SkeletalMeshComponent& c,
                     const rocks::SharedPtr<const rocks::SkinnedMeshShared>& shared) noexcept {
        SoftObjectRef<SkinnedAsset> hero(allocator);
        REQUIRE(hero.TryAssign(HeroAsset, {}));
        REQUIRE(c.SetSkinnedAsset(hero));
        REQUIRE(c.ApplyLoadedSkinnedMesh(HeroAsset, shared));
    };
    CHECK(world.With<SkeletalMeshComponent>(mesh, [&](SkeletalMeshComponent& c) noexcept {
        CHECK(c.NumLods() == 0 && c.PredictedLod() == 0 && c.DesiredSyncLod() == -1);
        apply(c, poseOnly);
        CHECK(c.NumLods() == 0 && c.ComputeMinLod() == 0 && !c.UpdateLodStatus());
        apply(c, three);
        // 메시 최소 1: 옛 값 0은 1로 올라간다.
        CHECK(c.NumLods() == 3 && c.ComputeMinLod() == 1 && c.PredictedLod() == 1);
        REQUIRE(c.SetForcedLodModel(3));
        CHECK(c.UpdateLodStatus() && c.PredictedLod() == 2);
        REQUIRE(c.SetForcedLodModel(1));
        CHECK(c.UpdateLodStatus() && c.PredictedLod() == 1);
        REQUIRE(c.SetForcedLodModel(9));
        CHECK(c.UpdateLodStatus() && c.PredictedLod() == 2);
        REQUIRE(c.SetForcedLodModel(0));
        // 렌더 값 0 → 최소 1, 2 → 2, bias −1 → 1.
        c.SetDesiredLodFromRender(0);
        CHECK(c.UpdateLodStatus() && c.PredictedLod() == 1 && c.DesiredSyncLod() == 0);
        c.SetDesiredLodFromRender(2);
        CHECK(c.UpdateLodStatus() && c.PredictedLod() == 2);
        REQUIRE(settings.Assign("render.skeletal_mesh.lod_bias", "-1"));
        CHECK(c.UpdateLodStatus() && c.PredictedLod() == 1 && c.DesiredSyncLod() == 1);
        REQUIRE(settings.Assign("render.skeletal_mesh.lod_bias", "0"));
        // override는 메시 최소보다 낮아지지 않는다, 높으면 그 값이다.
        c.SetOverrideMinLod(true);
        REQUIRE(c.SetMinLodModel(0));
        CHECK(c.ComputeMinLod() == 1);
        REQUIRE(c.SetMinLodModel(2));
        CHECK(c.ComputeMinLod() == 2);
        REQUIRE(c.SetMinLodModel(7));
        CHECK(c.ComputeMinLod() == 2);
        c.SetOverrideMinLod(false);
        // 렌더 값이 없으면 옛 값(1)을 [최소, 최대]로 자른다.
        c.SetDesiredLodFromRender(-1);
        CHECK(!c.UpdateLodStatus() && c.PredictedLod() == 1 && c.DesiredSyncLod() == -1);
        // LodSync: forcedLodModel = clamp(lod + 1, 0, 3).
        c.SetSyncLod(5);
        CHECK(c.ForcedLodModel() == 3 && c.ForceRenderedSyncLod() == 2 && c.NumSyncLods() == 3);
        c.SetSyncLod(-4);
        CHECK(c.ForcedLodModel() == 0);
        // 데이터 없는 LOD 1은 건너뛴다(최소 2).
        apply(c, gap);
        CHECK(c.ComputeMinLod() == 2 && c.PredictedLod() == 2);
        apply(c, three);
        c.SetDesiredLodFromRender(0);
        CHECK(!c.UpdateLodStatus() && c.PredictedLod() == 1);
    }));

    // 부착 부모 동기화: 부모 예측 LOD 그대로(최대로 자름), 끄면 자기 렌더 값.
    CHECK(world.With<SkeletalMeshComponent>(child, [&](SkeletalMeshComponent& c) noexcept {
        REQUIRE(c.AttachTo(mesh));
        apply(c, three);
        c.SetDesiredLodFromRender(2);
        CHECK(c.SyncsAttachParentLod() && c.PredictedLod() == 1);
        c.SetSyncAttachParentLod(false);
        CHECK(c.UpdateLodStatus() && c.PredictedLod() == 2);
    }));
    REQUIRE(world.Shutdown());
}

// 38.7절 skinning: 렌더 몫 없음은 아무것도 안 함, 첫 갱신은 이전 = 현재, 첫 frame 두 번째 갱신은
// 이전 = 다시 쓴 현재, 이어진 frame 두 번째 갱신은 이전 유지, renderStatic은 참조 pose·숨김 무시,
// LOD 바뀜은 이전 = 현재, Tick이 대기 표지를 두 번 쓴다, morph 가중치는 LOD target 수의 0, 렌더 몫
// 없는 메시로 바꾸면 이력이 빈다.
TEST(SkinnedMesh_Skinning) {
    Fixture fixture;
    REQUIRE(fixture.registered);
    SettingsFixture settings(fixture);
    REQUIRE(settings.ready);
    SkinnedAssets assets(fixture);
    REQUIRE(assets.ready);
    auto two = assets.ReadWithLods(fixture.allocator, 3);
    auto poseOnly = assets.Read(fixture.allocator);
    REQUIRE(two && poseOnly);
    rocks::World& world = *fixture.world;
    REQUIRE(world.Initialize());
    const ObjectHandle mesh = fixture.AddMesh();
    REQUIRE(!mesh.IsNull());
    rocks::Allocator& allocator = fixture.allocator;
    CHECK(world.With<SkeletalMeshComponent>(mesh, [&](SkeletalMeshComponent& c) noexcept {
        CHECK(c.GetTickSettings().tick &&
              c.GetTickSettings().phase == rocks::TickPhase::PrePhysics);
        SoftObjectRef<SkinnedAsset> hero(allocator);
        REQUIRE(hero.TryAssign(HeroAsset, {}));
        REQUIRE(c.SetSkinnedAsset(hero));
        REQUIRE(c.ApplyLoadedSkinnedMesh(HeroAsset, poseOnly));
        REQUIRE(c.RefreshSkinning(1));
        CHECK(c.SkinningHistory().Current().IsEmpty() && c.MorphWeights().IsEmpty());
        REQUIRE(c.ApplyLoadedSkinnedMesh(HeroAsset, two));
        CHECK(c.PredictedLod() == 1 && c.MorphWeights().Size() == 2 &&
              c.MorphWeights()[1] == 0.0f && c.IsSkinningRefreshPending());
        // Tick: 대기 두 번(바뀐 frame + 이전 맞춤).
        rocks::TickContext tick;
        tick.frameIndex = 10;
        c.OnTick(tick);
        const auto& history = c.SkinningHistory();
        REQUIRE(history.Current().Size() == 2 && history.Previous().Size() == 2);
        CHECK(SameMatrix(history.Previous()[1], history.Current()[1]));
        const rocks::SkinningMatrix reference = history.Current()[1];
        // 첫 frame 두 번째 갱신: 숨긴 arm은 접히고 이전(현재 복사)도 다시 쓴 현재다.
        REQUIRE(c.HideBone(1));
        REQUIRE(c.RefreshSkinning(10));
        const rocks::SkinningMatrix hidden = history.Current()[1];
        CHECK(!SameMatrix(hidden, reference) && SameMatrix(history.Previous()[1], hidden));
        tick.frameIndex = 11;
        c.OnTick(tick);
        CHECK(SameMatrix(history.Previous()[1], hidden) &&
              SameMatrix(history.Current()[1], hidden));
        // 이어진 frame 두 번째 갱신: 이전(지난 frame 값)은 그대로다.
        REQUIRE(c.UnHideBone(1));
        REQUIRE(c.RefreshSkinning(11));
        CHECK(SameMatrix(history.Current()[1], reference) &&
              SameMatrix(history.Previous()[1], hidden));
        tick.frameIndex = 12;
        c.OnTick(tick);
        tick.frameIndex = 13;
        c.OnTick(tick);
        CHECK(!c.IsSkinningRefreshPending());
        // renderStatic: 참조 pose(숨김 무시).
        REQUIRE(c.HideBone(1));
        c.SetRenderStatic(true);
        CHECK(c.IsSkinningRefreshPending());
        tick.frameIndex = 14;
        c.OnTick(tick);
        CHECK(SameMatrix(history.Current()[1], reference) &&
              SameMatrix(history.Previous()[1], reference));
        // LOD 바뀜: 배치가 달라 이전 = 현재, morph는 새 LOD target 수.
        REQUIRE(c.SetForcedLodModel(3));
        tick.frameIndex = 15;
        c.OnTick(tick);
        CHECK(c.PredictedLod() == 2 && c.MorphWeights().Size() == 3);
        CHECK(SameMatrix(history.Previous()[1], history.Current()[1]));
        CHECK(c.MaxMorphBlendWeight() == 5.0f);
        // 렌더 몫 없는 메시로 바꾸면 옛 행렬이 남지 않는다.
        REQUIRE(c.ApplyLoadedSkinnedMesh(HeroAsset, poseOnly));
        CHECK(history.Current().IsEmpty() && history.Previous().IsEmpty() &&
              c.MorphWeights().IsEmpty());
    }));
    REQUIRE(settings.Assign("render.morph_target.max_blend_weight", "2.5"));
    CHECK(SkeletalMeshComponent::MaxMorphBlendWeight() == 2.5f);
    REQUIRE(world.Shutdown());
}

// 38.8절 leader pose: 자기 자신·skinned 메시 아님·고리 거부, 이름 본 표(표 밖 본은 참조 local ×
// leader 결과), follower 숨김 무동작·leader 숨김 따르기, 가장 위 leader 연결·follower 옮기기, 같은
// 공유 값은 항등 표, LOD 따르기·무시, follower Tick skinning, bounds 갈래(leader CalcBounds·비균일
// scale·leader 고정 bounds), 끊기 = 자기 참조 pose·숨김, leader 파괴 = follower 끊김.
TEST(SkinnedMesh_LeaderPose) {
    Fixture fixture;
    REQUIRE(fixture.registered);
    SettingsFixture settings(fixture);
    REQUIRE(settings.ready);
    SkinnedAssets assets(fixture);
    REQUIRE(assets.ready);
    rocks::Allocator& allocator = fixture.allocator;
    auto leaderPose = assets.Read(allocator);
    auto lods = assets.ReadWithLods(allocator, 3);
    REQUIRE(leaderPose && lods);
    // follower 메시: arm 참조 (20, 0, 0), arm 아래 cape (0, 0, 5)(leader에 없음), 작은 상자.
    {
        auto borrowed = assets.Write();
        rocks::SkeletalMesh* mesh = borrowed ? Get(borrowed.Value()) : nullptr;
        REQUIRE(mesh != nullptr);
        mesh->bones.referencePose[1] = rocks::Transform(
            rocks::Quatd::Identity(), rocks::Vec3d(20.0, 0.0, 0.0), rocks::Vec3d::One());
        REQUIRE(assets.AddBone(*mesh, "cape", 1, rocks::Vec3d(0.0, 0.0, 5.0)));
        mesh->renderData.box =
            rocks::Box<double>{rocks::Vec3d(-1.0, -1.0, 0.0), rocks::Vec3d(1.0, 1.0, 10.0)};
    }

    auto followerPose = assets.Read(allocator);
    REQUIRE(followerPose);
    rocks::World& world = *fixture.world;
    REQUIRE(world.Initialize());
    const ObjectHandle leader = fixture.AddMesh();
    const ObjectHandle follower = fixture.AddMesh();
    const ObjectHandle middle = fixture.AddMesh();
    const ObjectHandle rider = fixture.AddMesh();
    const ObjectHandle lodLeader = fixture.AddMesh();
    const ObjectHandle lodFollower = fixture.AddMesh();
    REQUIRE(!leader.IsNull() && !follower.IsNull() && !middle.IsNull() && !rider.IsNull() &&
            !lodLeader.IsNull() && !lodFollower.IsNull());
    auto apply = [&](ObjectHandle handle,
                     const rocks::SharedPtr<const rocks::SkinnedMeshShared>& shared) noexcept {
        return world
            .With<SkeletalMeshComponent>(
                handle,
                [&](SkeletalMeshComponent& c) noexcept -> rocks::Result<void> {
                    SoftObjectRef<SkinnedAsset> hero(allocator);
                    if (auto assigned = hero.TryAssign(HeroAsset, {}); !assigned) {
                        return assigned;
                    }

                    if (auto set = c.SetSkinnedAsset(hero); !set) {
                        return set;
                    }

                    return c.ApplyLoadedSkinnedMesh(HeroAsset, shared);
                })
            .IsOk();
    };
    REQUIRE(apply(leader, leaderPose) && apply(follower, followerPose) &&
            apply(middle, leaderPose) && apply(rider, leaderPose) && apply(lodLeader, lods) &&
            apply(lodFollower, lods));
    rocks::SpawnParams params;
    auto actor = world.SpawnActor<EmptyActor>(params);
    REQUIRE(actor);
    // 연결: 거부 셋 뒤 이름 표, 표 밖 cape는 자기 참조 local × leader arm.
    CHECK(world.With<SkeletalMeshComponent>(follower, [&](SkeletalMeshComponent& c) noexcept {
        CHECK(ErrorOf(c.SetLeaderPoseComponent(follower)) == ErrorCode::InvalidArgument);
        CHECK(ErrorOf(c.SetLeaderPoseComponent(actor.Value())) == ErrorCode::InvalidArgument);
        CHECK(c.LeaderPoseComponent().IsNull());
        REQUIRE(c.SetLeaderPoseComponent(leader, false, true));
        CHECK(c.LeaderPoseComponent() == leader && c.FollowerShouldTickPose());
        const rocks::Span<const int32> map = c.LeaderBoneMap();
        REQUIRE(map.Size() == 3);
        CHECK(map[0] == 0 && map[1] == 1 && map[2] == -1);
        auto arm = c.BoneComponentTransform(1);
        auto cape = c.BoneComponentTransform(2);
        REQUIRE(arm && cape);
        CHECK(NearPoint(arm.Value().translation, 10.0, 0.0, 0.0) &&
              NearPoint(cape.Value().translation, 10.0, 0.0, 5.0));
        // follower 숨김은 무동작이다(성공).
        CHECK(c.HideBone(0).IsOk() && !c.IsBoneHidden(0));
    }));
    CHECK(world.With<SkeletalMeshComponent>(leader, [&](SkeletalMeshComponent& c) noexcept {
        REQUIRE(c.FollowerPoseComponents().Size() == 1);
        CHECK(c.FollowerPoseComponents()[0] == follower);
        // 고리: 자기 follower를 따르면 거부, 상태 그대로.
        CHECK(ErrorOf(c.SetLeaderPoseComponent(follower)) == ErrorCode::InvalidArgument);
        CHECK(c.LeaderPoseComponent().IsNull());
        REQUIRE(c.HideBone(1));
    }));
    // leader 숨김: 질의는 표로 묻고, Tick이 옮긴 보이기 상태는 표 밖 cape를 부모 따라 접는다.
    CHECK(world.With<SkeletalMeshComponent>(follower, [&](SkeletalMeshComponent& c) noexcept {
        CHECK(c.IsBoneHidden(1) && !c.IsBoneHidden(2));
        rocks::TickContext tick;
        tick.frameIndex = 1;
        c.OnTick(tick);
        const rocks::Span<const rocks::BoneVisibility> states = c.BoneVisibilityStates();
        REQUIRE(states.Size() == 3);
        CHECK(states[0] == rocks::BoneVisibility::Visible &&
              states[1] == rocks::BoneVisibility::ExplicitlyHidden &&
              states[2] == rocks::BoneVisibility::HiddenByParent);
    }));
    // follower 메시 교체: 본 수가 바뀌면 본 표·보이기 상태도 새 메시 길이다(같은 공유 값은 항등).
    REQUIRE(apply(follower, leaderPose));
    CHECK(world.With<SkeletalMeshComponent>(follower, [&](SkeletalMeshComponent& c) noexcept {
        CHECK(c.LeaderPoseComponent() == leader && c.LeaderBoneMap().Size() == 2 &&
              c.LeaderBoneMap()[1] == 1 && c.BoneVisibilityStates().Size() == 2);
    }));
    REQUIRE(apply(follower, followerPose));
    CHECK(world.With<SkeletalMeshComponent>(follower, [&](SkeletalMeshComponent& c) noexcept {
        CHECK(c.LeaderBoneMap().Size() == 3 && c.LeaderBoneMap()[2] == -1 &&
              c.BoneVisibilityStates().Size() == 3);
        auto cape = c.BoneComponentTransform(2);
        REQUIRE(cape);
        CHECK(NearPoint(cape.Value().translation, 10.0, 0.0, 5.0));
    }));
    // 가장 위 leader: rider → middle, 그 뒤 middle → follower(leader를 따름)면 둘 다 leader로 간다.
    REQUIRE(world.With<SkeletalMeshComponent>(rider, [&](SkeletalMeshComponent& c) noexcept {
        return c.SetLeaderPoseComponent(middle);
    }));
    REQUIRE(world.With<SkeletalMeshComponent>(middle, [&](SkeletalMeshComponent& c) noexcept {
        return c.SetLeaderPoseComponent(follower);
    }));
    CHECK(world.With<SkeletalMeshComponent>(middle, [&](SkeletalMeshComponent& c) noexcept {
        CHECK(c.LeaderPoseComponent() == leader && c.FollowerPoseComponents().IsEmpty());
    }));
    CHECK(world.With<SkeletalMeshComponent>(rider, [&](SkeletalMeshComponent& c) noexcept {
        CHECK(c.LeaderPoseComponent() == leader && !c.FollowerShouldTickPose());
        const rocks::Span<const int32> map = c.LeaderBoneMap();
        REQUIRE(map.Size() == 2);
        CHECK(map[0] == 0 && map[1] == 1);
    }));
    CHECK(world.With<SkeletalMeshComponent>(leader, [&](SkeletalMeshComponent& c) noexcept {
        CHECK(c.FollowerPoseComponents().Size() == 3);
    }));
    // bounds 갈래: 기본은 자기 메시, useBoundsFromLeaderPoseComponent면 leader CalcBounds(자기
    // 변환), 비균일 scale이면 자기 메시, leader 고정 bounds면 leader 메시.
    const rocks::Transform placed(rocks::Quatd::Identity(), rocks::Vec3d(100.0, 0.0, 0.0),
                                  rocks::Vec3d::One());
    const rocks::Transform stretched(rocks::Quatd::Identity(), rocks::Vec3d(100.0, 0.0, 0.0),
                                     rocks::Vec3d(1.0, 2.0, 1.0));
    auto boundsOf = [&](ObjectHandle handle, const rocks::Transform& transform) noexcept {
        auto bounds = world.With<SkeletalMeshComponent>(
            handle, [&](SkeletalMeshComponent& c) noexcept { return c.CalcBounds(transform); });
        return bounds ? bounds.Value() : rocks::ComponentBounds{};
    };
    CHECK(NearPoint(boundsOf(follower, placed).boxExtent, 1.0, 1.0, 5.0));
    REQUIRE(world.With<SkeletalMeshComponent>(follower, [](SkeletalMeshComponent& c) noexcept {
        c.SetUseBoundsFromLeaderPoseComponent(true);
    }));
    const rocks::ComponentBounds fromLeader = boundsOf(follower, placed);
    CHECK(NearPoint(fromLeader.origin, 100.0, 0.0, 50.0) &&
          NearPoint(fromLeader.boxExtent, 10.0, 20.0, 50.0) &&
          Near(fromLeader.sphereRadius, boundsOf(leader, placed).sphereRadius));
    CHECK(NearPoint(boundsOf(follower, stretched).boxExtent, 1.0, 2.0, 5.0));
    REQUIRE(world.With<SkeletalMeshComponent>(follower, [](SkeletalMeshComponent& c) noexcept {
        c.SetUseBoundsFromLeaderPoseComponent(false);
    }));
    REQUIRE(world.With<SkeletalMeshComponent>(leader, [](SkeletalMeshComponent& c) noexcept {
        c.SetComponentUseFixedSkeletonBounds(true);
    }));
    CHECK(NearPoint(boundsOf(follower, stretched).boxExtent, 10.0, 40.0, 50.0));
    // LOD: 같은 공유 값은 항등 표, leader가 고른 값을 follower가 따르고 따로 고르지 않는다,
    // ignoreLeaderPoseComponentLod면 자기 값, follower Tick은 매번 skinning을 쓴다.
    REQUIRE(world.With<SkeletalMeshComponent>(lodFollower, [&](SkeletalMeshComponent& c) noexcept {
        return c.SetLeaderPoseComponent(lodLeader);
    }));
    CHECK(world.With<SkeletalMeshComponent>(lodLeader, [&](SkeletalMeshComponent& c) noexcept {
        REQUIRE(c.SetForcedLodModel(3));
        CHECK(c.UpdateLodStatus() && c.PredictedLod() == 2);
    }));
    CHECK(world.With<SkeletalMeshComponent>(lodFollower, [&](SkeletalMeshComponent& c) noexcept {
        CHECK(c.PredictedLod() == 2 && !c.UpdateLodStatus());
        c.SetIgnoreLeaderPoseComponentLod(true);
        c.SetDesiredLodFromRender(1);
        CHECK(c.UpdateLodStatus() && c.PredictedLod() == 1);
        rocks::TickContext tick;
        tick.frameIndex = 5;
        c.OnTick(tick);
        CHECK(!c.IsSkinningRefreshPending() && c.SkinningHistory().Current().Size() == 2);
    }));
    CHECK(world.With<SkeletalMeshComponent>(
        lodLeader, [&](SkeletalMeshComponent& c) noexcept { (void)c.UpdateLodStatus(); }));
    CHECK(world.With<SkeletalMeshComponent>(
        lodFollower, [&](SkeletalMeshComponent& c) noexcept { CHECK(c.PredictedLod() == 1); }));
    // 끊기: 자기 참조 pose와 자기 숨김(follower 때 HideBone은 무동작이었다)으로 돌아간다.
    CHECK(world.With<SkeletalMeshComponent>(follower, [&](SkeletalMeshComponent& c) noexcept {
        REQUIRE(c.SetLeaderPoseComponent(ObjectHandle{}));
        auto arm = c.BoneComponentTransform(1);
        REQUIRE(arm);
        CHECK(NearPoint(arm.Value().translation, 20.0, 0.0, 0.0) && c.LeaderBoneMap().IsEmpty());
        for (const rocks::BoneVisibility state : c.BoneVisibilityStates()) {
            CHECK(state == rocks::BoneVisibility::Visible);
        }
    }));
    CHECK(world.With<SkeletalMeshComponent>(leader, [&](SkeletalMeshComponent& c) noexcept {
        CHECK(c.FollowerPoseComponents().Size() == 2);
    }));
    // leader 파괴: 해제가 follower 연결을 끊는다.
    REQUIRE(world.DestroyComponent(leader));
    REQUIRE(world.Tick(1.0 / 60.0));
    const ObjectHandle detached[] = {middle, rider};
    for (const ObjectHandle handle : detached) {
        CHECK(world.With<SkeletalMeshComponent>(handle, [](SkeletalMeshComponent& c) noexcept {
            CHECK(c.LeaderPoseComponent().IsNull() && c.LeaderBoneMap().IsEmpty());
        }));
    }

    REQUIRE(world.Shutdown());
}

// 38.9절 CM7d: UE 생성자·헤더·FSingleAnimationPlayData 기본값, setter 검증(비유한·음수 배율), bool·
// 열거형 setter 짝.
TEST(SkeletalMesh_DefaultsAndSetters) {
    Fixture fixture;
    REQUIRE(fixture.registered);
    rocks::World& world = *fixture.world;
    REQUIRE(world.Initialize());
    const ObjectHandle mesh = fixture.AddMesh();
    REQUIRE(!mesh.IsNull());
    rocks::Allocator& allocator = fixture.allocator;
    CHECK(world.With<SkeletalMeshComponent>(mesh, [&](SkeletalMeshComponent& c) noexcept {
        CHECK(c.AnimationMode() == rocks::AnimationMode::AnimationBlueprint &&
              c.AnimationToPlay().IsNull() && c.InitialLooping() && c.InitialPlaying());
        CHECK(c.InitialPosition() == 0.0f && c.InitialPlayRate() == 1.0f &&
              c.GlobalAnimRateScale() == 1.0f);
        CHECK(!c.PausesAnims() && c.EnablesAnimation() && !c.UsesRefPoseOnInitAnim() &&
              c.AllowsAnimCurveEvaluation() && !c.PropagatesCurvesToFollowers() &&
              !c.SuppressesNotifyEventDispatch() && !c.SkipsSkeletonUpdate() && !c.ForcesRefPose());
        CHECK(c.KinematicBonesUpdateType() ==
                  rocks::KinematicBonesUpdateToPhysics::SkipSimulatingBones &&
              c.PhysicsTransformUpdateMode() ==
                  rocks::PhysicsTransformUpdateMode::SimulationUpdatesComponentTransform);
        CHECK(c.UpdatesOverlapsOnAnimationFinalize() && c.EnablesPhysicsOnDedicatedServer() &&
              !c.UpdatesMeshWhenKinematic() && !c.UpdatesJointsFromAnimation() &&
              !c.DisablesRigidBodyAnimNode() && !c.DisablesAnimDynamicsAnimNode() &&
              !c.DefersKinematicBoneUpdate() && !c.EnablesPerPolyCollision() &&
              !c.SkipsKinematicUpdateWhenInterpolating() &&
              !c.SkipsBoundsUpdateWhenInterpolating());
        CHECK(c.NumMorphTargetOverrides() == 0 && !c.GeneratesOverlapEvents());

        const float nan = NAN;
        const float infinity = INFINITY;
        CHECK(ErrorOf(c.SetInitialPosition(nan)) == ErrorCode::InvalidArgument);
        CHECK(c.SetInitialPosition(-1.5f) && c.InitialPosition() == -1.5f);
        CHECK(ErrorOf(c.SetInitialPlayRate(infinity)) == ErrorCode::InvalidArgument);
        CHECK(c.SetInitialPlayRate(-1.0f) && c.InitialPlayRate() == -1.0f);
        CHECK(ErrorOf(c.SetGlobalAnimRateScale(-0.5f)) == ErrorCode::InvalidArgument);
        CHECK(ErrorOf(c.SetGlobalAnimRateScale(nan)) == ErrorCode::InvalidArgument);
        CHECK(c.SetGlobalAnimRateScale(0.0f) && c.GlobalAnimRateScale() == 0.0f);
        SoftObjectRef<rocks::AnimationAsset> broken(allocator);
        REQUIRE(broken.objectPath.TryAssign("Walk"));
        CHECK(ErrorOf(c.SetAnimationToPlay(broken)) == ErrorCode::InvalidArgument);
        SoftObjectRef<rocks::AnimationAsset> walk(allocator);
        REQUIRE(walk.TryAssign(OtherAsset, {}));
        CHECK(c.SetAnimationToPlay(walk) && c.AnimationToPlay().asset == OtherAsset);
        CHECK(c.SetAnimationToPlay(walk));

        c.SetAnimationMode(rocks::AnimationMode::AnimationCustomMode);
        c.SetInitialLooping(false);
        c.SetInitialPlaying(false);
        c.SetPauseAnims(true);
        c.SetEnableAnimation(false);
        c.SetUseRefPoseOnInitAnim(true);
        c.SetAllowAnimCurveEvaluation(false);
        c.SetPropagateCurvesToFollowers(true);
        c.SetSuppressNotifyEventDispatch(true);
        c.SetNoSkeletonUpdate(true);
        c.SetForceRefPose(true);
        CHECK(c.AnimationMode() == rocks::AnimationMode::AnimationCustomMode &&
              !c.InitialLooping() && !c.InitialPlaying() && c.PausesAnims() &&
              !c.EnablesAnimation() && c.UsesRefPoseOnInitAnim() &&
              !c.AllowsAnimCurveEvaluation() && c.PropagatesCurvesToFollowers() &&
              c.SuppressesNotifyEventDispatch() && c.SkipsSkeletonUpdate() && c.ForcesRefPose());
        c.SetKinematicBonesUpdateType(rocks::KinematicBonesUpdateToPhysics::SkipAllBones);
        c.SetPhysicsTransformUpdateMode(
            rocks::PhysicsTransformUpdateMode::ComponentTransformIsKinematic);
        c.SetUpdateOverlapsOnAnimationFinalize(false);
        c.SetEnablePhysicsOnDedicatedServer(false);
        c.SetUpdateMeshWhenKinematic(true);
        c.SetUpdateJointsFromAnimation(true);
        c.SetDisableRigidBodyAnimNode(true);
        c.SetDisableAnimDynamicsAnimNode(true);
        c.SetDeferKinematicBoneUpdate(true);
        c.SetEnablePerPolyCollision(true);
        c.SetSkipKinematicUpdateWhenInterpolating(true);
        c.SetSkipBoundsUpdateWhenInterpolating(true);
        CHECK(c.KinematicBonesUpdateType() == rocks::KinematicBonesUpdateToPhysics::SkipAllBones &&
              c.PhysicsTransformUpdateMode() ==
                  rocks::PhysicsTransformUpdateMode::ComponentTransformIsKinematic);
        CHECK(!c.UpdatesOverlapsOnAnimationFinalize() && !c.EnablesPhysicsOnDedicatedServer() &&
              c.UpdatesMeshWhenKinematic() && c.UpdatesJointsFromAnimation() &&
              c.DisablesRigidBodyAnimNode() && c.DisablesAnimDynamicsAnimNode() &&
              c.DefersKinematicBoneUpdate() && c.EnablesPerPolyCollision() &&
              c.SkipsKinematicUpdateWhenInterpolating() && c.SkipsBoundsUpdateWhenInterpolating());
    }));
    REQUIRE(world.Shutdown());
}

// 38.9절 morph override: 넣기·바꾸기·0 빼기·removeZeroWeight 거짓이면 0 유지·None·비유한 거부,
// 적용(예측 LOD target 이름·없는 이름 무시·상한 clamp·하한 0·disableMorphTarget), LOD 바뀜 이름
// 옮기기(38.7절), Tick 적용, follower는 leader override 뒤 자기 override, Clear.
TEST(SkeletalMesh_MorphOverrides) {
    Fixture fixture;
    REQUIRE(fixture.registered);
    SettingsFixture settings(fixture);
    REQUIRE(settings.ready);
    SkinnedAssets assets(fixture);
    REQUIRE(assets.ready);
    rocks::Allocator& allocator = fixture.allocator;
    auto lods = assets.ReadWithLods(allocator, 3);
    REQUIRE(lods);
    const rocks::Name m0 = assets.Intern("m0");
    const rocks::Name m1 = assets.Intern("m1");
    const rocks::Name m2 = assets.Intern("m2");
    const rocks::Name missing = assets.Intern("Frown");
    rocks::World& world = *fixture.world;
    REQUIRE(world.Initialize());
    const ObjectHandle leader = fixture.AddMesh();
    const ObjectHandle follower = fixture.AddMesh();
    REQUIRE(!leader.IsNull() && !follower.IsNull());
    auto apply = [&](ObjectHandle handle) noexcept {
        return world
            .With<SkeletalMeshComponent>(
                handle,
                [&](SkeletalMeshComponent& c) noexcept -> rocks::Result<void> {
                    SoftObjectRef<SkinnedAsset> hero(allocator);
                    if (auto assigned = hero.TryAssign(HeroAsset, {}); !assigned) {
                        return assigned;
                    }

                    if (auto set = c.SetSkinnedAsset(hero); !set) {
                        return set;
                    }

                    return c.ApplyLoadedSkinnedMesh(HeroAsset, lods);
                })
            .IsOk();
    };
    REQUIRE(apply(leader) && apply(follower));
    CHECK(world.With<SkeletalMeshComponent>(leader, [&](SkeletalMeshComponent& c) noexcept {
        CHECK(ErrorOf(c.SetMorphTarget(rocks::Name{}, 1.0f)) == ErrorCode::InvalidArgument);
        CHECK(ErrorOf(c.SetMorphTarget(m0, NAN)) == ErrorCode::InvalidArgument);
        REQUIRE(c.SetMorphTarget(m0, 7.0f) && c.SetMorphTarget(m1, 0.25f) &&
                c.SetMorphTarget(missing, 1.0f));
        REQUIRE(c.SetMorphTarget(m1, 0.5f));
        CHECK(c.NumMorphTargetOverrides() == 3 && c.MorphTarget(m1) == 0.5f &&
              c.MorphTarget(m2) == 0.0f);
        // 0에 가까우면 뺀다, removeZeroWeight 거짓이면 0으로 남긴다.
        REQUIRE(c.SetMorphTarget(m1, 0.000001f));
        CHECK(c.NumMorphTargetOverrides() == 2);
        REQUIRE(c.SetMorphTarget(m1, 0.0f, false));
        CHECK(c.NumMorphTargetOverrides() == 3 && c.MorphTarget(m1) == 0.0f);
        REQUIRE(c.SetMorphTarget(m1, 0.5f));
        // 적용: 예측 LOD 1(메시 최소)은 m0·m1, 상한 5로 자른다, Frown은 target이 없다.
        CHECK(c.PredictedLod() == 1 && c.MorphWeights().Size() == 2);
        c.RefreshMorphTargets();
        CHECK(c.MorphWeights()[0] == 5.0f && c.MorphWeights()[1] == 0.5f);
        // LOD 바뀜: 같은 이름 값을 옮기고 새 target m2는 0이다.
        REQUIRE(c.SetForcedLodModel(3));
        CHECK(c.UpdateLodStatus() && c.MorphWeights().Size() == 3);
        CHECK(c.MorphWeights()[0] == 5.0f && c.MorphWeights()[1] == 0.5f &&
              c.MorphWeights()[2] == 0.0f);
        // 하한 이하는 0이다(removeZeroWeight 거짓으로 남긴 아주 작은 값).
        REQUIRE(c.SetMorphTarget(m2, 1.0e-9f, false));
        c.RefreshMorphTargets();
        CHECK(c.MorphWeights()[2] == 0.0f);
    }));
    // 상한 CVar와 Tick 적용.
    REQUIRE(settings.Assign("render.morph_target.max_blend_weight", "2.5"));
    CHECK(world.With<SkeletalMeshComponent>(leader, [&](SkeletalMeshComponent& c) noexcept {
        REQUIRE(c.SetMorphTarget(m2, 1.0f));
        rocks::TickContext tick;
        tick.frameIndex = 3;
        c.OnTick(tick);
        CHECK(c.MorphWeights()[0] == 2.5f && c.MorphWeights()[2] == 1.0f);
        c.SetDisableMorphTarget(true);
        c.RefreshMorphTargets();
        CHECK(c.MorphWeights()[0] == 0.0f && c.MorphWeights()[1] == 0.0f);
        c.SetDisableMorphTarget(false);
    }));
    // follower: leader override(m0 2.5·m1 0.5·m2 1) 뒤 자기 override(m2 0.25).
    CHECK(world.With<SkeletalMeshComponent>(follower, [&](SkeletalMeshComponent& c) noexcept {
        REQUIRE(c.SetLeaderPoseComponent(leader));
        REQUIRE(c.SetMorphTarget(m2, 0.25f));
        CHECK(c.PredictedLod() == 2);
        c.RefreshMorphTargets();
        REQUIRE(c.MorphWeights().Size() == 3);
        CHECK(c.MorphWeights()[0] == 2.5f && c.MorphWeights()[1] == 0.5f &&
              c.MorphWeights()[2] == 0.25f);
    }));
    CHECK(world.With<SkeletalMeshComponent>(leader, [&](SkeletalMeshComponent& c) noexcept {
        c.ClearMorphTargets();
        c.RefreshMorphTargets();
        CHECK(c.NumMorphTargetOverrides() == 0 && c.MorphWeights()[0] == 0.0f);
    }));
    REQUIRE(world.Shutdown());
}

// 38.9절 SkeletalMeshActor: 선언 root·profile "PhysicsActor"·pose Tick AlwaysTickPose·
// shouldDoAnimNotifies 기본 참.
// 단일 클립 로드·binding 시험이다(38.10절 CM7e1 — 38.14절 5): 단일 노드 시작·끝 조건, 사본 넣기
// 대조, 메시·클립 어느 쪽이 바뀌어도 binding 다시 만들기, 스켈레톤 불일치·id 없음·가산 거부.
TEST(SkeletalMesh_SingleNodeClipBinding) {
    Fixture fixture;
    REQUIRE(fixture.registered);
    SettingsFixture settings(fixture);
    REQUIRE(settings.ready);
    SkinnedAssets assets(fixture);
    REQUIRE(assets.ready);
    rocks::Allocator& allocator = fixture.allocator;
    auto mesh = assets.ReadWithLods(allocator, 1, 0, SkeletonAsset);
    auto otherMesh = assets.ReadWithLods(allocator, 1, 0, OtherSkeletonAsset);
    auto clip = MakeClip(allocator, assets.skeleton, SkeletonAsset);
    auto additive = MakeClip(allocator, assets.skeleton, SkeletonAsset, true);
    auto unnamed = MakeClip(allocator, assets.skeleton, rocks::AssetId{});
    REQUIRE(mesh && otherMesh && clip && additive && unnamed);
    rocks::World& world = *fixture.world;
    REQUIRE(world.Initialize());
    const ObjectHandle handle = fixture.AddMesh();
    REQUIRE(!handle.IsNull());
    CHECK(world.With<SkeletalMeshComponent>(handle, [&](SkeletalMeshComponent& c) noexcept {
        REQUIRE(c.IsRegistered());
        // 애니메이션 그래프 모드(기본)는 단일 노드가 아니다.
        CHECK(!c.IsSingleNodeActive() && c.CurrentClip().IsNull());
        SoftObjectRef<rocks::AnimationAsset> animation(allocator);
        REQUIRE(animation.TryAssign(ClipAsset, {}));
        REQUIRE(c.SetAnimationToPlay(animation));
        CHECK(ErrorOf(c.ApplyLoadedClip(ClipAsset, clip)) == ErrorCode::InvalidArgument);
        c.SetAnimationMode(rocks::AnimationMode::AnimationSingleNode);
        CHECK(c.IsSingleNodeActive() && c.CurrentClip().asset == ClipAsset);
        // loader 없는 World는 대기하지 않는다(Warning).
        CHECK(!c.IsClipLoadPending() && c.IsReadyToStart());
        // 요청 참조 불일치·null 사본 거부.
        CHECK(ErrorOf(c.ApplyLoadedClip(OtherClipAsset, clip)) == ErrorCode::InvalidArgument);
        CHECK(ErrorOf(c.ApplyLoadedClip(ClipAsset, {})) == ErrorCode::InvalidArgument);
        CHECK(c.LoadedClip() == nullptr);
        // 메시가 없으면 binding이 없고, 메시가 붙으면 만든다.
        REQUIRE(c.ApplyLoadedClip(ClipAsset, clip));
        CHECK(c.LoadedClip() == clip.Get() && !c.HasClipBinding());
        SoftObjectRef<SkinnedAsset> hero(allocator);
        REQUIRE(hero.TryAssign(HeroAsset, {}));
        REQUIRE(c.SetSkinnedAsset(hero));
        // 메시 참조가 바뀌면 단일 노드가 다시 시작해 클립 사본을 놓는다(UE InitAnim(true)).
        CHECK(c.LoadedClip() == nullptr && c.CurrentClip().asset == ClipAsset);
        REQUIRE(c.ApplyLoadedClip(ClipAsset, clip));
        REQUIRE(c.ApplyLoadedSkinnedMesh(HeroAsset, mesh));
        CHECK(c.HasClipBinding());
        // 다른 스켈레톤 메시·id 없는 클립·가산 클립은 binding이 없다(Warning — ERD110).
        REQUIRE(c.ApplyLoadedSkinnedMesh(HeroAsset, otherMesh));
        CHECK(!c.HasClipBinding());
        REQUIRE(c.ApplyLoadedSkinnedMesh(HeroAsset, mesh));
        CHECK(c.HasClipBinding());
        REQUIRE(c.ApplyLoadedClip(ClipAsset, unnamed));
        CHECK(!c.HasClipBinding());
        REQUIRE(c.ApplyLoadedClip(ClipAsset, additive));
        CHECK(!c.HasClipBinding());
        REQUIRE(c.ApplyLoadedClip(ClipAsset, clip));
        CHECK(c.HasClipBinding());
        // 메시 사본을 놓으면 binding이 없고 클립 사본은 남는다.
        c.ClearLoadedSkinnedMesh();
        CHECK(!c.HasClipBinding() && c.LoadedClip() == clip.Get());
        REQUIRE(c.ApplyLoadedSkinnedMesh(HeroAsset, mesh));
        CHECK(c.HasClipBinding());
        // 저장 필드를 바꿔도 지금 클립은 그대로다(UE AnimationData와 instance가 따로다).
        SoftObjectRef<rocks::AnimationAsset> other(allocator);
        REQUIRE(other.TryAssign(OtherClipAsset, {}));
        REQUIRE(c.SetAnimationToPlay(other));
        CHECK(c.CurrentClip().asset == ClipAsset && c.HasClipBinding());
        // 애니메이션을 꺼도 단일 노드 상태는 남는다(UE SetEnableAnimation은 표지만). 끈 동안
        // 모드는 바꾸지 않는다(UE SetAnimationMode Warning).
        c.SetEnableAnimation(false);
        CHECK(c.IsSingleNodeActive() && c.LoadedClip() == clip.Get() && c.HasClipBinding() &&
              c.CurrentClip().asset == ClipAsset);
        c.SetAnimationMode(rocks::AnimationMode::AnimationCustomMode);
        CHECK(c.AnimationMode() == rocks::AnimationMode::AnimationSingleNode);
        c.SetEnableAnimation(true);
        CHECK(c.IsSingleNodeActive() && c.CurrentClip().asset == ClipAsset && c.HasClipBinding());
        // 메시 참조가 바뀌면 override를 비우고 저장 값(지금은 OtherClipAsset)으로 다시 시작한다(UE
        // SetSkeletalMesh — ClearMorphTargets·InitAnim(true)).
        REQUIRE(c.SetMorphTarget(assets.Intern("m0"), 1.0f));
        SoftObjectRef<SkinnedAsset> villain(allocator);
        REQUIRE(villain.TryAssign(VillainAsset, {}));
        REQUIRE(c.SetSkinnedAsset(villain));
        CHECK(c.NumMorphTargetOverrides() == 0 && c.IsSingleNodeActive() &&
              c.CurrentClip().asset == OtherClipAsset && c.LoadedClip() == nullptr &&
              !c.HasClipBinding());
        // 같은 참조를 다시 넣으면 무동작이다.
        REQUIRE(c.ApplyLoadedClip(OtherClipAsset, clip));
        REQUIRE(c.SetSkinnedAsset(villain));
        CHECK(c.LoadedClip() == clip.Get());
        // 모드를 바꾸면 끝난다.
        c.SetAnimationMode(rocks::AnimationMode::AnimationCustomMode);
        CHECK(!c.IsSingleNodeActive() && c.LoadedClip() == nullptr && !c.HasClipBinding() &&
              c.CurrentClip().IsNull());
    }));
}

// 단일 클립 재생 시험이다(38.10절 CM7e2 — 38.14절 6): 저장 값 시작, 시간 진행(rate·RateScale·
// 전역 배율·loop 감기·끝 정지·역재생), 일시정지·뼈대 갱신 건너뜀·끈 애니메이션, 위치 자르기, pose
// (평가·참조 pose·forceRefPose), 커브 → morph(override가 덮음), API 조건, SetAnimation·
// PlayAnimation·OverrideAnimationData.
TEST(SkeletalMesh_SingleNodePlayback) {
    Fixture fixture;
    REQUIRE(fixture.registered);
    SettingsFixture settings(fixture);
    REQUIRE(settings.ready);
    SkinnedAssets assets(fixture);
    REQUIRE(assets.ready);
    rocks::Allocator& allocator = fixture.allocator;
    const rocks::Name m0 = assets.Intern("m0");
    auto mesh = assets.ReadWithLods(allocator, 1, 0, SkeletonAsset);
    auto clip = MakeAnimatedClip(allocator, assets.skeleton, m0);
    REQUIRE(mesh && clip);
    rocks::World& world = *fixture.world;
    REQUIRE(world.Initialize());
    const ObjectHandle handle = fixture.AddMesh();
    REQUIRE(!handle.IsNull());
    auto with = [&](auto&& body) noexcept {
        return world.With<SkeletalMeshComponent>(handle, body).IsOk();
    };
    // 시험 World는 컴포넌트 Tick을 돌리지 않으므로 OnTick을 직접 부른다(다른 시험과 같다).
    uint64 frame = 0;
    auto tick = [&](double deltaSeconds) noexcept {
        return with([&](SkeletalMeshComponent& c) noexcept {
            rocks::TickContext context;
            context.deltaSeconds = deltaSeconds;
            context.frameIndex = ++frame;
            c.OnTick(context);
        });
    };
    auto armX = [](const SkeletalMeshComponent& c) noexcept {
        auto bone = c.BoneComponentTransform(1);
        return bone ? bone.Value().translation.x : -1.0;
    };
    SoftObjectRef<rocks::AnimationAsset> animation(allocator);
    REQUIRE(animation.TryAssign(ClipAsset, {}));
    CHECK(with([&](SkeletalMeshComponent& c) noexcept {
        // 단일 노드가 아니면 API는 Warning 뒤 무동작, 질의는 0·거짓이다.
        c.Play(true);
        CHECK(!c.IsPlaying() && !c.IsLooping() && c.Position() == 0.0f && c.PlayRate() == 0.0f);
        CHECK(ErrorOf(c.SetPosition(NAN)) == ErrorCode::InvalidArgument);
        CHECK(ErrorOf(c.SetPlayRate(INFINITY)) == ErrorCode::InvalidArgument);
        // 저장 값: 위치 0.5, rate 2, loop 아님, 재생.
        REQUIRE(c.SetAnimationToPlay(animation) && c.SetInitialPosition(0.5f) &&
                c.SetInitialPlayRate(2.0f));
        c.SetInitialLooping(false);
        c.SetAnimationMode(rocks::AnimationMode::AnimationSingleNode);
        CHECK(c.IsPlaying() && !c.IsLooping() && c.Position() == 0.5f && c.PlayRate() == 2.0f);
        SoftObjectRef<SkinnedAsset> hero(allocator);
        REQUIRE(hero.TryAssign(HeroAsset, {}));
        REQUIRE(c.SetSkinnedAsset(hero) && c.ApplyLoadedSkinnedMesh(HeroAsset, mesh) &&
                c.ApplyLoadedClip(ClipAsset, clip) && c.HasClipBinding());
        // binding이 생기면 바로 진행 0으로 평가한다(UE InitAnim — 0.5초 → x = 10 + 15).
        CHECK(Near(armX(c), 25.0));
    }));
    // 0.1초 × rate 2 = 0.7초 → arm x = 10 + 21.
    REQUIRE(tick(0.1));
    CHECK(with([&](SkeletalMeshComponent& c) noexcept {
        CHECK(fabs(c.Position() - 0.7f) < 1e-5f && Near(armX(c), 31.0));
        // 커브 m0 = 0.75가 morph 가중치가 되고, override가 그 위를 덮는다.
        CHECK(c.MorphWeights().Size() == 1 && fabs(c.MorphWeights()[0] - 0.75f) < 1e-6f);
        REQUIRE(c.SetMorphTarget(m0, 0.25f));
    }));
    // 0.2초 × 2 = 0.4 → 1.1은 길이 1로 잘린다(loop 아님). 멈춤은 다음 프레임이다(UE는 진행 전
    // 시간으로 끝을 본다).
    REQUIRE(tick(0.2));
    CHECK(with([&](SkeletalMeshComponent& c) noexcept {
        CHECK(c.Position() == 1.0f && c.IsPlaying() && Near(armX(c), 40.0));
        CHECK(fabs(c.MorphWeights()[0] - 0.25f) < 1e-6f);
    }));
    REQUIRE(tick(0.1));
    CHECK(with([&](SkeletalMeshComponent& c) noexcept {
        CHECK(c.Position() == 1.0f && !c.IsPlaying());
        c.ClearMorphTargets();
        // 위치는 [0, 길이]로 자른다.
        REQUIRE(c.SetPosition(5.0f));
        CHECK(c.Position() == 1.0f);
        REQUIRE(c.SetPosition(-1.0f));
        CHECK(c.Position() == 0.0f);
        // 역재생 loop: 0 − 0.25 → 0.75로 감는다.
        c.Play(true);
        REQUIRE(c.SetPlayRate(-1.0f));
        CHECK(c.IsPlaying() && c.IsLooping() && c.PlayRate() == -1.0f);
    }));
    REQUIRE(tick(0.25));
    CHECK(with([&](SkeletalMeshComponent& c) noexcept {
        CHECK(fabs(c.Position() - 0.75f) < 1e-5f && Near(armX(c), 32.5));
        // 전역 배율 2: 0.1 × 2 × −1 = −0.2.
        REQUIRE(c.SetGlobalAnimRateScale(2.0f));
    }));
    REQUIRE(tick(0.1));
    CHECK(with([&](SkeletalMeshComponent& c) noexcept {
        CHECK(fabs(c.Position() - 0.55f) < 1e-5f);
        // 일시정지·뼈대 갱신 건너뜀·끈 애니메이션은 진행하지 않는다.
        c.SetPauseAnims(true);
    }));
    REQUIRE(tick(0.1));
    CHECK(with([&](SkeletalMeshComponent& c) noexcept {
        CHECK(fabs(c.Position() - 0.55f) < 1e-5f);
        // 일시정지 중에도 지금 시간으로 평가한다(위치를 옮기면 pose가 따른다).
        REQUIRE(c.SetPosition(0.25f));
    }));
    REQUIRE(tick(0.1));
    CHECK(with([&](SkeletalMeshComponent& c) noexcept {
        CHECK(c.Position() == 0.25f && Near(armX(c), 17.5));
        REQUIRE(c.SetPosition(0.55f));
        c.SetPauseAnims(false);
        c.SetNoSkeletonUpdate(true);
    }));
    REQUIRE(tick(0.1));
    CHECK(with([&](SkeletalMeshComponent& c) noexcept {
        CHECK(fabs(c.Position() - 0.55f) < 1e-5f);
        c.SetNoSkeletonUpdate(false);
        c.SetEnableAnimation(false);
        // 끈 동안 API는 무동작이다.
        c.Stop();
        CHECK(c.IsPlaying());
    }));
    REQUIRE(tick(0.1));
    CHECK(with([&](SkeletalMeshComponent& c) noexcept {
        CHECK(fabs(c.Position() - 0.55f) < 1e-5f && c.IsPlaying());
        c.SetEnableAnimation(true);
        // 멈추면 시간은 그대로이고 pose는 평가한다.
        c.Stop();
        REQUIRE(c.SetPosition(0.5f));
    }));
    REQUIRE(tick(0.1));
    CHECK(with([&](SkeletalMeshComponent& c) noexcept {
        CHECK(c.Position() == 0.5f && !c.IsPlaying() && Near(armX(c), 25.0));
        // forceRefPose는 참조 pose다(커브도 비운다).
        c.SetForceRefPose(true);
    }));
    REQUIRE(tick(0.1));
    CHECK(with([&](SkeletalMeshComponent& c) noexcept {
        CHECK(Near(armX(c), 10.0) && c.MorphWeights()[0] == 0.0f);
        c.SetForceRefPose(false);
        // SetAnimation: 위치 0·rate 1·loop 거짓·멈춤, 다른 클립이면 사본을 놓는다(참조 pose).
        c.Play(true);
        REQUIRE(c.SetAnimation(animation));
        CHECK(c.Position() == 0.0f && c.PlayRate() == 1.0f && !c.IsLooping() && !c.IsPlaying() &&
              c.LoadedClip() == clip.Get());
        SoftObjectRef<rocks::AnimationAsset> other(allocator);
        REQUIRE(other.TryAssign(OtherClipAsset, {}));
        REQUIRE(c.SetAnimation(other));
        CHECK(c.CurrentClip().asset == OtherClipAsset && c.LoadedClip() == nullptr &&
              !c.HasClipBinding());
    }));
    REQUIRE(tick(0.1));
    CHECK(with([&](SkeletalMeshComponent& c) noexcept {
        CHECK(Near(armX(c), 10.0) && c.Position() == 0.0f);
        // PlayAnimation은 다른 모드에서도 단일 노드로 바꾸고 재생한다.
        c.SetAnimationMode(rocks::AnimationMode::AnimationCustomMode);
        REQUIRE(c.PlayAnimation(animation, true));
        CHECK(c.IsSingleNodeActive() && c.IsPlaying() && c.IsLooping() &&
              c.CurrentClip().asset == ClipAsset);
        REQUIRE(c.ApplyLoadedClip(ClipAsset, clip));
        // OverrideAnimationData: 이미 단일 노드면 저장 필드만 바뀌고 실행 상태는 그대로다(UE).
        CHECK(ErrorOf(c.OverrideAnimationData(animation, true, true, NAN)) ==
              ErrorCode::InvalidArgument);
        REQUIRE(c.OverrideAnimationData(animation, false, false, 0.25f, 3.0f));
        CHECK(!c.InitialLooping() && !c.InitialPlaying() && c.InitialPosition() == 0.25f &&
              c.InitialPlayRate() == 3.0f && c.IsPlaying() && c.PlayRate() == 1.0f);
        // 진행 0으로 평가했다(위치 0 → 참조 위치와 같은 x = 10).
        CHECK(Near(armX(c), 10.0));
        // 다른 모드에서 OverrideAnimationData는 저장 값으로 시작한다.
        c.SetAnimationMode(rocks::AnimationMode::AnimationCustomMode);
        REQUIRE(c.OverrideAnimationData(animation, true, true, 0.25f, 3.0f));
        CHECK(c.IsSingleNodeActive() && c.Position() == 0.25f && c.PlayRate() == 3.0f &&
              c.IsLooping() && c.IsPlaying());
    }));
}

// 단일 클립 LOD 전환·끈 애니메이션 메시 교체 시험이다(38.10절 CM7e2 — 리뷰 반영): 평가 목록에서
// 빠진 소켓 본은 기준 local로 돌아가고, 애니메이션이 꺼진 동안 메시 참조가 바뀌면 지금 클립·시간을
// 유지한다(UE InitAnim은 bEnableAnimation일 때만).
TEST(SkeletalMesh_SingleNodeLodSwitch) {
    Fixture fixture;
    REQUIRE(fixture.registered);
    SettingsFixture settings(fixture);
    REQUIRE(settings.ready);
    SkinnedAssets assets(fixture);
    REQUIRE(assets.ready);
    {
        // grip(arm)을 늘 애니메이션하지 않는 소켓으로 둔다(component 목록에만 남는다).
        auto borrowed = assets.Write();
        rocks::SkeletalMesh* source = borrowed ? Get(borrowed.Value()) : nullptr;
        REQUIRE(source != nullptr && source->sockets.Size() == 1);
        source->sockets[0].forceAlwaysAnimated = false;
        source->minLod.defaultValue = 0;
    }

    rocks::Allocator& allocator = fixture.allocator;
    // LOD 1은 root만 필요하다.
    auto mesh = assets.ReadWithLods(allocator, 2, 0, SkeletonAsset, true);
    auto clip = MakeAnimatedClip(allocator, assets.skeleton, assets.Intern("m0"));
    REQUIRE(mesh && clip);
    rocks::World& world = *fixture.world;
    REQUIRE(world.Initialize());
    const ObjectHandle handle = fixture.AddMesh();
    REQUIRE(!handle.IsNull());
    uint64 frame = 0;
    auto tick = [&]() noexcept {
        return world
            .With<SkeletalMeshComponent>(handle,
                                         [&](SkeletalMeshComponent& c) noexcept {
                                             rocks::TickContext context;
                                             context.deltaSeconds = 0.1;
                                             context.frameIndex = ++frame;
                                             c.OnTick(context);
                                         })
            .IsOk();
    };
    auto armX = [](const SkeletalMeshComponent& c) noexcept {
        auto bone = c.BoneComponentTransform(1);
        return bone ? bone.Value().translation.x : -1.0;
    };
    SoftObjectRef<rocks::AnimationAsset> animation(allocator);
    REQUIRE(animation.TryAssign(ClipAsset, {}));
    CHECK(world.With<SkeletalMeshComponent>(handle, [&](SkeletalMeshComponent& c) noexcept {
        REQUIRE(c.SetAnimationToPlay(animation) && c.SetInitialPosition(0.7f));
        c.SetInitialPlaying(false);
        c.SetAnimationMode(rocks::AnimationMode::AnimationSingleNode);
        SoftObjectRef<SkinnedAsset> hero(allocator);
        REQUIRE(hero.TryAssign(HeroAsset, {}));
        REQUIRE(c.SetSkinnedAsset(hero) && c.ApplyLoadedSkinnedMesh(HeroAsset, mesh) &&
                c.ApplyLoadedClip(ClipAsset, clip));
    }));
    REQUIRE(tick());
    CHECK(world.With<SkeletalMeshComponent>(handle, [&](SkeletalMeshComponent& c) noexcept {
        CHECK(c.PredictedLod() == 0 && Near(armX(c), 31.0));
        // LOD 1 강제(UE ForcedLodModel 2 = LOD 1).
        REQUIRE(c.SetForcedLodModel(2));
    }));
    REQUIRE(tick());
    CHECK(world.With<SkeletalMeshComponent>(handle, [&](SkeletalMeshComponent& c) noexcept {
        // arm은 평가 목록 밖이라 기준 local(x = 10)이다.
        CHECK(c.PredictedLod() == 1 && Near(armX(c), 10.0));
        REQUIRE(c.SetForcedLodModel(0));
        // 애니메이션을 끈 동안 메시 참조가 바뀌면 지금 클립·시간을 유지한다.
        c.SetEnableAnimation(false);
        SoftObjectRef<rocks::AnimationAsset> other(allocator);
        REQUIRE(other.TryAssign(OtherClipAsset, {}));
        REQUIRE(c.SetAnimationToPlay(other));
        SoftObjectRef<SkinnedAsset> villain(allocator);
        REQUIRE(villain.TryAssign(VillainAsset, {}));
        REQUIRE(c.SetSkinnedAsset(villain));
        CHECK(c.IsSingleNodeActive() && c.CurrentClip().asset == ClipAsset &&
              c.LoadedClip() == clip.Get());
        c.SetEnableAnimation(true);
        CHECK(c.Position() == 0.7f && c.CurrentClip().asset == ClipAsset);
    }));
}

// 단일 클립 이벤트·시작 평가·숨은 본·follower 커브 시험이다(38.10절 CM7e3): 진행 구간 이벤트가
// Triggered → Ended → Began → Ticked로 나고, 발행을 끄면 그 프레임은 건너뛰며, SetPosition 이벤트,
// 클립 바뀜·단일 노드 끝은 활성 구간을 끝낸다. useRefPoseOnInitAnim·숨은 본 빼기·leader 커브.
TEST(SkeletalMesh_SingleNodeEvents) {
    Fixture fixture;
    REQUIRE(fixture.registered);
    SettingsFixture settings(fixture);
    REQUIRE(settings.ready);
    SkinnedAssets assets(fixture);
    REQUIRE(assets.ready);
    {
        // arm 소켓을 늘 애니메이션하지 않게 둔다(숨기면 평가 목록에서 빠진다).
        auto borrowed = assets.Write();
        rocks::SkeletalMesh* source = borrowed ? Get(borrowed.Value()) : nullptr;
        REQUIRE(source != nullptr && source->sockets.Size() == 1);
        source->sockets[0].forceAlwaysAnimated = false;
    }

    rocks::Allocator& allocator = fixture.allocator;
    const rocks::Name m0 = assets.Intern("m0");
    const rocks::Name step = assets.Intern("step");
    const rocks::Name swing = assets.Intern("swing");
    auto mesh = assets.ReadWithLods(allocator, 1, 0, SkeletonAsset);
    auto clip = MakeAnimatedClip(allocator, assets.skeleton, m0, step, swing);
    REQUIRE(mesh && clip && clip->events.Size() == 2);
    rocks::World& world = *fixture.world;
    REQUIRE(world.Initialize());
    const ObjectHandle handle = fixture.AddMesh();
    const ObjectHandle follower = fixture.AddMesh();
    REQUIRE(!handle.IsNull() && !follower.IsNull());
    uint64 frame = 0;
    auto tickOf = [&](ObjectHandle target, double deltaSeconds) noexcept {
        return world
            .With<SkeletalMeshComponent>(target,
                                         [&](SkeletalMeshComponent& c) noexcept {
                                             rocks::TickContext context;
                                             context.deltaSeconds = deltaSeconds;
                                             context.frameIndex = ++frame;
                                             c.OnTick(context);
                                         })
            .IsOk();
    };
    auto tick = [&](double deltaSeconds) noexcept { return tickOf(handle, deltaSeconds); };
    auto with = [&](auto&& body) noexcept {
        return world.With<SkeletalMeshComponent>(handle, body).IsOk();
    };
    auto armX = [](const SkeletalMeshComponent& c) noexcept {
        auto bone = c.BoneComponentTransform(1);
        return bone ? bone.Value().translation.x : -1.0;
    };
    struct Recorded {
        rocks::ClipEventPhase phase = rocks::ClipEventPhase::Triggered;
        rocks::Name name;
        uint64 instanceId = 0;
    };
    constexpr usize RecorderCapacity = 32;
    struct Recorder {
        Recorded entries[RecorderCapacity];
        usize count = 0;
    } recorder;
    auto last = [&]() noexcept -> const Recorded& {
        return recorder.entries[recorder.count == 0 ? 0 : recorder.count - 1];
    };
    SoftObjectRef<rocks::AnimationAsset> animation(allocator);
    REQUIRE(animation.TryAssign(ClipAsset, {}));
    SoftObjectRef<SkinnedAsset> hero(allocator);
    REQUIRE(hero.TryAssign(HeroAsset, {}));
    CHECK(with([&](SkeletalMeshComponent& c) noexcept {
        REQUIRE(c.SetAnimationToPlay(animation) && c.SetInitialPosition(0.2f));
        c.SetInitialPlaying(true);
        c.SetUseRefPoseOnInitAnim(true);
        c.SetAnimationMode(rocks::AnimationMode::AnimationSingleNode);
        REQUIRE(c.SetSkinnedAsset(hero) && c.ApplyLoadedSkinnedMesh(HeroAsset, mesh) &&
                c.ApplyLoadedClip(ClipAsset, clip));
        // useRefPoseOnInitAnim: 시작 평가를 건너뛴다(참조 pose).
        CHECK(Near(armX(c), 10.0));
    }));
    REQUIRE(tick(0.0));
    CHECK(with([&](SkeletalMeshComponent& c) noexcept {
        CHECK(Near(armX(c), 16.0));
        // 기본 Tick 옵션(AlwaysTickPoseAndRefreshBones)은 숨은 본도 평가한다(UE
        // ExcludeHiddenBones).
        REQUIRE(c.HideBone(1));
    }));
    REQUIRE(tick(0.0));
    CHECK(with([&](SkeletalMeshComponent& c) noexcept {
        CHECK(Near(armX(c), 16.0));
        // 다른 옵션이면 숨은 본은 평가에서 빠진다(기준 local).
        c.SetVisibilityBasedPoseTick(rocks::VisibilityBasedPoseTick::AlwaysTickPose);
    }));
    REQUIRE(tick(0.0));
    CHECK(with([&](SkeletalMeshComponent& c) noexcept {
        CHECK(Near(armX(c), 10.0));
        REQUIRE(c.UnHideBone(1));
        c.SetVisibilityBasedPoseTick(rocks::VisibilityBasedPoseTick::AlwaysTickPoseAndRefreshBones);
    }));
    REQUIRE(tick(0.0));
    CHECK(with([&](SkeletalMeshComponent& c) noexcept {
        CHECK(Near(armX(c), 16.0) && recorder.count == 0);
        REQUIRE(c.clipEvent.TryAddLambda(
            [&recorder](WeakObjectRef<SkeletalMeshComponent>,
                        const rocks::SkeletalMeshClipEvent& event) noexcept {
                if (recorder.count < RecorderCapacity) {
                    recorder.entries[recorder.count++] =
                        Recorded{event.phase, event.name, event.instanceId};
                }
            }));
    }));
    // 0.2 → 0.4: 일반 이벤트 step(0.3).
    REQUIRE(tick(0.2));
    CHECK(recorder.count == 1 && last().phase == rocks::ClipEventPhase::Triggered &&
          last().name == step && last().instanceId == 0);
    // 0.4 → 0.6: swing 시작(같은 프레임에 진행도 — UE NotifyBegin 뒤 NotifyTick), 0.6 → 0.65:
    // 진행, 0.65 → 0.85: 진행(구간과 겹침), 0.85 → 0.95: 끝.
    REQUIRE(tick(0.2));
    REQUIRE(recorder.count == 3);
    const uint64 swingId = recorder.entries[1].instanceId;
    CHECK(recorder.entries[1].phase == rocks::ClipEventPhase::Began &&
          recorder.entries[1].name == swing && swingId != 0);
    CHECK(last().phase == rocks::ClipEventPhase::Ticked && last().instanceId == swingId);
    REQUIRE(tick(0.05));
    CHECK(recorder.count == 4 && last().phase == rocks::ClipEventPhase::Ticked &&
          last().instanceId == swingId);
    REQUIRE(tick(0.2));
    CHECK(recorder.count == 5 && last().phase == rocks::ClipEventPhase::Ticked);
    REQUIRE(tick(0.1));
    CHECK(recorder.count == 6 && last().phase == rocks::ClipEventPhase::Ended &&
          last().instanceId == swingId);
    CHECK(with([&](SkeletalMeshComponent& c) noexcept {
        // 발행을 끄면 그 프레임 이벤트를 버린다.
        REQUIRE(c.SetPosition(0.55f, false));
        c.SetSuppressNotifyEventDispatch(true);
    }));
    REQUIRE(tick(0.1));
    CHECK(recorder.count == 6);
    CHECK(with([&](SkeletalMeshComponent& c) noexcept {
        CHECK(fabs(c.Position() - 0.65f) < 1e-5f);
        c.SetSuppressNotifyEventDispatch(false);
    }));
    REQUIRE(tick(0.01));
    CHECK(recorder.count == 8 && recorder.entries[6].phase == rocks::ClipEventPhase::Began);
    CHECK(with([&](SkeletalMeshComponent& c) noexcept {
        // 다른 클립으로 바꾸면 활성 구간이 끝난다.
        const uint64 began = last().instanceId;
        SoftObjectRef<rocks::AnimationAsset> other(allocator);
        REQUIRE(other.TryAssign(OtherClipAsset, {}));
        REQUIRE(c.SetAnimation(other));
        CHECK(recorder.count == 9 && last().phase == rocks::ClipEventPhase::Ended &&
              last().instanceId == began);
        // SetPosition(fireEvents)는 이전 → 새 위치 구간을 바로 낸다(UE
        // SetPositionWithPreviousTime).
        REQUIRE(c.SetAnimation(animation) && c.ApplyLoadedClip(ClipAsset, clip));
        CHECK(!c.IsPlaying());
        CHECK(c.Position() == 0.0f);
        CHECK(recorder.count == 9);
        CHECK(c.LoadedClip() == clip.Get() && c.HasClipBinding());
        REQUIRE(c.SetPosition(0.4f));
        CHECK(recorder.count == 10);
        CHECK(last().phase == rocks::ClipEventPhase::Triggered && last().name == step);
        REQUIRE(c.SetPosition(0.0f, false));
        REQUIRE(c.SetPosition(0.6f, false));
    }));
    // 멈춤(진행 0)에도 걸친 구간 이벤트는 시작한다.
    REQUIRE(tick(0.1));
    CHECK(recorder.count == 12 && recorder.entries[10].phase == rocks::ClipEventPhase::Began);
    // 일시정지는 발행하지 않는다(UE ShouldTickPose 거짓 — TriggerAnimNotifies 없음).
    CHECK(with([](SkeletalMeshComponent& c) noexcept { c.SetPauseAnims(true); }));
    REQUIRE(tick(0.1));
    CHECK(recorder.count == 12);
    CHECK(with([&](SkeletalMeshComponent& c) noexcept {
        c.SetPauseAnims(false);
        // 단일 노드가 끝나면(모드 바꿈) 활성 구간이 끝난다.
        c.SetAnimationMode(rocks::AnimationMode::AnimationCustomMode);
        CHECK(recorder.count == 13 && last().phase == rocks::ClipEventPhase::Ended);
        // follower 커브를 보려고 단일 노드를 다시 시작한다(위치 0.2, 재생).
        c.SetAnimationMode(rocks::AnimationMode::AnimationSingleNode);
        REQUIRE(c.ApplyLoadedClip(ClipAsset, clip));
    }));
    REQUIRE(tick(0.0));
    CHECK(world.With<SkeletalMeshComponent>(follower, [&](SkeletalMeshComponent& c) noexcept {
        REQUIRE(c.SetSkinnedAsset(hero) && c.ApplyLoadedSkinnedMesh(HeroAsset, mesh));
        REQUIRE(c.SetLeaderPoseComponent(handle));
    }));
    // leader 커브는 propagateCurvesToFollowers일 때만 follower morph로 간다.
    REQUIRE(tickOf(follower, 0.1));
    CHECK(world.With<SkeletalMeshComponent>(follower, [&](SkeletalMeshComponent& c) noexcept {
        CHECK(c.MorphWeights().Size() == 1 && c.MorphWeights()[0] == 0.0f);
    }));
    CHECK(with([](SkeletalMeshComponent& c) noexcept { c.SetPropagateCurvesToFollowers(true); }));
    REQUIRE(tickOf(follower, 0.1));
    CHECK(world.With<SkeletalMeshComponent>(follower, [&](SkeletalMeshComponent& c) noexcept {
        CHECK(c.MorphWeights().Size() == 1 && fabs(c.MorphWeights()[0] - 0.75f) < 1e-6f);
    }));
    // 처리기 안 클립 교체: 이번 프레임 목록(시작·진행)을 다 낸 뒤 같은 instanceId로 끝을 낸다.
    struct Reentry {
        SkeletalMeshComponent* mesh = nullptr;
        const SoftObjectRef<rocks::AnimationAsset>* clip = nullptr;
        bool armed = false;
    } reentry;
    SoftObjectRef<rocks::AnimationAsset> other(allocator);
    REQUIRE(other.TryAssign(OtherClipAsset, {}));
    CHECK(with([&](SkeletalMeshComponent& c) noexcept {
        REQUIRE(fabs(c.Position() - 0.2f) < 1e-6f && c.IsPlaying());
        reentry = Reentry{&c, &other, true};
        REQUIRE(c.clipEvent.TryAddLambda(
            [&reentry](WeakObjectRef<SkeletalMeshComponent>,
                       const rocks::SkeletalMeshClipEvent& event) noexcept {
                if (reentry.armed && event.phase == rocks::ClipEventPhase::Triggered) {
                    reentry.armed = false;
                    CHECK(reentry.mesh->SetAnimation(*reentry.clip));
                }
            }));
    }));
    const usize beforeReentry = recorder.count;
    // 0.2 → 0.6: step(처리기가 클립을 바꿈) → swing 시작 → 진행 → 끝.
    REQUIRE(tick(0.4));
    REQUIRE(recorder.count == beforeReentry + 4);
    CHECK(recorder.entries[beforeReentry].phase == rocks::ClipEventPhase::Triggered);
    CHECK(recorder.entries[beforeReentry + 1].phase == rocks::ClipEventPhase::Began);
    CHECK(recorder.entries[beforeReentry + 2].phase == rocks::ClipEventPhase::Ticked);
    CHECK(last().phase == rocks::ClipEventPhase::Ended &&
          last().instanceId == recorder.entries[beforeReentry + 1].instanceId);
    // 발행 밖 SetAnimation이 낸 Ended의 처리기가 클립을 바꾸면 그 요청이 남는다(바깥이 덮지
    // 않는다).
    SoftObjectRef<rocks::AnimationAsset> third(allocator);
    REQUIRE(third.TryAssign(ThirdClipAsset, {}));
    CHECK(with([&](SkeletalMeshComponent& c) noexcept {
        REQUIRE(c.SetAnimation(animation) && c.ApplyLoadedClip(ClipAsset, clip));
        REQUIRE(c.SetPosition(0.6f, false));
    }));
    REQUIRE(tick(0.0));
    REQUIRE(recorder.count == beforeReentry + 6);
    CHECK(with([&](SkeletalMeshComponent& c) noexcept {
        reentry = Reentry{&c, &third, true};
        REQUIRE(c.clipEvent.TryAddLambda(
            [&reentry](WeakObjectRef<SkeletalMeshComponent>,
                       const rocks::SkeletalMeshClipEvent& event) noexcept {
                if (reentry.armed && event.phase == rocks::ClipEventPhase::Ended) {
                    reentry.armed = false;
                    CHECK(reentry.mesh->SetAnimation(*reentry.clip));
                }
            }));
        REQUIRE(c.SetAnimation(other));
        CHECK(recorder.count == beforeReentry + 7 && last().phase == rocks::ClipEventPhase::Ended);
        CHECK(c.CurrentClip().asset == ThirdClipAsset);
        // 처리기가 바꾼 뒤 늦게 온 옛 사본은 버린다.
        CHECK(ErrorOf(c.ApplyLoadedClip(OtherClipAsset, clip)) == ErrorCode::InvalidArgument);
    }));
    // 해제(파괴)도 활성 구간을 끝낸다(UE OnUnregister → UninitializeAnimation).
    CHECK(with([&](SkeletalMeshComponent& c) noexcept {
        REQUIRE(c.SetAnimation(animation) && c.ApplyLoadedClip(ClipAsset, clip));
        REQUIRE(c.SetPosition(0.6f, false));
    }));
    REQUIRE(tick(0.0));
    REQUIRE(recorder.count == beforeReentry + 9);
    const uint64 destroyedId = recorder.entries[beforeReentry + 7].instanceId;
    REQUIRE(world.DestroyComponent(handle));
    REQUIRE(world.Tick(1.0 / 60.0));
    CHECK(recorder.count == beforeReentry + 10 && last().phase == rocks::ClipEventPhase::Ended &&
          last().instanceId == destroyedId);
}

// PoseableMeshComponent 시험이다(38.11절 CM7f — 38.14절 8): 쓰기·읽기(component·world 공간, 부모
// 기준 상대, 성분 쓰기), Tick 전 합성 읽기·Tick 뒤 component 공간, 되돌리기, 오류, 메시 교체(같은
// 본 수는 pose 유지, 다른 본 수는 참조 local).
TEST(PoseableMesh_SetAndGet) {
    Fixture fixture;
    REQUIRE(fixture.registered);
    SkinnedAssets assets(fixture);
    REQUIRE(assets.ready);
    rocks::Allocator& allocator = fixture.allocator;
    auto mesh = assets.Read(allocator);
    auto sameCount = assets.Read(allocator);
    REQUIRE(mesh && sameCount);
    {
        auto borrowed = assets.Write();
        rocks::SkeletalMesh* source = borrowed ? Get(borrowed.Value()) : nullptr;
        REQUIRE(source != nullptr);
        REQUIRE(assets.AddBone(*source, "cape", 1, rocks::Vec3d(0.0, 0.0, 5.0)));
    }

    auto threeBones = assets.Read(allocator);
    REQUIRE(threeBones);
    rocks::World& world = *fixture.world;
    REQUIRE(world.Initialize());
    const ObjectHandle handle = fixture.AddPoseable();
    REQUIRE(!handle.IsNull());
    using rocks::BoneSpace;
    using rocks::PoseableMeshComponent;
    const rocks::Name root = assets.Intern("root");
    const rocks::Name arm = assets.Intern("arm");
    auto with = [&](auto&& body) noexcept {
        return world.With<PoseableMeshComponent>(handle, body).IsOk();
    };
    auto near3 = [](const rocks::Result<rocks::Vec3d>& value, double x, double y,
                    double z) noexcept { return value && PoseClose(value.Value(), x, y, z); };
    CHECK(with([&](PoseableMeshComponent& c) noexcept {
        // 사본이 없으면 쓰기·읽기는 InvalidArgument다.
        CHECK(ErrorOf(c.SetBoneLocationByName(arm, rocks::Vec3d::Zero(), BoneSpace::Component)) ==
              ErrorCode::InvalidArgument);
        CHECK(ErrorOf(c.GetBoneTransformByName(arm, BoneSpace::Component)) ==
              ErrorCode::InvalidArgument);
        SoftObjectRef<SkinnedAsset> hero(allocator);
        REQUIRE(hero.TryAssign(HeroAsset, {}));
        REQUIRE(c.SetSkinnedAsset(hero) && c.ApplyLoadedSkinnedMesh(HeroAsset, mesh));
        REQUIRE(c.BoneLocalTransforms().Size() == 2);
        CHECK(near3(c.GetBoneLocationByName(arm, BoneSpace::Component), 10.0, 0.0, 0.0));
        // 쓰기는 바로 읽히고 component 공간은 Tick 뒤다.
        REQUIRE(c.SetBoneLocationByName(arm, rocks::Vec3d(0.0, 20.0, 0.0), BoneSpace::Component));
        CHECK(near3(c.GetBoneLocationByName(arm, BoneSpace::Component), 0.0, 20.0, 0.0));
        CHECK(c.IsPoseRefreshPending() &&
              PoseClose(c.BoneComponentTransform(1).Value().translation, 10.0, 0.0, 0.0));
        rocks::TickContext context;
        context.frameIndex = 1;
        c.OnTick(context);
        CHECK(!c.IsPoseRefreshPending() &&
              PoseClose(c.BoneComponentTransform(1).Value().translation, 0.0, 20.0, 0.0));
        // 부모를 돌리면 자식 local은 그대로라 component 값이 따라 돈다(yaw 90: (0, 20) → (−20, 0)).
        REQUIRE(c.SetBoneRotationByName(root, rocks::Rotator<double>(0.0, 90.0, 0.0),
                                        BoneSpace::Component));
        CHECK(near3(c.GetBoneLocationByName(arm, BoneSpace::Component), -20.0, 0.0, 0.0));
        auto yaw = c.GetBoneRotationByName(root, BoneSpace::Component);
        CHECK(yaw && fabs(yaw.Value().yaw - 90.0) < PoseTolerance);
        // 자식 쓰기는 부모 기준 상대로 local에 들어간다.
        REQUIRE(c.SetBoneLocationByName(arm, rocks::Vec3d(0.0, 30.0, 0.0), BoneSpace::Component));
        CHECK(PoseClose(c.BoneLocalTransforms()[1].ToTransform().translation, 30.0, 0.0, 0.0));
        REQUIRE(c.SetBoneScaleByName(arm, rocks::Vec3d(2.0, 2.0, 2.0), BoneSpace::Component));
        CHECK(near3(c.GetBoneScaleByName(arm, BoneSpace::Component), 2.0, 2.0, 2.0));
        // 월드 공간: 컴포넌트를 x 100으로 옮긴다.
        REQUIRE(c.SetRelativeLocation(rocks::Vec3d(100.0, 0.0, 0.0)));
        CHECK(near3(c.GetBoneLocationByName(arm, BoneSpace::World), 100.0, 30.0, 0.0));
        REQUIRE(c.SetBoneLocationByName(arm, rocks::Vec3d(105.0, 0.0, 0.0), BoneSpace::World));
        CHECK(near3(c.GetBoneLocationByName(arm, BoneSpace::Component), 5.0, 0.0, 0.0));
        // 월드 왕복은 컴포넌트 회전·scale을 거쳐도 같은 값이다.
        REQUIRE(c.SetRelativeRotation(rocks::Rotator<double>(0.0, 30.0, 0.0).ToQuaternion()));
        REQUIRE(c.SetRelativeScale(rocks::Vec3d(2.0, 2.0, 2.0)));
        REQUIRE(c.SetBoneLocationByName(arm, rocks::Vec3d(50.0, 60.0, 7.0), BoneSpace::World));
        CHECK(near3(c.GetBoneLocationByName(arm, BoneSpace::World), 50.0, 60.0, 7.0));
        REQUIRE(c.SetRelativeRotation(rocks::Quatd::Identity()));
        REQUIRE(c.SetRelativeScale(rocks::Vec3d::One()));
        // 되돌리기는 참조 local이다(부모는 돈 그대로 — (10, 0) → (0, 10)).
        REQUIRE(c.ResetBoneTransformByName(arm));
        CHECK(near3(c.GetBoneLocationByName(arm, BoneSpace::Component), 0.0, 10.0, 0.0));
        // 오류: 없는 이름, 유효하지 않은 변환.
        const rocks::Name nope = assets.Intern("nope");
        CHECK(ErrorOf(c.ResetBoneTransformByName(nope)) == ErrorCode::InvalidArgument);
        CHECK(ErrorOf(c.GetBoneScaleByName(nope, BoneSpace::World)) == ErrorCode::InvalidArgument);
        CHECK(ErrorOf(c.SetBoneLocationByName(arm, rocks::Vec3d(NAN, 0.0, 0.0),
                                              BoneSpace::Component)) == ErrorCode::InvalidArgument);
        // 같은 본 수 메시로 바꾸면 local을 둔다(UE AllocateTransformData).
        REQUIRE(c.ApplyLoadedSkinnedMesh(HeroAsset, sameCount));
        CHECK(near3(c.GetBoneLocationByName(arm, BoneSpace::Component), 0.0, 10.0, 0.0));
        CHECK(PoseClose(c.BoneComponentTransform(1).Value().translation, 0.0, 10.0, 0.0));
        // 다른 본 수면 참조 local이다.
        REQUIRE(c.ApplyLoadedSkinnedMesh(HeroAsset, threeBones));
        REQUIRE(c.BoneLocalTransforms().Size() == 3);
        CHECK(near3(c.GetBoneLocationByName(arm, BoneSpace::Component), 10.0, 0.0, 0.0));
        CHECK(near3(c.GetBoneLocationByName(assets.Intern("cape"), BoneSpace::Component), 10.0, 0.0,
                    5.0));
    }));
}

// PoseableMeshComponent 복사·leader 시험이다(38.11절 CM7f): 같은 사본은 통째로, 다른 메시는 같은
// 이름 본만, SkeletalMeshComponent가 아닌 source는 오류, leader 중 쓰기 거부·읽기는 leader 값.
TEST(PoseableMesh_CopyAndLeader) {
    Fixture fixture;
    REQUIRE(fixture.registered);
    SettingsFixture settings(fixture);
    REQUIRE(settings.ready);
    SkinnedAssets assets(fixture);
    REQUIRE(assets.ready);
    rocks::Allocator& allocator = fixture.allocator;
    auto mesh = assets.ReadWithLods(allocator, 1, 0, SkeletonAsset);
    auto clip = MakeAnimatedClip(allocator, assets.skeleton, assets.Intern("m0"));
    REQUIRE(mesh && clip);
    {
        auto borrowed = assets.Write();
        rocks::SkeletalMesh* source = borrowed ? Get(borrowed.Value()) : nullptr;
        REQUIRE(source != nullptr);
        REQUIRE(assets.AddBone(*source, "cape", 1, rocks::Vec3d(0.0, 0.0, 5.0)));
    }

    auto threeBones = assets.Read(allocator);
    REQUIRE(threeBones);
    rocks::World& world = *fixture.world;
    REQUIRE(world.Initialize());
    const ObjectHandle skeletal = fixture.AddMesh();
    const ObjectHandle poseable = fixture.AddPoseable();
    const ObjectHandle other = fixture.AddPoseable();
    REQUIRE(!skeletal.IsNull() && !poseable.IsNull() && !other.IsNull());
    using rocks::BoneSpace;
    using rocks::PoseableMeshComponent;
    const rocks::Name arm = assets.Intern("arm");
    SoftObjectRef<SkinnedAsset> hero(allocator);
    REQUIRE(hero.TryAssign(HeroAsset, {}));
    // 단일 클립 0.5초에 멈춘 pose다(시작 평가 — arm x = 25).
    CHECK(world.With<SkeletalMeshComponent>(skeletal, [&](SkeletalMeshComponent& c) noexcept {
        SoftObjectRef<rocks::AnimationAsset> animation(allocator);
        REQUIRE(animation.TryAssign(ClipAsset, {}));
        REQUIRE(c.SetAnimationToPlay(animation) && c.SetInitialPosition(0.5f));
        c.SetInitialPlaying(false);
        c.SetAnimationMode(rocks::AnimationMode::AnimationSingleNode);
        REQUIRE(c.SetSkinnedAsset(hero) && c.ApplyLoadedSkinnedMesh(HeroAsset, mesh) &&
                c.ApplyLoadedClip(ClipAsset, clip));
        CHECK(PoseClose(c.BoneComponentTransform(1).Value().translation, 25.0, 0.0, 0.0));
    }));
    CHECK(world.With<PoseableMeshComponent>(poseable, [&](PoseableMeshComponent& c) noexcept {
        REQUIRE(c.SetSkinnedAsset(hero) && c.ApplyLoadedSkinnedMesh(HeroAsset, mesh));
        REQUIRE(c.CopyPoseFromSkeletalComponent(skeletal));
        CHECK(c.IsPoseRefreshPending());
        auto location = c.GetBoneLocationByName(arm, BoneSpace::Component);
        CHECK(location && PoseClose(location.Value(), 25.0, 0.0, 0.0));
        // SkeletalMeshComponent가 아닌 source는 World 조회 오류다.
        CHECK(!c.CopyPoseFromSkeletalComponent(other));
    }));
    CHECK(world.With<PoseableMeshComponent>(other, [&](PoseableMeshComponent& c) noexcept {
        CHECK(ErrorOf(c.CopyPoseFromSkeletalComponent(skeletal)) == ErrorCode::InvalidArgument);
        REQUIRE(c.SetSkinnedAsset(hero) && c.ApplyLoadedSkinnedMesh(HeroAsset, threeBones));
        // 다른 메시는 같은 이름 본만 덮고 나머지는 참조 local이다.
        REQUIRE(c.CopyPoseFromSkeletalComponent(skeletal));
        auto location = c.GetBoneLocationByName(arm, BoneSpace::Component);
        CHECK(location && PoseClose(location.Value(), 25.0, 0.0, 0.0));
        auto cape = c.GetBoneLocationByName(assets.Intern("cape"), BoneSpace::Component);
        CHECK(cape && PoseClose(cape.Value(), 25.0, 0.0, 5.0));
    }));
    // leader pose 중: 쓰기는 거부, 읽기는 leader 값이다.
    CHECK(world.With<PoseableMeshComponent>(poseable, [&](PoseableMeshComponent& c) noexcept {
        REQUIRE(c.ResetBoneTransformByName(arm));
        REQUIRE(c.SetBoneLocationByName(arm, rocks::Vec3d(0.0, 40.0, 0.0), BoneSpace::Component));
        REQUIRE(c.SetLeaderPoseComponent(skeletal));
        CHECK(ErrorOf(c.SetBoneLocationByName(arm, rocks::Vec3d::Zero(), BoneSpace::Component)) ==
              ErrorCode::InvalidArgument);
        CHECK(ErrorOf(c.ResetBoneTransformByName(arm)) == ErrorCode::InvalidArgument);
        CHECK(ErrorOf(c.CopyPoseFromSkeletalComponent(skeletal)) == ErrorCode::InvalidArgument);
        auto location = c.GetBoneLocationByName(arm, BoneSpace::Component);
        CHECK(location && PoseClose(location.Value(), 25.0, 0.0, 0.0));
        // 떼면 local과 보이는 pose가 모두 참조 pose다(UE AllocateTransformData — 붙기 전 쓴 값은
        // 남지 않는다).
        REQUIRE(c.SetLeaderPoseComponent(ObjectHandle{}));
        location = c.GetBoneLocationByName(arm, BoneSpace::Component);
        CHECK(location && PoseClose(location.Value(), 10.0, 0.0, 0.0));
        CHECK(!c.IsPoseRefreshPending() &&
              PoseClose(c.BoneComponentTransform(1).Value().translation, 10.0, 0.0, 0.0));
    }));
}

TEST(SkeletalMesh_Actor) {
    Fixture fixture;
    REQUIRE(fixture.registered);
    rocks::World& world = *fixture.world;
    REQUIRE(world.Initialize());
    auto placed = world.SpawnActor<rocks::SkeletalMeshActor>();
    REQUIRE(placed);
    auto root = world.With<rocks::SkeletalMeshActor>(placed.Value(),
                                                     [](rocks::SkeletalMeshActor& actor) noexcept {
                                                         CHECK(actor.ShouldDoAnimNotifies());
                                                         actor.SetShouldDoAnimNotifies(false);
                                                         CHECK(!actor.ShouldDoAnimNotifies());
                                                         return actor.SkeletalMeshComponentHandle();
                                                     });
    REQUIRE(root && !root.Value().IsNull());
    auto actorRoot = world.With<rocks::Actor>(
        placed.Value(), [](rocks::Actor& actor) noexcept { return actor.RootComponent(); });
    CHECK(actorRoot && actorRoot.Value() == root.Value());
    CHECK(world.With<SkeletalMeshComponent>(root.Value(), [](SkeletalMeshComponent& c) noexcept {
        CHECK(c.CollisionProfileName() == rocks::StringView("PhysicsActor"));
        CHECK(c.VisibilityBasedPoseTick() == VisibilityBasedPoseTick::AlwaysTickPose);
    }));
    REQUIRE(world.Shutdown());
}

// 38.5절 bounds(UE CalcMeshBound·CalcBounds 손계산): 사본 없음 = 위치의 점, 사본 = 메시 bounds를
// 옮기고 boundsScale을 곱한다, includeComponentLocationIntoBounds = 위치 상자(extent 1)와 합친다
// (위치가 상자 안이면 그대로).
TEST(SkinnedMesh_Bounds) {
    Fixture fixture;
    REQUIRE(fixture.registered);
    SkinnedAssets assets(fixture);
    REQUIRE(assets.ready);
    auto shared = assets.Read(fixture.allocator);
    REQUIRE(shared);
    rocks::World& world = *fixture.world;
    REQUIRE(world.Initialize());
    const ObjectHandle mesh = fixture.AddMesh();
    REQUIRE(!mesh.IsNull());
    rocks::Allocator& allocator = fixture.allocator;
    CHECK(world.With<SkeletalMeshComponent>(mesh, [&](SkeletalMeshComponent& c) noexcept {
        REQUIRE(c.SetRelativeLocation(rocks::Vec3d(100.0, 0.0, 0.0)));
        const rocks::ComponentBounds point = c.Bounds();
        CHECK(Near(point.origin.x, 100.0) && point.boxExtent.x == 0.0 && point.sphereRadius == 0.0);
        // 사본 없음 + 위치 포함: 점과 위치 상자(extent 1, 반지름 1)의 합치기다.
        c.SetIncludeComponentLocationIntoBounds(true);
        const rocks::ComponentBounds pointBox = c.Bounds();
        CHECK(Near(pointBox.origin.x, 100.0) && Near(pointBox.boxExtent.x, 1.0) &&
              Near(pointBox.boxExtent.z, 1.0) && Near(pointBox.sphereRadius, 1.0));
        c.SetIncludeComponentLocationIntoBounds(false);
        SoftObjectRef<SkinnedAsset> hero(allocator);
        REQUIRE(hero.TryAssign(HeroAsset, {}));
        REQUIRE(c.SetSkinnedAsset(hero));
        REQUIRE(c.ApplyLoadedSkinnedMesh(HeroAsset, shared));
        REQUIRE(c.SetBoundsScale(2.0f));
        const rocks::ComponentBounds loaded = c.Bounds();
        CHECK(Near(loaded.origin.x, 100.0) && Near(loaded.origin.z, 50.0));
        CHECK(Near(loaded.boxExtent.x, 20.0) && Near(loaded.boxExtent.y, 40.0) &&
              Near(loaded.boxExtent.z, 100.0) && Near(loaded.sphereRadius, 2.0 * HalfDiagonal));
        c.SetIncludeComponentLocationIntoBounds(true);
        const rocks::ComponentBounds withLocation = c.Bounds();
        CHECK(Near(withLocation.origin.x, 100.0) && Near(withLocation.origin.z, 50.0));
        CHECK(Near(withLocation.boxExtent.z, 100.0) &&
              Near(withLocation.sphereRadius, 2.0 * HalfDiagonal));
        // 위치 상자가 메시 상자 밖으로 나가면(scale 1 — 바닥 z 0, 위치 상자 z −1) 넓힌다: z −1–100,
        // 반지름 min(|extent| = √3050.25, max(0.5 + √3000, 49.5 + 1)) = √3050.25.
        REQUIRE(c.SetBoundsScale(1.0f));
        const rocks::ComponentBounds widened = c.Bounds();
        CHECK(Near(widened.origin.x, 100.0) && Near(widened.origin.z, 49.5) &&
              Near(widened.boxExtent.x, 10.0) && Near(widened.boxExtent.z, 50.5) &&
              Near(widened.sphereRadius, sqrt(3050.25)));
        // 회전(yaw 90)·비균일 scale (1, 1, 2): 상자는 (20, 10, 100), 원점 z 100, 반지름은 최대
        // 축 scale 2배를 새 상자 크기로 자른다(UE TransformBy — min(2√3000, √10500)).
        c.SetIncludeComponentLocationIntoBounds(false);
        REQUIRE(c.SetRelativeScale(rocks::Vec3d(1.0, 1.0, 2.0)));
        REQUIRE(c.SetRelativeRotation(rocks::Rotator<double>(0.0, 90.0, 0.0).ToQuaternion()));
        const rocks::ComponentBounds turned = c.Bounds();
        CHECK(Near(turned.origin.x, 100.0) && Near(turned.origin.z, 100.0));
        CHECK(Near(turned.boxExtent.x, 20.0) && Near(turned.boxExtent.y, 10.0) &&
              Near(turned.boxExtent.z, 100.0) && Near(turned.sphereRadius, sqrt(10500.0)));
        c.ClearLoadedSkinnedMesh();
        CHECK(c.Bounds().boxExtent.x == 0.0);
    }));

    // 합치기 식(UE operator+): 떨어진 두 상자 → 감싸는 상자, 반지름 min(|extent| = √38, max(5 + 1,
    // 5 + 1) = 6).
    rocks::ComponentBounds left;
    left.boxExtent = rocks::Vec3d::One();
    left.sphereRadius = 1.0;
    rocks::ComponentBounds right = left;
    right.origin = rocks::Vec3d(10.0, 0.0, 0.0);
    const rocks::ComponentBounds both = rocks::UnionBoxSphereBounds(left, right);
    CHECK(Near(both.origin.x, 5.0) && Near(both.boxExtent.x, 6.0) && Near(both.boxExtent.y, 1.0) &&
          Near(both.sphereRadius, 6.0));
    REQUIRE(world.Shutdown());
}

// 38.14절 9: LodSync 기본값·setter 검증·리플렉션 형태·저장 왕복(UE ULODSyncComponent 헤더 기본값).
TEST(LodSync_DefaultsAndSaveRoundTrip) {
    using rocks::LodSyncComponent;
    using rocks::LodSyncMapping;
    using rocks::LodSyncOption;
    using rocks::LodSyncTarget;
    Fixture fixture(rocks::WorldKind::Editor);
    REQUIRE(fixture.registered);
    {
        auto base = fixture.types.Acquire(rocks::ObjectTypeIdOf<rocks::Component>());
        auto lease = fixture.types.Acquire(rocks::ObjectTypeIdOf<LodSyncComponent>());
        REQUIRE(base && lease);
        const rocks::TypeSchema& schema = lease.Value().Schema();
        CHECK(schema.baseType == rocks::ObjectTypeIdOf<rocks::Component>());
        CHECK(!rocks::HasFlag(schema.flags, rocks::TypeFlags::Abstract));
        CHECK(schema.fields.Size() == base.Value().Schema().fields.Size() + 5);
        auto target = fixture.types.AcquireValueType(rocks::TypeIdOf<LodSyncTarget>(),
                                                     rocks::TypeKind::Struct);
        auto mapping = fixture.types.AcquireValueType(rocks::TypeIdOf<LodSyncMapping>(),
                                                      rocks::TypeKind::Struct);
        REQUIRE(target && mapping);
        CHECK(target.Value().Schema().fields.Size() == 2 &&
              mapping.Value().Schema().fields.Size() == 2);
    }

    rocks::World& world = *fixture.world;
    REQUIRE(world.Initialize());
    auto level = world.CreateLevel("Crowd");
    REQUIRE(level);
    rocks::SpawnParams params;
    params.level = level.Value();
    auto actor = world.SpawnActor<EmptyActor>(params);
    REQUIRE(actor);
    auto sync = world.AddComponent<LodSyncComponent>(actor.Value());
    REQUIRE(sync);
    rocks::Allocator& allocator = fixture.allocator;
    CHECK(world.With<LodSyncComponent>(sync.Value(), [&](LodSyncComponent& c) noexcept {
        CHECK(c.NumLods() == -1 && c.ForcedLod() == -1 && c.MinLod() == 0);
        CHECK(c.ComponentsToSync().IsEmpty() && c.CustomLodMapping().IsEmpty());
        CHECK(c.CurrentNumLods() == -1 && c.SyncedComponents().IsEmpty());
        CHECK(ErrorOf(c.SetNumLods(-2)) == ErrorCode::InvalidArgument);
        CHECK(ErrorOf(c.SetForcedLod(-2)) == ErrorCode::InvalidArgument);
        CHECK(ErrorOf(c.SetMinLod(-1)) == ErrorCode::InvalidArgument);
        LodSyncMapping bad(allocator);
        REQUIRE(bad.component.TryAssign("Body"));
        REQUIRE(bad.mapping.TryPushBack(0) && bad.mapping.TryPushBack(-1));
        CHECK(ErrorOf(c.SetCustomLodMapping(rocks::Span<const LodSyncMapping>(&bad, 1))) ==
              ErrorCode::InvalidArgument);
        CHECK(c.CustomLodMapping().IsEmpty());
        // 값 바꾸기(그대로 저장된다 — 없는 이름은 등록 때 Warning).
        REQUIRE(c.SetNumLods(3) && c.SetForcedLod(1) && c.SetMinLod(1));
        LodSyncTarget body(allocator);
        REQUIRE(body.component.TryAssign("Body"));
        body.option = LodSyncOption::Passive;
        REQUIRE(c.SetComponentsToSync(rocks::Span<const LodSyncTarget>(&body, 1)));
        LodSyncMapping mapping(allocator);
        REQUIRE(mapping.component.TryAssign("Body"));
        const int32 values[] = {0, 0, 1};
        REQUIRE(mapping.mapping.TryAppend(rocks::Span<const int32>(values, 3)));
        REQUIRE(c.SetCustomLodMapping(rocks::Span<const LodSyncMapping>(&mapping, 1)));
        CHECK(c.CurrentNumLods() == 3 && c.SyncedComponents().IsEmpty());
    }));

    rocks::Array<uint8> saved(allocator);
    {
        auto bytes =
            rocks::SaveObjectGraph(allocator, world.Objects(), world.Access(), level.Value());
        REQUIRE(bytes);
        saved = rocks::Move(bytes.Value());
    }

    {
        rocks::ObjectRegistry restored(allocator, fixture.types, {0x4c445359ull, 2});
        const auto access = restored.OwnerAccess();
        auto root =
            rocks::LoadObjectGraph(allocator, restored, fixture.types, access, saved.View());
        REQUIRE(root);
        ObjectHandle syncHandle;
        {
            auto borrowed = restored.Resolve<rocks::Level>(access, root.Value().Handle());
            REQUIRE(borrowed);
            rocks::Level* pointer = Get(borrowed.Value());
            REQUIRE(pointer != nullptr && pointer->Actors().Size() == 1);
            auto restoredActor = restored.Resolve<rocks::Actor>(access, pointer->Actors()[0]);
            REQUIRE(restoredActor);
            rocks::Actor* actorPointer = Get(restoredActor.Value());
            REQUIRE(actorPointer != nullptr && actorPointer->Components().Size() == 1);
            syncHandle = actorPointer->Components()[0];
        }

        auto borrowed = restored.Resolve<LodSyncComponent>(access, syncHandle);
        REQUIRE(borrowed);
        LodSyncComponent* c = Get(borrowed.Value());
        REQUIRE(c != nullptr);
        CHECK(c->NumLods() == 3 && c->ForcedLod() == 1 && c->MinLod() == 1);
        REQUIRE(c->ComponentsToSync().Size() == 1 && c->CustomLodMapping().Size() == 1);
        CHECK(c->ComponentsToSync()[0].component.View() == rocks::StringView("Body") &&
              c->ComponentsToSync()[0].option == LodSyncOption::Passive);
        const LodSyncMapping& mapping = c->CustomLodMapping()[0];
        CHECK(mapping.component.View() == rocks::StringView("Body") &&
              mapping.mapping.Size() == 3 && mapping.mapping[0] == 0 && mapping.mapping[2] == 1);
    }

    REQUIRE(world.Shutdown());
}

// 38.14절 9: 등록(이름 찾기·Disabled·Passive·못 찾은 이름·skinned 아님·LOD 수 최대), Tick 선행
// 간선, UpdateLod 순서(UE UpdateLOD — CVar·forcedLod·뒤 우선 drive·minLod·대응·streaming 요청),
// 설정 변경 즉시 갱신, 진단 문자열.
TEST(LodSync_UpdatesSyncedLods) {
    using rocks::LodSyncComponent;
    using rocks::LodSyncMapping;
    using rocks::LodSyncOption;
    using rocks::LodSyncTarget;
    Fixture fixture;
    REQUIRE(fixture.registered);
    SkinnedAssets assets(fixture);
    REQUIRE(assets.ready);
    SettingsFixture settings(fixture);
    REQUIRE(settings.ready);
    rocks::Allocator& allocator = fixture.allocator;
    rocks::World& world = *fixture.world;
    REQUIRE(world.Initialize());
    auto actor = world.SpawnActor<EmptyActor>(rocks::SpawnParams{});
    REQUIRE(actor);
    auto addMesh = [&](uint32 lodCount) noexcept -> ObjectHandle {
        auto added = world.AddComponent<SkeletalMeshComponent>(actor.Value());
        if (!added) {
            return {};
        }

        auto shared = assets.ReadWithLods(allocator, lodCount);
        auto applied = world.With<SkeletalMeshComponent>(
            added.Value(), [&](SkeletalMeshComponent& c) noexcept -> rocks::Result<void> {
                SoftObjectRef<SkinnedAsset> hero(allocator);
                if (auto assigned = hero.TryAssign(HeroAsset, {}); !assigned) {
                    return assigned;
                }

                if (auto set = c.SetSkinnedAsset(hero); !set) {
                    return set;
                }

                return c.ApplyLoadedSkinnedMesh(HeroAsset, shared);
            });
        return shared && applied ? added.Value() : ObjectHandle{};
    };
    // 몸 4 LOD·머리 3·옷 2, 렌더 몫 없는 메시 하나(best available −1).
    const ObjectHandle body = addMesh(4);
    const ObjectHandle head = addMesh(3);
    const ObjectHandle cloth = addMesh(2);
    const ObjectHandle empty = addMesh(0);
    REQUIRE(!body.IsNull() && !head.IsNull() && !cloth.IsNull() && !empty.IsNull());
    auto sync = world.AddComponent<LodSyncComponent>(actor.Value());
    REQUIRE(sync);
    auto nameOf = [&](ObjectHandle handle) noexcept {
        rocks::String name(allocator);
        CHECK(world.Objects().GetName(world.Access(), handle, name));
        return name;
    };
    const rocks::String bodyName = nameOf(body);
    const rocks::String headName = nameOf(head);
    const rocks::String clothName = nameOf(cloth);
    const rocks::String emptyName = nameOf(empty);
    const rocks::String syncName = nameOf(sync.Value());
    auto target = [&](const rocks::String& name, LodSyncOption option) noexcept {
        LodSyncTarget value(allocator);
        CHECK(value.component.TryAssign(name.View()));
        value.option = option;
        return value;
    };
    auto setDesired = [&](ObjectHandle handle, int32 lod) noexcept {
        CHECK(world.With<SkeletalMeshComponent>(
            handle, [lod](SkeletalMeshComponent& c) noexcept { c.SetDesiredLodFromRender(lod); }));
    };
    auto rendered = [&](ObjectHandle handle) noexcept {
        auto lod = world.With<SkeletalMeshComponent>(
            handle, [](SkeletalMeshComponent& c) noexcept { return c.ForceRenderedSyncLod(); });
        return lod ? lod.Value() : -100;
    };
    auto streamed = [&](ObjectHandle handle) noexcept {
        auto lod = world.With<SkeletalMeshComponent>(
            handle, [](SkeletalMeshComponent& c) noexcept { return c.SyncStreamedLod(); });
        return lod ? lod.Value() : -100;
    };
    auto update = [&]() noexcept {
        CHECK(world.With<LodSyncComponent>(sync.Value(),
                                           [](LodSyncComponent& c) noexcept { c.UpdateLod(); }));
    };
    auto expectLods = [&](int32 bodyLod, int32 headLod, int32 clothLod) noexcept {
        update();
        CHECK(rendered(body) == bodyLod);
        CHECK(rendered(head) == headLod);
        CHECK(rendered(cloth) == clothLod);
    };

    // 대상 없음: 아무것도 하지 않는다.
    expectLods(-1, -1, -1);
    // 등록: 몸·머리 Drive, 옷 Passive, 없는 이름·자기 자신(skinned 아님)·Disabled는 빠진다. 렌더
    // 몫 없는 메시는 Drive지만 LOD를 정하지 못한다(뒤가 우선 — 맨 뒤에 둔다).
    {
        rocks::String missingName(allocator);
        REQUIRE(missingName.TryAssign("NoSuchComponent"));
        const LodSyncTarget targets[] = {
            target(bodyName, LodSyncOption::Drive),     target(headName, LodSyncOption::Drive),
            target(clothName, LodSyncOption::Passive),  target(syncName, LodSyncOption::Drive),
            target(emptyName, LodSyncOption::Disabled), target(missingName, LodSyncOption::Drive),
        };
        CHECK(world.With<LodSyncComponent>(sync.Value(), [&](LodSyncComponent& c) noexcept {
            REQUIRE(c.SetComponentsToSync(rocks::Span<const LodSyncTarget>(targets, 6)));
            REQUIRE(c.SyncedComponents().Size() == 3 && c.DriveComponents().Size() == 2);
            CHECK(c.SyncedComponents()[0] == body && c.SyncedComponents()[1] == head &&
                  c.SyncedComponents()[2] == cloth);
            CHECK(c.DriveComponents()[0] == body && c.DriveComponents()[1] == head);
            // numLods −1: Drive 최대(옷은 Passive라 세지 않는다).
            CHECK(c.CurrentNumLods() == 4);
            REQUIRE(c.SetNumLods(2));
            CHECK(c.CurrentNumLods() == 2);
            REQUIRE(c.SetNumLods(-1));
            CHECK(c.CurrentNumLods() == 4);
        }));
    }
    // 대상은 LodSync 뒤에 Tick한다(대상 → LodSync 사용자 간선은 고리).
    CHECK(ErrorOf(world.AddTickPrerequisite(rocks::TickPoint{sync.Value()},
                                            rocks::TickPoint{body})) == ErrorCode::CycleDetected);
    CHECK(ErrorOf(world.AddTickPrerequisite(rocks::TickPoint{sync.Value()},
                                            rocks::TickPoint{cloth})) == ErrorCode::CycleDetected);
    // 원하는 LOD가 아직 없다(렌더 값 없음): 바꾸지 않는다.
    expectLods(-1, -1, -1);
    // 뒤(머리)가 우선이다. 옷은 자기 LOD 수로 잘린다(UE SetForceRenderedLOD).
    setDesired(body, 2);
    setDesired(head, 1);
    expectLods(1, 1, 1);
    CHECK(streamed(body) == 1 && streamed(head) == 1 && streamed(cloth) == 1);
    // 머리가 원하는 LOD가 없으면 건너뛰고 몸이 정한다.
    setDesired(head, -1);
    expectLods(2, 2, 1);
    // 렌더 몫 없는 Drive(best available −1)는 원하는 값이 있어도 건너뛴다.
    setDesired(empty, 0);
    CHECK(world.With<LodSyncComponent>(sync.Value(), [&](LodSyncComponent& c) noexcept {
        const LodSyncTarget targets[] = {
            target(bodyName, LodSyncOption::Drive), target(headName, LodSyncOption::Drive),
            target(clothName, LodSyncOption::Passive), target(emptyName, LodSyncOption::Drive)};
        REQUIRE(c.SetComponentsToSync(rocks::Span<const LodSyncTarget>(targets, 4)));
        CHECK(c.DriveComponents().Size() == 3 && c.CurrentNumLods() == 4);
    }));
    expectLods(2, 2, 1);
    // minLod로 자른다(UE Clamp(값, MinLOD, LOD 수 − 1)).
    CHECK(world.With<LodSyncComponent>(sync.Value(),
                                       [](LodSyncComponent& c) noexcept { (void)c.SetMinLod(3); }));
    expectLods(3, 2, 1);
    CHECK(world.With<LodSyncComponent>(sync.Value(),
                                       [](LodSyncComponent& c) noexcept { (void)c.SetMinLod(0); }));
    // forcedLod가 원하는 값보다 앞선다. LOD 수 이상이면 자동이다.
    CHECK(world.With<LodSyncComponent>(
        sync.Value(), [](LodSyncComponent& c) noexcept { (void)c.SetForcedLod(0); }));
    expectLods(0, 0, 0);
    CHECK(world.With<LodSyncComponent>(
        sync.Value(), [](LodSyncComponent& c) noexcept { (void)c.SetForcedLod(4); }));
    expectLods(2, 2, 1);
    // CVar가 forcedLod보다 앞선다.
    CHECK(world.With<LodSyncComponent>(
        sync.Value(), [](LodSyncComponent& c) noexcept { (void)c.SetForcedLod(0); }));
    REQUIRE(settings.Assign("render.force_lod", "3"));
    expectLods(3, 2, 1);
    REQUIRE(settings.Assign("render.force_lod", "-1"));
    CHECK(world.With<LodSyncComponent>(
        sync.Value(), [](LodSyncComponent& c) noexcept { (void)c.SetForcedLod(-1); }));
    // 대응: 머리 {0, 2, 2}(역 대응 0 → 0, 빈 1 → 앞 값 0, 2 → 뒤 index 2), 옷 {0, 0, 1, 1}. 같은
    // 컴포넌트의 두 번째 대응은 무시한다(Warning).
    {
        LodSyncMapping headMapping(allocator);
        REQUIRE(headMapping.component.TryAssign(headName.View()));
        const int32 headValues[] = {0, 2, 2};
        REQUIRE(headMapping.mapping.TryAppend(rocks::Span<const int32>(headValues, 3)));
        LodSyncMapping clothMapping(allocator);
        REQUIRE(clothMapping.component.TryAssign(clothName.View()));
        const int32 clothValues[] = {0, 0, 1, 1};
        REQUIRE(clothMapping.mapping.TryAppend(rocks::Span<const int32>(clothValues, 4)));
        LodSyncMapping duplicate(allocator);
        REQUIRE(duplicate.component.TryAssign(headName.View()));
        const int32 duplicateValues[] = {1, 1, 1, 1};
        REQUIRE(duplicate.mapping.TryAppend(rocks::Span<const int32>(duplicateValues, 4)));
        LodSyncMapping mappings[3] = {LodSyncMapping(allocator), LodSyncMapping(allocator),
                                      LodSyncMapping(allocator)};
        REQUIRE(mappings[0].TryCopyFrom(headMapping) && mappings[1].TryCopyFrom(clothMapping) &&
                mappings[2].TryCopyFrom(duplicate));
        CHECK(world.With<LodSyncComponent>(sync.Value(), [&](LodSyncComponent& c) noexcept {
            REQUIRE(c.SetCustomLodMapping(rocks::Span<const LodSyncMapping>(mappings, 3)));
        }));
    }
    setDesired(body, -1);
    setDesired(head, 1);
    // 머리 1 → 묶음 0 → 머리 mapping[0] 0, 옷 mapping[0] 0.
    expectLods(0, 0, 0);
    setDesired(head, 2);
    // 머리 2 → 묶음 2 → 머리 mapping[2] 2, 옷 mapping[2] 1.
    expectLods(2, 2, 1);
    CHECK(streamed(cloth) == 1);
    // 진단: 이름 : 렌더 LOD (원하는 LOD) — 원하는 값이 없으면 괄호 없음.
    {
        auto text = world.With<LodSyncComponent>(
            sync.Value(), [](LodSyncComponent& c) noexcept { return c.LodSyncDebugText(); });
        REQUIRE(text);
        auto expected =
            rocks::TryFormat(allocator, "{} : 2\n{} : 2 (2)\n{} : 1\n{} : -1 (0)\n",
                             bodyName.View(), headName.View(), clothName.View(), emptyName.View());
        REQUIRE(expected);
        CHECK(text.Value().View() == expected.Value().View());
    }
    // 대상을 비우면 바로 해제한다(간선이 없어져 반대 방향 간선을 걸 수 있다).
    CHECK(world.With<LodSyncComponent>(sync.Value(), [](LodSyncComponent& c) noexcept {
        REQUIRE(c.SetComponentsToSync(rocks::Span<const LodSyncTarget>()));
        CHECK(c.SyncedComponents().IsEmpty() && c.DriveComponents().IsEmpty());
    }));
    REQUIRE(world.AddTickPrerequisite(rocks::TickPoint{sync.Value()}, rocks::TickPoint{body}));
    REQUIRE(world.RemoveTickPrerequisite(rocks::TickPoint{sync.Value()}, rocks::TickPoint{body}));
    REQUIRE(world.Shutdown());
}

// 38.14절 9(리뷰 반영): 등록 뒤 붙는 메시 사본(LOD 수를 UpdateLod마다 센다), 같은 대상 두 번(해제
// 때 두 번째는 조용히 NotFound), 없는 대응 이름, 파괴된 대상(해제 StaleHandle·다시 찾기 Warning),
// 대상이 남은 채 World 종료.
TEST(LodSync_LateMeshAndTargetChanges) {
    using rocks::LodSyncComponent;
    using rocks::LodSyncMapping;
    using rocks::LodSyncOption;
    using rocks::LodSyncTarget;
    Fixture fixture;
    REQUIRE(fixture.registered);
    SkinnedAssets assets(fixture);
    REQUIRE(assets.ready);
    // UpdateLod가 render.force_lod를 읽는다(이 스레드에 설정 문맥이 묶여야 한다).
    SettingsFixture settings(fixture);
    REQUIRE(settings.ready);
    rocks::Allocator& allocator = fixture.allocator;
    rocks::World& world = *fixture.world;
    REQUIRE(world.Initialize());
    auto actor = world.SpawnActor<EmptyActor>(rocks::SpawnParams{});
    REQUIRE(actor);
    auto body = world.AddComponent<SkeletalMeshComponent>(actor.Value());
    auto cloth = world.AddComponent<SkeletalMeshComponent>(actor.Value());
    auto sync = world.AddComponent<LodSyncComponent>(actor.Value());
    REQUIRE(body && cloth && sync);
    auto nameOf = [&](ObjectHandle handle) noexcept {
        rocks::String name(allocator);
        CHECK(world.Objects().GetName(world.Access(), handle, name));
        return name;
    };
    const rocks::String bodyName = nameOf(body.Value());
    const rocks::String clothName = nameOf(cloth.Value());
    auto target = [&](const rocks::String& name, LodSyncOption option) noexcept {
        LodSyncTarget value(allocator);
        CHECK(value.component.TryAssign(name.View()));
        value.option = option;
        return value;
    };
    auto rendered = [&](ObjectHandle handle) noexcept {
        auto lod = world.With<SkeletalMeshComponent>(
            handle, [](SkeletalMeshComponent& c) noexcept { return c.ForceRenderedSyncLod(); });
        return lod ? lod.Value() : -100;
    };
    // 메시 사본 전: 대상은 찾지만 LOD 수는 0이다. 같은 대상을 두 번 둘 수 있다(UE와 같다).
    {
        const LodSyncTarget targets[] = {target(bodyName, LodSyncOption::Drive),
                                         target(bodyName, LodSyncOption::Drive),
                                         target(clothName, LodSyncOption::Passive)};
        CHECK(world.With<LodSyncComponent>(sync.Value(), [&](LodSyncComponent& c) noexcept {
            REQUIRE(c.SetComponentsToSync(rocks::Span<const LodSyncTarget>(targets, 3)));
            CHECK(c.SyncedComponents().Size() == 3 && c.DriveComponents().Size() == 2);
            CHECK(c.CurrentNumLods() == 0);
        }));
    }
    // 사본이 붙은 뒤 UpdateLod가 LOD 수를 다시 센다(몸 3, 옷 2).
    auto apply = [&](ObjectHandle handle, uint32 lodCount) noexcept {
        auto shared = assets.ReadWithLods(allocator, lodCount);
        return shared && world
                             .With<SkeletalMeshComponent>(
                                 handle,
                                 [&](SkeletalMeshComponent& c) noexcept -> rocks::Result<void> {
                                     SoftObjectRef<SkinnedAsset> hero(allocator);
                                     if (auto assigned = hero.TryAssign(HeroAsset, {}); !assigned) {
                                         return assigned;
                                     }

                                     if (auto set = c.SetSkinnedAsset(hero); !set) {
                                         return set;
                                     }

                                     return c.ApplyLoadedSkinnedMesh(HeroAsset, shared);
                                 })
                             .IsOk();
    };
    REQUIRE(apply(body.Value(), 3) && apply(cloth.Value(), 2));
    CHECK(world.With<SkeletalMeshComponent>(
        body.Value(), [](SkeletalMeshComponent& c) noexcept { c.SetDesiredLodFromRender(2); }));
    CHECK(world.With<LodSyncComponent>(sync.Value(), [](LodSyncComponent& c) noexcept {
        c.UpdateLod();
        CHECK(c.CurrentNumLods() == 3);
    }));
    CHECK(rendered(body.Value()) == 2 && rendered(cloth.Value()) == 1);
    // 범위 밖 streaming 요청은 자기 LOD 수로 잘린다(UE SetForceStreamedLOD).
    CHECK(world.With<SkeletalMeshComponent>(cloth.Value(), [](SkeletalMeshComponent& c) noexcept {
        CHECK(c.SyncStreamedLod() == 1);
        c.SetSyncStreamedLod(9);
        CHECK(c.SyncStreamedLod() == 1);
        c.SetSyncStreamedLod(-5);
        CHECK(c.SyncStreamedLod() == -1);
    }));
    // 없는 이름의 대응은 Warning 뒤 쓰지 않는다.
    {
        LodSyncMapping mapping(allocator);
        REQUIRE(mapping.component.TryAssign("NoSuchComponent"));
        REQUIRE(mapping.mapping.TryPushBack(1));
        CHECK(world.With<LodSyncComponent>(sync.Value(), [&](LodSyncComponent& c) noexcept {
            REQUIRE(c.SetCustomLodMapping(rocks::Span<const LodSyncMapping>(&mapping, 1)));
            c.UpdateLod();
        }));
        CHECK(rendered(body.Value()) == 2 && rendered(cloth.Value()) == 1);
    }
    // 대상 파괴: 다시 찾으면 그 이름은 Warning 뒤 빠지고, 떼는 간선은 StaleHandle로 조용히 넘긴다.
    REQUIRE(world.DestroyComponent(cloth.Value()));
    REQUIRE(world.Tick(1.0 / 60.0));
    {
        const LodSyncTarget targets[] = {target(bodyName, LodSyncOption::Drive),
                                         target(clothName, LodSyncOption::Passive)};
        CHECK(world.With<LodSyncComponent>(sync.Value(), [&](LodSyncComponent& c) noexcept {
            REQUIRE(c.SetComponentsToSync(rocks::Span<const LodSyncTarget>(targets, 2)));
            CHECK(c.SyncedComponents().Size() == 1 && c.SyncedComponents()[0] == body.Value());
        }));
    }
    // 대상이 남은 채 World를 끝낸다(철거 중 해제는 간선을 떼지 않는다).
    REQUIRE(world.Shutdown());
}

} // namespace skinned_mesh_component_tests_file
} // namespace rocks::test
