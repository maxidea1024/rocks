#include <TestSupport/Test.h>
#include <TestSupport/NFailAllocator.h>
#include <ContentHashing/DeriveGuid.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Diagnostics/LogSystem.h>
#include <Core/Memory/SystemAllocator.h>
#include <Localization/LocalizationLog.h>
#include <Localization/LocalizedTextDesc.h>
#include <Localization/TextAllocatorOverride.h>
#include "TextContextTestSupport.h"

using namespace rocks;
namespace localized_text_desc_tests_file {

namespace {

constexpr LocalizedTextDesc FileText{"Strata.Shell", "Menu.File", "File"};

// 기준값은 Python blake3로 따로 계산했다(도메인·길이 접두 형식 — DeriveGuid.h).
constexpr TextId FileTextId{0xB02BC412AC0FC2B0ull, 0x561DE3AF9317E760ull};
constexpr uint64 FileSourceRevision = 0xE4A8AC633845EE3Eull;
constexpr uint64 EmptySourceRevision = 0x70FD426CA695DEEEull;

constexpr LocalizedTextDesc UniqueTable[] = {FileText,
                                             {"Strata.Shell", "Menu.Edit", "Edit"},
                                             {"Strata.Other", "Menu.File", "File"},
                                             {"Strata.Shell", "menu.file", "File"}};
constexpr LocalizedTextDesc DuplicateTable[] = {FileText, {"Strata.Shell", "Menu.File", "Other"}};
constexpr LocalizedTextDesc EmptyKeyTable[] = {FileText, {"Strata.Shell", "", "Empty"}};
constexpr LocalizedTextDesc EmptyNamespaceTable[] = {FileText, {"", "Menu.Empty", "Empty"}};

static_assert(IsValidLocalizedTextTable(UniqueTable));
static_assert(!IsValidLocalizedTextTable(DuplicateTable));
static_assert(!IsValidLocalizedTextTable(EmptyKeyTable));
static_assert(!IsValidLocalizedTextTable(EmptyNamespaceTable));

Result<String> Resolve(const Text& text, const TextContextSnapshot& context,
                       TextResolveDiagnostics* diagnostics = nullptr) noexcept {
    auto resolved = ResolveText(text, context);
    if (!resolved) {
        return Result<String>::Failure(resolved.Error());
    }

    if (diagnostics) {
        *diagnostics = resolved.Value().diagnostics;
    }

    return Result<String>::Success(Move(resolved.Value().value));
}

// Localization 카테고리의 Warning을 센다.
class WarningCounter final : public RuntimeLogSink {
public:
    Result<void> Write(const LogEvent& event) noexcept override {
        if (event.level == LogLevel::Warning && event.category == LogLocalization.Name()) {
            ++warnings;
        }

        return Result<void>::Success();
    }

    Result<void> Flush() noexcept override {
        return Result<void>::Success();
    }

    uint32 warnings = 0;
};

// 시험 준비가 실패했을 때 돌려주는 수다(어느 기대값과도 다르다).
constexpr uint32 SetupFailed = 0xFFFFFFFFu;

// ResolveLocalizedText를 부르고 남긴 Localization Warning 수를 센다.
uint32 CountResolveWarnings(const LocalizedTextDesc& desc, const TextContextSnapshot& context,
                            StringView expected) {
    SystemAllocator allocator;
    LogSystemConfig config;
    config.mode = LogMode::Manual;
    config.globalMinimum = LogLevel::Trace;
    WarningCounter sink;
    LogSystem logs(allocator, config);
    if (!logs.AddSink(sink) || !logs.Start()) {
        return SetupFailed;
    }

    {
        LogInstallScope installed(logs);
        auto shown = ResolveLocalizedText(desc, context);
        CHECK(shown);
        CHECK(shown && shown.Value().View() == expected);
        (void)logs.Pump();
    }

    logs.Stop();
    return sink.warnings;
}

} // namespace

TEST(CodeTextIdMatchesGoldenAndDeriveGuidFormat) {
    CHECK(CodeTextId(FileText.textNamespace, FileText.key) == FileTextId);
    const StringView ns = FileText.textNamespace;
    const StringView key = FileText.key;
    const Span<const uint8> parts[] = {
        Span<const uint8>(reinterpret_cast<const uint8*>(ns.Data()), ns.ByteCount()),
        Span<const uint8>(reinterpret_cast<const uint8*>(key.Data()), key.ByteCount())};
    CHECK(CodeTextId(ns, key) ==
          DeriveGuid(CodeTextKeyDomain, Span<const Span<const uint8>>(parts)));
}

TEST(CodeTextIdSeparatesNamespaceKeyBoundaryAndCase) {
    CHECK(!(CodeTextId("ab", "c") == CodeTextId("a", "bc")));
    CHECK(!(CodeTextId("Strata.Shell", "Menu.File") == CodeTextId("Strata.Shell", "Menu.Edit")));
    CHECK(!(CodeTextId("Strata.Shell", "Menu.File") == CodeTextId("Strata.Other", "Menu.File")));
    CHECK(!(CodeTextId("Strata.Shell", "Menu.File") == CodeTextId("Strata.Shell", "menu.file")));
}

TEST(CodeTextSourceRevisionMatchesGoldenAndIsNeverZero) {
    CHECK(CodeTextSourceRevision("File") == FileSourceRevision);
    CHECK(CodeTextSourceRevision("") == EmptySourceRevision);
    CHECK(CodeTextSourceRevision("File") != CodeTextSourceRevision("Files"));
}

TEST(MakeLocalizedTextKeepsIdWhenSourceChanges) {
    SystemAllocator allocator;
    constexpr LocalizedTextDesc renamed{"Strata.Shell", "Menu.File", "Files"};
    auto first = MakeLocalizedText(FileText);
    auto second = MakeLocalizedText(renamed);
    REQUIRE(first);
    REQUIRE(second);

    TextPersistentView a;
    TextPersistentView b;
    REQUIRE(first.Value().TryGetPersistentForm(a));
    REQUIRE(second.Value().TryGetPersistentForm(b));
    CHECK(a.form == TextPersistentForm::Localized);
    CHECK(a.id == FileTextId);
    CHECK(b.id == FileTextId);
    CHECK(a.sourceRevision == FileSourceRevision);
    CHECK(b.sourceRevision != a.sourceRevision);
    CHECK(a.source == "File");
}

TEST(MakeLocalizedTextResolvesSourceTranslationAndStaleTranslation) {
    SystemAllocator allocator;
    auto text = MakeLocalizedText(FileText);
    REQUIRE(text);

    TextResolveDiagnostics diagnostics;
    auto fallback = Resolve(text.Value(), TextContextSnapshot::Source(), &diagnostics);
    REQUIRE(fallback);
    CHECK(fallback.Value().View() == "File");

    const CatalogEntry current[] = {{FileTextId, FileSourceRevision, "Fichier"}};
    auto catalog = CatalogSnapshot::Create("fr-FR", 1, {current, 1});
    REQUIRE(catalog);
    auto translated = Resolve(text.Value(), test::localization::ContextOf(catalog.Value()), &diagnostics);
    REQUIRE(translated);
    CHECK(translated.Value().View() == "Fichier");
    CHECK(diagnostics.staleTranslations == 0);

    const CatalogEntry stale[] = {{FileTextId, FileSourceRevision + 1, "Fichier"}};
    auto old = CatalogSnapshot::Create("fr-FR", 2, {stale, 1});
    REQUIRE(old);
    auto staled = Resolve(text.Value(), test::localization::ContextOf(old.Value()), &diagnostics);
    REQUIRE(staled);
    CHECK(diagnostics.staleTranslations == 1);
}

TEST(MakeLocalizedTextRejectsEmptyNamespaceKeyAndInvalidUtf8) {
    SystemAllocator allocator;
    auto noNamespace = MakeLocalizedText({"", "Menu.File", "File"});
    auto noKey = MakeLocalizedText({"Strata.Shell", "", "File"});
    CHECK(!noNamespace && noNamespace.Error() == ErrorCode::InvalidArgument);
    CHECK(!noKey && noKey.Error() == ErrorCode::InvalidArgument);

    const char invalid[] = {'B', 'a', 'd', '\xC3'};
    auto badSource =
        MakeLocalizedText({"Strata.Shell", "Bad", StringView(invalid, sizeof(invalid))});
    CHECK(!badSource);

    auto emptySource = MakeLocalizedText({"Strata.Shell", "Status.Empty", ""});
    CHECK(emptySource);
}

TEST(MakeLocalizedTextEveryAllocationFailureLeavesNoLeaks) {
    SystemAllocator backing;
    test::NFailAllocator allocator(backing);
    ScopedTextAllocatorOverride scope(allocator);
    {
        auto made = MakeLocalizedText(FileText);
        REQUIRE(made);
    }

    const uint64 attempts = allocator.Attempts();
    REQUIRE(attempts > 0);
    for (uint64 nth = 1; nth <= attempts; ++nth) {
        allocator.FailOnAttempt(nth);
        auto made = MakeLocalizedText(FileText);
        CHECK(!made && made.Error() == ErrorCode::OutOfMemory);
        CHECK(backing.Stats().liveAllocations == 0);
    }
}

TEST(ResolveLocalizedTextWarnsOnlyWhenATranslatedContextFallsBack) {
    SystemAllocator allocator;
    // 원문 언어(빈 사슬): 원문이 정상이라 알리지 않는다.
    CHECK(CountResolveWarnings(FileText, TextContextSnapshot::Source(), "File") == 0);

    const CatalogEntry current[] = {{FileTextId, FileSourceRevision, "Fichier"}};
    auto translated = CatalogSnapshot::Create("fr-FR", 1, {current, 1});
    REQUIRE(translated);
    CHECK(CountResolveWarnings(FileText, test::localization::ContextOf(translated.Value()), "Fichier") == 0);

    const CatalogEntry stale[] = {{FileTextId, FileSourceRevision + 1, "Fichier"}};
    auto old = CatalogSnapshot::Create("fr-FR", 2, {stale, 1});
    REQUIRE(old);
    CHECK(CountResolveWarnings(FileText, test::localization::ContextOf(old.Value()), "File") == 1);

    const CatalogEntry other[] = {{CodeTextId("Strata.Shell", "Menu.Edit"), 1, "Edition"}};
    auto missing = CatalogSnapshot::Create("fr-FR", 3, {other, 1});
    REQUIRE(missing);
    CHECK(CountResolveWarnings(FileText, test::localization::ContextOf(missing.Value()), "File") == 1);
}

TEST(ResolveLocalizedTextEveryAllocationFailureLeavesNoLeaks) {
    SystemAllocator backing;
    test::NFailAllocator allocator(backing);
    ScopedTextAllocatorOverride scope(allocator);
    {
        auto shown = ResolveLocalizedText(FileText, TextContextSnapshot::Source());
        REQUIRE(shown);
    }

    const uint64 attempts = allocator.Attempts();
    REQUIRE(attempts > 0);
    for (uint64 nth = 1; nth <= attempts; ++nth) {
        allocator.FailOnAttempt(nth);
        auto shown = ResolveLocalizedText(FileText, TextContextSnapshot::Source());
        CHECK(!shown && shown.Error() == ErrorCode::OutOfMemory);
        CHECK(backing.Stats().liveAllocations == 0);
    }
}

TEST(CheckLocalizedTextTableRejectsDuplicatesAndEmptyKeys) {
    CHECK(CheckLocalizedTextTable(Span<const LocalizedTextDesc>(UniqueTable)));
    CHECK(CheckLocalizedTextTable(Span<const LocalizedTextDesc>()));

    auto duplicated = CheckLocalizedTextTable(Span<const LocalizedTextDesc>(DuplicateTable));
    CHECK(!duplicated && duplicated.Error() == ErrorCode::AlreadyExists);

    auto noKey = CheckLocalizedTextTable(Span<const LocalizedTextDesc>(EmptyKeyTable));
    CHECK(!noKey && noKey.Error() == ErrorCode::InvalidArgument);

    auto noNamespace = CheckLocalizedTextTable(Span<const LocalizedTextDesc>(EmptyNamespaceTable));
    CHECK(!noNamespace && noNamespace.Error() == ErrorCode::InvalidArgument);
}

} // namespace localized_text_desc_tests_file
