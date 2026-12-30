#include "../Private/Shell/ShellOuterSubsystems.h"

#include <Core/Memory/SystemAllocator.h>
#include <TestSupport/Test.h>

// 셸 바깥 subsystem 표 시험이다(Docs/Design/RocksStrata 40-PeerRequests.ko.md 40.10절 OS1): 더하기·
// 찾기·지우기, 같은 키 AlreadyExists·빈 키·null InvalidArgument, 창(Lookup)이 표를 읽음(뒤에 넣은
// 것도 보임).
namespace shell_outer_subsystems_tests_file {

using namespace rocks;
using namespace rocks::editor;

namespace {

struct RenderSide {
    int value = 1;
};

struct ScriptSide {
    int value = 2;
};

template <class T>
ErrorCode OuterErrorOf(const Result<T>& result) noexcept {
    return result ? ErrorCode::None : result.Error();
}

} // namespace

TEST(ShellOuterSubsystems_AddFindRemove) {
    SystemAllocator allocator;
    ShellOuterSubsystems outer(allocator);
    RenderSide render;
    ScriptSide script;
    const SubsystemKey renderKey = SubsystemKeyOf<RenderSide>();
    const SubsystemKey scriptKey = SubsystemKeyOf<ScriptSide>();
    REQUIRE(outer.Add(renderKey, &render));
    CHECK(outer.Find(renderKey) == &render);
    CHECK(outer.Find(scriptKey) == nullptr);
    CHECK(OuterErrorOf(outer.Add(renderKey, &script)) == ErrorCode::AlreadyExists);
    CHECK(OuterErrorOf(outer.Add(nullptr, &script)) == ErrorCode::InvalidArgument);
    CHECK(OuterErrorOf(outer.Add(scriptKey, nullptr)) == ErrorCode::InvalidArgument);
    CHECK(outer.Find(renderKey) == &render);

    const OuterSubsystemLookup lookup = outer.Lookup();
    REQUIRE(lookup.find != nullptr);
    CHECK(lookup.find(lookup.context, renderKey) == &render);
    CHECK(lookup.find(lookup.context, scriptKey) == nullptr);
    REQUIRE(outer.Add(scriptKey, &script));
    CHECK(lookup.find(lookup.context, scriptKey) == &script);

    outer.Remove(renderKey);
    outer.Remove(renderKey);
    CHECK(outer.Find(renderKey) == nullptr);
    CHECK(lookup.find(lookup.context, renderKey) == nullptr);
    CHECK(outer.Find(scriptKey) == &script);
}

} // namespace shell_outer_subsystems_tests_file
