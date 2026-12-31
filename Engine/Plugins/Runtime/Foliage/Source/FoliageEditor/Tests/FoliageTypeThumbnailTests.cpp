// 식생 타입의 썸네일 시험이다(Docs/Design/Foliage 11.12절 FL3a7c): 메시 타입은 메시와 재질, 액터
// 타입은 그 클래스의 Actor를 무대에 놓음, 놓을 것이 없는 타입, 로드를 마치기 전에 부숨.
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA
#include "../../../../../../Source/Editor/EditorViewport/Tests/FakeThumbnailStage.h"
#include "../../Foliage/Tests/FoliageDisplayTestSupport.h"
#include "../Private/Assets/FoliageTypeThumbnail.h"

#include <Base/InitializerList.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Move.h>
#include <EditorFramework/Thumbnails/AssetThumbnailExtension.h>
#include <Foliage/Display/FoliageMeshLook.h>
#include <Material/MaterialBase.generated.h>
#include <Material/MaterialInstance.generated.h>
#include <Material/MaterialInstance.h>
#include <Object/NativeClass.h>
#include <TestSupport/Test.h>
#include <WorldIntegration/Actors/StaticMeshActor.generated.h>
#include <WorldIntegration/Actors/StaticMeshActor.h>
#include <WorldIntegration/Components/StaticMeshComponent.generated.h>
#include <WorldIntegration/Components/StaticMeshComponent.h>

namespace rocks::test::foliage_type_thumbnail_tests_file {

using editor::AssetThumbnailArgs;
using editor::AssetThumbnailJob;
using editor::AssetThumbnailStage;
using editor_viewport_test::FakeThumbnailStage;

namespace {

using namespace rocks::test::foliage_display;

constexpr uint64 PaintId = 0x7f28;
constexpr int32 PictureSize = 256;
// 타입, 메시, 메시가 부르는 것의 순으로 읽는다. 넉넉히 둔 상한이다.
constexpr uint32 MaxRounds = 8;

// 태어날 때 PlantMesh를 다는 Actor다.
class ThumbnailBush final : public Actor {
    ROCKS_NATIVE_TYPE(ThumbnailBush, Actor, 0x3b1f7c0a52d94e68ull, 0x8f05d1c6a7e34b92ull)

public:
    explicit ThumbnailBush(Allocator& allocator) noexcept : Actor(allocator) {
    }

protected:
    Result<void> OnAwake() noexcept override {
        const auto mesh = GetWorld().AddComponent<StaticMeshComponent>(Handle());
        return mesh ? GetWorld().With<StaticMeshComponent>(
                          mesh.Value(),
                          [](StaticMeshComponent& value) noexcept {
                              SoftObjectRef<StaticMesh> plant(FoliageAllocator());
                              auto set = plant.TryAssign(asset_test::FixedId(PlantMesh), {});
                              return set ? value.SetStaticMesh(plant) : Move(set);
                          })
                    : Result<void>::Failure(mesh.Error());
    }
};

// ThumbnailBush를 등록하고, World가 사라진 뒤에 뺀다. plants 뒤, bench 앞에 만든다.
struct BushRegistration {
    explicit BushRegistration(TypeRegistry& registry) noexcept
        : types(registry), token(RegisterNativeClass<ThumbnailBush>(registry)) {
    }

    ~BushRegistration() {
        if (token) {
            CHECK(types.Unregister(token.Value()));
        }
    }

    BushRegistration(const BushRegistration&) = delete;
    BushRegistration& operator=(const BushRegistration&) = delete;

    TypeRegistry& types;
    Result<TypeRegistrationToken> token;
};

struct ThumbnailBench {
    explicit ThumbnailBench(PlantAssets& plants, WorldKind kind = WorldKind::Editor) noexcept
        : assets(plants), rig(plants, kind) {
        REQUIRE(rig.isReady);
        stage.Emplace(*rig.world);
    }

    Result<UniquePtr<AssetThumbnailJob>> Make(uint64 id, TypeId type) noexcept {
        return MakeFoliageTypeThumbnail(
            {.allocator = FoliageAllocator(),
             .asset = asset_test::FixedId(id),
             .type = type,
             .assets = assets.cooked.manager.Get(),
             .stage = editor::AssetThumbnailStageLender::CreateLambda(
                 [this]() noexcept { return Result<AssetThumbnailStage*>::Success(&*stage); }),
             .maxSize = PictureSize});
    }

    // 준비가 끝나거나 실패할 때까지 로드를 돌린다.
    Result<bool> Prepare(AssetThumbnailJob& job, IntVec2& size) noexcept {
        for (uint32 round = 0; round < MaxRounds; ++round) {
            auto prepared = job.Prepare(size);
            if (!prepared || prepared.Value()) {
                return prepared;
            }

            CHECK(assets.cooked.Settle());
        }

        return Result<bool>::Success(false);
    }

    // 준비하지 못한 까닭이다.
    ErrorCode Refusal(uint64 id, TypeId type) noexcept {
        auto job = Make(id, type);
        CHECK(job);
        IntVec2 size;
        return job ? Prepare(*job.Value(), size).Error() : job.Error();
    }

    PlantAssets& assets;
    FoliageWorldRig rig;
    Optional<FakeThumbnailStage> stage;
};

const TypeId MeshType = GeneratedType<FoliageTypeStaticMesh>::Id();
const TypeId ActorType = GeneratedType<FoliageTypeActor>::Id();

} // namespace

// 메시를 타입의 재질로 놓고 메시의 크기에 맞춘다. 빈 재질 칸은 메시의 것이다. 부수면 무대가 빈다.
TEST(FoliageEditor_MeshTypeThumbnailShowsTheOverrides) {
    PlantAssets plants{0x464f4d31ull};
    ObjectRegistry& registry = *plants.env.source;
    auto package = NewPackage(registry, registry.OwnerAccess(), asset_test::FixedId(PaintId),
                              PackageKind::Cooked);
    REQUIRE(package);
    const ObjectHandle paint = asset_test::Make<MaterialInstance>(
        registry, GeneratedType<MaterialInstance>::Id(), package.Value().Handle(), "");
    REQUIRE(!paint.IsNull() && plants.cooked.Add(Move(package.Value()), PaintId));
    REQUIRE(plants.AddType(GrassType, [&](FoliageTypeStaticMesh& type) noexcept {
        const ObjectAccessContext access = registry.OwnerAccess();
        const ObjectHandle owner = type.Handle();
        CHECK(registry.InsertReferenceAt(access, owner, type.overrideMaterials, 0, {}));
        CHECK(registry.InsertReferenceAt(access, owner, type.overrideMaterials, 1, paint));
    }));
    REQUIRE(plants.cooked.Publish());
    ThumbnailBench bench(plants);
    {
        auto job = bench.Make(GrassType, MeshType);
        REQUIRE(job);
        IntVec2 size;
        const auto early = job.Value()->Prepare(size);
        CHECK(early && !early.Value() && bench.stage->Actors() == 0);

        const auto prepared = bench.Prepare(*job.Value(), size);
        REQUIRE(prepared && prepared.Value());
        CHECK(size == IntVec2(PictureSize, PictureSize) && bench.stage->Actors() == 1);
        // PlantAssets의 메시는 높이 20의 상자다.
        CHECK(bench.stage->pose.bounds.min.z == 0.0 && bench.stage->pose.bounds.max.z == 20.0);

        uint32 meshes = 0;
        bench.rig.world->ForEachActor([&](ObjectHandle actor) noexcept {
            const auto mesh = bench.rig.world->With<StaticMeshActor>(
                actor, [](const StaticMeshActor& value) noexcept {
                    return value.StaticMeshComponentHandle();
                });
            if (!mesh) {
                return; // World의 WorldSettings다
            }

            CHECK(mesh &&
                  bench.rig.world->With<StaticMeshComponent>(
                      mesh.Value(), [&](const StaticMeshComponent& value) noexcept {
                          ++meshes;
                          CHECK(value.GetStaticMesh().asset == asset_test::FixedId(PlantMesh));
                          REQUIRE(value.NumOverrideMaterials() == 2);
                          CHECK(value.OverrideMaterial(0)->IsNull());
                          CHECK(value.OverrideMaterial(1)->asset == asset_test::FixedId(PaintId));
                      }));
        });
        CHECK(meshes == 1);
        CHECK(job.Value()->Draw({}));
        const auto drawn = job.Value()->IsDrawn();
        CHECK(drawn && drawn.Value());
    }

    CHECK(bench.stage->Actors() == 0 && !bench.stage->isDrawing);
}

// 액터 타입은 그 클래스의 Actor를 놓는다. 정적 메시만 그리는 타입도 같다.
TEST(FoliageEditor_ActorTypeThumbnailShowsTheActor) {
    PlantAssets plants{0x464f4d32ull};
    const BushRegistration registration(plants.env.types);
    REQUIRE(registration.token);
    REQUIRE(plants.AddActorType(BushType, ClassRef<Actor>(ObjectTypeIdOf<ThumbnailBush>())) &&
            plants.cooked.Publish());
    // 태어나는 함수가 돌도록 게임 World를 쓴다.
    ThumbnailBench bench(plants, WorldKind::Game);
    auto job = bench.Make(BushType, ActorType);
    REQUIRE(job);
    IntVec2 size;
    const auto prepared = bench.Prepare(*job.Value(), size);
    REQUIRE(prepared && prepared.Value());
    CHECK(bench.stage->Actors() == 1 && bench.stage->pose.bounds.max.z == 20.0);
    job.Value().Reset();
    CHECK(bench.stage->Actors() == 0);
}

// 메시나 클래스가 비었거나 그릴 메시가 없으면 그림이 없는 에셋이고, 로드하다 부숴도 남는 것이 없다.
TEST(FoliageEditor_TypeThumbnailNeedsSomethingToShow) {
    PlantAssets plants{0x464f4d33ull};
    REQUIRE(plants.AddMeshType(GrassType, {}, [](FoliageTypeStaticMesh&) noexcept {}) &&
            plants.AddActorType(BushType, {}) &&
            plants.AddActorType(PieceType, ClassRef<Actor>::Of<Actor>()) &&
            plants.cooked.Publish());
    ThumbnailBench bench(plants);
    CHECK(bench.Refusal(GrassType, MeshType) == ErrorCode::Unsupported);
    CHECK(bench.Refusal(BushType, ActorType) == ErrorCode::Unsupported);
    CHECK(bench.Refusal(PieceType, ActorType) == ErrorCode::Unsupported);
    CHECK(bench.stage->Actors() == 0 && bench.stage->frames == 0);

    CHECK(bench.Make(GrassType, MeshType));
    CHECK(plants.cooked.Settle() && bench.stage->Actors() == 0);

    // 무대나 에셋을 로드할 곳이 없다.
    CHECK(MakeFoliageTypeThumbnail({.allocator = FoliageAllocator(),
                                    .asset = asset_test::FixedId(GrassType),
                                    .type = MeshType})
              .Error() == ErrorCode::NotReady);
}

} // namespace rocks::test::foliage_type_thumbnail_tests_file
#endif
