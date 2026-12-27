#include "../Private/ContextActionPlan.h"
#include "InputEditTestSupport.h"

#include <Core/Memory/SystemAllocator.h>
#include <TestSupport/NFailAllocator.h>

// 컨텍스트의 actions 맞추기 계산 시험이다(Docs/Design/InputActions 9.4절 — IA6c1): 더할 것과 뺄 것,
// 프로필만 가리키는 액션, 하위 객체, 같은 객체의 되풀이, null 원소, 남는 순서, 할당 실패.
using namespace rocks;
using namespace rocks::input_edit_test;
using editor::ContextActionEntry;
using editor::ContextActionPlan;
namespace context_action_plan_tests_file {

namespace {

constexpr uint64 RegistryId = 7;
constexpr uint32 MaxAttempts = 64;

ContextActionEntry AssetEntry(uint32 action) noexcept {
    return {ObjectHandle{RegistryId, action, 1}, ActionId(action), false};
}

ContextActionEntry EmbeddedEntry(uint32 action) noexcept {
    return {ObjectHandle{RegistryId, action, 1}, ActionId(action), true};
}

bool SameActions(Span<const Guid> ids, Span<const uint32> actions) noexcept {
    if (ids.Size() != actions.Size()) {
        return false;
    }

    for (usize index = 0; index < ids.Size(); ++index) {
        if (ids[index] != ActionId(actions[index])) {
            return false;
        }
    }

    return true;
}

// 기본 바인딩 base와 프로필마다의 바인딩으로 데이터를 채운다.
bool Fill(input::InputContextData& data, Allocator& allocator, Span<const uint32> base,
          Span<const uint32> profile) noexcept {
    data.bindings = Bindings(allocator, base);
    if (profile.IsEmpty()) {
        return true;
    }

    input::InputProfileBindings bindings(allocator);
    bindings.bindings = Bindings(allocator, profile);
    return bindings.profile.TryAssign("Southpaw").IsOk() &&
           data.profileOverrides.TryPushBack(Move(bindings)).IsOk();
}

} // namespace

TEST(ContextActionPlan_EmptyContext) {
    SystemAllocator allocator;
    const input::InputContextData data(allocator);
    ContextActionPlan plan(allocator);
    CHECK(!plan.Changes());
    REQUIRE(plan.TryBuild(data, {}));
    CHECK(plan.Kept().IsEmpty() && plan.Missing().IsEmpty() && !plan.Changes());
}

// 없는 액션은 처음 나온 차례로 한 번씩 더한다(기본 바인딩 먼저, 그다음 프로필). 빈 액션은 더하지
// 않는다.
TEST(ContextActionPlan_AddsBoundActionsOnce) {
    SystemAllocator allocator;
    input::InputContextData data(allocator);
    const uint32 base[] = {31, 1, 11, 32};
    const uint32 profile[] = {12, 41, 2, 42};
    REQUIRE(Fill(data, allocator, base, profile));
    ContextActionPlan plan(allocator);
    REQUIRE(plan.TryBuild(data, {}));
    const uint32 added[] = {3, 1, 4};
    CHECK(SameActions(plan.Missing(), added) && plan.Kept().IsEmpty() && plan.Changes());

    // 이미 있는 것은 남고 없는 것만 더한다.
    const ContextActionEntry current[] = {AssetEntry(4), AssetEntry(3)};
    REQUIRE(plan.TryBuild(data, current));
    const uint32 kept[] = {0, 1};
    const uint32 rest[] = {1};
    CHECK(SameNumbers(plan.Kept(), kept) && SameActions(plan.Missing(), rest) && plan.Changes());
}

// 가리키는 바인딩이 없는 원소, 같은 객체의 되풀이, null 원소를 뺀다. 남는 순서는 그대로다. 프로필만
// 가리키는 액션은 남는다.
TEST(ContextActionPlan_DropsUnusedElements) {
    SystemAllocator allocator;
    input::InputContextData data(allocator);
    const uint32 base[] = {11, 31};
    const uint32 profile[] = {21};
    REQUIRE(Fill(data, allocator, base, profile));
    const ContextActionEntry current[] = {AssetEntry(3), AssetEntry(9),        AssetEntry(2),
                                          AssetEntry(3), ContextActionEntry{}, AssetEntry(1)};
    ContextActionPlan plan(allocator);
    REQUIRE(plan.TryBuild(data, current));
    const uint32 kept[] = {0, 2, 5};
    CHECK(SameNumbers(plan.Kept(), kept) && plan.Missing().IsEmpty() && plan.Changes());

    // 맞는 목록은 바뀌지 않는다.
    const ContextActionEntry settled[] = {AssetEntry(3), AssetEntry(2), AssetEntry(1)};
    REQUIRE(plan.TryBuild(data, settled));
    CHECK(plan.Kept().Size() == 3 && !plan.Changes());
}

// 하위 객체 액션은 가리키는 바인딩이 없어도, id가 0이어도 남는다. 되풀이는 뺀다. 바인딩이 하위
// 객체를 가리키면 더하지 않는다.
TEST(ContextActionPlan_KeepsEmbeddedActions) {
    SystemAllocator allocator;
    input::InputContextData data(allocator);
    const uint32 base[] = {51};
    REQUIRE(Fill(data, allocator, base, {}));
    const ContextActionEntry nameless{ObjectHandle{RegistryId, 90, 1}, Guid{}, true};
    const ContextActionEntry current[] = {EmbeddedEntry(5), EmbeddedEntry(6), nameless,
                                          EmbeddedEntry(6)};
    ContextActionPlan plan(allocator);
    REQUIRE(plan.TryBuild(data, current));
    const uint32 kept[] = {0, 1, 2};
    CHECK(SameNumbers(plan.Kept(), kept) && plan.Missing().IsEmpty() && plan.Changes());
}

TEST(ContextActionPlan_AllocationFailuresKeepPlan) {
    SystemAllocator allocator;
    input::InputContextData data(allocator);
    const uint32 base[] = {11, 21, 31};
    REQUIRE(Fill(data, allocator, base, {}));
    input::InputContextData beforeData(allocator);
    const uint32 beforeBase[] = {71};
    REQUIRE(Fill(beforeData, allocator, beforeBase, {}));
    const ContextActionEntry current[] = {AssetEntry(2)};
    const uint32 beforeAdded[] = {7};
    const uint32 added[] = {1, 3};
    bool done = false;
    uint32 failures = 0;
    for (uint32 attempt = 1; attempt <= MaxAttempts && !done; ++attempt) {
        test::NFailAllocator failing(allocator);
        ContextActionPlan plan(failing);
        REQUIRE(plan.TryBuild(beforeData, {}));
        failing.FailOnAttempt(attempt);
        auto built = plan.TryBuild(data, current);
        done = built.IsOk();
        failures += done ? 0 : 1;
        CHECK(done || built.Error() == ErrorCode::OutOfMemory);
        CHECK(plan.Kept().Size() == (done ? 1 : 0));
        CHECK(SameActions(plan.Missing(),
                          done ? Span<const uint32>(added) : Span<const uint32>(beforeAdded)));
    }

    CHECK(done && failures > 0);
}

} // namespace context_action_plan_tests_file
