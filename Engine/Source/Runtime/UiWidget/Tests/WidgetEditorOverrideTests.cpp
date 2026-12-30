#include <Base/Compiler.h>
#include <TestSupport/Test.h>
#include <UiWidget/Lists/ListViewWidget.generated.h>
#include <UiWidget/Lists/TileViewWidget.generated.h>
#include <UiWidget/Scrolling/WidgetScrollBarVisibility.generated.h>
#include <UiWidget/Text/EditableTextBoxWidget.generated.h>
#include <UiWidget/Text/EditableTextWidget.generated.h>
#include <UiWidget/Text/MultiLineEditableTextBoxWidget.generated.h>
#include <UiWidget/Text/MultiLineEditableTextWidget.generated.h>

// UiWidget의 CU1g 편집 메타(Docs/Design/EditorMetadata 2.11·2.12절, 5.36절): 목록 막대 가시성의
// enum 거름과 EditableText 가족의 errorText 숨김·text 여러 줄을 생성 블록에서 본다.
namespace rocks::ui {

#if ROCKS_WITH_EDITOR_DATA
namespace {

// schema에서 도구 이름이 name인 필드다(없으면 null).
const FieldSchema* FindWidgetField(const TypeSchema& schema, StringView name) noexcept {
    for (const FieldSchema& field : schema.fields) {
        if (StringView(field.toolName.Data(), field.toolName.Size()) == name) {
            return &field;
        }
    }

    return nullptr;
}

} // namespace

TEST(UiWidget_ListScrollBarVisibilityOffersAutoAndAlways) {
    const EnumSchema& visibility = GeneratedType<WidgetScrollBarVisibility>::Schema();
    const TypeSchema* const lists[] = {&GeneratedType<ListViewWidget>::Schema(),
                                       &GeneratedType<TileViewWidget>::Schema()};
    for (const TypeSchema* schema : lists) {
        const FieldSchema* field = FindWidgetField(*schema, "scrollbarVisibility");
        REQUIRE(field != nullptr && field->editor != nullptr);
        CHECK(IsEnumValueOffered(field->editor, visibility,
                                 static_cast<int64>(WidgetScrollBarVisibility::Auto)));
        CHECK(IsEnumValueOffered(field->editor, visibility,
                                 static_cast<int64>(WidgetScrollBarVisibility::Always)));
        CHECK(!IsEnumValueOffered(field->editor, visibility,
                                  static_cast<int64>(WidgetScrollBarVisibility::HideWhenNotInUse)));
        CHECK(!IsEnumValueOffered(field->editor, visibility,
                                  static_cast<int64>(WidgetScrollBarVisibility::OnHover)));
    }
}

TEST(UiWidget_EditableTextFamilyHidesErrorAndMultiLinesText) {
    struct Case {
        const TypeSchema* schema;
        bool errorShown;
        bool multiLine;
    };
    const Case cases[] = {
        {&GeneratedType<EditableTextWidget>::Schema(), false, false},
        {&GeneratedType<EditableTextBoxWidget>::Schema(), true, false},
        {&GeneratedType<MultiLineEditableTextWidget>::Schema(), false, true},
        {&GeneratedType<MultiLineEditableTextBoxWidget>::Schema(), true, true},
    };
    for (const Case& test : cases) {
        const FieldSchema* error = FindWidgetField(*test.schema, "errorText");
        const FieldSchema* text = FindWidgetField(*test.schema, "text");
        REQUIRE(error != nullptr && text != nullptr && text->editor != nullptr);
        CHECK(IsFieldHiddenByType(test.schema->editor, error->id) == !test.errorShown);
        CHECK(!IsFieldHiddenByType(test.schema->editor, text->id));
        const uint32 flags = FieldEditFlagsFor(*text->editor, test.schema->editor, text->id);
        CHECK(HasFlag(flags, FieldEditFlags::MultiLine) == test.multiLine);
    }
}
#endif

} // namespace rocks::ui
