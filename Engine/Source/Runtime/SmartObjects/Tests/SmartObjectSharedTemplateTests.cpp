#include "SmartObjectParameterSeatScene.h"

// 매개변수 값을 바꾼 컴포넌트들이 실행 사본을 나눠 쓰는 시험이다(Docs/Design/SmartObject 7.3절).
namespace rocks::test {

namespace smart_object_shared_template_tests_file {

namespace {

using namespace smart_object_test;

constexpr usize SeatCount = 5;

} // namespace

TEST(SmartObjectSharedTemplate_SameValuesShareOne) {
    ParameterSeatScene scene;
    REQUIRE(scene.Open());
    // 그대로, 바꿈, 같은 값으로 바꿈, 기본값과 같은 값을 줌, 다른 값으로 바꿈.
    const int64 given[SeatCount] = {0, GivenMarker, GivenMarker, DefaultMarker, GivenMarker + 1};
    ObjectHandle seats[SeatCount];
    ObjectHandle actors[SeatCount];
    for (usize index = 0; index < SeatCount; ++index) {
        actors[index] = scene.Seat(DefinitionScene::DefinitionId, seats[index]);
        REQUIRE(!actors[index].IsNull());
        CHECK(given[index] == 0 || scene.Give(seats[index], given[index]) == ErrorCode::None);
    }

    REQUIRE(scene.Settle());
    CHECK(scene.Objects().ObjectCount() == SeatCount && scene.logs.Total() == 0);
    CHECK(scene.MarkerAt(seats[0]) == DefaultMarker && scene.MarkerAt(seats[1]) == GivenMarker);
    CHECK(scene.MarkerAt(seats[4]) == GivenMarker + 1);
    CHECK(scene.DefinitionOf(seats[1]) == scene.DefinitionOf(seats[2]));
    CHECK(scene.DefinitionOf(seats[0]) == scene.DefinitionOf(seats[3]));
    CHECK(scene.DefinitionOf(seats[0]) != scene.DefinitionOf(seats[1]));
    CHECK(scene.DefinitionOf(seats[1]) != scene.DefinitionOf(seats[4]));

    // 아무도 쓰지 않는 사본은 에셋이 남아 있어도 없어진다.
    WeakPtr<const SmartObjectTemplate> unused(scene.DefinitionOf(seats[4]));
    REQUIRE(scene.world.Current().DestroyActor(actors[4]) && scene.Settle());
    CHECK(unused.IsExpired());

    // 같은 값을 다시 쓰면 다시 만든다.
    REQUIRE(!scene.Seat(DefinitionScene::DefinitionId, seats[4]).IsNull());
    REQUIRE(scene.Give(seats[4], GivenMarker + 1) == ErrorCode::None && scene.Settle());
    CHECK(scene.MarkerAt(seats[4]) == GivenMarker + 1 && scene.logs.Total() == 0);
}

// 등록한 동안에는 바꿀 수 없고, 코드가 둔 정의는 매개변수를 바꿔도 그대로다.
TEST(SmartObjectSharedTemplate_ParametersAreFixedWhileRegistered) {
    ParameterSeatScene scene;
    REQUIRE(scene.Open());
    ObjectHandle seat;
    REQUIRE(!scene.Seat(DefinitionScene::DefinitionId, seat).IsNull() && scene.Settle());
    CHECK(scene.Give(seat, GivenMarker) == ErrorCode::Busy);
    CHECK(scene.logs.Count(LogLevel::Warning, "can't change while it is registered") == 1);
    CHECK(scene.MarkerAt(seat) == DefaultMarker);

    const auto kept = scene.DefinitionOf(seat);
    REQUIRE(scene.On(seat, [&](SmartObjectComponent& value) noexcept {
        return scene.Objects().Unregister(value).IsOk() && value.SetDefinition(kept).IsOk() &&
               scene.Objects().Unregister(value).IsOk();
    }));
    CHECK(scene.Give(seat, GivenMarker) == ErrorCode::None);
    CHECK(scene.DefinitionOf(seat) == kept && !scene.Pending(seat));

    // 에셋을 다시 두면 바꾼 값으로 로드한다.
    REQUIRE(scene.On(seat, [&](SmartObjectComponent& value) noexcept {
        SoftObjectRef<SmartObjectDefinition> asset(scene.world.allocator);
        return asset.TryAssign(asset_test::FixedId(DefinitionScene::DefinitionId), StringView())
                   .IsOk() &&
               value.SetDefinitionAsset(asset).IsOk();
    }));
    REQUIRE(scene.Settle());
    CHECK(scene.MarkerAt(seat) == GivenMarker);
}

} // namespace smart_object_shared_template_tests_file

} // namespace rocks::test
