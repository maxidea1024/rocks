#include "../Private/LanguageOptionCells.h"

#include <Core/Memory/SystemAllocator.h>
#include <EditorBackend/Localization/EditorCultureOptions.h>
#include <EditorBackend/Localization/RegionAndLanguageSettings.generated.h>
#include <EditorBackend/Localization/RegionAndLanguageSettings.h>
#include <Inspector/InspectorValueEditors.h>
#include <Localization/Catalog.h>
#include <Localization/CultureTag.h>
#include <Localization/TextContext.h>
#include <Meta/TypeSchema.h>
#include <TestSupport/Test.h>

// 설정 화면 언어 칸 시험이다(Docs/Design/Localization 8.4절 "LZ5e5b 구현 규칙" LZ5e5b4 — UE
// ActiveAndNativeCultureDisplayName): 글자는 지금 UI 언어로 쓴 이름과 자기 이름이 다르면 "{이름}
// [{자기 이름}]", 같으면 하나다. pseudo UI 언어는 원문 언어로 짓는다. 콤보 머리 글자는 이름
// 하나다(LZ19b).
namespace language_option_cells_tests_file {

using namespace rocks;
using editor::InspectorValueEditors;
using editor::LanguageCellsOwner;
using editor::LanguageHeaderLabel;
using editor::LanguageHeaderLabelIn;
using editor::LanguageOptionLabel;
using editor::LanguageOptionLabelIn;

namespace {

// 정한 언어 문맥 하나를 주는 공급자다(알림은 보내지 않는다).
class FixedCultureProvider final : public TextContextProvider {
public:
    FixedCultureProvider(Allocator& allocator, StringView culture) noexcept
        : FixedCultureProvider(allocator, culture, StringView()) {
    }

    // formats는 따로 고른 서식 언어다(빈 뷰면 culture를 따른다).
    FixedCultureProvider(Allocator& allocator, StringView culture, StringView formats) noexcept
        : changed_(allocator), current_(TextContextSnapshot::Source()) {
        auto tag = CultureTag::Parse(culture);
        CHECK(tag.IsOk());
        auto formatTag = CultureTag::Parse(formats);
        CHECK((formats.IsEmpty() || formatTag.IsOk()));
        if (tag) {
            auto made = TextContextSnapshot::Create(tag.Value(),
                                                    formatTag ? formatTag.Value() : CultureTag(),
                                                    Span<const CatalogSnapshot>(), nullptr);
            CHECK(made.IsOk());
            if (made) {
                current_ = Move(made.Value());
            }
        }
    }

    TextContextSnapshot Acquire() const noexcept override {
        return current_;
    }

    MulticastDelegate<void(uint64)>& OnTextRevisionChanged() noexcept override {
        return changed_;
    }

private:
    MulticastDelegate<void(uint64)> changed_;
    TextContextSnapshot current_;
};

void ExpectLabel(StringView value, StringView ui, StringView expected) noexcept {
    SystemAllocator allocator;
    String label(allocator);
    REQUIRE(LanguageOptionLabelIn(value, ui, label).IsOk());
    CHECK(label.View() == expected);
}

void ExpectHeader(StringView value, StringView ui, StringView expected) noexcept {
    SystemAllocator allocator;
    String label(allocator);
    REQUIRE(LanguageHeaderLabelIn(value, ui, label).IsOk());
    CHECK(label.View() == expected);
}

Guid FieldId(StringView name) noexcept {
    for (const FieldSchema& field :
         GeneratedType<editor::RegionAndLanguageSettings>::Schema().fields) {
        const Span<const char> effective = EffectiveToolName(field);
        if (StringView(effective.Data(), effective.Size()) == name) {
            return field.id;
        }
    }

    return Guid{};
}

Result<editor::InspectorValueCell> UnusedCell(const editor::InspectorValueArgs&) noexcept {
    return Result<editor::InspectorValueCell>::Failure(ErrorCode::Unsupported);
}

} // namespace

// 이름과 자기 이름이 다르면 둘, 같으면 하나다. pseudo UI 언어는 원문 언어로 짓는다.
TEST(LanguageOptionCells_Labels) {
    ExpectLabel("ko", "en", "Korean [한국어]");
    ExpectLabel("en", "en", "English");
    ExpectLabel("ko", "ko", "한국어");
    ExpectLabel("en", "ko", "영어 [English]");
    ExpectLabel("pt-BR", "en", "Portuguese (Brazil) [português (Brasil)]");
    ExpectLabel("ko", "en-XA", "Korean [한국어]");

    SystemAllocator allocator;
    String label(allocator);
    CHECK(!LanguageOptionLabelIn("", "en", label).IsOk());
    CHECK(!LanguageOptionLabelIn("ko", "", label).IsOk());
    CHECK(LanguageOptionLabelIn("en-XA", "en", label).Error() == ErrorCode::InvalidArgument);
}

// 머리 글자는 UI 언어로 쓴 이름 하나다(자기 이름을 붙이지 않는다). 오류는 항목 글자와 같다.
TEST(LanguageOptionCells_Headers) {
    ExpectHeader("ko", "en", "Korean");
    ExpectHeader("en", "ko", "영어");
    ExpectHeader("ko", "ko", "한국어");
    ExpectHeader("pt-BR", "en", "Portuguese (Brazil)");
    ExpectHeader("ko", "en-XA", "Korean");

    SystemAllocator allocator;
    String label(allocator);
    CHECK(!LanguageHeaderLabelIn("", "en", label).IsOk());
    CHECK(!LanguageHeaderLabelIn("ko", "", label).IsOk());
    CHECK(LanguageHeaderLabelIn("en-XA", "en", label).Error() == ErrorCode::InvalidArgument);
}

// 지금 UI 언어는 기본 텍스트 공급자의 문맥 언어이고, 공급자가 없으면 원문 언어다.
TEST(LanguageOptionCells_FollowsDefaultProvider) {
    SystemAllocator allocator;
    String label(allocator);
    FixedCultureProvider korean(allocator, "ko");
    {
        const TextContextProviderScope installed(&korean);
        REQUIRE(LanguageOptionLabel("en", label).IsOk());
        CHECK(label.View() == StringView("영어 [English]"));
        REQUIRE(LanguageHeaderLabel("en", label).IsOk());
        CHECK(label.View() == StringView("영어"));
    }

    {
        const TextContextProviderScope none(nullptr);
        REQUIRE(LanguageOptionLabel("ko", label).IsOk());
        CHECK(label.View() == StringView("Korean [한국어]"));
        REQUIRE(LanguageHeaderLabel("ko", label).IsOk());
        CHECK(label.View() == StringView("Korean"));
    }
}

// 빈 값은 지금 쓰는 언어의 이름이고 값이 있으면 LanguageHeaderLabel과 같다. pseudo 언어는 태그다.
TEST(LanguageOptionCells_EditorLanguageNamesTheCurrentCulture) {
    SystemAllocator allocator;
    String label(allocator);
    FixedCultureProvider korean(allocator, "ko");
    {
        const TextContextProviderScope installed(&korean);
        REQUIRE(editor::EditorLanguageHeader("", label).IsOk());
        CHECK(label.View() == StringView("한국어"));
        REQUIRE(editor::EditorLanguageHeader("en", label).IsOk());
        CHECK(label.View() == StringView("영어"));
    }

    FixedCultureProvider pseudo(allocator, "en-XA");
    {
        const TextContextProviderScope installed(&pseudo);
        REQUIRE(editor::EditorLanguageHeader("", label).IsOk());
        CHECK(label.View() == StringView("en-XA"));
    }

    {
        const TextContextProviderScope none(nullptr);
        REQUIRE(editor::EditorLanguageHeader("", label).IsOk());
        CHECK(label.View() == StringView("English"));
    }
}

// 서식 언어 칸의 빈 값은 지금 표기를 정하는 언어다(8.8절). 후보 목록의 모든 언어에 이름이 있다.
TEST(LanguageOptionCells_FormatCultureNamesTheCurrentFormats) {
    SystemAllocator allocator;
    String label(allocator);
    FixedCultureProvider korean(allocator, "ko");
    FixedCultureProvider mixed(allocator, "en", "de-CH");
    {
        const TextContextProviderScope installed(&korean);
        REQUIRE(editor::EditorFormatCultureHeader("", label).IsOk());
        CHECK(label.View() == StringView("한국어"));
    }

    {
        const TextContextProviderScope installed(&mixed);
        REQUIRE(editor::EditorFormatCultureHeader("", label).IsOk());
        CHECK(label.View() == StringView("German (Switzerland)"));
        REQUIRE(editor::EditorFormatCultureHeader("ko", label).IsOk());
        CHECK(label.View() == StringView("Korean"));
    }

    FixedCultureProvider pseudo(allocator, "en-XA");
    {
        const TextContextProviderScope installed(&pseudo);
        REQUIRE(editor::EditorFormatCultureHeader("", label).IsOk());
        CHECK(label.View() == StringView("English"));
    }

    const Array<String> options = editor::EditorCultureOptions::EditorFormatCultures();
    CHECK(options.Size() > 400);
    for (const String& option : options) {
        CHECK(LanguageOptionLabelIn(option.View(), "en", label).IsOk());
        CHECK(!label.IsEmpty());
    }
}

// 세 언어 필드에 필드 공장을 등록하고, 두 번째는 AlreadyRegistered, 주인으로 셋을 지운다.
TEST(LanguageOptionCells_Registers) {
    SystemAllocator allocator;
    InspectorValueEditors editors(allocator);
    REQUIRE(editor::RegisterLanguageCells(editors).IsOk());
    const Guid editorField = FieldId("editorLanguage");
    const Guid formatField = FieldId("editorFormatCulture");
    const Guid previewField = FieldId("previewGameLanguage");
    CHECK(editors.FindField(formatField) != nullptr);
    CHECK(editors.FindField(editorField) != nullptr);
    CHECK(editors.FindField(previewField) != nullptr);
    // 두 칸은 공장이 다르다(미리보기 게임 언어만 빈 값 "None" 항목 — LZ5e5c, 칸 내용은 설정
    // 패널 selfCheck가 본다).
    CHECK(editors.FindField(editorField) != editors.FindField(previewField));
    CHECK(editor::RegisterLanguageCells(editors).Error() == ErrorCode::AlreadyRegistered);
    CHECK(editors.UnregisterOwner(LanguageCellsOwner) == 3u);

    // 한 필드가 이미 다른 주인의 공장이면 그 오류이고, 앞서 등록한 것은 남는다.
    REQUIRE(editors.RegisterField(previewField, "Other", &UnusedCell).IsOk());
    CHECK(editor::RegisterLanguageCells(editors).Error() == ErrorCode::AlreadyRegistered);
    CHECK(editors.UnregisterOwner(LanguageCellsOwner) == 2u);
    CHECK(editors.FindField(previewField) == &UnusedCell);
}

} // namespace language_option_cells_tests_file
