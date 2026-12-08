#include "DialogTestBench.h"

#include <Localization/Loc.h>
#include <TestSupport/Test.h>
#include <ToolElements/Dialogs/MessageDialog.h>
#include <UiCore/StyleRegistry.h>
#include <UiCore/StyleSet.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiCore/Styles/MetricStyles.h>
#include <UiFramework/Controls/Button.h>
#include <UiFramework/Controls/CheckBox.h>
#include <UiFramework/Tests/TextContextTestSupport.h>
#include <UiFramework/Text/TextLabel.h>

// 메시지 대화상자 시험이다(Docs/Design/UiToolkit 41.3절 a3b — UE SChoiceDialog). 본문·창 제목·
// 복사가 창의 언어를 따름(Docs/Design/Localization 9.2b절 LZ2b4a).

namespace rocks::ui {

namespace {

// 가짜 클립보드다(시험마다 비운다).
struct MessageClipboard {
    static inline String* text = nullptr;
    static inline int32 writes = 0;

    static Result<void> Write(StringView value) noexcept {
        ++writes;
        return text ? text->TryAssign(value) : Result<void>::Failure(ErrorCode::Unsupported);
    }
};

// 언어 전환 시험의 문구다(원문·독일어).
constexpr uint64 DialogTextRevision = 1;
constexpr TextId DialogMessageId{0x4C5A324234444C47ULL, 1};
constexpr TextId DialogTitleId{0x4C5A324234444C47ULL, 2};
constexpr char DialogMessageSource[] = "Delete it?";
constexpr char DialogMessageGerman[] = "Loeschen?";
constexpr char DialogTitleSource[] = "Confirm";
constexpr char DialogTitleGerman[] = "Bestaetigen";

// element 아래(자신 포함)에 글자가 text인 레이블이 있으면 참이다.
bool DialogHasLabelText(const Element& element, StringView text) noexcept {
    if (const TextLabel* label = ElementCast<TextLabel>(&element)) {
        if (label->GetText() == text) {
            return true;
        }
    }

    for (usize i = 0; i < element.ChildCount(); ++i) {
        if (DialogHasLabelText(*element.ChildAt(i), text)) {
            return true;
        }
    }

    return false;
}

struct MessageDialogFixture {
    DialogBench bench;
    Platform platform{};
    SharedPtr<MessageDialog> dialog;
    int32 results = 0;
    AppReturnType result = AppReturnType::Ok;

    bool Make(AppMessageType type, AppMessageCategory category = AppMessageCategory::Warning,
              bool clipboard = true) noexcept {
        if (!bench.Make()) {
            return false;
        }

        if (clipboard) {
            platform.writeClipboardText = &MessageClipboard::Write;
        }

        Allocator& allocator = bench.owner.allocator;
        auto made =
            SharedPtr<MessageDialog>::TryMake(allocator, allocator, bench.owner.shaper, platform);
        if (!made) {
            return false;
        }

        dialog = made.Value();
        return static_cast<bool>(dialog->Initialize({.category = category,
                                                     .type = type,
                                                     .message = Loc("Test.Message", "Delete it?"),
                                                     .title = Loc("Test.Title", "Confirm")}));
    }

    Result<void> Show() noexcept {
        return dialog->Show(*bench.opener, MessageDialog::ResultCallback::CreateLambda(
                                               [this](AppReturnType value) noexcept {
                                                   ++results;
                                                   result = value;
                                               }));
    }

    // 열고 단추를 눌러 결과를 받는다.
    AppReturnType PressAndRead(usize index) noexcept {
        if (!Show() || !dialog->PressButton(index)) {
            return AppReturnType::NoAll;
        }

        (void)bench.DialogFrame();
        return result;
    }
};

} // namespace

// 형식별 단추 수·값·역할(첫 단추 Confirm, Cancel 단추 Cancel)이 UE SChoiceDialog 표와 같다.
TEST(ToolElements_MessageDialogButtonsPerType) {
    struct Expected {
        AppMessageType type;
        usize count;
        AppReturnType values[3];
    };

    using enum AppReturnType;
    const Expected table[] = {
        {AppMessageType::Ok, 1, {Ok}},
        {AppMessageType::YesNo, 2, {Yes, No}},
        {AppMessageType::OkCancel, 2, {Ok, Cancel}},
        {AppMessageType::YesNoCancel, 3, {Yes, No, Cancel}},
        {AppMessageType::CancelRetryContinue, 3, {Continue, Retry, Cancel}},
        {AppMessageType::YesNoYesAllNoAll, 2, {Yes, No}},
        {AppMessageType::YesNoYesAllNoAllCancel, 3, {Yes, No, Cancel}},
        {AppMessageType::YesNoYesAll, 3, {Yes, No, YesAll}},
    };
    for (const Expected& expected : table) {
        MessageDialogFixture fixture;
        REQUIRE(fixture.Make(expected.type));
        REQUIRE(fixture.dialog->ButtonCount() == expected.count);
        CHECK(fixture.dialog->InitialFocusButton() == Optional<usize>(0));
        for (usize i = 0; i < expected.count; ++i) {
            CHECK(fixture.dialog->ButtonValue(i) == expected.values[i]);
            CHECK(fixture.PressAndRead(i) == expected.values[i]);
        }

        const bool applyToAll = expected.type == AppMessageType::YesNoYesAllNoAll ||
                                expected.type == AppMessageType::YesNoYesAllNoAllCancel;
        REQUIRE(fixture.dialog->ApplyToAllCheckBox());
        CHECK((fixture.dialog->ApplyToAllCheckBox()->GetVisibility() == Visibility::Visible) ==
              applyToAll);
    }
}

// Apply to All을 켜면 Yes·No가 YesAll·NoAll이다(Cancel은 그대로).
TEST(ToolElements_MessageDialogApplyToAll) {
    MessageDialogFixture fixture;
    REQUIRE(fixture.Make(AppMessageType::YesNoYesAllNoAllCancel));
    REQUIRE(fixture.dialog->ApplyToAllCheckBox()->SetState(CheckState::Checked));
    CHECK(fixture.PressAndRead(0) == AppReturnType::YesAll);
    CHECK(fixture.PressAndRead(1) == AppReturnType::NoAll);
    CHECK(fixture.PressAndRead(2) == AppReturnType::Cancel);

    // 숨은 형식은 상태가 켜져 있어도 바꾸지 않는다.
    MessageDialogFixture hidden;
    REQUIRE(hidden.Make(AppMessageType::YesNo));
    REQUIRE(hidden.dialog->ApplyToAllCheckBox()->SetState(CheckState::Checked));
    CHECK(hidden.PressAndRead(0) == AppReturnType::Yes);
}

// Escape·창 X는 Cancel이다(Cancel 단추가 없는 형식도).
TEST(ToolElements_MessageDialogEscapeAndCloseAreCancel) {
    MessageDialogFixture fixture;
    REQUIRE(fixture.Make(AppMessageType::YesNo));
    REQUIRE(fixture.Show());
    REQUIRE(fixture.bench.DialogFrame());
    REQUIRE(fixture.bench.Key(input::Key::Escape));
    CHECK(fixture.result == AppReturnType::Cancel && fixture.results == 1);

    REQUIRE(fixture.bench.DialogFrame());
    REQUIRE(fixture.Show());
    fixture.bench.service->RequestClose();
    CHECK(fixture.result == AppReturnType::Cancel && fixture.results == 2);

    // Enter는 첫(Confirm) 단추다.
    REQUIRE(fixture.bench.DialogFrame());
    REQUIRE(fixture.Show());
    REQUIRE(fixture.bench.DialogFrame());
    REQUIRE(fixture.bench.Key(input::Key::Enter));
    CHECK(fixture.result == AppReturnType::Yes && fixture.results == 3);
}

// 복사 단추와 Ctrl+C가 메시지를 클립보드에 쓴다. 클립보드가 없으면 Unsupported다.
TEST(ToolElements_MessageDialogCopiesMessage) {
    MessageDialogFixture fixture;
    REQUIRE(fixture.Make(AppMessageType::Ok, AppMessageCategory::Info));
    String clipboard(fixture.bench.owner.allocator);
    MessageClipboard::text = &clipboard;
    MessageClipboard::writes = 0;
    CHECK(fixture.dialog->MessageText().SourcePattern() == "Delete it?");
    REQUIRE(fixture.Show());
    REQUIRE(fixture.bench.DialogFrame());
    REQUIRE(fixture.bench.Click(*fixture.dialog->CopyButton()));
    CHECK(clipboard.View() == "Delete it?" && MessageClipboard::writes == 1);
    CHECK(fixture.dialog->IsOpen());

    clipboard.Clear();
    REQUIRE(
        fixture.bench.dialogApp.RouteKey(0, input::InputEvent::KeyDown(input::Key::LeftControl)));
    REQUIRE(fixture.bench.Key(input::Key::C));
    REQUIRE(fixture.bench.dialogApp.RouteKey(0, input::InputEvent::KeyUp(input::Key::LeftControl)));
    CHECK(clipboard.View() == "Delete it?" && MessageClipboard::writes == 2);
    MessageClipboard::text = nullptr;

    MessageDialogFixture none;
    REQUIRE(none.Make(AppMessageType::Ok, AppMessageCategory::Error, false));
    CHECK(none.dialog->CopyMessage().Error() == ErrorCode::Unsupported);
}

// 잘못된 인자는 InvalidArgument, Initialize 전 Show는 NotReady, 두 번째 Initialize는
// AlreadyExists다.
// 본문은 묶인 레이블이라 언어가 바뀌면 다시 풀리고, 창 제목은 연 창의 언어로, 복사는 복사할 때
// 그 창의 언어로 푼다.
TEST(ToolElements_MessageDialogTextsFollowTheHostLanguage) {
    // 공급자는 두 Application보다 오래 산다(먼저 선언).
    SystemAllocator providerAllocator;
    SwitchingTextContextProvider provider(providerAllocator);
    MessageDialogFixture fixture;
    REQUIRE(fixture.bench.Make());
    // 독일어를 먼저 정하고 붙인다(SetTextContextProvider가 그 자리에서 문맥을 맞춘다).
    const CatalogEntry entries[] = {{DialogMessageId, DialogTextRevision, DialogMessageGerman},
                                    {DialogTitleId, DialogTextRevision, DialogTitleGerman}};
    provider.Set(MakeTestTextContext("de", Span<const CatalogEntry>(entries)));
    fixture.bench.owner.app.SetTextContextProvider(&provider);
    fixture.bench.dialogApp.SetTextContextProvider(&provider);
    fixture.platform.writeClipboardText = &MessageClipboard::Write;
    Allocator& allocator = fixture.bench.owner.allocator;
    auto made = SharedPtr<MessageDialog>::TryMake(allocator, allocator, fixture.bench.owner.shaper,
                                                  fixture.platform);
    REQUIRE(made);
    fixture.dialog = made.Value();
    REQUIRE(fixture.dialog->Initialize(
        {.category = AppMessageCategory::Info,
         .type = AppMessageType::Ok,
         .message = MakeTestLocalizedText(DialogMessageId, DialogTextRevision, DialogMessageSource),
         .title = MakeTestLocalizedText(DialogTitleId, DialogTextRevision, DialogTitleSource)}));
    String clipboard(allocator);
    MessageClipboard::text = &clipboard;
    REQUIRE(fixture.Show());
    CHECK(fixture.bench.service->title.View() == StringView(DialogTitleGerman));
    REQUIRE(fixture.bench.DialogFrame());
    CHECK(DialogHasLabelText(*fixture.dialog, DialogMessageGerman));
    REQUIRE(fixture.bench.Click(*fixture.dialog->CopyButton()));
    CHECK(clipboard.View() == StringView(DialogMessageGerman));

    // 원문으로 돌리면 다시 짓지 않아도 다음 프레임이 원문으로 푼다(복사도 따라간다).
    provider.Set(TextContextSnapshot::Source());
    REQUIRE(fixture.bench.DialogFrame());
    CHECK(DialogHasLabelText(*fixture.dialog, DialogMessageSource));
    REQUIRE(fixture.bench.Click(*fixture.dialog->CopyButton()));
    CHECK(clipboard.View() == StringView(DialogMessageSource));
    MessageClipboard::text = nullptr;
}

TEST(ToolElements_MessageDialogInitializeFailures) {
    MessageDialogFixture fixture;
    REQUIRE(fixture.Make(AppMessageType::Ok, AppMessageCategory::Success));
    CHECK(fixture.dialog->Initialize({}).Error() == ErrorCode::AlreadyExists);

    Allocator& allocator = fixture.bench.owner.allocator;
    auto fresh = SharedPtr<MessageDialog>::TryMake(allocator, allocator, fixture.bench.owner.shaper,
                                                   fixture.platform);
    REQUIRE(fresh);
    CHECK(fresh.Value()->Show(*fixture.bench.opener, {}).Error() == ErrorCode::NotReady);
    CHECK(fresh.Value()->Initialize({.type = static_cast<AppMessageType>(200)}).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(fresh.Value()->Initialize({.category = static_cast<AppMessageCategory>(200)}).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(fresh.Value()->Initialize({.wrapMessageAt = -1}).Error() == ErrorCode::InvalidArgument);
    REQUIRE(fresh.Value()->Initialize({}));
}

// 단추 격자가 제 폭을 받는 시험 화면이다.
inline constexpr Vec2 MessageDialogTestViewport{800, 600};

// 메시지 대화상자는 자기 키("MessageDialog.*")를 따른다(Docs/Design/UiToolkit 42.7절 UWS3a1).
TEST(ToolElements_MessageDialogSpacingFollowsTheme) {
    BasicsBench bench;
    bench.shaper = MakeShaper(bench.allocator);
    auto registry = CreateStandardStyleRegistry(bench.allocator);
    REQUIRE(bench.shaper && registry);
    StyleSet* editor = registry.Value()->FindSet(EditorStyleName).Get();
    REQUIRE(editor);
    bench.app.SetStyleRegistry(registry.Value());
    // ToolElements 앱처럼 EditorStyle을 활성 집합으로 쓴다(키는 EditorStyle 몫).
    REQUIRE(bench.app.SetAppStyle(EditorStyleName));
    Allocator& allocator = bench.allocator;
    auto dialog = SharedPtr<MessageDialog>::TryMake(allocator, allocator, bench.shaper, Platform{});
    REQUIRE(dialog);
    REQUIRE(dialog.Value()->Initialize(
        {.type = AppMessageType::YesNoYesAllNoAll, .message = Loc("Test.Message", "Delete it?")}));
    // 기본 시험 화면(EditorBasicsViewport)은 단추 격자를 폭 0으로 누르므로 넓은 화면으로 돈다.
    const auto wideFrame = [&bench]() noexcept {
        bench.app.BeginFrame();
        return static_cast<bool>(
            bench.app.UpdatePaintCache(Geometry::Root(MessageDialogTestViewport, {}), 1));
    };
    REQUIRE(bench.Make(dialog.Value()));
    REQUIRE(wideFrame());
    CHECK(dialog.Value()->GetPadding() == DefaultMetricValue(MessageDialogPaddingMetric));
    const float copyPadding = DefaultMetricValue(MessageDialogCopyButtonPaddingMetric);
    CHECK(dialog.Value()->CopyButton()->GetContentPadding() == UniformMetricPadding(copyPadding));
    const auto left = [](const Element& element) noexcept {
        return element.GetGeometry().render.Apply({}).x;
    };
    const auto applyGap = [&]() noexcept {
        const Element& copy = *dialog.Value()->CopyButton();
        return left(*dialog.Value()->ApplyToAllCheckBox()) - left(copy) - copy.GetGeometry().size.x;
    };
    CHECK(applyGap() == DefaultMetricValue(MessageDialogApplyToAllGapMetric));
    // 같은 폭 단추 격자는 칸마다 앞 여백 "CustomDialog.ButtonGap"을 둔다 — 단추가 칸을 채우므로
    // 단추 사이 빈 곳이 그 값이다.
    const auto buttonGap = [&]() noexcept {
        const Element& first = *dialog.Value()->ButtonAt(0);
        return left(*dialog.Value()->ButtonAt(1)) - left(first) - first.GetGeometry().size.x;
    };
    CHECK(buttonGap() == DefaultMetricValue(CustomDialogButtonGapMetric));
    const float height = dialog.Value()->GetDesiredSize().y;
    const Vec4 area = DefaultMetricValue(MessageDialogButtonAreaPaddingMetric);
    const Vec4 content = DefaultMetricValue(MessageDialogContentAreaPaddingMetric);
    REQUIRE(editor->Set<Vec4>(MessageDialogPaddingMetric.name, Vec4(9, 9, 9, 9)));
    REQUIRE(editor->Set<Vec4>(MessageDialogButtonAreaPaddingMetric.name,
                              Vec4(area.x, area.y + 3, area.z, area.w)));
    REQUIRE(editor->Set<Vec4>(MessageDialogContentAreaPaddingMetric.name,
                              Vec4(content.x, content.y + 2, content.z, content.w)));
    REQUIRE(editor->Set<float>(CustomDialogButtonGapMetric.name, 11.0f));
    REQUIRE(editor->Set<float>(MessageDialogCopyButtonPaddingMetric.name, copyPadding + 1));
    REQUIRE(editor->Set<float>(MessageDialogApplyToAllGapMetric.name, 7.0f));
    REQUIRE(wideFrame());
    CHECK(dialog.Value()->GetPadding() == Vec4(9, 9, 9, 9));
    CHECK(dialog.Value()->CopyButton()->GetContentPadding() ==
          UniformMetricPadding(copyPadding + 1));
    CHECK(applyGap() == 7.0f);
    CHECK(buttonGap() == 11.0f);
    // 바탕 위·아래 16 → 9는 높이 −14, 단추 줄 위 +3, 내용 위 +2다.
    const float defaultPadding = DefaultMetricValue(MessageDialogPaddingMetric).y;
    CHECK(dialog.Value()->GetDesiredSize().y == height - 2 * (defaultPadding - 9) + 3 + 2);
}

} // namespace rocks::ui
