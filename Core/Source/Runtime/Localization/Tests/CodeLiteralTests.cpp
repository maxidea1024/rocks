#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>
#include <Core/Diagnostics/LogSystem.h>
#include <Core/Memory/SystemAllocator.h>
#include <Localization/CodeTextId.h>
#include <Localization/CodeTextRegistry.h>
#include <Localization/Loc.h>
#include <Localization/LocalizationLog.h>
#include <Localization/TextAllocatorOverride.h>
#include <Localization/TextMemory.h>
#include "TextContextTestSupport.h"

// 코드 문구 영속 형태 CodeLiteral과 코드 문구 등록부(Docs/Design/Localization 4.9절 — LZ1d). wire·
// 그래프·JSON 왕복은 Serialization TextWireTests, ObjectSerialization TextGraphTests,
// ReflectionText TextFieldTextTests가 본다.
using namespace rocks;

namespace code_literal_tests_file {

namespace {

// view가 key의 코드 문구(CodeLiteral, 키에서 파생한 id·revision)이고 원문이 source인지 본다.
bool IsCodeLiteral(const Text& text, StringView key, StringView source) noexcept {
    TextPersistentView view;
    return text.TryGetPersistentForm(view) && view.form == TextPersistentForm::CodeLiteral &&
           view.key == key && view.source == source && view.id == CodeKeyTextId(key) &&
           view.sourceRevision == CodeTextSourceRevision(source);
}

// Localization 범주의 Warning·Error 수를 센다.
class LevelCounter final : public RuntimeLogSink {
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

// 시험이 등록부를 바꾸면 끝에 비운다(다른 시험이 빈 등록부를 본다).
struct RegistryScope {
    ~RegistryScope() noexcept {
        ClearCodeTextRegistry();
    }
};

} // namespace

TEST(CodeLiteral_LocPersistsAsKeyReference) {
    const Text save = Loc("CodeTest.Save", "Save");
    CHECK(IsCodeLiteral(save, "CodeTest.Save", "Save"));
    // Invariant은 코드 문구가 아니다(키가 없다).
    TextPersistentView view;
    REQUIRE(Text(Invariant("X")).TryGetPersistentForm(view));
    CHECK(view.form == TextPersistentForm::Invariant && view.key.IsEmpty());
}

TEST(CodeLiteral_InternedKeyReturnsTheSameNodeWithoutAllocating) {
    const Text original = Loc("CodeTest.Interned", "Current source");
    const TextMemoryStats before = GetTextMemoryStats();
    // 저장 당시 원문이 달라도 이 프로세스의 Loc(지금 원문)이다.
    auto loaded = Text::CodeLiteral("CodeTest.Interned", "Old source");
    REQUIRE(loaded);
    CHECK(loaded.Value().IsIdentical(original, {.maxDepth = 1, .maxWork = 0}));
    CHECK(IsCodeLiteral(loaded.Value(), "CodeTest.Interned", "Current source"));
    const TextMemoryStats after = GetTextMemoryStats();
    CHECK(after.allocator.totalAllocations == before.allocator.totalAllocations);
    CHECK(after.liveObjects == before.liveObjects);
}

TEST(CodeLiteral_RegistryGivesTheCurrentSource) {
    RegistryScope scope;
    const CodeTextSource entries[] = {{"CodeTest.Registered", "Registered source"},
                                      {"CodeTest.Other", "Other"}};
    REQUIRE(SetCodeTextRegistry(Span<const CodeTextSource>(entries)));
    CHECK(CodeTextRegistrySize() == 2);
    const uint64 live = GetTextMemoryStats().liveObjects;
    {
        auto loaded = Text::CodeLiteral("CodeTest.Registered", "Stored source");
        REQUIRE(loaded);
        CHECK(IsCodeLiteral(loaded.Value(), "CodeTest.Registered", "Registered source"));
        // intern하지 않는 보통 노드다(신뢰할 수 없는 데이터가 intern 표를 키우지 않는다 — 4.4절).
        CHECK(GetTextMemoryStats().liveObjects == live + 1);

        // 키에서 파생한 TextId로 번역을 찾는다(코드 문구의 번역을 그대로 쓴다).
        const CatalogEntry translation[] = {{CodeKeyTextId("CodeTest.Registered"),
                                             CodeTextSourceRevision("Registered source"),
                                             "Eingetragen"}};
        auto catalog = CatalogSnapshot::Create("de", 1, {translation, 1});
        REQUIRE(catalog);
        auto resolved = ResolveText(loaded.Value(), test::localization::ContextOf(catalog.Value()));
        REQUIRE(resolved);
        CHECK(resolved.Value().value.View() == StringView("Eingetragen"));

        // 같은 원문·id의 에셋 문구(Localized)와는 영속 형태가 달라 다르다.
        auto asset =
            Text::Localized(CodeKeyTextId("CodeTest.Registered"),
                            CodeTextSourceRevision("Registered source"), "Registered source");
        REQUIRE(asset);
        CHECK(!loaded.Value().IsIdentical(asset.Value()));
    }

    CHECK(GetTextMemoryStats().liveObjects == live);
}

TEST(CodeLiteral_MissingKeyShowsTheStoredSource) {
    // 코드에서 지운 문구다: 저장 당시 원문을 쓰고(Error 로그) 다시 저장해도 코드 문구다.
    auto loaded = Text::CodeLiteral("CodeTest.Removed", "Stored only");
    REQUIRE(loaded);
    CHECK(IsCodeLiteral(loaded.Value(), "CodeTest.Removed", "Stored only"));
    auto resolved = ResolveText(loaded.Value(), TextContextSnapshot::Source());
    REQUIRE(resolved);
    CHECK(resolved.Value().value.View() == StringView("Stored only"));
}

TEST(CodeLiteral_RejectsBadKeysAndSources) {
    const StringView badKeys[] = {"", ".A", "A..B", "A.", "A-B", "A B", "\xED\x95\x9C"};
    for (const StringView key : badKeys) {
        auto made = Text::CodeLiteral(key, "x");
        CHECK(!made && made.Error() == ErrorCode::InvalidArgument);
    }

    char longKey[MaxTextKeyBytes + 1];
    for (char& value : longKey) {
        value = 'K';
    }

    auto tooLong = Text::CodeLiteral(StringView(longKey, sizeof(longKey)), "x");
    CHECK(!tooLong && tooLong.Error() == ErrorCode::InvalidArgument);
    CHECK(IsValidTextKey(StringView(longKey, MaxTextKeyBytes)));
    CHECK(!Text::CodeLiteral("A.B", StringView("\xFF", 1)));
    TextCreateLimits small;
    small.maxSourceBytes = 2;
    auto longSource = Text::CodeLiteral("A.B", "abc", small);
    CHECK(!longSource && longSource.Error() == ErrorCode::CapacityExceeded);
}

TEST(CodeLiteral_RegistryIsAllOrNothing) {
    RegistryScope scope;
    const CodeTextSource first[] = {{"CodeTest.Keep", "Keep"}};
    REQUIRE(SetCodeTextRegistry(Span<const CodeTextSource>(first)));

    const CodeTextSource badKey[] = {{"CodeTest.Fine", "Fine"}, {"Bad Key", "x"}};
    CHECK(SetCodeTextRegistry(Span<const CodeTextSource>(badKey)).Error() ==
          ErrorCode::InvalidArgument);
    const CodeTextSource emptySource[] = {{"CodeTest.Empty", ""}};
    CHECK(SetCodeTextRegistry(Span<const CodeTextSource>(emptySource)).Error() ==
          ErrorCode::InvalidArgument);
    const CodeTextSource badUtf8[] = {{"CodeTest.Utf8", StringView("\xC0\xAF", 2)}};
    CHECK(!SetCodeTextRegistry(Span<const CodeTextSource>(badUtf8)));
    const CodeTextSource duplicate[] = {{"CodeTest.Twice", "a"}, {"CodeTest.Twice", "b"}};
    CHECK(SetCodeTextRegistry(Span<const CodeTextSource>(duplicate)).Error() ==
          ErrorCode::AlreadyExists);

    // 실패한 등록은 아무것도 바꾸지 않았다.
    CHECK(CodeTextRegistrySize() == 1);
    auto kept = Text::CodeLiteral("CodeTest.Keep", "Stored");
    REQUIRE(kept);
    CHECK(IsCodeLiteral(kept.Value(), "CodeTest.Keep", "Keep"));

    ClearCodeTextRegistry();
    CHECK(CodeTextRegistrySize() == 0);
}

// 에디터 코드 문구 고르기 목록(6.4절 "LZ5c1 구현 규칙"): 키 byte 순 사본, 빈 등록부는 빈 목록,
// 할당 실패(목록 allocator·문구 allocator)는 그 오류와 빈 목록이다.
TEST(CodeTextRegistry_Copy) {
    RegistryScope scope;
    SystemAllocator backing;
    Array<CodeTextEntry> copied(backing);
    REQUIRE(CopyCodeTextRegistry(copied));
    CHECK(copied.IsEmpty());

    const CodeTextSource entries[] = {
        {"CodeTest.Zeta", "Last"}, {"CodeTest.Alpha", "First"}, {"CodeTest.alpha", "Lower"}};
    REQUIRE(SetCodeTextRegistry(Span<const CodeTextSource>(entries)));
    REQUIRE(CopyCodeTextRegistry(copied));
    REQUIRE(copied.Size() == 3);
    CHECK(copied[0].key.View() == "CodeTest.Alpha" && copied[0].source.View() == "First");
    CHECK(copied[1].key.View() == "CodeTest.Zeta" && copied[1].source.View() == "Last");
    CHECK(copied[2].key.View() == "CodeTest.alpha" && copied[2].source.View() == "Lower");

    // 사본은 등록부가 바뀌어도 그대로다.
    ClearCodeTextRegistry();
    CHECK(copied.Size() == 3 && copied[1].source.View() == "Last");
    REQUIRE(SetCodeTextRegistry(Span<const CodeTextSource>(entries)));

    test::NFailAllocator failingList(backing);
    Array<CodeTextEntry> listFails(failingList);
    failingList.FailOnAttempt(1);
    CHECK(CopyCodeTextRegistry(listFails).Error() == ErrorCode::OutOfMemory);
    failingList.DisableFailure();
    CHECK(listFails.IsEmpty());

    test::NFailAllocator failingText(backing);
    bool succeeded = false;
    uint64 failures = 0;
    for (uint64 attempt = 1; attempt <= 16 && !succeeded; ++attempt) {
        ScopedTextAllocatorOverride override(failingText);
        failingText.FailOnAttempt(attempt);
        Array<CodeTextEntry> texts(backing);
        auto made = CopyCodeTextRegistry(texts);
        failingText.DisableFailure();
        if (made) {
            succeeded = true;
            CHECK(texts.Size() == 3);
        } else {
            ++failures;
            CHECK(made.Error() == ErrorCode::OutOfMemory);
            CHECK(texts.IsEmpty());
        }
    }

    CHECK(succeeded && failures > 0);
}

TEST(CodeLiteral_MissingKeysAreReportedOncePerKeyAndLevelFollowsTheRegistry) {
    RegistryScope scope;
    SystemAllocator allocator;
    LogSystemConfig config;
    config.mode = LogMode::Manual;
    LevelCounter sink;
    LogSystem logs(allocator, config);
    REQUIRE(logs.AddSink(sink) && logs.Start());
    {
        LogInstallScope installed(logs);
        // 원문 언어 데이터를 읽기 전에는 Warning이고 같은 키는 한 번만이다.
        for (int round = 0; round < 3; ++round) {
            REQUIRE(Text::CodeLiteral("CodeTest.Unloaded", "x"));
        }

        (void)logs.Pump();
        CHECK(sink.warnings == 1 && sink.errors == 0);

        // intern·등록부에서 찾으면 알리지 않는다.
        const Text interned = Loc("CodeTest.Quiet", "Quiet");
        REQUIRE(Text::CodeLiteral("CodeTest.Quiet", "x"));
        const CodeTextSource entries[] = {{"CodeTest.Known", "Known"}};
        REQUIRE(SetCodeTextRegistry(Span<const CodeTextSource>(entries)));
        REQUIRE(Text::CodeLiteral("CodeTest.Known", "x"));
        (void)logs.Pump();
        CHECK(sink.warnings == 1 && sink.errors == 0);

        // 등록부를 채운 뒤에도 없으면 지운 문구라 Error다(등록부를 바꾸면 기록을 새로 시작한다).
        for (int round = 0; round < 3; ++round) {
            REQUIRE(Text::CodeLiteral("CodeTest.Unloaded", "x"));
        }

        (void)logs.Pump();
        CHECK(sink.warnings == 1 && sink.errors == 1);
    }

    logs.Stop();
}

TEST(CodeLiteral_InternWinsOverTheRegistryAndTheLatestLocWins) {
    RegistryScope scope;
    const CodeTextSource entries[] = {{"CodeTest.Priority", "Registry source"}};
    REQUIRE(SetCodeTextRegistry(Span<const CodeTextSource>(entries)));
    const Text code = Loc("CodeTest.Priority", "Code source");
    auto loaded = Text::CodeLiteral("CodeTest.Priority", "Stored");
    REQUIRE(loaded);
    CHECK(loaded.Value().IsIdentical(code, {.maxDepth = 1, .maxWork = 0}));

    // 같은 키의 원문이 바뀐 Loc(모듈을 다시 읽은 경우와 같다)이 나중에 바뀌면 그것이 이긴다.
    const Text before = Loc("CodeTest.Reloaded", "Old source");
    const Text after = Loc("CodeTest.Reloaded", "New source");
    auto reloaded = Text::CodeLiteral("CodeTest.Reloaded", "Old source");
    REQUIRE(reloaded);
    CHECK(reloaded.Value().IsIdentical(after, {.maxDepth = 1, .maxWork = 0}));
    CHECK(!reloaded.Value().IsIdentical(before));
}

TEST(CodeLiteral_AllocationFailuresUnderTheOverrideLeaveNothing) {
    RegistryScope scope;
    const CodeTextSource entries[] = {{"CodeTest.Failing", "Registered"}};
    REQUIRE(SetCodeTextRegistry(Span<const CodeTextSource>(entries)));
    SystemAllocator backing;
    test::NFailAllocator failing(backing);
    bool succeeded = false;
    uint64 failures = 0;
    for (uint64 attempt = 1; attempt <= 16 && !succeeded; ++attempt) {
        ScopedTextAllocatorOverride override(failing);
        failing.FailOnAttempt(attempt);
        auto made = Text::CodeLiteral("CodeTest.Failing", "Stored");
        failing.DisableFailure();
        if (made) {
            succeeded = true;
            CHECK(IsCodeLiteral(made.Value(), "CodeTest.Failing", "Registered"));
        } else {
            ++failures;
            CHECK(made.Error() == ErrorCode::OutOfMemory);
        }
    }

    CHECK(succeeded && failures > 0);
    // 실패마다 만든 노드를 되돌렸다(바탕 allocator가 파괴 때 남은 할당을 잡는다).
}

// 스크립트 `Loc`의 패턴(ScriptRuntime 23.2절 b-D7): 코드 문구 보통 노드(intern하지 않음)이고 원문은
// 스크립트의 것이다(intern·등록부를 보지 않는다). Format의 pattern이 되고 번역은 키 id로 찾는다.
TEST(CodeLiteral_ScriptCodeIsAPlainCodeTextPattern) {
    RegistryScope scope;
    const CodeTextSource entries[] = {{"CodeTest.Script", "Registry source"}};
    REQUIRE(SetCodeTextRegistry(Span<const CodeTextSource>(entries)));
    const uint64 live = GetTextMemoryStats().liveObjects;
    {
        auto pattern = Text::ScriptCode("CodeTest.Script", "{Count} coins for {Name}");
        REQUIRE(pattern);
        CHECK(IsCodeLiteral(pattern.Value(), "CodeTest.Script", "{Count} coins for {Name}"));
        CHECK(GetTextMemoryStats().liveObjects == live + 1);
        CHECK(!pattern.Value().IsEmpty());

        const Text name = Text::FromValue("Kim");
        const Text line = Text::Format(pattern.Value(), {{"Count", 3}, {"Name", name}});
        auto resolved = ResolveText(line, TextContextSnapshot::Source());
        REQUIRE(resolved);
        CHECK(resolved.Value().value.View() == StringView("3 coins for Kim"));

        const CatalogEntry translation[] = {{CodeKeyTextId("CodeTest.Script"),
                                             CodeTextSourceRevision("{Count} coins for {Name}"),
                                             "{Name}: {Count} Muenzen"}};
        auto catalog = CatalogSnapshot::Create("de", 1, {translation, 1});
        REQUIRE(catalog);
        auto german = ResolveText(line, test::localization::ContextOf(catalog.Value()));
        REQUIRE(german);
        CHECK(german.Value().value.View() == StringView("Kim: 3 Muenzen"));

        // 같은 키·원문을 다시 만들면 새 노드다(참조 계수 — 스크립트를 다시 읽어도 쌓이지 않는다).
        const uint64 beforeAgain = GetTextMemoryStats().liveObjects;
        auto again = Text::ScriptCode("CodeTest.Script", "{Count} coins for {Name}");
        REQUIRE(again);
        CHECK(GetTextMemoryStats().liveObjects == beforeAgain + 1);
        CHECK(again.Value().IsIdentical(pattern.Value()));
    }

    CHECK(GetTextMemoryStats().liveObjects == live);
}

TEST(CodeLiteral_ScriptCodeRejectsBadKeysAndSources) {
    const StringView badKeys[] = {"", ".A", "A..B", "A-B"};
    for (const StringView key : badKeys) {
        auto made = Text::ScriptCode(key, "x");
        CHECK(!made && made.Error() == ErrorCode::InvalidArgument);
    }

    char longSource[MaxTextLiteralBytes + 1];
    for (char& value : longSource) {
        value = 's';
    }

    const char withNul[] = {'a', '\0', 'b'};
    const StringView badSources[] = {
        "",       StringView(withNul, sizeof(withNul)), StringView(longSource, sizeof(longSource)),
        "{Count", "{Count, plural, one {#}}",           "}"};
    for (const StringView source : badSources) {
        auto made = Text::ScriptCode("CodeTest.Bad", source);
        CHECK(!made && made.Error() == ErrorCode::InvalidArgument);
    }

    auto invalidUtf8 = Text::ScriptCode("CodeTest.Bad", "\xC3");
    CHECK(!invalidUtf8 && invalidUtf8.Error() != ErrorCode::None);
    CHECK(Text::ScriptCode("CodeTest.Bad", StringView(longSource, MaxTextLiteralBytes)));
}

// 실행 중 키 조회(스크립트 `Text.Find` — b-D8): intern(같은 노드, 할당 없음) → 등록부(보통 노드) →
// NotFound. 로그를 남기지 않고 놓친 키를 기록하지 않는다(뒤의 CodeLiteral 알림이 그대로 한 번
// 난다).
TEST(CodeLiteral_FindCodeTextLooksUpInternThenRegistryQuietly) {
    RegistryScope scope;
    SystemAllocator allocator;
    LogSystemConfig config;
    config.mode = LogMode::Manual;
    LevelCounter sink;
    LogSystem logs(allocator, config);
    REQUIRE(logs.AddSink(sink) && logs.Start());
    {
        LogInstallScope installed(logs);
        const Text code = Loc("CodeTest.FindInterned", "Interned");
        const TextMemoryStats before = GetTextMemoryStats();
        auto interned = Text::FindCodeText("CodeTest.FindInterned");
        REQUIRE(interned);
        CHECK(interned.Value().IsIdentical(code, {.maxDepth = 1, .maxWork = 0}));
        CHECK(GetTextMemoryStats().allocator.totalAllocations == before.allocator.totalAllocations);

        auto missing = Text::FindCodeText("CodeTest.FindMissing");
        CHECK(!missing && missing.Error() == ErrorCode::NotFound);
        auto bad = Text::FindCodeText("Bad..Key");
        CHECK(!bad && bad.Error() == ErrorCode::InvalidArgument);

        const CodeTextSource entries[] = {{"CodeTest.FindRegistered", "Registered"}};
        REQUIRE(SetCodeTextRegistry(Span<const CodeTextSource>(entries)));
        const uint64 live = GetTextMemoryStats().liveObjects;
        {
            auto registered = Text::FindCodeText("CodeTest.FindRegistered");
            REQUIRE(registered);
            CHECK(IsCodeLiteral(registered.Value(), "CodeTest.FindRegistered", "Registered"));
            CHECK(GetTextMemoryStats().liveObjects == live + 1);
        }

        CHECK(GetTextMemoryStats().liveObjects == live);
        (void)logs.Pump();
        CHECK(sink.warnings == 0 && sink.errors == 0);

        // FindCodeText가 놓친 키를 기록하지 않았으므로 CodeLiteral의 알림이 난다.
        REQUIRE(Text::CodeLiteral("CodeTest.FindMissing", "Stored"));
        (void)logs.Pump();
        CHECK(sink.errors == 1);
    }

    logs.Stop();
}

TEST(CodeLiteral_ScriptCodeAndFindAllocationFailuresLeaveNothing) {
    RegistryScope scope;
    const CodeTextSource entries[] = {{"CodeTest.FailingFind", "Registered"}};
    REQUIRE(SetCodeTextRegistry(Span<const CodeTextSource>(entries)));
    SystemAllocator backing;
    test::NFailAllocator failing(backing);
    for (int which = 0; which < 2; ++which) {
        bool succeeded = false;
        uint64 failures = 0;
        for (uint64 attempt = 1; attempt <= 16 && !succeeded; ++attempt) {
            ScopedTextAllocatorOverride override(failing);
            failing.FailOnAttempt(attempt);
            auto made = which == 0 ? Text::ScriptCode("CodeTest.FailingScript", "{N} left")
                                   : Text::FindCodeText("CodeTest.FailingFind");
            failing.DisableFailure();
            if (made) {
                succeeded = true;
            } else {
                ++failures;
                CHECK(made.Error() == ErrorCode::OutOfMemory);
            }
        }

        CHECK(succeeded && failures > 0);
    }
}

} // namespace code_literal_tests_file
