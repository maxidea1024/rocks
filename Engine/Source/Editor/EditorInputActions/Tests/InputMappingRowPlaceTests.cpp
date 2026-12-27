#include "../Private/InputContextEditing.h"
#include "../Private/InputMappingRowPlace.h"
#include "InputEditTestSupport.h"

#include <TestSupport/Test.h>

// 매핑 화면의 줄을 놓을 수 있는 자리의 시험이다(Docs/Design/InputActions 9.4절 8).
using namespace rocks;
using editor::CanDropInputMapping;
using editor::InputDropSide;
using editor::InputMappingRowPlace;

namespace input_mapping_row_place_tests_file {

namespace {

InputMappingRowPlace Row(uint32 action, uint32 position, bool isGroup = false) noexcept {
    return {.list = 0,
            .action = input_edit_test::ActionId(action),
            .index = position,
            .position = position,
            .isGroup = isGroup,
            .build = 1};
}

} // namespace

// 같은 묶음의 매핑끼리만 옮기고, 지금 자리인 곳은 받지 않는다.
TEST(InputMappingRowPlace_MovesWithinItsGroup) {
    CHECK(CanDropInputMapping(Row(1, 0), Row(1, 2), InputDropSide::Above));
    CHECK(CanDropInputMapping(Row(1, 0), Row(1, 1), InputDropSide::Below));
    CHECK(CanDropInputMapping(Row(1, 2), Row(1, 0), InputDropSide::Below));
    CHECK(CanDropInputMapping(Row(1, 1), Row(1, 0), InputDropSide::Above));
    CHECK(!CanDropInputMapping(Row(1, 0), Row(1, 1), InputDropSide::Above));
    CHECK(!CanDropInputMapping(Row(1, 1), Row(1, 0), InputDropSide::Below));
    CHECK(!CanDropInputMapping(Row(1, 1), Row(1, 1), InputDropSide::Below));
    CHECK(!CanDropInputMapping(Row(1, 0), Row(2, 2), InputDropSide::Below));
}

// 묶음은 액션이 달라도 묶음끼리 옮긴다. 다른 목록과 앞서 지은 화면의 줄은 받지 않는다.
TEST(InputMappingRowPlace_MovesGroupsInOneList) {
    CHECK(CanDropInputMapping(Row(1, 0, true), Row(2, 1, true), InputDropSide::Below));
    CHECK(!CanDropInputMapping(Row(1, 0, true), Row(2, 1, true), InputDropSide::Above));
    CHECK(!CanDropInputMapping(Row(1, 0), Row(2, 1, true), InputDropSide::Below));
    InputMappingRowPlace other = Row(2, 1, true);
    other.list = 1;
    CHECK(!CanDropInputMapping(Row(1, 0, true), other, InputDropSide::Below));
    other = Row(2, 1, true);
    other.build = 2;
    CHECK(!CanDropInputMapping(Row(1, 0, true), other, InputDropSide::Below));
}

} // namespace input_mapping_row_place_tests_file
