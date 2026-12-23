#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>
#include <Core/Diagnostics/LogSystem.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Text/StringBuilder.h>
#include <Localization/CodeTextId.h>
#include <Localization/CodeTextRegistry.h>
#include <Localization/Loc.h>
#include <Localization/LocalizationLog.h>
#include <Localization/ReceivedText.h>
#include <Localization/TextAllocatorOverride.h>
#include <Localization/TextHistory.h>
#include <Localization/TextKey.h>
#include <Platform/Fatal.h>
#include "TextContextTestSupport.h"

// 네트워크에서 받은 문구 읽기(Localization/ReceivedText.h — Docs/Design/Localization 4.9절 LZ7c)
// 시험이다. 저장된 문구 읽기와 결과가 같고 빠진 키를 알리지도 기록하지도 않는지 본다.
using namespace rocks;

namespace received_text_tests_file {

namespace {

// 알린 키 기록의 한도(CodeTextRegistry.cpp의 1024)보다 많은 수다.
constexpr usize ForgedKeyCount = 1100;

// Localization 범주의 Warning·Error 수를 센다.
class ReceivedTextLogCounter final : public RuntimeLogSink {
public:
    Result<void> Write(const LogEvent& event) noexcept override {
        if (event.category == LogLocalization.Name()) {
            warnings += event.level == LogLevel::Warning ? 1 : 0;
            errors += event.level == LogLevel::Error ? 1 : 0;
        }

        return Result<void>::Success();
    }

    Result<void> Flush() noexcept override {
        return Result<void>::Success();
    }

    uint32 warnings = 0;
    uint32 errors = 0;
};

// 시험이 등록부를 바꾸면 끝에 비운다(알린 키 기록도 함께 비워진다).
struct ReceivedTextRegistryScope {
    ~ReceivedTextRegistryScope() noexcept {
        ClearCodeTextRegistry();
    }
};

bool ReceivedTextIsCode(const Text& text, StringView key, StringView source) noexcept {
    TextPersistentView view;
    return text.TryGetPersistentForm(view) && view.form == TextPersistentForm::CodeLiteral &&
           view.key == key && view.source == source && view.id == CodeKeyTextId(key) &&
           view.sourceRevision == CodeTextSourceRevision(source);
}

bool ReceivedTextShows(const Text& text, StringView expected) noexcept {
    auto resolved = ResolveText(text, TextContextSnapshot::Source());
    return resolved && resolved.Value().value.View() == expected;
}

} // namespace

// 읽기 순서는 저장된 문구와 같다: 이 프로세스의 Loc, 등록부, 받은 원문.
TEST(ReceivedText_CodeTextUsesTheCurrentSource) {
    const ReceivedTextRegistryScope registry;
    const Text local = Loc("ReceivedTest.Local", "Local source");
    auto interned = ReadReceivedCodeText("ReceivedTest.Local", "Peer source");
    REQUIRE(interned);
    CHECK(interned.Value().IsIdentical(local, {.maxDepth = 1, .maxWork = 0}));

    const CodeTextSource entries[] = {{"ReceivedTest.Known", "Known here"}};
    REQUIRE(SetCodeTextRegistry(Span<const CodeTextSource>(entries)));
    auto known = ReadReceivedCodeText("ReceivedTest.Known", "Peer source");
    REQUIRE(known);
    CHECK(ReceivedTextIsCode(known.Value(), "ReceivedTest.Known", "Known here"));

    auto missing = ReadReceivedCodeText("ReceivedTest.Missing", "Peer source");
    REQUIRE(missing);
    CHECK(ReceivedTextIsCode(missing.Value(), "ReceivedTest.Missing", "Peer source"));
    CHECK(ReceivedTextShows(missing.Value(), "Peer source"));
}

// 거부 집합도 Text::CodeLiteral·ReadTextHistory와 같다. 키가 이 프로세스에 있어도 받은 원문을 본다.
TEST(ReceivedText_RejectsWhatStoredTextRejects) {
    SystemAllocator allocator;
    const Text local = Loc("ReceivedTest.Local", "Local source");
    CHECK(ReadReceivedCodeText("Bad Key", "x").Error() == ErrorCode::InvalidArgument);
    CHECK(ReadReceivedCodeText("", "x").Error() == ErrorCode::InvalidArgument);
    const StringView badUtf8("\xFF", 1);
    auto stored = Text::CodeLiteral("ReceivedTest.Local", badUtf8);
    auto received = ReadReceivedCodeText("ReceivedTest.Local", badUtf8);
    CHECK(!stored && !received && stored.Error() == received.Error());

    Array<char> large(allocator);
    REQUIRE(large.TryResize(TextCreateLimits{}.maxSourceBytes + 1));
    for (char& value : large) {
        value = 'a';
    }

    CHECK(ReadReceivedCodeText("ReceivedTest.Large", StringView(large.Data(), large.Size()))
              .Error() == ErrorCode::CapacityExceeded);

    const uint8 leafRoot[] = {1, 0, 0, 0, 0};
    CHECK(ReadReceivedTextHistory(leafRoot).Error() == ErrorCode::CorruptData);
    CHECK(ReadReceivedTextHistory(Span<const uint8>()).Error() == ErrorCode::CorruptData);
}

// 상대가 지어낸 키는 등록부를 채우기 전에도 뒤에도 알리지 않고, 진짜 빠진 키의 알림을 가리지
// 않는다.
TEST(ReceivedText_ForgedKeysAreNotReported) {
    const ReceivedTextRegistryScope registry;
    SystemAllocator allocator;
    // pattern과 인자 자리 모두에 이 프로세스가 모르는 키가 있는 이력이다.
    auto pattern = ReadReceivedCodeText("ReceivedTest.Forged.Pattern", "{Who} won");
    auto who = ReadReceivedCodeText("ReceivedTest.Forged.Who", "Bob");
    REQUIRE(pattern && who);
    Array<uint8> history(allocator);
    REQUIRE(WriteTextHistory(Text::Format(pattern.Value(), {{"Who", who.Value()}}), history));

    LogSystemConfig config;
    config.mode = LogMode::Manual;
    ReceivedTextLogCounter sink;
    LogSystem logs(allocator, config);
    REQUIRE(logs.AddSink(sink) && logs.Start());
    {
        LogInstallScope installed(logs);
        const auto receiveForged = [&]() noexcept {
            for (usize index = 0; index < ForgedKeyCount; ++index) {
                char storage[MaxTextKeyBytes];
                FixedStringBuilder key{Span<char>(storage)};
                if (!key.TryAppendFormat("ReceivedTest.Forged.K{}", index) ||
                    !ReadReceivedCodeText(key.View(), "x")) {
                    platform::Fatal("test forged key could not be read");
                }
            }

            auto line = ReadReceivedTextHistory(history.View());
            return line && ReceivedTextShows(line.Value(), "Bob won");
        };
        CHECK(receiveForged());
        const CodeTextSource entries[] = {{"ReceivedTest.Known", "Known here"}};
        REQUIRE(SetCodeTextRegistry(Span<const CodeTextSource>(entries)));
        CHECK(receiveForged());
        (void)logs.Pump();
        CHECK(sink.warnings == 0 && sink.errors == 0);

        // 저장된 문구의 빠진 키는 그 뒤에도 키마다 한 번 알린다. 상대가 먼저 보낸 키도 그렇다.
        REQUIRE(Text::CodeLiteral("ReceivedTest.Removed", "x"));
        REQUIRE(Text::CodeLiteral("ReceivedTest.Removed", "x"));
        (void)logs.Pump();
        CHECK(sink.warnings == 0 && sink.errors == 1);
        REQUIRE(ReadTextHistory(history.View()));
        (void)logs.Pump();
        CHECK(sink.warnings == 0 && sink.errors == 3);
    }

    logs.Stop();
}

TEST(ReceivedText_AllocationFailuresLeaveNothing) {
    const ReceivedTextRegistryScope registry;
    SystemAllocator allocator;
    auto pattern = ReadReceivedCodeText("ReceivedTest.Alloc", "{N}: {Who}");
    REQUIRE(pattern);
    Array<uint8> history(allocator);
    REQUIRE(WriteTextHistory(
        Text::Format(pattern.Value(), {{"N", 1}, {"Who", Text::FromValue("Bob")}}), history));
    SystemAllocator backing;
    test::NFailAllocator failing(backing);
    bool succeeded = false;
    uint64 failures = 0;
    for (uint64 attempt = 1; attempt <= 64 && !succeeded; ++attempt) {
        ScopedTextAllocatorOverride scope(failing);
        failing.FailOnAttempt(attempt);
        auto line = ReadReceivedTextHistory(history.View());
        failing.DisableFailure();
        if (line) {
            succeeded = true;
            CHECK(ReceivedTextShows(line.Value(), "1: Bob"));
        } else {
            ++failures;
            CHECK(line.Error() == ErrorCode::OutOfMemory);
            CHECK(backing.Stats().liveAllocations == 0);
        }
    }

    CHECK(succeeded && failures > 0);
    CHECK(backing.Stats().liveAllocations == 0);
}

} // namespace received_text_tests_file
