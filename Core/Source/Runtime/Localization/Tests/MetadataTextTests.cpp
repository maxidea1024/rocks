#include <TestSupport/Test.h>
#include <TestSupport/NFailAllocator.h>
#include <Base/Compiler.h>
#include <ContentHashing/DeriveGuid.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Memory/SystemAllocator.h>
#include <Localization/CodeTextId.h>
#include <Localization/CultureTag.h>
#include <Localization/MetadataTextId.h>
#include <Localization/Text.h>
#include <Localization/TextAllocatorOverride.h>
#include <Localization/TextContext.h>
#include <string.h>

// 메타데이터 문구(Docs/Design/Localization 6.2절 "LZ5a1 구현 규칙"): 서식이 아닌 Localized 노드의
// 해석·저장·비교와 id 파생 golden.
using namespace rocks;

namespace metadata_text_tests_file {

namespace {

constexpr TextId HelpId{0x4D45544148454C50ULL, 1};
constexpr Guid OwnerType{0x0102030405060708ULL, 0x1112131415161718ULL};
constexpr Guid FieldItem{0x2122232425262728ULL, 0x3132333435363738ULL};

Text Metadata(TextId id, StringView source) {
    auto made = Text::Metadata(id, source);
    CHECK(made);
    return made ? Move(made.Value()) : Text();
}

String Resolve(const Text& text, const TextContextSnapshot& context, SystemAllocator& allocator,
               TextResolveDiagnostics* diagnostics = nullptr) {
    String out(allocator);
    auto resolved = ResolveText(text, context);
    CHECK(resolved);
    if (resolved) {
        CHECK(out.TryAssign(resolved.Value().value.View()));
        if (diagnostics) {
            *diagnostics = resolved.Value().diagnostics;
        }
    }

    return out;
}

// 못 찾은 번역 알림을 센다.
class MissObserver final : public TextTranslationObserver {
public:
    void OnTranslationMissing(const TextTranslationMiss& miss) noexcept override {
        ++count;
        lastId = miss.id;
        lastStale = miss.stale;
        lastKeyEmpty = miss.key.IsEmpty();
    }

    usize count = 0;
    TextId lastId{};
    bool lastStale = false;
    bool lastKeyEmpty = false;
};

} // namespace

TEST(MetadataText_SourceAndTranslationAreLiteral) {
    SystemAllocator allocator;
    const Text help = Metadata(HelpId, "Uses {Count} '{' braces");
    CHECK(help.SourcePattern() == StringView("Uses {Count} '{' braces"));
    CHECK(!help.IsEmpty());

    // 원문 언어 문맥은 원문 글자 그대로다(서식으로 읽지 않는다).
    CHECK(Resolve(help, TextContextSnapshot::Source(), allocator).View() ==
          StringView("Uses {Count} '{' braces"));

    // 사슬 둘째 단계의 번역도 글자 그대로다.
    const uint64 revision = CodeTextSourceRevision("Uses {Count} '{' braces");
    const CatalogEntry regional[] = {{TextId{9, 9}, 1, "unrelated"}};
    const CatalogEntry language[] = {{HelpId, revision, "{Count} '{' Klammern"}};
    auto first = CatalogSnapshot::Create("ko-KR", 1, Span<const CatalogEntry>(regional));
    auto second = CatalogSnapshot::Create("ko", 1, Span<const CatalogEntry>(language));
    REQUIRE(first);
    REQUIRE(second);
    CatalogSnapshot chain[2];
    chain[0] = Move(first.Value());
    chain[1] = Move(second.Value());
    auto context = TextContextSnapshot::Create(CultureTag::Parse("ko-KR").Value(),
                                               Span<const CatalogSnapshot>(chain, 2));
    REQUIRE(context);
    TextResolveDiagnostics diagnostics;
    CHECK(Resolve(help, context.Value(), allocator, &diagnostics).View() ==
          StringView("{Count} '{' Klammern"));
    CHECK(diagnostics.missingTranslations == 0);
    CHECK(diagnostics.staleTranslations == 0);
    CHECK(diagnostics.missingArguments == 0);
}

TEST(MetadataText_MissingAndStaleAreCountedAndObserved) {
    SystemAllocator allocator;
    auto observer = SharedPtr<MissObserver>::TryMake(allocator);
    REQUIRE(observer);
    const Text help = Metadata(HelpId, "Health when spawned.");
    const CatalogEntry entries[] = {{HelpId, 1, "Old translation"}};
    auto catalog = CatalogSnapshot::Create("de", 1, Span<const CatalogEntry>(entries));
    REQUIRE(catalog);
    auto stale = TextContextSnapshot::Create(CultureTag::Parse("de").Value(),
                                             Span<const CatalogSnapshot>(&catalog.Value(), 1),
                                             observer.Value());
    REQUIRE(stale);
    TextResolveDiagnostics diagnostics;
    CHECK(Resolve(help, stale.Value(), allocator, &diagnostics).View() ==
          StringView("Health when spawned."));
    CHECK(diagnostics.staleTranslations == 1);
    CHECK(diagnostics.missingTranslations == 0);
    CHECK(observer.Value()->count == 1);
    CHECK(observer.Value()->lastId == HelpId);
    CHECK(observer.Value()->lastStale);
    CHECK(observer.Value()->lastKeyEmpty);

    const Text other = Metadata(TextId{7, 7}, "Other");
    CHECK(Resolve(other, stale.Value(), allocator, &diagnostics).View() == StringView("Other"));
    CHECK(diagnostics.missingTranslations == 1);
    CHECK(observer.Value()->count == 2);
    CHECK(!observer.Value()->lastStale);
}

TEST(MetadataText_PseudoTransformsTheWholeSource) {
    auto pseudo = TextContextSnapshot::Create(CultureTag::Parse("pseudo").Value(), {});
    if (IsReleaseBuild) {
        CHECK(!pseudo);
        return;
    }

    REQUIRE(pseudo);
    SystemAllocator allocator;
    // Loc("Save")의 pseudo golden과 같다(PseudoTextTests).
    CHECK(Resolve(Metadata(HelpId, "Save"), pseudo.Value(), allocator).View() ==
          StringView("[S\xC3\xA0"
                     "v\xC3\xA9"
                     "!!]"));
    // 서식이 아니므로 `{` 뒤 글자도 바꾼다(서식 문구라면 인자 이름 Count는 그대로다). 문법이 틀린
    // 데이터 문구와 같은 golden이다(PseudoTextTests).
    CHECK(Resolve(Metadata(HelpId, "Broken {"), pseudo.Value(), allocator).View() ==
          StringView("[Br\xC3\xB6"
                     "k\xC3\xA9"
                     "\xC3\xB1"
                     " {!!!]"));
    const String braces = Resolve(Metadata(HelpId, "Uses {Count}"), pseudo.Value(), allocator);
    CHECK(braces.View().Contains("{", StringComparison::CaseSensitive));
    CHECK(braces.View().Find("Count", StringComparison::CaseSensitive) == StringView::NotFound);
}

TEST(MetadataText_RejectsBadInput) {
    auto zero = Text::Metadata(TextId{}, "Name");
    CHECK(!zero);
    CHECK(zero.Error() == ErrorCode::InvalidArgument);
    auto empty = Text::Metadata(HelpId, "");
    CHECK(!empty);
    CHECK(empty.Error() == ErrorCode::InvalidArgument);
    auto broken = Text::Metadata(HelpId, StringView("\xC0\xAF", 2));
    CHECK(!broken);
    CHECK(broken.Error() == ErrorCode::InvalidArgument);

    // MaxTextSourceBytes를 넘는 원문이다('a' 채움 — 크기만 어긋난다).
    SystemAllocator base;
    {
        const usize bytes = MaxTextSourceBytes + 1;
        auto block = base.Allocate(bytes, 1);
        REQUIRE(block);
        memset(block.Value(), 'a', bytes);
        auto tooLarge =
            Text::Metadata(HelpId, StringView(static_cast<const char*>(block.Value()), bytes));
        CHECK(!tooLarge);
        CHECK(tooLarge.Error() == ErrorCode::CapacityExceeded);
        CHECK(base.Deallocate(block.Value()));
    }

    rocks::test::NFailAllocator failing(base);
    failing.FailFromAttempt(1);
    {
        ScopedTextAllocatorOverride scope(failing);
        auto failed = Text::Metadata(HelpId, "Name");
        CHECK(!failed);
        CHECK(failed.Error() == ErrorCode::OutOfMemory);
    }
}

TEST(MetadataText_IsNotPersistedButIsAFormatArgument) {
    const Text name = Metadata(HelpId, "Max Health");
    TextPersistentView view;
    auto persisted = name.TryGetPersistentForm(view);
    CHECK(!persisted);
    CHECK(persisted.Error() == ErrorCode::Unsupported);

    SystemAllocator allocator;
    const Text line = Text::Format(Text::FromValue("Set {Name}"), {{"Name", name}});
    CHECK(Resolve(line, TextContextSnapshot::Source(), allocator).View() ==
          StringView("Set Max Health"));

    // 번역 사슬에서는 인자 자리에 번역이 글자 그대로 들어간다.
    const CatalogEntry entries[] = {{HelpId, CodeTextSourceRevision("Max Health"), "{Max} LP"}};
    auto catalog = CatalogSnapshot::Create("de", 1, Span<const CatalogEntry>(entries));
    REQUIRE(catalog);
    auto context = TextContextSnapshot::Create(CultureTag::Parse("de").Value(),
                                               Span<const CatalogSnapshot>(&catalog.Value(), 1));
    REQUIRE(context);
    CHECK(Resolve(line, context.Value(), allocator).View() == StringView("Set {Max} LP"));
}

TEST(MetadataText_IdenticalComparesThePatternFlag) {
    const Text first = Metadata(HelpId, "Max Health");
    const Text second = Metadata(HelpId, "Max Health");
    CHECK(first.IsIdentical(second));
    auto asset = Text::Localized(HelpId, CodeTextSourceRevision("Max Health"), "Max Health");
    REQUIRE(asset);
    CHECK(!first.IsIdentical(asset.Value()));
    CHECK(!asset.Value().IsIdentical(first));
    CHECK(!first.IsIdentical(Metadata(HelpId, "Max Mana")));
}

TEST(MetadataText_IdsMatchTheDerivationGolden) {
    const GuidByteArray owner = GuidBytes(OwnerType);
    const GuidByteArray item = GuidBytes(FieldItem);
    const uint8 kind = 4;
    const Span<const uint8> parts[] = {owner.View(), item.View(), Span<const uint8>(&kind, 1)};
    CHECK(MetadataTextId(OwnerType, FieldItem, MetadataTextKind::FieldHelp) ==
          DeriveGuid("Rocks.Text.Meta.v1", Span<const Span<const uint8>>(parts)));

    constexpr StringView path = "Rendering|Lighting";
    const Span<const uint8> pathParts[] = {
        Span<const uint8>(reinterpret_cast<const uint8*>(path.Data()), path.ByteCount())};
    CHECK(CategoryTextId(path) ==
          DeriveGuid("Rocks.Text.Category.v1", Span<const Span<const uint8>>(pathParts)));
    CHECK(CategoryTextId("Rendering") != CategoryTextId(path));

    // 종류·item·owner 중 하나만 달라도 다른 id다.
    const TextId base = MetadataTextId(OwnerType, FieldItem, MetadataTextKind::FieldDisplayName);
    CHECK(base != MetadataTextId(OwnerType, FieldItem, MetadataTextKind::FieldHelp));
    CHECK(base != MetadataTextId(OwnerType, Guid{}, MetadataTextKind::FieldDisplayName));
    CHECK(base != MetadataTextId(FieldItem, FieldItem, MetadataTextKind::FieldDisplayName));

    // 열거자 item은 값의 2의 보수다(음수 값도 서로 다르다).
    constexpr Guid MinusOneItem{0, 0xFFFFFFFFFFFFFFFFULL};
    constexpr Guid OneItem{0, 1};
    CHECK(MetadataEnumeratorItem(-1) == MinusOneItem);
    CHECK(MetadataEnumeratorItem(1) == OneItem);
    CHECK(MetadataTextId(OwnerType, MetadataEnumeratorItem(-1),
                         MetadataTextKind::EnumeratorDisplayName) !=
          MetadataTextId(OwnerType, MetadataEnumeratorItem(1),
                         MetadataTextKind::EnumeratorDisplayName));
}

} // namespace metadata_text_tests_file
