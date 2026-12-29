#include "../Private/InputMappingNames.h"
#include "InputEditTestSupport.h"

#include <Base/InitializerList.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Move.h>
#include <Localization/TextContext.h>
#include <TestSupport/NFailAllocator.h>

// 매핑 이름 검사 시험이다(Docs/Design/InputActions 9.7절 — IA6c5): 다른 에셋·같은 컨텍스트·프로필의
// 겹침, 자기 이름, 여러 자리, 길이, 빈 이름, 끄기, 할당 실패.
using namespace rocks;
using namespace rocks::input_edit_test;
using editor::InputMappingNameProblem;
using editor::InputMappingNames;
using editor::InputMappingPlace;

namespace input_mapping_names_tests_file {

namespace {

constexpr ObjectHandle JumpAction{7, 1, 1};
constexpr ObjectHandle WalkContext{7, 2, 1};
constexpr ObjectHandle NewAction{7, 3, 1};
constexpr uint32 MaxNameAttempts = 64;

bool SetMappingName(Allocator& allocator, Optional<input::PlayerMappingSettings>& settings,
                    StringView name) noexcept {
    input::PlayerMappingSettings value(allocator);
    const bool assigned = value.name.TryAssign(name).IsOk();
    settings = Move(value);
    return assigned;
}

// 액션 "Jump"와, 기본 바인딩 셋("Forward", 이름 없음, "Back")·프로필 바인딩 하나("Southpaw
// Forward")를 가진 컨텍스트다.
struct MappingNameBench {
    SystemAllocator allocator;
    input::InputActionSettings action{allocator};
    input::InputContextData context{allocator};
    bool ready = false;

    MappingNameBench() noexcept {
        const uint32 actions[] = {1, 1, 1};
        context.bindings = Bindings(allocator, actions);
        input::InputProfileBindings profile(allocator);
        profile.bindings = Bindings(allocator, Span<const uint32>(actions, 1));
        ready =
            SetMappingName(allocator, action.mappingSettings, "Jump") &&
            SetMappingName(allocator, context.bindings[0].mappingSettings, "Forward") &&
            SetMappingName(allocator, context.bindings[2].mappingSettings, "Back") &&
            SetMappingName(allocator, profile.bindings[0].mappingSettings, "Southpaw Forward") &&
            context.profileOverrides.TryPushBack(Move(profile)).IsOk();
    }

    Result<void> Collect(InputMappingNames& names) const noexcept {
        auto added = names.TryAddAction(JumpAction, action);
        return added ? names.TryAddContext(WalkContext, context) : Move(added);
    }
};

constexpr InputMappingPlace NewPlace{.object = NewAction};

} // namespace

TEST(InputMappingNames_RefusesNamesUsedElsewhere) {
    MappingNameBench bench;
    REQUIRE(bench.ready);
    InputMappingNames names(bench.allocator);
    REQUIRE(bench.Collect(names));
    const Span<const InputMappingPlace> edited(&NewPlace, 1);
    CHECK(names.Check("Crouch", edited, true).problem == InputMappingNameProblem::None);
    const auto jump = names.Check("Jump", edited, true);
    CHECK(jump.problem == InputMappingNameProblem::InUse && jump.user == JumpAction);
    for (const StringView name : {"Forward", "Back", "Southpaw Forward"}) {
        const auto verdict = names.Check(name, edited, true);
        CHECK(verdict.problem == InputMappingNameProblem::InUse && verdict.user == WalkContext);
        CHECK(names.Check(name, edited, false).problem == InputMappingNameProblem::None);
    }

    // 저장된 키를 찾는 비교와 같이 대소문자를 가린다. 빈 이름은 저장할 때 막는다.
    CHECK(names.Check("jump", edited, true).problem == InputMappingNameProblem::None);
    CHECK(names.Check("", edited, true).problem == InputMappingNameProblem::None);
}

TEST(InputMappingNames_KeepsItsOwnName) {
    MappingNameBench bench;
    REQUIRE(bench.ready);
    // 이미 겹친 데이터에서도 바꾸지 않은 이름은 막지 않는다.
    REQUIRE(SetMappingName(bench.allocator, bench.context.bindings[1].mappingSettings, "Jump"));
    InputMappingNames names(bench.allocator);
    REQUIRE(bench.Collect(names));
    const InputMappingPlace jump{.object = JumpAction};
    CHECK(names.Check("Jump", Span<const InputMappingPlace>(&jump, 1), true).problem ==
          InputMappingNameProblem::None);
    // 같은 컨텍스트의 다른 바인딩은 자기 이름이 아니다.
    const InputMappingPlace back{WalkContext, InputMappingPlace::BaseList, 2};
    const auto forward = names.Check("Forward", Span<const InputMappingPlace>(&back, 1), true);
    CHECK(forward.problem == InputMappingNameProblem::InUse && forward.user == WalkContext);
    CHECK(names.Check("Back", Span<const InputMappingPlace>(&back, 1), true).problem ==
          InputMappingNameProblem::None);
    // 프로필의 같은 번호는 다른 자리다.
    const InputMappingPlace profile{WalkContext, InputMappingPlace::BaseList + 1, 0};
    CHECK(names.Check("Forward", Span<const InputMappingPlace>(&profile, 1), true).problem ==
          InputMappingNameProblem::InUse);
}

TEST(InputMappingNames_SeveralPlacesCannotShareANewName) {
    MappingNameBench bench;
    REQUIRE(bench.ready);
    InputMappingNames names(bench.allocator);
    REQUIRE(bench.Collect(names));
    const InputMappingPlace places[] = {{.object = JumpAction}, {.object = NewAction}};
    const auto shared = names.Check("Crouch", places, true);
    CHECK(shared.problem == InputMappingNameProblem::Shared && shared.user.IsNull());
    // 고른 것 가운데 하나만 쓰던 이름도 나눠 갖지 못한다. 고른 차례와 상관없다.
    const InputMappingPlace reversed[] = {places[1], places[0]};
    CHECK(names.Check("Jump", places, true).problem == InputMappingNameProblem::Shared);
    CHECK(names.Check("Jump", reversed, true).problem == InputMappingNameProblem::Shared);
    // 고르지 않은 곳이 쓰는 이름이면 그곳을 알린다.
    const auto taken = names.Check("Forward", places, true);
    CHECK(taken.problem == InputMappingNameProblem::InUse && taken.user == WalkContext);
    CHECK(names.Check("", places, true).problem == InputMappingNameProblem::None);
    CHECK(names.Check("Crouch", places, false).problem == InputMappingNameProblem::None);
}

TEST(InputMappingNames_LimitsTheLength) {
    SystemAllocator allocator;
    const InputMappingNames names(allocator);
    char longest[editor::MaxMappingNameBytes + 1];
    for (char& letter : longest) {
        letter = 'a';
    }

    const Span<const InputMappingPlace> edited(&NewPlace, 1);
    CHECK(names.Check(StringView(longest, editor::MaxMappingNameBytes), edited, true).problem ==
          InputMappingNameProblem::None);
    for (const bool checkUses : {false, true}) {
        CHECK(names.Check(StringView(longest, sizeof(longest)), edited, checkUses).problem ==
              InputMappingNameProblem::TooLong);
    }
}

TEST(InputMappingNames_SaysWhy) {
    const auto shows = [](InputMappingNameProblem problem, StringView expected) noexcept {
        const Text text =
            editor::InputMappingNameProblemText(problem, Text::FromValue(StringView("IA_Jump")));
        auto shown = ResolveText(text, TextContextSnapshot::Source());
        return shown && shown.Value().value.View() == expected;
    };
    CHECK(shows(InputMappingNameProblem::InUse, "Name is already in use by 'IA_Jump'"));
    CHECK(shows(InputMappingNameProblem::Shared, "Several mappings cannot share one name"));
    CHECK(shows(InputMappingNameProblem::TooLong, "Names must be at most 1,023 bytes long"));
}

TEST(InputMappingNames_ReportsAllocationFailure) {
    MappingNameBench bench;
    REQUIRE(bench.ready);
    bool done = false;
    uint32 failures = 0;
    for (uint32 attempt = 1; attempt <= MaxNameAttempts && !done; ++attempt) {
        test::NFailAllocator failing(bench.allocator);
        InputMappingNames names(failing);
        failing.FailOnAttempt(attempt);
        auto added = bench.Collect(names);
        done = added.IsOk();
        failures += done ? 0 : 1;
        CHECK(done || added.Error() == ErrorCode::OutOfMemory);
    }

    CHECK(done && failures > 0);
}

} // namespace input_mapping_names_tests_file
