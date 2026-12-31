// 스크립트 brush의 기반 Actor 시험이다(Docs/Design/Terrain 18.4절 — 에디터 데이터 빌드): 등록과
// 번호, C++ 재정의, 받는 render target, 키.
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA
#include <Core/Containers/Array.h>
#include <Core/Text/String.h>
#include <Terrain/TerrainAllocator.h>
#include <Terrain/World/TerrainWorldSubsystem.h>
#include <TestSupport/Test.h>
#include <World/EntityRef.h>
#include <World/World.h>

#include "TerrainBrushTestSupport.h"
#include "TerrainWorldTestSupport.h"

namespace rocks::test::brush_tests_file {

// 켜진 World에 놓이면 목록에 들고, 붙은 곳, 순서, 바꾸는 종류, 보임이 바뀔 때마다 번호가 는다. 같은
// 값과 다른 필드는 세지 않는다. 지우면 목록에서 빠진다.
TEST(Terrain_BrushRegistration) {
    TerrainTestWorld fixture;
    TerrainBrushTypes types(fixture.types, fixture.world);
    REQUIRE(fixture.Ready());
    World& world = *fixture.world;
    TerrainWorldSubsystem& subsystem = *fixture.Subsystem();
    CHECK(subsystem.Brushes().IsEmpty());
    uint64 serial = subsystem.BrushSerial();
    const auto advanced = [&]() noexcept {
        const bool hasAdvanced = subsystem.BrushSerial() != serial;
        serial = subsystem.BrushSerial();
        return hasAdvanced;
    };
    auto brush = world.SpawnActor<TestTerrainBrush>();
    REQUIRE(brush);
    REQUIRE(subsystem.Brushes().Size() == 1);
    CHECK(subsystem.Brushes()[0] == brush.Value());
    CHECK(advanced());

    const auto change = [&](auto&& write) noexcept {
        auto written = world.With<TerrainBrush>(brush.Value(), write);
        CHECK(written);
        return advanced();
    };
    CHECK(world.With<TerrainBrush>(brush.Value(), [](TerrainBrush& value) noexcept {
        CHECK(value.AffectsHeight() && !value.AffectsWeights() && !value.AffectsVisibility());
        CHECK(value.AffectsAnything());
        CHECK(value.UpdatesOnPropertyChange() && value.IsBrushVisible());
        CHECK(value.TerrainRef().IsNull() && value.EditLayer() == Guid{});
        CHECK(value.Order() == 0 && !value.IsPlaced());
        CHECK(!value.CanBeSpatiallyLoaded() && !value.IsSpatiallyLoaded());
    }));
    CHECK(change([](TerrainBrush& value) noexcept { return value.SetAffectsHeight(false); }));
    CHECK(!change([](TerrainBrush& value) noexcept { return value.SetAffectsHeight(false); }));
    CHECK(change([](TerrainBrush& value) noexcept { return value.SetAffectsWeights(true); }));
    // 칠 layer를 고르지 않은 weight는 바꾸는 것이 없다.
    CHECK(world.With<TerrainBrush>(
        brush.Value(), [](TerrainBrush& value) noexcept { CHECK(!value.AffectsAnything()); }));
    CHECK(change([](TerrainBrush& value) noexcept -> Result<void> {
        Array<String> layers(TerrainAllocator());
        String rock(TerrainAllocator());
        if (auto named = rock.TryAssign("Rock"); !named) {
            return named;
        }

        if (auto added = layers.TryPushBack(Move(rock)); !added) {
            return added;
        }

        return value.SetAffectedLayers(layers);
    }));
    CHECK(world.With<TerrainBrush>(brush.Value(), [](TerrainBrush& value) noexcept {
        REQUIRE(value.AffectedLayers().Size() == 1);
        CHECK(value.AffectedLayers()[0].View() == StringView("Rock"));
        CHECK(value.AffectsAnything());
    }));
    CHECK(change([](TerrainBrush& value) noexcept { return value.SetAffectsVisibility(true); }));
    CHECK(change([](TerrainBrush& value) noexcept { return value.SetBrushVisible(false); }));
    CHECK(change([](TerrainBrush& value) noexcept { return value.SetEditLayer(Guid{3, 4}); }));
    CHECK(change([](TerrainBrush& value) noexcept { return value.SetOrder(7); }));
    CHECK(change([](TerrainBrush& value) noexcept {
        EntityRef terrain(TerrainAllocator());
        terrain.entity = Guid{5, 6};
        return value.SetTerrain(terrain);
    }));
    CHECK(!change([](TerrainBrush& value) noexcept {
        EntityRef terrain(TerrainAllocator());
        terrain.entity = Guid{5, 6};
        return value.SetTerrain(terrain);
    }));
    CHECK(!change(
        [](TerrainBrush& value) noexcept { return value.SetUpdatesOnPropertyChange(false); }));
    CHECK(!change([](TerrainBrush& value) noexcept { return value.MarkPlaced(); }));

    REQUIRE(world.DestroyActor(brush.Value()));
    CHECK(world.Settle());
    CHECK(subsystem.Brushes().IsEmpty());
    CHECK(advanced());
}

// 저장하지 않는 Actor(끌어 놓기의 미리 보기)는 지형을 바꾸지 않는다.
TEST(Terrain_BrushSkipsTransientActors) {
    TerrainTestWorld fixture;
    TerrainBrushTypes types(fixture.types, fixture.world);
    REQUIRE(fixture.Ready());
    SpawnParams params;
    params.transient = true;
    REQUIRE(fixture.world->SpawnActor<TestTerrainBrush>(params));
    CHECK(fixture.Subsystem()->Brushes().IsEmpty());
}

// C++ 파생은 재정의가 불리고, render target은 부르는 동안만 보인다. 재정의가 없는 brush의 그리기는
// Unsupported이고 나머지는 아무 일도 하지 않는다.
TEST(Terrain_BrushCallsOverrides) {
    TerrainTestWorld fixture;
    TerrainBrushTypes types(fixture.types, fixture.world);
    REQUIRE(fixture.Ready());
    World& world = *fixture.world;
    auto brush = world.SpawnActor<TestTerrainBrush>();
    auto empty = world.SpawnActor<TestEmptyTerrainBrush>();
    REQUIRE(brush && empty);
    const RenderTargetRef input(AssetId{Guid{1, 2}});
    const RenderTargetRef output(AssetId{Guid{1, 3}});
    CHECK(world.With<TestTerrainBrush>(brush.Value(), [&](TestTerrainBrush& value) noexcept {
        const TerrainBrushArea area;
        const TerrainBrushLayer layer(TerrainAllocator());
        CHECK(value.InputTarget().IsNull() && value.OutputTarget().IsNull());
        CHECK(value.CallPlaced());
        CHECK(value.CallInitialize(area));
        CHECK(value.CallRenderLayer(layer, input, output));
        CHECK(value.CallEditorTick(0.25));
        CHECK(value.placed == 1 && value.initialized == 1 && value.rendered == 1);
        CHECK(value.seenInput == input && value.seenOutput == output);
        CHECK(value.InputTarget().IsNull() && value.OutputTarget().IsNull());
        CHECK(value.UpdateRequests() == 0);
        value.RequestUpdate();
        CHECK(value.UpdateRequests() == 1);
    }));
    CHECK(world.With<TerrainBrush>(empty.Value(), [&](TerrainBrush& value) noexcept {
        const TerrainBrushLayer layer(TerrainAllocator());
        CHECK(value.CallPlaced());
        CHECK((value.CallInitialize(TerrainBrushArea{})));
        CHECK(value.CallEditorTick(0.25));
        const auto rendered = value.CallRenderLayer(layer, input, output);
        CHECK(!rendered && rendered.Error() == ErrorCode::Unsupported);
        CHECK(value.CodeVersion() == 0);
        // Sparks 재정의가 있을 때만 부르는 본문이다. 여기까지 오면 스크립트가 실패한 것이다.
        const auto faulted = value.ReceivePlaced();
        CHECK(!faulted && faulted.Error() == ErrorCode::DependencyFailed);
    }));
}

// 키는 Actor마다 다르고, 값을 바꿔도 그대로다.
TEST(Terrain_BrushKeys) {
    TerrainTestWorld fixture;
    TerrainBrushTypes types(fixture.types, fixture.world);
    REQUIRE(fixture.Ready());
    World& world = *fixture.world;
    Guid keys[2];
    for (Guid& key : keys) {
        auto brush = world.SpawnActor<TestTerrainBrush>();
        REQUIRE(brush);
        CHECK(world.With<TerrainBrush>(brush.Value(), [&](TerrainBrush& value) noexcept {
            key = value.BrushKey();
            CHECK(value.SetOrder(4));
            CHECK(value.BrushKey() == key);
        }));
    }

    CHECK(keys[0] != Guid{} && keys[1] != Guid{} && keys[0] != keys[1]);
}

} // namespace rocks::test::brush_tests_file
#endif // ROCKS_WITH_EDITOR_DATA
