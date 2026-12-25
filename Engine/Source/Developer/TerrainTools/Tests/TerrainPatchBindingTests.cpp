// 지형 패치 붙이기의 시험이다(Docs/Design/Terrain 15.7절, 15.8절 — 에디터 데이터 빌드): 문제의
// 종류, 붙을 곳의 차례, layer 만들기와 상한, 처음 놓은 패치의 우선순위와 크기, 복사본, 빠진 패치
// 기록 지우기.
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA
#include <Base/InitializerList.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/Transform.h>
#include <Terrain/Edit/TerrainAppliedPatch.h>
#include <TerrainTools/Patch/TerrainMissingPatches.h>
#include <TerrainTools/Patch/TerrainPatchBinding.h>
#include <TerrainTools/Patch/TerrainPatchPlacement.h>
#include <TestSupport/Test.h>
#include <World/Primitives/BoxComponent.generated.h>

#include "TerrainPatchTestSupport.h"

namespace rocks::test::terrain_edit_layer_ops::patch_binding_tests_file {

namespace {

constexpr Guid BindingOtherTerrain{OpsTerrainHigh, 2};
constexpr double BindingTolerance = 1.0e-3;

bool BindingNear(double left, double right) noexcept {
    return math::Abs(left - right) <= BindingTolerance;
}

// 패치 layer가 아직 없는 지형이다.
struct BindingScene {
    // 아무 데도 붙지 않은 원 패치를 world 자리에 놓는다.
    ObjectHandle Add(const Vec3d& location = Vec3d::Zero()) noexcept {
        World& world = scene.GetWorld();
        auto actor = world.SpawnActor<Actor>();
        CHECK(actor);
        auto added = actor ? world.AddComponent<TerrainCircleHeightPatch>(actor.Value())
                           : Result<ObjectHandle>::Failure(actor.Error());
        CHECK(added);
        if (!added) {
            return {};
        }

        Change(added.Value(), [&](TerrainCircleHeightPatch& patch) noexcept {
            CHECK(patch.SetRelativeLocation(location));
        });
        return added.Value();
    }

    template <class Fn>
    void Change(ObjectHandle patch, Fn&& change) noexcept {
        CHECK(scene.GetWorld().With<TerrainCircleHeightPatch>(patch, change));
    }

    void Assign(ObjectHandle patch, ObjectHandle terrain, const Guid& layer) noexcept {
        auto ref = scene.GetWorld().MakeEntityRef(TerrainAllocator(), terrain);
        CHECK(ref);
        if (ref) {
            Change(patch, [&](TerrainCircleHeightPatch& value) noexcept {
                CHECK(value.SetTerrain(ref.Value()));
                CHECK(value.SetEditLayer(layer));
            });
        }
    }

    TerrainPatchProblem Problem(ObjectHandle patch) noexcept {
        auto problem = TerrainPatchBinding::Check(scene.GetWorld(), patch);
        CHECK(problem);
        return problem ? problem.Value() : TerrainPatchProblem::None;
    }

    ErrorCode Bind(ObjectHandle patch) noexcept {
        auto bound = TerrainPatchBinding::Bind(scene.GetWorld(), patch, settings, sink);
        return bound ? ErrorCode::None : bound.Error();
    }

    usize Place(Span<const ObjectHandle> created) noexcept {
        auto placed =
            TerrainPatchPlacement::PlaceCreated(scene.GetWorld(), created, settings, sink);
        CHECK(placed);
        return placed ? placed.Value() : 0;
    }

    // 붙은 지형의 주인이다.
    ObjectHandle TerrainOf(ObjectHandle patch) noexcept {
        ObjectHandle terrain{};
        Change(patch, [&](TerrainCircleHeightPatch& value) noexcept {
            auto ref = value.TerrainRef().ToRef(TerrainAllocator());
            CHECK(ref);
            if (ref) {
                terrain = scene.GetWorld().Resolve(ref.Value());
            }
        });
        return terrain;
    }

    Guid LayerOf(ObjectHandle patch) noexcept {
        Guid layer;
        Change(patch, [&](TerrainCircleHeightPatch& value) noexcept { layer = value.EditLayer(); });
        return layer;
    }

    double PriorityOf(ObjectHandle patch) noexcept {
        double priority = 0.0;
        Change(patch,
               [&](TerrainCircleHeightPatch& value) noexcept { priority = value.Priority(); });
        return priority;
    }

    Guid CreatePatchLayer(ObjectHandle owner) noexcept {
        auto made = CreateTerrainEditLayer(
            scene.GetWorld(), owner, ObjectTypeIdOf<TerrainPatchLayer>(), NullOpt, settings, sink);
        CHECK(made);
        return made ? made.Value() : Guid{};
    }

    // 첫 지형에서 멀리 떨어진 둘째 지형이다.
    ObjectHandle SpawnOther() noexcept {
        World& world = scene.GetWorld();
        OpsSpawned spawned;
        CHECK(OpsSpawnTerrain(world, scene.fixture.names, 1, false, {}, spawned,
                              BindingOtherTerrain));
        ObjectHandle root{};
        CHECK(world.With<Actor>(spawned.owner,
                                [&](Actor& actor) noexcept { root = actor.RootComponent(); }));
        CHECK(world.With<SceneComponent>(root, [](SceneComponent& component) noexcept {
            CHECK(component.SetRelativeLocation(Vec3d(1.0e6, 0.0, 0.0)));
        }));
        return spawned.owner;
    }

    OpsScene scene;
    TerrainSettings settings{TerrainAllocator()};
    TerrainDiscardChangeSink sink;
};

} // namespace

// 문제마다 알맞은 종류를 준다. World는 그대로다.
TEST(TerrainTools_PatchBindingProblems) {
    BindingScene bindings;
    REQUIRE(bindings.scene.ready);
    const ObjectHandle patch = bindings.Add();
    REQUIRE(!patch.IsNull());
    CHECK(bindings.Problem(patch) == TerrainPatchProblem::Unbound);
    bindings.Change(patch, [](TerrainCircleHeightPatch& value) noexcept {
        CHECK(value.SetPatchEnabled(false));
    });
    CHECK(bindings.Problem(patch) == TerrainPatchProblem::None);
    bindings.Change(patch, [](TerrainCircleHeightPatch& value) noexcept {
        CHECK(value.SetPatchEnabled(true));
    });

    const ObjectHandle owner = bindings.scene.owner;
    const Guid layer = bindings.CreatePatchLayer(owner);
    bindings.Assign(patch, owner, layer);
    CHECK(bindings.Problem(patch) == TerrainPatchProblem::None);
    bindings.Assign(patch, owner, OpsLayerGuid(OpsUpper));
    CHECK(bindings.Problem(patch) == TerrainPatchProblem::NotPatchLayer);
    bindings.Assign(patch, owner, Guid{73, 1});
    CHECK(bindings.Problem(patch) == TerrainPatchProblem::LayerMissing);

    const ObjectHandle other = bindings.SpawnOther();
    bindings.Assign(patch, other, layer);
    CHECK(bindings.Problem(patch) == TerrainPatchProblem::OtherTerrain);
    bindings.Change(patch, [](TerrainCircleHeightPatch& value) noexcept {
        EntityRef gone(TerrainAllocator());
        gone.entity = Guid{74, 1};
        CHECK(value.SetTerrain(gone));
        CHECK(value.SetEditLayer(Guid{73, 1}));
    });
    CHECK(bindings.Problem(patch) == TerrainPatchProblem::TerrainMissing);

    for (const TerrainPatchProblem problem :
         {TerrainPatchProblem::Unbound, TerrainPatchProblem::TerrainMissing,
          TerrainPatchProblem::OtherTerrain, TerrainPatchProblem::LayerMissing,
          TerrainPatchProblem::NotPatchLayer}) {
        CHECK(!TerrainPatchProblemReason(problem).IsEmpty());
    }

    CHECK(!TerrainPatchBinding::Check(bindings.scene.GetWorld(), owner));
    CHECK(bindings.scene.logs.ToolErrors() == 0);
}

// GUID의 layer, 가리키는 지형, 원점 아래의 지형 순으로 붙는다.
TEST(TerrainTools_PatchBindingOrder) {
    BindingScene bindings;
    REQUIRE(bindings.scene.ready);
    const ObjectHandle owner = bindings.scene.owner;
    const ObjectHandle other = bindings.SpawnOther();
    const Guid otherLayer = bindings.CreatePatchLayer(other);

    // layer가 있는 지형이 이긴다.
    const ObjectHandle patch = bindings.Add();
    REQUIRE(!patch.IsNull());
    bindings.Assign(patch, owner, otherLayer);
    REQUIRE(bindings.Bind(patch) == ErrorCode::None);
    CHECK(bindings.TerrainOf(patch) == other && bindings.LayerOf(patch) == otherLayer);
    CHECK(bindings.Problem(patch) == TerrainPatchProblem::None);

    // 가리키는 지형이 있으면 원점이 다른 지형 위여도 그 지형이다. 패치 layer가 없어 만든다.
    const ObjectHandle named = bindings.Add(Vec3d(1.0e6 + 100.0, 100.0, 0.0));
    bindings.Assign(named, owner, Guid{});
    REQUIRE(bindings.Bind(named) == ErrorCode::None);
    CHECK(bindings.TerrainOf(named) == owner);
    CHECK(bindings.Problem(named) == TerrainPatchProblem::None);
    Array<Guid> order(TerrainAllocator());
    bindings.scene.Order(order);
    REQUIRE(order.Size() == OpsLayerCount + 1);
    CHECK(order[OpsLayerCount] == bindings.LayerOf(named));

    // 패치 layer가 아닌 layer를 가리키면 그 지형의 첫 패치 layer로 간다. 더 만들지 않는다.
    const ObjectHandle wrong = bindings.Add(Vec3d(1.0e6 + 100.0, 100.0, 0.0));
    bindings.Assign(wrong, owner, OpsLayerGuid(OpsUpper));
    REQUIRE(bindings.Bind(wrong) == ErrorCode::None);
    CHECK(bindings.LayerOf(wrong) == bindings.LayerOf(named));
    bindings.scene.Order(order);
    CHECK(order.Size() == OpsLayerCount + 1);

    // 아무것도 가리키지 않으면 원점 아래의 지형, 없으면 첫 지형이다.
    const ObjectHandle above = bindings.Add(Vec3d(1.0e6 + 100.0, 100.0, 5000.0));
    REQUIRE(bindings.Bind(above) == ErrorCode::None);
    CHECK(bindings.TerrainOf(above) == other && bindings.LayerOf(above) == otherLayer);
    const ObjectHandle outside = bindings.Add(Vec3d(-1.0e6, 0.0, 0.0));
    REQUIRE(bindings.Bind(outside) == ErrorCode::None);
    CHECK(bindings.TerrainOf(outside) == bindings.scene.Subsystem().InfoAt(0).Owner());
    CHECK(bindings.scene.logs.ToolErrors() == 0);
}

// layer 수가 상한이거나 지형이 없으면 아무것도 바꾸지 않고 까닭을 준다.
TEST(TerrainTools_PatchBindingRefuses) {
    BindingScene bindings;
    REQUIRE(bindings.scene.ready);
    const ObjectHandle patch = bindings.Add();
    REQUIRE(!patch.IsNull());
    bindings.settings.maxNumberOfLayers = static_cast<int32>(OpsLayerCount);
    CHECK(bindings.Bind(patch) == ErrorCode::CapacityExceeded);
    CHECK(bindings.LayerOf(patch) == Guid{} && bindings.TerrainOf(patch).IsNull());
    Array<Guid> order(TerrainAllocator());
    bindings.scene.Order(order);
    CHECK(order.Size() == OpsLayerCount);

    // 처음 놓은 패치는 붙지 못해도 놓은 것이 되고, 까닭을 알린다.
    const usize warnings = bindings.scene.logs.ToolWarnings();
    CHECK(bindings.Place(Span<const ObjectHandle>(&patch, 1)) == 1);
    CHECK(bindings.scene.logs.ToolWarnings() == warnings + 1);
    bindings.Change(patch, [](TerrainCircleHeightPatch& value) noexcept {
        CHECK(value.IsPlaced());
        CHECK(value.Priority() == TerrainPatchComponent::DefaultPriority);
    });

    World& world = bindings.scene.GetWorld();
    REQUIRE(world.DestroyActor(bindings.scene.owner));
    REQUIRE(world.Settle());
    CHECK(bindings.Bind(patch) == ErrorCode::NotFound);
    CHECK(bindings.Problem(patch) == TerrainPatchProblem::Unbound);
    CHECK(bindings.scene.logs.ToolErrors() == 0);
}

// 새 패치는 위로 쌓인다. 복사본은 원래 순서대로 그 위에 쌓이고 붙은 곳과 크기는 그대로다.
TEST(TerrainTools_PatchPlacementPriorities) {
    BindingScene bindings;
    REQUIRE(bindings.scene.ready);
    const ObjectHandle made[] = {bindings.Add(), bindings.Add(), bindings.scene.owner};
    CHECK(bindings.Place(made) == 2);
    constexpr double Base = TerrainPatchComponent::DefaultPriority;
    CHECK(bindings.PriorityOf(made[0]) == Base + 1.0);
    CHECK(bindings.PriorityOf(made[1]) == Base + 2.0);
    CHECK(bindings.LayerOf(made[0]) == bindings.LayerOf(made[1]));

    // 뒤에 만든 복사본이 원래는 더 아래였다.
    const ObjectHandle copies[] = {bindings.Add(), bindings.Add(), bindings.Add(), bindings.Add()};
    const double priorities[] = {Base + 2.0, Base + 1.0, 5.0, 7.0};
    for (usize index = 0; index < 4; ++index) {
        bindings.Assign(copies[index], bindings.scene.owner, bindings.LayerOf(made[0]));
        bindings.Change(copies[index], [&](TerrainCircleHeightPatch& value) noexcept {
            CHECK(value.SetPriority(priorities[index]));
            CHECK(value.SetRadius(123.0f));
            CHECK(value.MarkPlaced());
        });
    }

    bindings.Change(copies[2], [](TerrainCircleHeightPatch& value) noexcept {
        CHECK(value.SetPriorityInitialization(TerrainPatchPriorityInitialization::KeepOriginal));
    });
    bindings.Change(copies[3], [](TerrainCircleHeightPatch& value) noexcept {
        CHECK(value.SetPriorityInitialization(TerrainPatchPriorityInitialization::SmallIncrement));
    });
    CHECK(bindings.Place(copies) == 4);
    CHECK(bindings.PriorityOf(copies[1]) == Base + 3.0);
    CHECK(bindings.PriorityOf(copies[0]) == Base + 4.0);
    CHECK(bindings.PriorityOf(copies[2]) == 5.0);
    CHECK(BindingNear(bindings.PriorityOf(copies[3]), 7.01));
    bindings.Change(copies[0], [](TerrainCircleHeightPatch& value) noexcept {
        CHECK(value.Radius() == 123.0f);
    });
    CHECK(bindings.scene.logs.ToolWarnings() == 0 && bindings.scene.logs.ToolErrors() == 0);
}

// 복사본도 붙을 곳이 없으면 새로 붙인다. 크기와 자리는 원본 그대로다.
TEST(TerrainTools_PatchPlacementBindsCopies) {
    BindingScene bindings;
    REQUIRE(bindings.scene.ready);
    const Vec3d location(10.0, 20.0, 30.0);
    const ObjectHandle copies[] = {bindings.Add(location), bindings.Add(location)};
    bindings.Assign(copies[1], bindings.scene.owner, Guid{73, 1});
    for (const ObjectHandle copy : copies) {
        bindings.Change(copy, [](TerrainCircleHeightPatch& value) noexcept {
            CHECK(value.SetRadius(123.0f));
            CHECK(value.MarkPlaced());
        });
    }

    CHECK(bindings.Problem(copies[0]) == TerrainPatchProblem::Unbound);
    CHECK(bindings.Problem(copies[1]) == TerrainPatchProblem::LayerMissing);
    CHECK(bindings.Place(copies) == 2);
    for (const ObjectHandle copy : copies) {
        CHECK(bindings.Problem(copy) == TerrainPatchProblem::None);
        CHECK(bindings.TerrainOf(copy) == bindings.scene.owner);
        bindings.Change(copy, [&](TerrainCircleHeightPatch& value) noexcept {
            CHECK(value.Radius() == 123.0f);
            CHECK(value.WorldLocation() == location);
        });
    }

    CHECK(bindings.scene.logs.ToolWarnings() == 0 && bindings.scene.logs.ToolErrors() == 0);
}

// 원 패치는 소유 Actor의 바닥 가운데로 가고 그 경계를 덮는다. 경계가 없으면 기본값 그대로다.
TEST(TerrainTools_PatchPlacementFitsTheActor) {
    BindingScene bindings;
    REQUIRE(bindings.scene.ready);
    World& world = bindings.scene.GetWorld();
    auto actor = world.SpawnActor<Actor>();
    REQUIRE(actor);
    auto box = world.AddComponent<BoxComponent>(actor.Value());
    REQUIRE(box);
    CHECK(world.With<BoxComponent>(box.Value(), [](BoxComponent& value) noexcept {
        CHECK(value.SetBoxExtent(Vec3d(300.0, 400.0, 50.0)));
        CHECK(value.SetRelativeLocation(Vec3d(1000.0, 2000.0, 500.0)));
    }));
    auto patch = world.AddComponent<TerrainCircleHeightPatch>(actor.Value());
    REQUIRE(patch);
    CHECK(world.With<SceneComponent>(patch.Value(), [&](SceneComponent& value) noexcept {
        CHECK(value.AttachTo(box.Value()));
    }));
    const ObjectHandle plain = bindings.Add(Vec3d(10.0, 20.0, 30.0));
    const ObjectHandle created[] = {patch.Value(), plain};
    CHECK(bindings.Place(created) == 2);
    bindings.Change(patch.Value(), [](TerrainCircleHeightPatch& value) noexcept {
        const Vec3d location = value.WorldLocation();
        CHECK(BindingNear(location.x, 1000.0) && BindingNear(location.y, 2000.0) &&
              BindingNear(location.z, 450.0));
        CHECK(BindingNear(value.Radius(), 500.0));
        CHECK(BindingNear(value.Falloff(), 250.0));
    });
    bindings.Change(plain, [](TerrainCircleHeightPatch& value) noexcept {
        CHECK(BindingNear(value.WorldLocation().z, 30.0));
        CHECK(value.Radius() == TerrainCircleHeightPatch::DefaultRadius);
        CHECK(value.Falloff() == TerrainCircleHeightPatch::DefaultFalloff);
    });
}

// 빠진 행만 지우고 재저장 목록에 넣는다. 다시 부르면 할 일이 없다.
TEST(TerrainTools_ForgetMissingPatches) {
    PatchScene patches;
    REQUIRE(patches.ready);
    World& world = patches.GetWorld();
    REQUIRE(!patches.Add(PatchPlan{}).IsNull());
    patches.Process(TerrainMergeKind::Heightmap | TerrainMergeKind::Weightmap);
    const auto rowCount = [&]() noexcept {
        usize count = 0;
        CHECK(world.With<TerrainComponent>(patches.scene.component,
                                           [&](TerrainComponent& value) noexcept {
                                               count = value.EditData()->merged.patches.Size();
                                           }));
        return count;
    };
    REQUIRE(rowCount() == 1);
    CHECK(
        world.With<TerrainComponent>(patches.scene.component, [](TerrainComponent& value) noexcept {
            // 행은 키 순서다. 0은 모든 키보다 앞이다.
            TerrainAppliedPatch missing;
            missing.key = Guid{0, 1};
            missing.layer = Guid{75, 1};
            missing.level = AssetId{Guid{76, 1}};
            missing.missing = true;
            CHECK(value.EditData()->merged.patches.TryInsert(missing, 0));
            CHECK(value.EditData()->Validate());
        }));
    CHECK(patches.scene.Subsystem().ClearModifiedProxies(OpsTerrainGuid()));
    auto forgotten = ForgetMissingTerrainPatches(world, OpsTerrainGuid());
    REQUIRE(forgotten);
    CHECK(forgotten.Value() == 1 && rowCount() == 1);
    CHECK(patches.scene.Subsystem().FindInfo(OpsTerrainGuid())->ModifiedProxyCount() == 1);
    CHECK(!patches.scene.HasMerge());
    forgotten = ForgetMissingTerrainPatches(world, OpsTerrainGuid());
    CHECK(forgotten && forgotten.Value() == 0);
    CHECK(!ForgetMissingTerrainPatches(world, Guid{77, 1}));
}

} // namespace rocks::test::terrain_edit_layer_ops::patch_binding_tests_file
#endif // ROCKS_WITH_EDITOR_DATA
