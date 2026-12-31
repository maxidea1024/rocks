#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA
#include <Core/Containers/Array.h>
#include <Terrain/Brushes/TerrainBrush.generated.h>
#include <TerrainTools/Edit/TerrainChangeSink.h>
#include <TerrainTools/ScriptBrush/TerrainScriptBrushBinding.h>
#include <TerrainTools/ScriptBrush/TerrainScriptBrushOrder.h>
#include <TerrainTools/ScriptBrush/TerrainScriptBrushPlacement.h>
#include <TestSupport/Test.h>
#include <World/Actor.generated.h>

#include "../../../Runtime/Terrain/Tests/TerrainBrushTestSupport.h"
#include "TerrainEditLayerOpsTestSupport.h"

// 스크립트 brush를 놓은 시험 지형이다(Docs/Design/Terrain 18.9절).
namespace rocks::test::terrain_edit_layer_ops {

// 첫 지형에서 멀리 떨어진 둘째 지형의 마커와 자리다.
inline constexpr Guid ScriptBrushOtherTerrain{OpsTerrainHigh, 2};
inline constexpr double ScriptBrushOtherX = 1.0e6;

// brush가 없는 지형 하나와 brush의 형이다. edit layer는 Base(표준), Splines, Upper(표준)다.
// painted와 withRegion은 OpsScene과 같다.
struct ScriptBrushScene {
    explicit ScriptBrushScene(Span<const OpsTargetLayer> targets = {}, bool painted = false,
                              bool withRegion = false) noexcept
        : scene(OpsLayerCount, painted, withRegion, true, nullptr, targets),
          types(scene.fixture.types, scene.fixture.world) {
    }

    World& GetWorld() noexcept {
        return scene.GetWorld();
    }

    // 아무 데도 붙지 않은 brush를 놓는다.
    ObjectHandle Add(const Vec3d& location = Vec3d::Zero(), ObjectHandle level = {}) noexcept {
        SpawnParams params;
        params.level = level;
        auto brush = GetWorld().SpawnActor<TestTerrainBrush>(params);
        CHECK(brush);
        if (!brush) {
            return {};
        }

        Change(brush.Value(),
               [&](TestTerrainBrush& value) noexcept { CHECK(value.SetActorLocation(location)); });
        return brush.Value();
    }

    template <class Fn>
    void Change(ObjectHandle brush, Fn&& change) noexcept {
        CHECK(GetWorld().With<TestTerrainBrush>(brush, change));
    }

    void Assign(ObjectHandle brush, ObjectHandle terrain, const Guid& layer,
                int32 order = 0) noexcept {
        auto ref = GetWorld().MakeEntityRef(TerrainAllocator(), terrain);
        CHECK(ref);
        if (ref) {
            Change(brush, [&](TestTerrainBrush& value) noexcept {
                CHECK(value.SetTerrain(ref.Value()));
                CHECK(value.SetEditLayer(layer));
                CHECK(value.SetOrder(order));
            });
        }
    }

    TerrainScriptBrushProblem Problem(ObjectHandle brush) noexcept {
        auto problem = TerrainScriptBrushBinding::Check(GetWorld(), brush);
        CHECK(problem);
        return problem ? problem.Value() : TerrainScriptBrushProblem::None;
    }

    TerrainScriptBrushProblem Bind(ObjectHandle brush,
                                   const TerrainScriptBrushPlace& place = {}) noexcept {
        auto bound = TerrainScriptBrushBinding::Bind(GetWorld(), brush, place);
        CHECK(bound);
        return bound ? bound.Value() : TerrainScriptBrushProblem::Unbound;
    }

    ObjectHandle TerrainOf(ObjectHandle brush) noexcept {
        auto terrain = TerrainScriptBrushBinding::FindTerrain(GetWorld(), brush);
        CHECK(terrain);
        return terrain ? terrain.Value() : ObjectHandle{};
    }

    Guid LayerOf(ObjectHandle brush) noexcept {
        Guid layer;
        Change(brush, [&](TestTerrainBrush& value) noexcept { layer = value.EditLayer(); });
        return layer;
    }

    int32 OrderOf(ObjectHandle brush) noexcept {
        int32 order = 0;
        Change(brush, [&](TestTerrainBrush& value) noexcept { order = value.Order(); });
        return order;
    }

    // layer의 brush가 expected의 차례인지다.
    template <usize Count>
    bool Lists(const Guid& layer, const ObjectHandle (&expected)[Count]) noexcept {
        Array<ObjectHandle> brushes(TerrainAllocator());
        CHECK(TerrainScriptBrushOrder::List(GetWorld(), scene.owner, layer, brushes));
        bool isSame = brushes.Size() == Count;
        for (usize index = 0; isSame && index < Count; ++index) {
            isSame = brushes[index] == expected[index];
        }

        return isSame;
    }

    ObjectHandle SpawnOther() noexcept {
        World& world = GetWorld();
        OpsSpawned spawned;
        CHECK((OpsSpawnTerrain(world, scene.fixture.names, 1, false, {}, spawned,
                               ScriptBrushOtherTerrain)));
        CHECK(world.With<Actor>(spawned.owner, [](Actor& actor) noexcept {
            CHECK(actor.SetActorLocation(Vec3d(ScriptBrushOtherX, 0.0, 0.0)));
        }));
        return spawned.owner;
    }

    OpsScene scene;
    TerrainBrushTypes types;
};

} // namespace rocks::test::terrain_edit_layer_ops

#endif // ROCKS_WITH_EDITOR_DATA
