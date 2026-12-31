// 스크립트 brush의 상태 해시와 저장된 결과 견주기의 시험이다(Docs/Design/Terrain 18.7절 — 에디터
// 데이터 빌드): 무엇이 바뀌면 다시 그리는지, 무엇이 바뀌어도 그대로인지, 행에 적는 낡음.
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA
#include <Core/Math/Vector3.h>
#include <Object/NativeClass.h>
#include <Object/ObjectRegistry.h>
#include <TerrainTools/ScriptBrush/TerrainBrushCodeSource.h>
#include <TerrainTools/ScriptBrush/TerrainBrushStage.h>
#include <TerrainTools/ScriptBrush/TerrainBrushStageState.h>
#include <TerrainTools/ScriptBrush/TerrainBrushStates.h>
#include <TestSupport/Test.h>
#include <World/SceneComponent.generated.h>

#include "TerrainBrushStageTestSupport.h"

namespace rocks::test::terrain_edit_layer_ops::brush_states_tests_file {

namespace {

// 정한 해시를 주는 코드의 소스다.
class StatesCode final : public TerrainBrushCodeSource {
public:
    Result<ContentHash> CodeHash(const TypeId& type) const noexcept override {
        lastType = type;
        return error == ErrorCode::None ? Result<ContentHash>::Success(BrushStageState(value))
                                        : Result<ContentHash>::Failure(error);
    }

    uint8 value = 1;
    ErrorCode error = ErrorCode::None;
    mutable TypeId lastType{};
};

Result<TerrainBrushStates> StatesRead(BrushStageScene& stages,
                                      const TerrainBrushCodeSource* code = nullptr) noexcept {
    const TerrainInfo* const info = stages.scene.Subsystem().FindInfo(OpsTerrainGuid());
    CHECK(info != nullptr);
    return info != nullptr ? TerrainBrushStates::Read(stages.GetWorld(), *info, code)
                           : Result<TerrainBrushStates>::Failure(ErrorCode::NotFound);
}

// 첫 단의 상태다.
TerrainBrushStageState StatesFirst(BrushStageScene& stages,
                                   const TerrainBrushCodeSource* code = nullptr) noexcept {
    auto states = StatesRead(stages, code);
    CHECK(states && !states.Value().States().IsEmpty());
    return states && !states.Value().States().IsEmpty() ? states.Value().States()[0]
                                                        : TerrainBrushStageState{};
}

template <class Fn>
void StatesChangeRoot(BrushStageScene& stages, ObjectHandle actor, Fn&& change) noexcept {
    ObjectHandle root{};
    CHECK(stages.GetWorld().With<Actor>(
        actor, [&](Actor& value) noexcept { root = value.RootComponent(); }));
    CHECK(stages.GetWorld().With<SceneComponent>(root, change));
}

} // namespace

// 자리, 저장되는 값, 지형의 자리, 차례가 바뀌면 달라진다. 이름, 폴더, 보임을 거쳐 돌아온 것은
// 그대로다.
TEST(TerrainTools_BrushStateFollowsBrushAndTerrain) {
    BrushStageScene stages;
    REQUIRE(stages.scene.ready);
    const ObjectHandle first = stages.Attach(OpsBase, true, 0);
    const ObjectHandle second = stages.Attach(OpsBase, true, 1);
    TerrainBrushStageState last = StatesFirst(stages);
    CHECK(last.heights != ContentHash{} && last.weights == ContentHash{});
    CHECK(StatesFirst(stages) == last);
    const auto isChanged = [&]() noexcept {
        const TerrainBrushStageState now = StatesFirst(stages);
        const bool isDifferent = now != last;
        last = now;
        return isDifferent;
    };
    stages.Change(first, [](TestTerrainBrush& value) noexcept {
        CHECK(value.SetLabel("Another name"));
        value.SetFolderId(Guid{1, 2});
        value.RequestUpdate();
    });
    CHECK(!isChanged());
    stages.Change(first, [](TestTerrainBrush& value) noexcept {
        CHECK(value.SetActorLocation(Vec3d(1.0, 0.0, 0.0)));
    });
    CHECK(isChanged());
    StatesChangeRoot(stages, second,
                     [](SceneComponent& root) noexcept { root.SetVisibility(false); });
    CHECK(isChanged());
    StatesChangeRoot(stages, stages.scene.owner, [](SceneComponent& root) noexcept {
        CHECK(root.SetRelativeScale(Vec3d(1.0, 1.0, 2.0)));
    });
    CHECK(isChanged());
    stages.Change(first, [](TestTerrainBrush& value) noexcept { CHECK(value.SetOrder(5)); });
    CHECK(isChanged());
    const TerrainBrushStageState before = last;
    stages.Change(first,
                  [](TestTerrainBrush& value) noexcept { CHECK(value.SetBrushVisible(false)); });
    CHECK(isChanged());
    stages.Change(first,
                  [](TestTerrainBrush& value) noexcept { CHECK(value.SetBrushVisible(true)); });
    CHECK(isChanged() && last == before);
}

// updateOnPropertyChange를 끄면 값은 보지 않고 자리와 코드만 본다.
TEST(TerrainTools_BrushStateIgnoresPropertiesWhenAsked) {
    BrushStageScene stages;
    REQUIRE(stages.scene.ready);
    const ObjectHandle brush = stages.Attach(OpsBase, true);
    const TerrainBrushStageState on = StatesFirst(stages);
    stages.Change(brush, [](TestTerrainBrush& value) noexcept {
        CHECK(value.SetUpdatesOnPropertyChange(false));
    });
    const TerrainBrushStageState off = StatesFirst(stages);
    CHECK(off != on);
    StatesChangeRoot(stages, brush,
                     [](SceneComponent& root) noexcept { root.SetVisibility(false); });
    CHECK(StatesFirst(stages) == off);
    stages.Change(brush, [](TestTerrainBrush& value) noexcept {
        CHECK(value.SetActorLocation(Vec3d(0.0, 0.0, 5.0)));
    });
    CHECK(StatesFirst(stages) != off);
}

// 높이와 weight의 상태는 따로다. 칠 layer의 이름은 weight에만 든다.
TEST(TerrainTools_BrushStateSplitsKinds) {
    BrushStageScene stages;
    REQUIRE(stages.scene.ready);
    REQUIRE(!stages.Attach(OpsBase, true, 0).IsNull());
    const TerrainBrushStageState alone = StatesFirst(stages);
    const ObjectHandle paint = stages.Attach(OpsBase, false, 1);
    stages.Paint(paint, {"Grass"});
    const TerrainBrushStageState both = StatesFirst(stages);
    CHECK(both.heights == alone.heights);
    CHECK(alone.weights == ContentHash{} && both.weights != ContentHash{});
    CHECK(both.Of(TerrainMergeKind::Heightmap) == both.heights);
    CHECK(both.Of(TerrainMergeKind::Weightmap) == both.weights);
    stages.Paint(paint, {"Grass", "Rock"});
    const TerrainBrushStageState more = StatesFirst(stages);
    CHECK(more.heights == both.heights && more.weights != both.weights);
}

// 코드의 해시가 다르면 낡는다. 코드를 읽지 못하면 그 오류다.
TEST(TerrainTools_BrushStateFollowsCode) {
    BrushStageScene stages;
    REQUIRE(stages.scene.ready);
    REQUIRE(!stages.Attach(OpsBase, true).IsNull());
    StatesCode code;
    const TerrainBrushStageState first = StatesFirst(stages, &code);
    CHECK(code.lastType == ObjectTypeIdOf<TestTerrainBrush>());
    CHECK(StatesFirst(stages, &code) == first);
    code.value = 2;
    CHECK(StatesFirst(stages, &code) != first);
    code.error = ErrorCode::NotReady;
    CHECK(StatesRead(stages, &code).Error() == ErrorCode::NotReady);
}

// 행의 상태와 다르면 낡음을 적고 proxy를 저장할 것으로 둔다. 되돌아오면 푼다.
TEST(TerrainTools_BrushStatesMarkRows) {
    BrushStageScene stages;
    REQUIRE(stages.scene.ready);
    TerrainWorldSubsystem& subsystem = stages.scene.Subsystem();
    const ObjectHandle brush = stages.Attach(OpsBase, true);
    Array<TerrainMergeKind> stale(TerrainAllocator());
    const auto check = [&](bool requests, TerrainMergeKind expected, bool notes) noexcept {
        REQUIRE(subsystem.ClearModifiedProxies(OpsTerrainGuid()));
        auto states = StatesRead(stages);
        REQUIRE(states);
        auto requested = states.Value().CheckRows(stages.GetWorld(), OpsTerrainGuid(), stale);
        REQUIRE(requested);
        CHECK(requested.Value() == requests);
        CHECK(stale.Size() == states.Value().Stages().Size());
        CHECK(stale.IsEmpty() || stale[0] == expected);
        const TerrainInfo* const info = subsystem.FindInfo(OpsTerrainGuid());
        CHECK(info != nullptr && info->ModifiedProxies().IsEmpty() == !notes);
    };
    // 단이 생겨 병합해야 한다.
    check(true, TerrainMergeKind::Heightmap, false);
    // 예약이 남은 동안 다시 예약하지 않는다.
    check(false, TerrainMergeKind::Heightmap, false);
    stages.Process();
    check(false, TerrainMergeKind::Heightmap, false);
    // 지금 상태의 결과를 넣는다.
    const TerrainBrushStageState now = StatesFirst(stages);
    stages.Rows(stages.scene.component, [&](Array<TerrainBrushStageData>& rows) noexcept {
        Array<uint16> input(TerrainAllocator());
        Array<uint16> output(TerrainAllocator());
        CHECK(input.TryResize(OpsVertices) && output.TryResize(OpsVertices));
        for (uint16& height : input) {
            height = OpsBaseHeight;
        }

        CHECK(StoreTerrainBrushHeights(rows, OpsLayerGuid(OpsBase), now.heights, Move(input),
                                       Move(output)));
    });
    check(false, TerrainMergeKind::None, false);
    // 입력이 낡은 것은 상태가 같아도 풀지 않는다.
    const auto setInputs = [&](TerrainMergeKind kinds) noexcept {
        stages.Rows(stages.scene.component, [&](Array<TerrainBrushStageData>& rows) noexcept {
            REQUIRE(rows.Size() == 1);
            rows[0].staleInputs = kinds;
        });
    };
    setInputs(TerrainMergeKind::Heightmap);
    check(false, TerrainMergeKind::Heightmap, false);
    CHECK(stages.HasOneRow(OpsBase, TerrainMergeKind::Heightmap));
    setInputs(TerrainMergeKind::None);
    stages.Change(brush, [](TestTerrainBrush& value) noexcept {
        CHECK(value.SetActorLocation(Vec3d(10.0, 0.0, 0.0)));
    });
    check(false, TerrainMergeKind::Heightmap, true);
    CHECK(stages.HasOneRow(OpsBase, TerrainMergeKind::Heightmap));
    check(false, TerrainMergeKind::Heightmap, false);
    stages.Change(brush, [](TestTerrainBrush& value) noexcept {
        CHECK(value.SetActorLocation(Vec3d::Zero()));
    });
    check(false, TerrainMergeKind::None, true);
    CHECK(stages.HasOneRow(OpsBase, TerrainMergeKind::None));
    // 단이 없어지면 병합이 행을 지운다.
    stages.Change(brush,
                  [](TestTerrainBrush& value) noexcept { CHECK(value.SetBrushVisible(false)); });
    check(true, TerrainMergeKind::None, false);
    CHECK(subsystem.HasMergeRequests(OpsTerrainGuid(), TerrainMergeKind::Heightmap));
}

// brush가 없으면 단도 없고 값도 늘 같다. 모르는 지형은 거절한다.
TEST(TerrainTools_BrushStatesWithoutBrushes) {
    BrushStageScene stages;
    REQUIRE(stages.scene.ready);
    auto first = StatesRead(stages);
    auto second = StatesRead(stages);
    REQUIRE(first && second);
    CHECK(first.Value().Stages().IsEmpty() && first.Value().Key() == second.Value().Key());
    CHECK(first.Value().IndexOf(OpsLayerGuid(OpsBase)) == 0);
    Array<TerrainMergeKind> stale(TerrainAllocator());
    auto missing = first.Value().CheckRows(stages.GetWorld(), OpsMissingGuid(), stale);
    CHECK(!missing && missing.Error() == ErrorCode::NotFound);
}

} // namespace rocks::test::terrain_edit_layer_ops::brush_states_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
