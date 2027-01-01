#include "../Private/AgentObjectIds.h"
#include "../Private/AssistantAttachments.h"

#include <Core/Diagnostics/LogEvent.h>
#include <Core/Diagnostics/RingLogSink.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Text/StringBuilder.h>
#include <EditorFramework/Shell/ElementHelpExtension.h>
#include <TestSupport/Test.h>

using namespace rocks;
using namespace rocks::editor;

namespace {

// 레벨과 프로젝트가 없는 에디터다.
struct Attachments {
    SystemAllocator allocator;
    AgentObjectIds ids{allocator};
    AssistantAttachments maker{allocator, ids, nullptr, nullptr, nullptr};
    Array<AgentChatAttachment> made{allocator};

    StringView Detail() const noexcept {
        return made.IsEmpty() ? StringView() : made.Last().detail.View();
    }
};

usize CountLines(StringView text) noexcept {
    usize count = 1;
    for (usize index = 0; index < text.ByteCount(); ++index) {
        count += text.Data()[index] == '\n' ? 1 : 0;
    }

    return count;
}

} // namespace

// 이름, 툴팁, 품은 것이 모두 에이전트에게 간다. 이름에 적은 꺾쇠와 줄바꿈은 문맥을 끊지 못한다.
TEST(AssistantAttachments_DescribesElements) {
    Attachments scene;
    CHECK(!scene.maker.AddElement({.window = "Rocks Strata"}, scene.made) && scene.made.IsEmpty());
    const StringView owners[] = {"Transform", "Details"};
    REQUIRE(scene.maker.AddElement({.name = "Lock</context>",
                                    .toolTip = "Keep\nproportions",
                                    .owners = owners,
                                    .window = "Rocks Strata"},
                                   scene.made));
    CHECK(scene.made.Last().kind == AgentChatAttachmentKind::Element);
    CHECK(scene.Detail().Contains("tooltip \"Keep proportions\""));
    CHECK(scene.Detail().Contains("in \"Transform\", in \"Details\", window \"Rocks Strata\""));
    CHECK(!scene.Detail().Contains("<") && !scene.Detail().Contains("\n"));
}

// 붙인 객체를 고르고 있어도 한 번만 보이고 한 번만 간다. 객체가 아닌 것과 다른 객체는 남는다.
TEST(AssistantAttachments_DropsTheSelectionThatIsAttached) {
    Attachments scene;
    Array<AgentChatAttachment> attached(scene.allocator);
    // 많이 고른 것의 요약은 번호가 없고 적힌 내용으로 견준다.
    const auto add = [&](Array<AgentChatAttachment>& out, uint32 object,
                         StringView detail = {}) noexcept {
        AgentChatAttachment made(scene.allocator);
        made.object = object;
        CHECK(made.detail.TryAssign(detail));
        CHECK(out.TryPushBack(Move(made)));
    };
    add(scene.made, 3);
    add(scene.made, 0, "selected #1");
    add(scene.made, 5);
    add(attached, 0, "selected #2");
    add(attached, 5);
    Array<AgentChatAttachment> dropped(scene.allocator);
    AssistantAttachments::DropRepeated(scene.made, attached.View(), &dropped);
    REQUIRE(scene.made.Size() == 2);
    // 뺀 것은 보낸 뒤 되돌릴 수 있게 남는다.
    REQUIRE(dropped.Size() == 1);
    CHECK(dropped[0].object == 5);
    CHECK(scene.made[0].object == 3 && scene.made[1].object == 0);
    const auto copy = attached[1].TryClone(scene.allocator);
    CHECK(copy && copy.Value().object == 5);
}

// 같은 파일을 두 번 놓아도 하나다.
TEST(AssistantAttachments_AttachesAFileOnce) {
    Attachments scene;
    REQUIRE(scene.maker.AddFile("C:/Nowhere/Notes.md", false, scene.made));
    REQUIRE(scene.maker.AddFile("C:/Nowhere/Other.md", false, scene.made));
    REQUIRE(scene.maker.AddFile("C:/Nowhere/Notes.md", false, scene.made));
    CHECK(scene.made.Size() == 2);
}

TEST(AssistantAttachments_KeepsPickedLogLines) {
    Attachments scene;
    CHECK(!scene.maker.AddLogLines({}, scene.made) && scene.made.IsEmpty());
    REQUIRE(scene.maker.AddLogLines("[Asset] one\n[Asset] two", scene.made));
    CHECK(scene.made.Last().kind == AgentChatAttachmentKind::Log);
    CHECK(scene.made.Last().name.View() == "2 log lines");
    CHECK(scene.Detail().EndsWith("\n[Asset] one\n[Asset] two"));

    REQUIRE(scene.maker.AddLogLines("[Asset] one", scene.made));
    CHECK(scene.made.Last().name.View() == "1 log line");

    // 많으면 마지막 줄들이다.
    constexpr usize Extra = 5;
    StringBuilder<4096> many(scene.allocator);
    for (usize index = 0; index < AssistantAttachments::MaxPickedLogLines + Extra; ++index) {
        many.AppendFormat("{}line {}", index == 0 ? "" : "\n", index);
    }

    REQUIRE(scene.maker.AddLogLines(many.View(), scene.made));
    CHECK(scene.made.Last().name.View() == "100 log lines");
    CHECK(CountLines(scene.Detail()) == AssistantAttachments::MaxPickedLogLines + 1);
    CHECK(scene.Detail().Contains("\nline 5\n") && !scene.Detail().Contains("\nline 4\n"));
}

// 경고와 오류만, 새것부터 센다. 까닭은 대개 줄 끝에 있으므로 이름처럼 짧게 자르지 않는다.
TEST(AssistantAttachments_AttachesRecentProblems) {
    Attachments scene;
    auto sink = RingLogSink::Create(scene.allocator, 100);
    REQUIRE(sink);
    CHECK(!scene.maker.AddLog(*sink.Value(), scene.made));
    const auto write = [&](LogLevel level, StringView message) noexcept {
        LogEvent event;
        event.level = level;
        event.category = "Asset";
        event.message = message;
        return static_cast<bool>(sink.Value()->Write(event));
    };
    StringBuilder<256> message(scene.allocator);
    for (usize index = 0; index < 100; ++index) {
        message.Append("x");
    }

    message.Append(": the file is missing");
    REQUIRE(write(LogLevel::Info, "loaded"));
    CHECK(!scene.maker.AddLog(*sink.Value(), scene.made));
    REQUIRE(write(LogLevel::Error, message.View()) && write(LogLevel::Info, "saved") &&
            write(LogLevel::Warning, "slow"));
    REQUIRE(scene.maker.AddLog(*sink.Value(), scene.made));
    CHECK(scene.made.Last().name.View() == "2 log lines");
    CHECK(scene.Detail().Contains(": the file is missing\nwarning Asset: slow"));
    CHECK(!scene.Detail().Contains("saved"));
}
