#include <Base/Compiler.h>
#include <TestSupport/Test.h>
#include <UiScreens/HardwareVisibilityWidget.generated.h>
#include <UiWidget/Core/WidgetVisibility.generated.h>

// HardwareVisibility hiddenMode의 enum 거름(Docs/Design/EditorMetadata 2.11절, 5.37절 — CU1g):
// Inspector 콤보는 Collapsed·Hidden만 보인다.
namespace rocks::ui {

#if ROCKS_WITH_EDITOR_DATA
TEST(UiScreens_HardwareVisibilityHiddenModeOffersCollapsedAndHidden) {
    const TypeSchema& schema = GeneratedType<HardwareVisibilityWidget>::Schema();
    const EnumSchema& visibility = GeneratedType<WidgetVisibility>::Schema();
    const FieldSchema* hiddenMode = nullptr;
    for (const FieldSchema& field : schema.fields) {
        if (StringView(field.toolName.Data(), field.toolName.Size()) == StringView("hiddenMode")) {
            hiddenMode = &field;
        }
    }

    REQUIRE(hiddenMode != nullptr && hiddenMode->editor != nullptr);
    const auto offered = [&](WidgetVisibility value) noexcept {
        return IsEnumValueOffered(hiddenMode->editor, visibility, static_cast<int64>(value));
    };
    CHECK(offered(WidgetVisibility::Collapsed));
    CHECK(offered(WidgetVisibility::Hidden));
    CHECK(!offered(WidgetVisibility::Visible));
    CHECK(!offered(WidgetVisibility::HitTestInvisible));
    CHECK(!offered(WidgetVisibility::SelfHitTestInvisible));
}
#endif

} // namespace rocks::ui
