// Actor의 정적 메시만 그리는 식생(staticMeshOnly)의 도구 시험이다(Docs/Design/Foliage 9.9절, 9.11절
// FL2f): 메시 뽑기, 타입에 적기, 다시 적용할 때 자신의 다른 메시를 보지 않기, 켜고 끄기.
#include "FoliageActorStrokeTestSupport.h"

#include <Base/Compiler.h>
#include <Base/InitializerList.h>

#if ROCKS_WITH_EDITOR_DATA
#include <FoliageTools/Actors/FoliageActorEdits.h>
#include <FoliageTools/Actors/FoliageActorTraits.h>
#include <FoliageTools/Actors/FoliageActorPieces.h>
#include <FoliageTools/Actors/FoliageActorProbe.h>
#include <Material/MaterialInstance.generated.h>
#include <Material/MaterialInstance.h>
#include <WorldIntegration/Components/InstancedStaticMeshComponent.generated.h>
#include <WorldIntegration/Components/InstancedStaticMeshComponent.h>
#include <WorldIntegration/Components/StaticMeshComponent.generated.h>
#include <WorldIntegration/Components/StaticMeshComponent.h>

namespace rocks::test::foliage_actor_piece_tests_file {

namespace {

using namespace rocks::test::foliage_actor_stroke;

constexpr uint64 PaintId = 0x7f28;
constexpr uint64 StoredTypeId = 0x7f29;
constexpr uint64 UnknownId = 0x7f2e;
constexpr double Upper = 30.0;

template <class Asset>
SoftObjectRef<Asset> Refer(uint64 id) noexcept {
    SoftObjectRef<Asset> reference(FoliageAllocator());
    CHECK(reference.TryAssign(asset_test::FixedId(id), StringView()));
    return reference;
}

// 크기를 재는 미리보기 Actor에 컴포넌트를 더해 가며 뽑아 본다.
struct ProbeBench : ActorBench {
    ProbeBench() noexcept : probe(FoliageActorProbe::Begin(Current(), source.actorClass)) {
        REQUIRE(probe);
        World& world = Current();
        world.ForEachActorWithPreviews([&](ObjectHandle each) noexcept {
            actor = world.IsEditorPreviewActor(each) ? each : actor;
        });
    }

    // place에 PlantMesh를 그리는 컴포넌트를 더하고 edit로 고친다.
    template <class Part, class Edit>
    void AddMesh(const Vec3d& place, Edit&& edit) noexcept {
        auto added = Current().AddComponent<Part>(actor);
        REQUIRE(added);
        REQUIRE(Current().With<Part>(added.Value(), [&](Part& part) noexcept -> Result<void> {
            if (auto set = part.SetStaticMesh(Refer<StaticMesh>(PlantMesh)); !set) {
                return set;
            }

            if (auto moved = part.SetRelativeLocation(place); !moved) {
                return moved;
            }

            edit(part);
            return Result<void>::Success();
        }));
    }

    Array<CapturedFoliagePiece> Capture() noexcept {
        auto pieces = probe.Value().CapturePieces();
        CHECK(pieces);
        return pieces ? Move(pieces.Value()) : Array<CapturedFoliagePiece>(FoliageAllocator());
    }

    Result<FoliageActorProbe> probe;
    ObjectHandle actor;
};

void KeepMesh(StaticMeshComponent&) noexcept {
}

// 연 에셋의 표다.
class TableOpener final : public FoliageAssetOpener {
public:
    void Add(uint64 id, ObjectHandle asset) noexcept {
        CHECK(ids_.TryPushBack(asset_test::FixedId(id)) && assets_.TryPushBack(asset));
    }

    Result<ObjectHandle> Open(const AssetId& asset, StringView) noexcept override {
        for (usize index = 0; index < ids_.Size(); ++index) {
            if (ids_[index] == asset) {
                return Result<ObjectHandle>::Success(assets_[index]);
            }
        }

        return Result<ObjectHandle>::Failure(ErrorCode::NotFound);
    }

private:
    Array<AssetId> ids_{FoliageAllocator()};
    Array<ObjectHandle> assets_{FoliageAllocator()};
};

// 편집하는 Registry에 있는 메시 둘, 재질 하나, Actor 타입 하나다.
struct StoreBench {
    StoreBench() noexcept {
        ObjectRegistry& registry = Registry();
        auto paintPackage = NewPackage(registry, registry.OwnerAccess(),
                                       asset_test::FixedId(PaintId), PackageKind::Editor);
        auto typePackage = NewPackage(registry, registry.OwnerAccess(),
                                      asset_test::FixedId(StoredTypeId), PackageKind::Editor);
        REQUIRE(paintPackage && typePackage);
        paintRoot = Move(paintPackage.Value());
        typeRoot = Move(typePackage.Value());
        paint = asset_test::Make<MaterialInstance>(registry, GeneratedType<MaterialInstance>::Id(),
                                                   paintRoot.Handle(), "");
        type = asset_test::Make<FoliageTypeActor>(registry, GeneratedType<FoliageTypeActor>::Id(),
                                                  typeRoot.Handle(), "");
        leaf = plants.AddLeafMesh();
        REQUIRE(!paint.IsNull() && !type.IsNull() && !leaf.IsNull());
        opener.Add(PlantMesh, plants.Plant());
        opener.Add(LeafMesh, leaf);
        opener.Add(PaintId, paint);

        // 줄기 둘은 둘째 칸에 재질이 있고, 잎 하나는 메시의 재질을 쓴다.
        REQUIRE(pieces.TryResize(2));
        pieces[0].mesh = Refer<StaticMesh>(PlantMesh);
        REQUIRE(pieces[0].materials.TryEmplaceBack(FoliageAllocator()) &&
                pieces[0].materials.TryPushBack(Refer<MaterialBase>(PaintId)));
        REQUIRE(pieces[0].transforms.TryPushBack(Transform{}) &&
                pieces[0].transforms.TryPushBack(At(Vec3d(0.0, 0.0, Upper))));
        pieces[1].mesh = Refer<StaticMesh>(LeafMesh);
        REQUIRE(pieces[1].transforms.TryPushBack(At(Vec3d(5.0, 0.0, 0.0))));
    }

    static Transform At(const Vec3d& place) noexcept {
        return Transform(Quatd::Identity(), place, Vec3d::One());
    }

    ObjectRegistry& Registry() noexcept {
        return *plants.env.source;
    }

    Result<bool> Store(ObjectHandle target) noexcept {
        return StoreFoliageActorPieces(Registry(), Registry().OwnerAccess(), target, pieces.View(),
                                       opener);
    }

    // 바뀌었다고 답했는지다. 실패면 시험도 실패한다.
    bool Changes() noexcept {
        // 적기 전에 묻는 답은 적을 때의 답과 거꾸로다.
        const auto held = HasFoliageActorPieces(Registry(), Registry().OwnerAccess(), type,
                                                pieces.View(), opener);
        auto stored = Store(type);
        CHECK(stored && held && held.Value() != stored.Value());
        return stored && stored.Value();
    }

    template <class Read>
    void Look(Read&& read) noexcept {
        CHECK(asset_test::WithBorrow<FoliageTypeActor>(Registry(), type,
                                                       [&](FoliageTypeActor& value) noexcept {
                                                           read(value);
                                                           return true;
                                                       }));
    }

    PlantAssets plants{0x464f4c39ull};
    RootRef<Package> paintRoot;
    RootRef<Package> typeRoot;
    ObjectHandle paint;
    ObjectHandle type;
    ObjectHandle leaf;
    TableOpener opener;
    Array<CapturedFoliagePiece> pieces{FoliageAllocator()};
};

// 메시 둘이 위아래로 붙은 식생이다. 충돌이 있다.
bool AddTowers(PlantAssets& plants, Span<MemoryBulkSource>) noexcept {
    const ObjectHandle mesh = plants.Plant();
    return plants.AddPieceType(
        PieceType, Span<const ObjectHandle>(&mesh, 1), [](FoliageTypeActor& type) noexcept {
            CHECK(type.pieces[0].transforms.TryPushBack(Transform{}) &&
                  type.pieces[0].transforms.TryPushBack(
                      Transform(Quatd::Identity(), Vec3d(0.0, 0.0, Upper), Vec3d::One())) &&
                  type.collisionProfileName.TryAssign(TreeProfile));
        });
}

struct TowerBench {
    TowerBench() noexcept : bench(&FillGrass, &AddTowers), source(FoliageAllocator()) {
        plate = bench.surface.AddPlate(0.0);
        REQUIRE(bench.type.TryAssign(asset_test::FixedId(PieceType), StringView()));
        source.actorClass = ClassRef<Actor>::Of<TriggerBox>();
        source.staticMeshOnly = true;
        source.alignToNormal = false;
        source.collisionWithWorld = true;
        shape.footprint.radius = 5.0;
        shape.bounds.origin = Vec3d(0.0, 0.0, 25.0);
        shape.bounds.boxExtent = Vec3d(10.0, 10.0, 25.0);
        shape.bounds.sphereRadius = 30.0;
    }

    Optional<FoliagePaintType> Tower() noexcept {
        Optional<FoliagePaintType> made;
        auto type = FoliagePaintType::CaptureActor(bench.Current(), bench.type, source, shape);
        CHECK(type);
        if (type) {
            made.Emplace(Move(type.Value()));
        }

        return made;
    }

    // (x, 0)에 하나 놓고 화면과 충돌까지 만든다.
    bool Place(double x) noexcept {
        const Optional<FoliagePaintType> tower = Tower();
        FoliageStroke stroke = bench.Begin();
        auto placed = stroke.PlaceOne(*tower, StrokeBench::BrushAt(x, 0.0));
        return placed && placed.Value().added == 1 && stroke.Finish() &&
               bench.surface.rig.Settle() && bench.surface.rig.Tick();
    }

    StrokeBench bench;
    FoliageTypeActor source;
    FoliageFitShape shape;
    ObjectHandle plate;
};

} // namespace

// 메시와 재질이 같은 것은 하나로 묶고, 인스턴스는 펼치고, 보이지 않는 것은 뺀다.
TEST(FoliageTools_ProbeCapturesStaticMeshes) {
    ProbeBench rig;
    CHECK(rig.Capture().IsEmpty());
    rig.AddMesh<StaticMeshComponent>(Vec3d(10.0, 0.0, 0.0), &KeepMesh);
    rig.AddMesh<StaticMeshComponent>(Vec3d(0.0, 20.0, 0.0), &KeepMesh);
    rig.AddMesh<StaticMeshComponent>(Vec3d(0.0, 0.0, 30.0), [](StaticMeshComponent& part) noexcept {
        CHECK(part.SetMaterial(1, Refer<MaterialBase>(PaintId)));
        // 뒤쪽의 빈 칸은 없는 것과 같다.
        CHECK(part.SetMaterial(2, Refer<MaterialBase>(PaintId)));
        CHECK(part.SetMaterial(2, SoftObjectRef<MaterialBase>(FoliageAllocator())));
    });
    rig.AddMesh<InstancedStaticMeshComponent>(
        Vec3d(100.0, 0.0, 0.0), [](InstancedStaticMeshComponent& part) noexcept {
            CHECK(part.AddInstance(StoreBench::At(Vec3d(1.0, 0.0, 0.0))));
            CHECK(part.AddInstance(StoreBench::At(Vec3d(2.0, 0.0, 0.0))));
        });
    rig.AddMesh<InstancedStaticMeshComponent>(Vec3d::Zero(),
                                              [](InstancedStaticMeshComponent&) noexcept {});
    rig.AddMesh<StaticMeshComponent>(
        Vec3d::Zero(), [](StaticMeshComponent& part) noexcept { part.SetHiddenInGame(true); });
    rig.AddMesh<StaticMeshComponent>(
        Vec3d::Zero(), [](StaticMeshComponent& part) noexcept { part.SetVisibility(false); });
    rig.AddMesh<StaticMeshComponent>(Vec3d::Zero(), [](StaticMeshComponent& part) noexcept {
        CHECK(part.SetStaticMesh(SoftObjectRef<StaticMesh>(FoliageAllocator())));
    });

    const Array<CapturedFoliagePiece> pieces = rig.Capture();
    REQUIRE(pieces.Size() == 2);
    CHECK(pieces[0].mesh.asset == asset_test::FixedId(PlantMesh) && pieces[0].materials.IsEmpty());
    REQUIRE(pieces[0].transforms.Size() == 4);
    const Vec3d places[] = {Vec3d(10.0, 0.0, 0.0), Vec3d(0.0, 20.0, 0.0), Vec3d(101.0, 0.0, 0.0),
                            Vec3d(102.0, 0.0, 0.0)};
    for (usize index = 0; index < 4; ++index) {
        CHECK((pieces[0].transforms[index].translation - places[index]).Length() < Tolerance);
    }

    REQUIRE(pieces[1].materials.Size() == 2 && pieces[1].transforms.Size() == 1);
    CHECK(pieces[1].materials[0].IsNull());
    CHECK(pieces[1].materials[1].asset == asset_test::FixedId(PaintId));
}

// 적은 것은 타입의 hard 참조가 된다. 같은 것을 다시 적으면 바뀌지 않았다고 답한다.
TEST(FoliageTools_StoringPiecesReportsChanges) {
    StoreBench rig;
    CHECK(rig.Changes());
    rig.Look([&](FoliageTypeActor& type) noexcept {
        REQUIRE(type.pieces.Size() == 2 && type.pieceMaterials.Size() == 2);
        CHECK(type.pieces[0].mesh.Handle() == rig.plants.Plant());
        CHECK(type.pieces[0].firstMaterial == 0 && type.pieces[0].materialCount == 2);
        CHECK(type.pieceMaterials[0].IsNull() && type.pieceMaterials[1] == rig.paint);
        CHECK(type.pieces[0].transforms.Size() == 2);
        CHECK(type.pieces[0].transforms[1].translation.z == Upper);
        CHECK(type.pieces[1].mesh.Handle() == rig.leaf);
        CHECK(type.pieces[1].firstMaterial == 2 && type.pieces[1].materialCount == 0);
        type.actorClass = ClassRef<Actor>::Of<TriggerBox>();
        CHECK(type.ValidateValues());
    });

    CHECK(!rig.Changes());
    rig.pieces[1].transforms[0].translation.x = 6.0;
    CHECK(rig.Changes());
    rig.Look([](FoliageTypeActor& type) noexcept {
        CHECK(type.pieces[1].transforms[0].translation.x == 6.0);
    });
    REQUIRE(rig.pieces[0].materials.TryPopBack());
    CHECK(rig.Changes() && !rig.Changes());
    rig.pieces.Clear();
    CHECK(rig.Changes() && !rig.Changes());
    rig.Look([](FoliageTypeActor& type) noexcept {
        CHECK(type.pieces.IsEmpty() && type.pieceMaterials.IsEmpty());
    });
}

// 열지 못하거나 종류가 다른 에셋이 하나라도 있으면 에셋은 그대로다.
TEST(FoliageTools_StoringPiecesFailsWithoutChanges) {
    StoreBench rig;
    REQUIRE(rig.Changes());
    CHECK(!rig.Store(rig.leaf));

    rig.pieces[1].mesh = Refer<StaticMesh>(UnknownId);
    CHECK(rig.Store(rig.type).Error() == ErrorCode::NotFound);
    rig.pieces[1].mesh = Refer<StaticMesh>(PaintId);
    CHECK(rig.Store(rig.type).Error() == ErrorCode::TypeMismatch);
    rig.pieces[1].mesh = Refer<StaticMesh>(LeafMesh);
    rig.pieces[1].transforms.Clear();
    CHECK(rig.Store(rig.type).Error() == ErrorCode::InvalidArgument);
    rig.Look([&](FoliageTypeActor& type) noexcept {
        CHECK(type.pieces.Size() == 2 && type.pieces[1].mesh.Handle() == rig.leaf);
        CHECK(type.pieces[1].transforms.Size() == 1);
    });
}

// 다시 적용은 자신의 위쪽 메시를 땅으로 보지 않고, 자신의 다른 메시에 막히지 않는다.
TEST(FoliageTools_ReapplyIgnoresEveryPieceOfThePlant) {
    TowerBench rig;
    REQUIRE(rig.Place(0.0));
    const Array<FoliageFoundInstance> placed = rig.bench.Find(Vec3d::Zero(), 100.0);
    REQUIRE(placed.Size() == 1);

    // 위에서 보면 자신이 아니면 위쪽 메시에, 자신이면 판에 닿는다.
    FoliageSurfaceTracer tracer(rig.bench.Current());
    FoliageSurfaceQuery query = SurfaceBench::Down(0.0, 0.0);
    auto found = tracer.Trace(query);
    CHECK(found && found.Value() && IsNear(found.Value()->position.z, Upper + 20.0));
    query.self = placed[0].key;
    found = tracer.Trace(query);
    CHECK(found && found.Value() && found.Value()->surface.component == rig.plate);

    rig.source.reapplyCollisionWithWorld = true;
    rig.source.reapplyGroundSlope = true;
    const auto reapply = [&]() noexcept {
        const Optional<FoliagePaintType> tower = rig.Tower();
        FoliageStroke stroke = rig.bench.Begin();
        auto applied = stroke.Reapply(*tower, StrokeBench::BrushAt(0.0, 0.0));
        CHECK(applied && stroke.Finish());
        return applied ? applied.Value().removed : NumericLimits<usize>::Max();
    };
    CHECK(reapply() == 0 && rig.bench.CountAll() == 1);

    // 옆에 막는 것이 생기면 지운다.
    (void)rig.bench.surface.AddBox(Vec3d(12.0, 0.0, 40.0), Vec3d(5.0, 5.0, 5.0));
    REQUIRE(rig.bench.surface.rig.Tick());
    CHECK(reapply() == 1 && rig.bench.CountAll() == 0);
}

// 켜면 Actor를 지우고 식생은 남긴다. 끄면 제자리에 다시 만든다. 실패하면 그대로다.
TEST(FoliageTools_RespawnFollowsStaticMeshOnly) {
    ActorBench rig;
    REQUIRE(rig.PaintOnce() == BrushCount);
    const Array<FoliageInstance> before = rig.bench.CopyAll();
    rig.source.staticMeshOnly = true;
    const auto respawn = [&rig]() noexcept {
        return RespawnFoliageActors(rig.Current(), rig.bench.type,
                                    FoliageActorTraits::Of(rig.source), rig.bench.sink);
    };
    rig.bench.sink.canDestroyActors = false;
    CHECK(respawn().Error() == ErrorCode::OutOfMemory);
    CHECK(rig.IsWhole());

    rig.bench.sink.canDestroyActors = true;
    auto removed = respawn();
    CHECK(removed && removed.Value() == BrushCount && rig.CountActors() == 0);
    CHECK(IsSame(rig.bench.CopyAll(), before));
    REQUIRE(!rig.bench.sink.changes.IsEmpty());
    // 붓이 여러 칸에 걸친다.
    usize unlinked = 0;
    for (const FoliageBlockChange& change : rig.bench.sink.changes) {
        unlinked += change.actorsBefore.Size();
        CHECK(change.actorsAfter.IsEmpty());
    }

    CHECK(unlinked == BrushCount);
    for (const FoliageFoundInstance& found : rig.bench.Find(Vec3d::Zero(), 1000.0)) {
        CHECK(rig.ActorOf(found.key).IsNull());
    }

    auto again = respawn();
    CHECK(again && again.Value() == 0);
    rig.source.staticMeshOnly = false;
    auto restored = respawn();
    CHECK(restored && restored.Value() == BrushCount && rig.IsWhole());
}

// 켠 타입을 칠하면 Actor가 생기지 않는다. 레벨의 Actor를 넣을 수도 없다.
TEST(FoliageTools_StaticMeshOnlyPaintsNoActors) {
    ActorBench rig;
    rig.source.staticMeshOnly = true;
    const Optional<FoliagePaintType> bush = rig.Bush();
    FoliageStroke stroke = rig.bench.Begin();
    auto painted = stroke.Paint(*bush, StrokeBench::BrushAt(0.0, 0.0));
    CHECK(painted && painted.Value().added == BrushCount && rig.CountActors(true) == 0);
    CHECK(stroke.Finish() && rig.bench.CountAll() == BrushCount);
    CHECK(rig.CountActors() == 0 && rig.bench.sink.actorSpawns == 0);
    CHECK(IncludeFoliageActors(rig.Current(), {}, rig.bench.type,
                               FoliageActorTraits::Of(rig.source), rig.bench.sink)
              .Error() == ErrorCode::InvalidArgument);
}

} // namespace rocks::test::foliage_actor_piece_tests_file
#endif
