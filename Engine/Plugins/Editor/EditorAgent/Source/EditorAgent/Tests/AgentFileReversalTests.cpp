#include "../Private/AgentFileReversal.h"
#include "AgentTestFolder.h"

#include <Core/Containers/Array.h>
#include <Core/FileRead.h>

using namespace rocks;

// 에이전트가 고친 파일을 되돌리는 시험이다: 줄바꿈과 BOM, 새 파일, 뒤에 고친 파일, 밖의 파일.
namespace agent_file_reversal_tests_file {

using agent_chat_test::TestFolder;
using editor::AgentChatFileChange;
using editor::AgentFileState;

namespace {

struct Scene {
    explicit Scene(StringView tag) noexcept : folder(tag), change(folder.allocator) {
        change.whole = true;
    }

    bool Changes(StringView path, StringView before, StringView after) noexcept {
        return change.path.TryAssign(folder.At(path)) && change.before.TryAssign(before) &&
               change.after.TryAssign(after);
    }

    AgentFileState State() noexcept {
        return editor::ReadAgentFileState(platform::PhysicalFileSystem(), folder.allocator, change,
                                          folder.root.View());
    }

    // 되돌리거나 다시 적용한 뒤의 상태다. 쓰지 못하면 Unreadable이다.
    AgentFileState Revert(bool reapplies = false) noexcept {
        auto state = editor::RevertAgentFile(platform::PhysicalFileSystem(), folder.allocator,
                                             change, folder.root.View(), reapplies);
        return state ? state.Value() : AgentFileState::Unreadable;
    }

    bool Holds(StringView path, StringView text) noexcept {
        Array<uint8> bytes(folder.allocator);
        bool exists = false;
        return ReadWholeFile(platform::PhysicalFileSystem(), folder.At(path), 1024, bytes,
                             exists) &&
               exists &&
               StringView(reinterpret_cast<const char*>(bytes.Data()), bytes.Size()) == text;
    }

    TestFolder folder;
    AgentChatFileChange change;
};

} // namespace

TEST(AgentFileReversal_KeepsTheShapeOfTheFile) {
    Scene scene("file-shape");
    REQUIRE(scene.folder.Write("a.txt", "\xEF\xBB\xBF"
                                        "1\r\n2\r\n"));
    // 프로그램은 BOM과 CR을 빼고 알린다.
    REQUIRE(scene.Changes("a.txt", "0\n2\n", "1\n2\n"));
    CHECK(scene.State() == AgentFileState::Applied);
    CHECK(scene.Revert() == AgentFileState::Reverted);
    CHECK(scene.Holds("a.txt", "\xEF\xBB\xBF"
                               "0\r\n2\r\n"));
    CHECK(scene.State() == AgentFileState::Reverted);
    CHECK(scene.Revert(true) == AgentFileState::Applied);
    CHECK(scene.Holds("a.txt", "\xEF\xBB\xBF"
                               "1\r\n2\r\n"));
}

TEST(AgentFileReversal_DoesNotOverwriteLaterEdits) {
    Scene scene("file-later");
    REQUIRE(scene.folder.Write("a.txt", "mine"));
    REQUIRE(scene.Changes("a.txt", "0", "1"));
    CHECK(scene.State() == AgentFileState::Changed && scene.Revert() == AgentFileState::Changed);
    CHECK(scene.Holds("a.txt", "mine"));
    // 바뀐 자리만 알면 되돌리지 않는다.
    scene.change.whole = false;
    CHECK(scene.Revert() == AgentFileState::NotKept);
}

TEST(AgentFileReversal_RemovesCreatedFiles) {
    Scene scene("file-created");
    REQUIRE(scene.folder.Write("new.txt", "text"));
    REQUIRE(scene.Changes("new.txt", "", "text"));
    scene.change.created = true;
    CHECK(scene.Revert() == AgentFileState::Reverted);
    CHECK(!scene.folder.Has("new.txt"));
    CHECK(scene.Revert(true) == AgentFileState::Applied);
    CHECK(scene.Holds("new.txt", "text"));
}

TEST(AgentFileReversal_StaysInTheProject) {
    Scene scene("file-outside");
    REQUIRE(scene.folder.Write("project/a.txt", "1"));
    REQUIRE(scene.folder.Write("b.txt", "1"));
    REQUIRE(scene.Changes("project/../b.txt", "0", "1"));
    String project(scene.folder.allocator);
    REQUIRE(project.TryAssign(scene.folder.At("project")));
    const auto state = [&]() noexcept {
        return editor::ReadAgentFileState(platform::PhysicalFileSystem(), scene.folder.allocator,
                                          scene.change, project.View());
    };
    CHECK(state() == AgentFileState::Outside);
    REQUIRE(scene.Changes("b.txt", "0", "1"));
    CHECK(state() == AgentFileState::Outside);
    REQUIRE(scene.change.path.TryAssign("a.txt"));
    CHECK(state() == AgentFileState::Applied);
}

TEST(AgentChatFileChange_JoinsStepsOfOneFile) {
    SystemAllocator allocator;
    const auto make = [&](StringView before, StringView after) noexcept {
        AgentChatFileChange change(allocator);
        change.whole = true;
        CHECK(change.path.TryAssign("a.txt") && change.before.TryAssign(before) &&
              change.after.TryAssign(after));
        return change;
    };
    AgentChatFileChange first = make("0", "1");
    AgentChatFileChange second = make("1", "2");
    CHECK(first.TryMerge(second));
    CHECK(first.before.View() == "0" && first.after.View() == "2");
    // 사이에 다른 쪽이 고쳤으면 잇지 않는다.
    AgentChatFileChange third = make("9", "3");
    CHECK(!first.TryMerge(third));
}

} // namespace agent_file_reversal_tests_file
