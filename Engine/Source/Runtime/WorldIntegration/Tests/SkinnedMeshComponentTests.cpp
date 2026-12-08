#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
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
#include <WorldIntegration/Components/MeshComponent.generated.h>
#include <WorldIntegration/Components/SkeletalMeshComponent.generated.h>
#include <WorldIntegration/Components/SkeletalMeshComponent.h>
#include <WorldIntegration/Components/SkinnedMeshComponent.generated.h>
#include <WorldIntegration/WorldIntegrationTypes.h>
#include <math.h>

// skinned 메시 컴포넌트 CM7a 시험이다(Docs/Design/EngineRuntime 38.10절 1): 기본값, setter 검증,
// 리플렉션 형태와 저장 왕복.
namespace rocks::test {
namespace skinned_mesh_component_tests_file {

namespace {

constexpr rocks::AssetId HeroAsset{rocks::Guid{0x4845524f00000000ull, 1}};
constexpr int32 TooManyLods = static_cast<int32>(rocks::SkeletalMeshMaxLods);

ErrorCode ErrorOf(const Result<void>& result) noexcept {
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
    // 빌드는 displayBones 하나 더)를 더한다.
    constexpr usize SkinnedEditorFields = ROCKS_WITH_EDITOR_DATA ? 1 : 0;
    constexpr usize SkinnedFields = 70 + 31 + SkinnedEditorFields;
    const Expected expected[] = {
        {rocks::ObjectTypeIdOf<rocks::SkinnedMeshComponent>(),
         rocks::ObjectTypeIdOf<rocks::MeshComponent>(), SkinnedFields, true},
        {rocks::ObjectTypeIdOf<SkeletalMeshComponent>(),
         rocks::ObjectTypeIdOf<rocks::SkinnedMeshComponent>(), SkinnedFields, false},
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
    }

    REQUIRE(world.Shutdown());
}

} // namespace skinned_mesh_component_tests_file
} // namespace rocks::test
