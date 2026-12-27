#include "../Private/LevelScript/LevelScriptRequests.h"

#include <Base/InitializerList.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Text/Uri.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>

// VS Code 확장에 맡기는 편집 요청 URI 시험이다(Docs/Design/LevelScript 4.8절 — LS4d1): 두 명령의
// 내용, 경로의 인코딩, 빈 값과 상대 경로 거부, 할당 실패.
using namespace rocks;
using editor::LevelScriptEvent;
using editor::LevelScriptReference;
using editor::MakeAddEventUri;
using editor::MakeAddReferenceUri;

namespace level_script_requests_tests_file {

namespace {

constexpr uint32 MaxRequestAttempts = 128;
constexpr StringView StageFile = "C:/Game/Levels/Stage01.spark";
constexpr LevelScriptReference Gate{.name = "Gate", .type = "Actor", .module = {}};
constexpr LevelScriptReference Door{.name = "Door", .type = "Door", .module = "Game/Props/Door"};

// uri가 command로 시작하고, '?' 뒤에 인코딩하지 않은 글자가 없으며, 풀면 json인지다.
bool Asks(const String& uri, StringView command, StringView json) noexcept {
    const StringView text = uri.View();
    if (!text.StartsWith(command)) {
        return false;
    }

    const StringView query =
        text.SliceBytes(command.ByteCount(), text.ByteCount() - command.ByteCount());
    for (usize index = 0; index < query.ByteCount(); ++index) {
        for (const char reserved : {'&', '=', '#', '+', '"', ' ', '{', ':', '/'}) {
            if (query.Data()[index] == reserved) {
                return false;
            }
        }
    }

    Array<char> decoded(uri.GetAllocator());
    if (!decoded.TryResize(query.ByteCount())) {
        return false;
    }

    auto size = TryPercentDecode(query, decoded.View());
    return size && StringView(decoded.View().Data(), size.Value()) == json;
}

constexpr StringView ReferenceCommand = "vscode://rocks.sparks/levelScript/addReference?";
constexpr StringView EventCommand = "vscode://rocks.sparks/levelScript/addEvent?";

} // namespace

TEST(LevelScriptRequests_AddReference) {
    SystemAllocator allocator;
    String uri(allocator);
    REQUIRE(MakeAddReferenceUri(StageFile, "Stage01", Gate, uri));
    CHECK(Asks(uri, ReferenceCommand,
               "{\"uri\":\"file:///C%3A/Game/Levels/Stage01.spark\",\"class\":\"Stage01\","
               "\"name\":\"Gate\",\"type\":\"Actor\"}"));
    REQUIRE(MakeAddReferenceUri(StageFile, "Stage01", Door, uri));
    CHECK(Asks(uri, ReferenceCommand,
               "{\"uri\":\"file:///C%3A/Game/Levels/Stage01.spark\",\"class\":\"Stage01\","
               "\"name\":\"Door\",\"type\":\"Door\",\"import\":\"Game/Props/Door\"}"));
}

TEST(LevelScriptRequests_AddEvent) {
    SystemAllocator allocator;
    String uri(allocator);
    REQUIRE(MakeAddEventUri(
        StageFile, "Stage01",
        LevelScriptEvent{.field = "Gate", .event = "TriggerEntered", .reference = nullptr}, uri));
    CHECK(Asks(uri, EventCommand,
               "{\"uri\":\"file:///C%3A/Game/Levels/Stage01.spark\",\"class\":\"Stage01\","
               "\"field\":\"Gate\",\"event\":\"TriggerEntered\"}"));
    // 필드가 없으면 필드와 handler를 요청 하나로 넣는다.
    const LevelScriptEvent opened{.field = "Door", .event = "Opened", .reference = &Door};
    REQUIRE(MakeAddEventUri(StageFile, "Stage01", opened, uri));
    CHECK(Asks(uri, EventCommand,
               "{\"uri\":\"file:///C%3A/Game/Levels/Stage01.spark\",\"class\":\"Stage01\","
               "\"field\":\"Door\",\"event\":\"Opened\",\"reference\":{\"name\":\"Door\","
               "\"type\":\"Door\",\"import\":\"Game/Props/Door\"}}"));
}

TEST(LevelScriptRequests_EncodesThePath) {
    struct PathCase {
        StringView path;
        StringView uri;
    };
    const PathCase cases[] = {
        {"C:\\My Game\\a&b=c#d%.spark", "file:///C%3A/My%20Game/a%26b%3Dc%23d%25.spark"},
        {"C:/\xEA\xB0\x80.spark", "file:///C%3A/%EA%B0%80.spark"},
        {"/Users/me/Stage.spark", "file:///Users/me/Stage.spark"},
        {"\\\\server\\share\\Stage.spark", "file://server/share/Stage.spark"},
    };
    SystemAllocator allocator;
    for (const PathCase& each : cases) {
        String uri(allocator);
        String json(allocator);
        REQUIRE(MakeAddReferenceUri(each.path, "Stage", Gate, uri));
        REQUIRE(json.TryAppend("{\"uri\":\""));
        REQUIRE(json.TryAppend(each.uri));
        REQUIRE(json.TryAppend("\",\"class\":\"Stage\",\"name\":\"Gate\",\"type\":\"Actor\"}"));
        CHECK(Asks(uri, ReferenceCommand, json.View()));
    }
}

TEST(LevelScriptRequests_RejectsIncompleteRequests) {
    SystemAllocator allocator;
    String uri(allocator);
    REQUIRE(uri.TryAssign("Old"));
    for (const StringView path :
         {"", "Levels/Stage.spark", "C:Stage.spark", "C:", "C:/\xFF.spark"}) {
        CHECK(MakeAddReferenceUri(path, "Stage", Gate, uri).Error() == ErrorCode::InvalidArgument);
    }

    CHECK(MakeAddReferenceUri(StageFile, "", Gate, uri).Error() == ErrorCode::InvalidArgument);
    LevelScriptReference untyped = Gate;
    untyped.type = {};
    CHECK(MakeAddReferenceUri(StageFile, "Stage", untyped, uri).Error() ==
          ErrorCode::InvalidArgument);
    const LevelScriptEvent unnamed{.field = "Gate", .event = {}, .reference = nullptr};
    CHECK(MakeAddEventUri(StageFile, "Stage", unnamed, uri).Error() == ErrorCode::InvalidArgument);
    // 함께 넣는 필드는 handler가 쓰는 필드여야 한다.
    const LevelScriptEvent other{.field = "Gate", .event = "Opened", .reference = &Door};
    CHECK(MakeAddEventUri(StageFile, "Stage", other, uri).Error() == ErrorCode::InvalidArgument);
    CHECK(uri.View() == "Old");
}

TEST(LevelScriptRequests_AllocationFailureKeepsTheOldText) {
    SystemAllocator allocator;
    const LevelScriptEvent opened{.field = "Door", .event = "Opened", .reference = &Door};
    bool done = false;
    uint32 failures = 0;
    for (uint32 attempt = 1; attempt <= MaxRequestAttempts && !done; ++attempt) {
        test::NFailAllocator failing(allocator);
        String uri(failing);
        REQUIRE(uri.TryAssign("Old"));
        failing.FailOnAttempt(attempt);
        auto made = MakeAddEventUri(StageFile, "Stage01", opened, uri);
        done = made.IsOk();
        failures += done ? 0 : 1;
        CHECK(done || (made.Error() == ErrorCode::OutOfMemory && uri.View() == "Old"));
    }

    CHECK(done && failures > 0);
}

} // namespace level_script_requests_tests_file
