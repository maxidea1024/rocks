#pragma once

#include <Animation/Skeleton.generated.h>
#include <Animation/Skeleton.h>
#include <Config/ConfigContext.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Text/NamePool.h>
#include <Core/Math/Rotator.h>
#include <Core/Memory/UniquePtr.h>
#include <Mesh/SkeletalMesh/Clothing/ClothingData.h>
#include <Mesh/SkeletalMesh/SkeletalMesh.generated.h>
#include <Mesh/SkeletalMesh/SkeletalMesh.h>
#include <Mesh/SkeletalMesh/SkinnedAsset.generated.h>
#include <Meta/TypeSchema.h>
#include <ObjectSerialization/ObjectGraph.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>
#include <World/Actor.generated.h>
#include <World/Component.generated.h>
#include <World/Level.generated.h>
#include <World/Primitives/PrimitiveComponent.generated.h>
#include <World/SceneComponent.generated.h>
#include <World/World.h>
#include <World/WorldSettings.generated.h>
#include <World/WorldSettings.h>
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
#include <WorldIntegration/Physics/PhysicsAssetShared.h>
#include <WorldIntegration/WorldIntegrationSettings.h>
#include <WorldIntegration/WorldIntegrationTypes.h>
#include <math.h>
#include <string.h>

// skinned 메시 컴포넌트 시험 공용 도구다(Docs/Design/EngineRuntime 38.14절): World·에셋 fixture,
// 시험 메시·클립 공유 사본, 설정 문맥. SkinnedMesh·SkeletalMesh·PoseableMesh·LodSync 시험 파일이
// 함께 쓴다.
namespace rocks::test::skinned_mesh_component_tests_file {

constexpr rocks::AssetId HeroAsset{rocks::Guid{0x4845524f00000000ull, 1}};
constexpr rocks::AssetId VillainAsset{rocks::Guid{0x4845524f00000000ull, 2}};
constexpr rocks::AssetId ClipAsset{rocks::Guid{0x434c495000000000ull, 1}};
constexpr rocks::AssetId OtherClipAsset{rocks::Guid{0x434c495000000000ull, 2}};
constexpr rocks::AssetId ThirdClipAsset{rocks::Guid{0x434c495000000000ull, 3}};
constexpr rocks::AssetId SkeletonAsset{rocks::Guid{0x534b454c00000000ull, 1}};
constexpr rocks::AssetId OtherSkeletonAsset{rocks::Guid{0x534b454c00000000ull, 2}};
// ReadWithLods가 주는 LOD 화면 크기 문턱이다. LOD 0이 1이고 LOD마다 절반이다.
constexpr float FirstLodScreenSize = 1.0f;
constexpr float LodHysteresis = 0.05f;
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
        : worldAllocator(allocator), types(allocator), modules(types, allocator) {
        registered = rocks::RegisterWorldIntegrationTypes(modules).IsOk();
        if (registered) {
            auto token = rocks::RegisterNativeClass<EmptyActor>(types);
            registered = token.IsOk();
            if (token) {
                emptyToken = token.Value();
            }
        }

        MakeWorld(kind, nullptr);
    }

    // World를 새로 만든다. settings가 있으면 World가 그 문맥의 설정을 읽는다.
    void MakeWorld(rocks::WorldKind kind, rocks::config::ConfigContext* settings) noexcept {
        rocks::WorldDesc desc;
        desc.name = "Skinned";
        desc.settings = settings;
        desc.context = {0x534b494eull, 1};
        desc.timeStep = {1.0 / 60.0, 0.25, 8};
        desc.kind = kind;
        auto created =
            rocks::UniquePtr<rocks::World>::TryMake(allocator, worldAllocator, types, desc);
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
    // World가 쓴다. 실패를 켜지 않으면 그대로 통과한다.
    rocks::test::NFailAllocator worldAllocator;
    rocks::TypeRegistry types;
    rocks::ModuleRegistration modules;
    rocks::TypeRegistrationToken emptyToken{};
    bool registered = false;
    rocks::UniquePtr<rocks::World> world;
};

constexpr double Tolerance = 1.0e-6;
// 시험 메시 상자 (10, 20, 50) 반 크기의 대각선 길이다.
inline const double HalfDiagonal = sqrt(3000.0);
constexpr rocks::AssetId OtherAsset{rocks::Guid{0x4f54484552000000ull, 2}};
constexpr rocks::AssetId RedAsset{rocks::Guid{0x5245440000000000ull, 3}};

inline bool Near(double value, double expected) noexcept {
    return fabs(value - expected) <= Tolerance;
}

// Poseable 시험 허용 오차다(local은 float — 회전 합성의 반올림).
constexpr double PoseTolerance = 1.0e-3;

inline bool PoseClose(const rocks::Vec3d& value, double x, double y, double z) noexcept {
    return fabs(value.x - x) < PoseTolerance && fabs(value.y - y) < PoseTolerance &&
           fabs(value.z - z) < PoseTolerance;
}

inline bool NearPoint(const rocks::Vec3d& value, double x, double y, double z) noexcept {
    return Near(value.x, x) && Near(value.y, y) && Near(value.z, z);
}

// 이름 pool을 쓰는 에셋 Registry 선택이다(본·소켓 원문 질의 — 38.6절).
inline rocks::RegistryOptions NamedRegistry(rocks::NamePool& pool) noexcept {
    rocks::RegistryOptions options;
    options.names = &pool;
    return options;
}

// 에셋 Registry의 SkeletalMesh(슬롯 둘)와 독립 Skeleton이다(38.5절 원본). 본은 root·arm, 소켓
// grip(arm), 스켈레톤 커브는 morph 커브 Smile 하나와 머티리얼 커브 Tint 하나다. 메시 bounds는
// 상자 (−10, −20, 0)–(10, 20, 100)이다(확장 없음 — 반지름은 UE CalculateExtendedBounds처럼 반
// 대각선 √3000).
struct SkinnedAssets {
    // fixture는 allocator·types를 가진 시험 묶음이다(Fixture, render scene SceneRig).
    template <class Rig>
    explicit SkinnedAssets(Rig& fixture) noexcept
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
    // clothLodMask가 0이 아니면 천 데이터 하나(AddTestCloth)를 두고, 비트 LOD는 천 섹션 하나(천
    // 데이터 0번)를 둔다. editCloth가 있으면 만든 천 데이터와 editContext로 부른다(이름·설정
    // 바꾸기).
    // 메시의 소켓과 최소 LOD를 없앤다. 소켓이 있는 본은 LOD가 빼도 계산하고, 최소 LOD보다 세밀한
    // LOD는 고를 수 없다. LOD를 바꾸는 시험은 ReadWithLods 앞에 부른다.
    bool AllowEveryLod() noexcept {
        auto borrowed = Write();
        rocks::SkeletalMesh* const mesh = borrowed ? Get(borrowed.Value()) : nullptr;
        if (mesh == nullptr) {
            return false;
        }

        mesh->sockets.Clear();
        mesh->minLod.defaultValue = 0;
        return true;
    }

    rocks::SharedPtr<const rocks::SkinnedMeshShared> ReadWithLods(
        rocks::Allocator& allocator, uint32 lodCount, uint32 noDataMask = 0,
        rocks::AssetId skeletonId = {}, bool rootOnlyLastLod = false, uint32 clothLodMask = 0,
        rocks::SharedPtr<const rocks::PhysicsAssetShared> physics = {}, uint16 clothBone = 0,
        void (*editCloth)(rocks::ClothingSimulationData&, const void*) noexcept = nullptr,
        const void* editContext = nullptr) noexcept {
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
        float screenSize = FirstLodScreenSize;
        for (uint32 lod = 0; lod < lodCount; ++lod) {
            if (!shared.lodThresholds.TryPushBack(
                    rocks::SkinnedMeshLodThreshold{screenSize, LodHysteresis})) {
                return {};
            }

            screenSize *= 0.5f;
            rocks::SkinnedMeshLodInfo info(allocator);
            // skinning 본은 늘 필요 본 안에 있다.
            const uint16 bones[] = {0, 1};
            const rocks::Span<const uint16> used(bones,
                                                 rootOnlyLastLod && lod + 1 == lodCount ? 1 : 2);
            if (!info.boneMap.TryAppend(used) || !info.requiredBones.TryAppend(used) ||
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
            if (((clothLodMask >> lod) & 1u) != 0 && !info.clothDataIndices.TryPushBack(0)) {
                return {};
            }

            if (!shared.lods.TryPushBack(rocks::Move(info))) {
                return {};
            }
        }

        // 본마다 항등 inverse bind다(본 수와 같아야 천 문맥이 skinning 행렬을 채운다).
        const float identity[16] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
        const usize boneCount = shared.bones.RawBoneCount();
        if (!shared.inverseBindMatrices.TryResize(boneCount * sizeof(identity))) {
            return {};
        }

        for (usize bone = 0; bone < boneCount; ++bone) {
            memcpy(shared.inverseBindMatrices.Data() + bone * sizeof(identity), identity,
                   sizeof(identity));
        }

        shared.physicsAsset = rocks::Move(physics);
        if (clothLodMask != 0 && !AddTestCloth(allocator, lodCount, clothLodMask, shared, clothBone,
                                               editCloth, editContext)) {
            return {};
        }

        return rocks::SharedPtr<const rocks::SkinnedMeshShared>(rocks::Move(made.Value()));
    }

    // 천 시험용 천 데이터 하나를 shared.cloth에 더한다: 한 변 TestClothSide cm 정사각형 두
    // 삼각형(감김 +z, 정점마다 루트 본 weight 1), 앞 두 정점은 최대 거리 0(고정), 나머지는
    // TestClothFree다. clothLodMask 비트 메시 LOD는 천 LOD 0, 나머지는 ClothNoLod다. 충돌 없음.
    // clothBone이 0이 아니면 정점 weight를 그 메시 본에 둔다(기준 본은 그대로 루트). editCloth가
    // 있으면 다 만든 천 데이터와 editContext로 부른다.
    static bool AddTestCloth(rocks::Allocator& allocator, uint32 lodCount, uint32 clothLodMask,
                             rocks::SkinnedMeshShared& shared, uint16 clothBone = 0,
                             void (*editCloth)(rocks::ClothingSimulationData&,
                                               const void*) noexcept = nullptr,
                             const void* editContext = nullptr) noexcept {
        constexpr float TestClothSide = 10.0f;
        constexpr float TestClothFree = 1000.0f;
        auto cloth = shared.cloth.TryEmplaceBack(allocator);
        if (!cloth) {
            return false;
        }

        // 로드 사본의 천 실행 사본에 바로 채운다(13.3.14절).
        rocks::ClothingSimulationData& data = cloth.Value()->data;
        auto lod = data.lods.TryEmplaceBack(allocator);
        if (!lod) {
            return false;
        }

        rocks::ClothSimMesh& mesh = lod.Value()->simMesh;
        const rocks::Vec3 positions[] = {rocks::Vec3(0.0f, 0.0f, 0.0f),
                                         rocks::Vec3(TestClothSide, 0.0f, 0.0f),
                                         rocks::Vec3(0.0f, TestClothSide, 0.0f),
                                         rocks::Vec3(TestClothSide, TestClothSide, 0.0f)};
        const uint32 indices[] = {0, 1, 2, 2, 1, 3};
        const float maxDistances[] = {0.0f, 0.0f, TestClothFree, TestClothFree};
        if (!mesh.positions.TryAppend(rocks::Span<const rocks::Vec3>(positions, 4)) ||
            !mesh.indices.TryAppend(rocks::Span<const uint32>(indices, 6))) {
            return false;
        }

        for (usize vertex = 0; vertex < 4; ++vertex) {
            rocks::ClothVertexBones bones;
            bones.influenceCount = 1;
            // 천 본 번호다(usedBoneIndices 칸 — clothBone이면 1번 칸).
            bones.boneIndices[0] = clothBone != 0 ? 1 : 0;
            bones.boneWeights[0] = 1.0f;
            if (!mesh.normals.TryPushBack(rocks::Vec3(0.0f, 0.0f, 1.0f)) ||
                !mesh.boneData.TryPushBack(bones)) {
                return false;
            }
        }

        auto weights = mesh.weightMaps.TryEmplaceBack(allocator);
        if (!weights) {
            return false;
        }

        weights.Value()->target = rocks::ClothWeightTarget::MaxDistance;
        if (!weights.Value()->values.TryAppend(rocks::Span<const float>(maxDistances, 4))) {
            return false;
        }

        mesh.maxBoneWeights = 1;
        for (uint32 meshLod = 0; meshLod < lodCount; ++meshLod) {
            if (!data.lodMap.TryPushBack(
                    ((clothLodMask >> meshLod) & 1u) != 0 ? 0 : rocks::ClothNoLod)) {
                return false;
            }
        }

        if (!data.usedBoneNames.TryPushBack(rocks::Name{}) ||
            !data.usedBoneIndices.TryPushBack(0)) {
            return false;
        }

        if (clothBone != 0 && (!data.usedBoneNames.TryPushBack(rocks::Name{}) ||
                               !data.usedBoneIndices.TryPushBack(clothBone))) {
            return false;
        }

        data.referenceBoneIndex = 0;
        if (editCloth != nullptr) {
            editCloth(data, editContext);
        }

        return true;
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
inline rocks::SharedPtr<const rocks::AnimationClipShared> MakeClip(rocks::Allocator& allocator,
                                                                   const rocks::Skeleton& skeleton,
                                                                   rocks::AssetId skeletonId,
                                                                   bool additive = false) noexcept {
    auto made = rocks::SharedPtr<rocks::AnimationClipShared>::TryMake(allocator, allocator);
    if (!made) {
        return {};
    }

    rocks::AnimationClipShared& clip = *made.Value();
    clip.skeleton = skeletonId;
    clip.additiveType = additive ? rocks::AdditiveType::LocalSpace : rocks::AdditiveType::None;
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
inline rocks::SharedPtr<const rocks::AnimationClipShared>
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
        if (!clip.events.TryPushBack(rocks::Move(step)) ||
            !clip.events.TryPushBack(rocks::Move(swing))) {
            return {};
        }
    }

    return rocks::SharedPtr<const rocks::AnimationClipShared>(rocks::Move(made.Value()));
}

// 설정 문맥(CVar 읽기 — 이 스레드에 묶인다)과 WorldIntegration CVar 등록이다. 래그돌 물리 상태
// 생성도 CVar를 읽으므로(physics.ragdoll.enabled) 래그돌 시험 rig도 갖는다.
struct SettingsFixture {
    explicit SettingsFixture(Fixture& fixture) noexcept
        : SettingsFixture(fixture.allocator, fixture.types) {
    }

    SettingsFixture(rocks::Allocator& allocator, rocks::TypeRegistry& types) noexcept
        : names(allocator), objects(allocator, types, {0x534b4346ull, 1}, NamedRegistry(names)) {
        ready = names.Initialize(rocks::NamePoolConfig{}).IsOk();
        rocks::config::ConfigContextOptions options;
        options.releaseRules = false;
        auto made = rocks::UniquePtr<rocks::config::ConfigContext>::TryMake(allocator, allocator,
                                                                            objects, options);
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

inline bool SameMatrix(const rocks::SkinningMatrix& left,
                       const rocks::SkinningMatrix& right) noexcept {
    return memcmp(&left, &right, sizeof(left)) == 0;
}

} // namespace rocks::test::skinned_mesh_component_tests_file
