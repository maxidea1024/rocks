#pragma once

#include <AssetRuntime/AssetDiagnosticCode.h>
#include <Core/Math/Rotator.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Object/ModuleRegistration.h>
#include <Prefab/PrefabArchetype.h>
#include <Prefab/PrefabBody.h>
#include <Prefab/PrefabInstance.h>
#include <Prefab/PrefabModule.h>
#include <Prefab/PrefabOverride.h>
#include <Prefab/PrefabRevision.h>
#include <Prefab/PrefabSpawn.h>
#include <TestSupport/Test.h>
#include <World/Actor.generated.h>
#include <World/Level.generated.h>
#include <World/SceneComponent.generated.h>
#include <World/World.h>
#include <WorldTestFixtures/PrefabFixture.generated.h>
#include <WorldTestFixtures/SaveFixture.generated.h>
#include <WorldTestFixtures/SubobjectFixture.generated.h>

// 추적 인스턴스 시험이 함께 쓰는 장면과 도우미다(PrefabInstanceTests·PrefabInstanceRemovalTests).
namespace rocks::prefab_instance_test_support {

using world_fixture::PrefabHookActor;

// WorldTestFixtures 타입을 등록한다(모듈 생성 헤더는 PrefabInstanceTestScene.cpp만 include한다).
Result<void> RegisterInstanceFixtureTypes(ModuleRegistration& modules) noexcept;

inline constexpr uint64 InstanceContextKind = 0x50494e53ull;
inline constexpr AssetId InstanceAsset{Guid{0x50494e41, 1}};
// 시험이 정하는 인스턴스 Guid다.
inline constexpr Guid FirstInstance{0x50494e47, 1};
inline constexpr Guid SecondInstance{0x50494e47, 2};
inline constexpr Guid ThirdInstance{0x50494e47, 3};
// override 추가 노드와 원형에 없는 NodeGuid다.
inline constexpr Guid AddedNode{0x50494e4e, 1};
inline constexpr Guid UnknownNode{0x50494e4e, 2};
// spawn 원점 x(cm)다.
inline constexpr double SpawnX = 100.0;
// 앵커 시험의 원형 root 위치(cm)·이동 뒤 높이(cm)다.
inline constexpr double RootX = 10.0;
inline constexpr double MovedZ = 50.0;
// 위치·행렬 비교 허용 오차다.
inline constexpr double Tolerance = 1.0e-9;

// 원형을 만드는 World(source)와 spawn 대상 World(target), 편집기 구성 PrefabWorld다.
struct InstanceScene {
    explicit InstanceScene(uint64 context, WorldKind kind = WorldKind::Game) noexcept
        : types(allocator), modules(types, allocator), cache(allocator) {
        registered = RegisterWorldTypes(modules).IsOk() && RegisterPrefabTypes(modules).IsOk() &&
                     RegisterInstanceFixtureTypes(modules).IsOk();
        source = MakeWorld("InstanceSource", context * 2, WorldKind::Game);
        target = MakeWorld("InstanceTarget", context * 2 + 1, kind);
    }

    ~InstanceScene() {
        PrefabHookActor::SetAwakeHook(nullptr, nullptr);
        prefabs.Reset();
        if (target.Get() != nullptr && targetReady) {
            CHECK(target->Shutdown());
        }

        if (source.Get() != nullptr && sourceReady) {
            CHECK(source->Shutdown());
        }

        target.Reset();
        source.Reset();
        cache.Clear();
        CHECK(modules.Unregister().IsOk());
    }

    UniquePtr<World> MakeWorld(const char* name, uint64 context, WorldKind kind) noexcept {
        WorldDesc desc;
        desc.name = name;
        desc.kind = kind;
        desc.context = {InstanceContextKind, context};
        desc.timeStep = {1.0 / 60.0, 0.25, 8};
        auto made = UniquePtr<World>::TryMake(allocator, allocator, types, desc);
        return made ? Move(made.Value()) : UniquePtr<World>();
    }

    bool Ready() noexcept {
        if (!registered || source.Get() == nullptr || target.Get() == nullptr) {
            return false;
        }

        sourceReady = source->Initialize().IsOk();
        targetReady = target->Initialize().IsOk();
        auto level = sourceReady ? source->CreateLevel("Source")
                                 : Result<ObjectHandle>::Failure(ErrorCode::InvalidArgument);
        if (!targetReady || !level) {
            return false;
        }

        sourceLevel = level.Value();
        PrefabWorldDesc desc;
        desc.world = target.Get();
        desc.cache = &cache;
        desc.configuration = ClassDefaultsConfiguration::Editor;
        auto made = PrefabWorld::Create(allocator, desc);
        if (!made) {
            return false;
        }

        prefabs = Move(made.Value());
        return true;
    }

    template <class T>
    ObjectHandle Author() noexcept {
        SpawnParams params;
        params.level = sourceLevel;
        auto actor = source->SpawnActor<T>(params);
        CHECK(actor);
        return actor ? actor.Value() : ObjectHandle{};
    }

    SharedPtr<const PrefabArchetype> Make(Span<const ObjectHandle> roots) noexcept {
        PrefabBodyEncodeResult encoded(allocator);
        if (!EncodePrefabBody(allocator, source->Objects(), types, source->Access(), roots, {},
                              encoded)) {
            return {};
        }

        PrefabArchetypeInput input(allocator);
        input.asset = InstanceAsset;
        input.contentRevision =
            ComputePrefabContentRevision(encoded.bytes.View(), encoded.nodeInfo.View());
        input.objectCount = encoded.description.objectCount;
        if (!input.body.TryAppend(encoded.bytes.View()) ||
            !input.nodeInfo.TryAppend(encoded.nodeInfo.View()) ||
            !input.bodyTypes.TryAppend(encoded.description.types.View()) ||
            !input.bodySubobjects.TryAppend(encoded.description.subobjects.View())) {
            return {};
        }

        auto key = ComputePrefabResolvedRevision(
            allocator, types, ClassDefaultsConfiguration::Editor,
            PrefabResolveKeyInput{input.contentRevision, input.objectCount, input.bodyTypes.View(),
                                  input.bodySubobjects.View()});
        if (!key) {
            return {};
        }

        input.resolvedRevision = key.Value();
        auto made = ResolvePrefabArchetype(allocator, types, ClassDefaultsConfiguration::Editor,
                                           Move(input));
        return made ? Move(made.Value()) : SharedPtr<const PrefabArchetype>();
    }

    SpawnPrefabParams Tracked(Guid instance) noexcept {
        SpawnPrefabParams params;
        params.level = target->PersistentLevel();
        params.instanceGuid = instance;
        params.tracked = true;
        return params;
    }

    bool Frame() noexcept {
        return target->Tick(1.0 / 60.0).IsOk();
    }

    SystemAllocator allocator;
    TypeRegistry types;
    ModuleRegistration modules;
    PrefabArchetypeCache cache;
    bool registered = false;
    bool sourceReady = false;
    bool targetReady = false;
    UniquePtr<World> source;
    UniquePtr<World> target;
    UniquePtr<PrefabWorld> prefabs;
    ObjectHandle sourceLevel;
};

inline bool Near(double left, double right) noexcept {
    const double delta = left - right;
    return delta < Tolerance && delta > -Tolerance;
}

inline ObjectHandle RootOf(World& world, ObjectHandle actor) noexcept {
    auto root =
        world.With<Actor>(actor, [](Actor& value) noexcept { return value.RootComponent(); });
    return root ? root.Value() : ObjectHandle{};
}

inline Transform RelativeOf(World& world, ObjectHandle scene) noexcept {
    auto relative = world.With<SceneComponent>(
        scene, [](SceneComponent& value) noexcept { return value.RelativeTransform(); });
    return relative ? relative.Value() : Transform::Identity();
}

inline Mat4d WorldMatrixOf(World& world, ObjectHandle scene) noexcept {
    auto matrix = world.With<SceneComponent>(
        scene, [](SceneComponent& value) noexcept { return value.WorldMatrix(); });
    return matrix ? matrix.Value() : Mat4d();
}

inline bool SameTransform(const Transform& left, const Transform& right) noexcept {
    return left.translation == right.translation && left.rotation == right.rotation &&
           left.scale == right.scale;
}

// source Actor의 root relative를 relative로 둔다(원형에 들어간다).
inline bool PlaceSourceRoot(InstanceScene& scene, ObjectHandle actor,
                            const Transform& relative) noexcept {
    return scene.source
        ->With<SceneComponent>(
            RootOf(*scene.source, actor),
            [&](SceneComponent& value) noexcept { return value.SetRelativeTransform(relative); })
        .IsOk();
}

// archetype 원형 루트 k의 NodeGuid다.
inline Guid RootNode(const PrefabArchetype& archetype, usize k) noexcept {
    return archetype.NodeInfo()[archetype.Roots()[k]].node;
}

// 원형 노드 주소 전부를 둔 집합을 시작한다.
inline bool BeginSet(const PrefabArchetype& archetype, PrefabOverrideSet& set) noexcept {
    for (const PrefabNodeInfo& info : archetype.NodeInfo()) {
        PrefabNodeAddress address(set.addresses.GetAllocator());
        address.node = info.node;
        if (!set.addresses.TryPushBack(Move(address))) {
            return false;
        }
    }

    set.archetypeNodes = static_cast<uint32>(set.addresses.Size());
    return true;
}

// 최상위 추가 Actor 노드 하나(Record 없음)를 둔다.
inline bool AddRootActor(PrefabOverrideSet& set, TypeId type, Guid node) noexcept {
    PrefabNodeAddress address(set.addresses.GetAllocator());
    address.node = node;
    PrefabAddedNode added(set.added.GetAllocator());
    added.kind = PrefabAddedNodeKind::Object;
    added.type = type;
    return set.addresses.TryPushBack(Move(address)).IsOk() &&
           set.added.TryPushBack(Move(added)).IsOk();
}

} // namespace rocks::prefab_instance_test_support
