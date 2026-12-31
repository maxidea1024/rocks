#include "../Private/AgentObjectIds.h"

#include <Core/Memory/SystemAllocator.h>
#include <TestSupport/Test.h>

using namespace rocks;

// 에이전트가 쓰는 짧은 객체 번호의 시험이다.
namespace agent_object_ids_tests_file {

namespace {

ObjectHandle MakeHandle(uint32 slot) noexcept {
    return ObjectHandle{.registry = 1, .slot = slot, .generation = 1};
}

} // namespace

TEST(AgentObjectIds_KeepNumbers) {
    SystemAllocator allocator;
    editor::AgentObjectIds ids(allocator);
    const uint32 first = ids.IdOf(MakeHandle(10));
    const uint32 second = ids.IdOf(MakeHandle(11));
    CHECK(first == 1);
    CHECK(second == 2);
    CHECK(ids.IdOf(MakeHandle(10)) == first);
    CHECK(ids.HandleOf(second) == MakeHandle(11));
    CHECK(ids.HandleOf(0).IsNull());
    CHECK(ids.HandleOf(3).IsNull());
}

TEST(AgentObjectIds_RevivedEntityKeepsNumber) {
    SystemAllocator allocator;
    editor::AgentObjectIds ids(allocator);
    const Guid entity{1, 2};
    const uint32 before = ids.IdOf(MakeHandle(10), entity);
    // undo가 다른 handle로 되살렸다.
    CHECK(ids.IdOf(MakeHandle(20), entity) == before);
    CHECK(ids.HandleOf(before) == MakeHandle(20));
}

TEST(AgentObjectIds_ClearedNumbersAreNotReused) {
    SystemAllocator allocator;
    editor::AgentObjectIds ids(allocator);
    const uint32 old = ids.IdOf(MakeHandle(10));
    ids.Clear();
    CHECK(ids.HandleOf(old).IsNull());
    CHECK(ids.IdOf(MakeHandle(10)) != old);
}

} // namespace agent_object_ids_tests_file
