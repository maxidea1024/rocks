#include "../Private/AgentChatDisk.h"
#include "../Private/AgentObjectIdStore.h"
#include "AgentTestFolder.h"

#include <Core/FileRead.h>

using namespace rocks;

// 에이전트가 쓰는 짧은 객체 번호의 시험이다.
namespace agent_object_ids_tests_file {

using agent_chat_test::TestFolder;

namespace {

constexpr uint32 SecondSeat = editor::AgentObjectIdStore::IdsPerSeat + 1;

// 에디터 하나의 번호다. 같은 폴더로 둘을 만들면 두 에디터가 된다.
struct Editor {
    explicit Editor(StringView folder) noexcept
        : disk(allocator, platform::PhysicalFileSystem()), ids(allocator),
          store(allocator, disk, ids) {
        store.Open(folder);
    }

    SystemAllocator allocator;
    editor::AgentChatDisk disk;
    editor::AgentObjectIds ids;
    editor::AgentObjectIdStore store;
};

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
    ids.ForgetObjects();
    CHECK(ids.HandleOf(old).IsNull());
    CHECK(ids.IdOf(MakeHandle(10)) != old);
}

TEST(AgentObjectIds_EntityKeepsNumberWhenLevelCloses) {
    SystemAllocator allocator;
    editor::AgentObjectIds ids(allocator);
    const Guid entity{1, 2};
    const uint32 before = ids.IdOf(MakeHandle(10), entity);
    ids.ForgetObjects();
    CHECK(ids.HandleOf(before).IsNull());
    CHECK(ids.IdOf(MakeHandle(30), entity) == before);
}

TEST(AgentObjectIds_NextRunKeepsNumbers) {
    TestFolder folder("ids-next-run");
    const Guid entity{0x1234, 0x5678};
    uint32 actor = 0;
    uint32 part = 0;
    {
        Editor first(folder.At("Project"));
        part = first.ids.IdOf(MakeHandle(9));
        actor = first.ids.IdOf(MakeHandle(10), entity);
        CHECK(actor == 2);
    }

    Editor second(folder.At("Project"));
    CHECK(!second.store.NeedsUpdate());
    CHECK(second.ids.HandleOf(part).IsNull());
    CHECK(second.ids.IdOf(MakeHandle(40), entity) == actor);
    CHECK(second.ids.IdOf(MakeHandle(41)) == actor + 1);
}

// 저장하고 더 준 번호는 갑자기 꺼지면 파일에 없다. 그래도 다음 실행이 다시 주지 않는다.
TEST(AgentObjectIds_CrashDoesNotReuseNumbers) {
    TestFolder folder("ids-crash");
    TestFolder copy("ids-crash-copy");
    uint32 last = 0;
    {
        Editor first(folder.At("Project"));
        CHECK(first.ids.IdOf(MakeHandle(1), Guid{1, 1}) == 1);
        CHECK(first.store.NeedsUpdate());
        first.store.Update(10'000);
        CHECK(!first.store.NeedsUpdate());
        first.disk.Flush();
        // 꺼진 순간의 파일이다.
        Array<uint8> bytes(first.allocator);
        bool existed = false;
        CHECK(ReadWholeFile(platform::PhysicalFileSystem(), folder.At("Project/objects.json"),
                            1 << 20, bytes, existed));
        CHECK(copy.Write("Project/objects.json",
                         StringView(reinterpret_cast<const char*>(bytes.Data()), bytes.Size())));
        // Component의 번호는 저장하지 않지만 앞서 적은 끝을 넘기 전까지만이다.
        for (uint32 slot = 2; !first.store.NeedsUpdate(); ++slot) {
            last = first.ids.IdOf(MakeHandle(slot));
        }

        CHECK(last > 100);
    }

    Editor second(copy.At("Project"));
    CHECK(second.ids.IdOf(MakeHandle(7)) >= last);
    CHECK(second.ids.IdOf(MakeHandle(8), Guid{1, 1}) == 1);
}

TEST(AgentObjectIds_NewActorsWaitForTheNextSave) {
    TestFolder folder("ids-wait");
    Editor editor(folder.At("Project"));
    CHECK(editor.ids.IdOf(MakeHandle(1), Guid{1, 1}) != 0);
    editor.store.Update(10'000);
    CHECK(editor.ids.IdOf(MakeHandle(2), Guid{1, 2}) != 0);
    editor.store.Update(10'500);
    CHECK(editor.store.NeedsUpdate());
    editor.store.Update(12'000);
    CHECK(!editor.store.NeedsUpdate());
}

TEST(AgentObjectIds_TwoEditorsNeverShareNumbers) {
    TestFolder folder("ids-two");
    const Guid mine{1, 1};
    const Guid theirs{2, 2};
    uint32 other = 0;
    {
        Editor first(folder.At("Project"));
        Editor second(folder.At("Project"));
        CHECK(first.ids.IdOf(MakeHandle(1), mine) == 1);
        other = second.ids.IdOf(MakeHandle(1), theirs);
        CHECK(other == SecondSeat);
    }

    Editor again(folder.At("Project"));
    // 둘째 에디터의 대화에 있던 번호도 안다. 새 번호는 제 자리에서 준다.
    CHECK(again.ids.IdOf(MakeHandle(5), theirs) == other);
    CHECK(again.ids.IdOf(MakeHandle(6), mine) == 1);
    CHECK(again.ids.IdOf(MakeHandle(7)) == 2);
}

TEST(AgentObjectIds_BadFileLeavesItsSeat) {
    TestFolder folder("ids-bad");
    CHECK(folder.Write("Project/objects.json", R"({"version":1,"next":12,"actors":{"3)"));
    CHECK(folder.Write("Project/objects-2.json", R"({"version":2,"next":100000009})"));
    Editor editor(folder.At("Project"));
    CHECK(editor.ids.IdOf(MakeHandle(1)) == 2 * editor::AgentObjectIdStore::IdsPerSeat + 1);
}

TEST(AgentObjectIds_BadActorsAreSkipped) {
    TestFolder folder("ids-actors");
    CHECK(folder.Write("Project/objects.json",
                       R"({"version":1,"next":12,"actors":{"3":"nothing","x":"","20":)"
                       R"("00000000-0000-0001-0000-000000000001","4":)"
                       R"("00000000-0000-0002-0000-000000000002"}})"));
    Editor editor(folder.At("Project"));
    CHECK(editor.ids.IdOf(MakeHandle(1), Guid{2, 2}) == 4);
    CHECK(editor.ids.IdOf(MakeHandle(2), Guid{1, 1}) == 12);
}

} // namespace agent_object_ids_tests_file
