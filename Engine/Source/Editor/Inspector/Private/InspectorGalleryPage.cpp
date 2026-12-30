#include "InspectorGalleryPage.h"

#include "Editors/InspectorTextOptions.h"
#include "InspectorLog.h"

#include <Core/Diagnostics/Log.h>
#include <EditorFramework/Shell/PanelSelfCheckContext.h>
#include <Inspector/InspectorClassLayout.h>
#include <Inspector/InspectorSinglePropertyView.h>
#include <Inspector/InspectorValueEditors.h>
#include <Inspector/InspectorView.h>
#include <Localization/Loc.h>
#include <ToolElements/Controls/SearchableComboBox.h>
#include <ToolElements/PropertyGrid/PropertyGrid.h>
#include <UiCore/Brush.h>
#include <UiFramework/Controls/Button.h>
#include <UiFramework/Controls/ComboBox.h>
#include <UiFramework/Controls/TextComboBox.h>
#include <UiFramework/Layout/Frame.h>
#include <UiFramework/Layout/HorizontalStack.h>
#include <UiFramework/Layout/SizeBox.h>
#include <UiFramework/Layout/VerticalStack.h>
#include <UiFramework/Text/TextLabel.h>

namespace rocks::editor {

namespace {

// 보기 식별자다(격자 열 폭·펼침 저장 키 앞말 — 보기 기억은 두지 않는다).
constexpr StringView GalleryViewId = "InspectorGallery";
// 대상 고르기 선택지(고정 ID)와 표시 문구다.
constexpr usize GalleryChoiceCount = 2;
constexpr StringView GalleryChoiceIds[GalleryChoiceCount] = {"One", "Two"};
constexpr TextLiteral GalleryChoiceTexts[GalleryChoiceCount] = {
    Loc("Inspector.Gallery.OneObject", "One object"),
    Loc("Inspector.Gallery.TwoObjects", "Two objects")};
constexpr TextLiteral GalleryGlowNameText = Loc("Inspector.Gallery.GlowName", "Glow");
// 고르기 줄 여백·단일 속성 열 폭이다.
constexpr Vec4 GalleryChoicePadding{4.0f, 4.0f, 4.0f, 4.0f};
constexpr float GallerySingleColumnWidth = 320.0f;
constexpr float GallerySingleSpacing = 4.0f;
// self-test가 보는 행과 캡처 파일이다.
constexpr StringView GalleryCountRow = "InspectorGalleryComponent/Basic/count";
constexpr StringView GalleryLevelRow = "InspectorGalleryComponent/Basic/level";
constexpr StringView GalleryCaptureFileName = "GalleryInspector.ppm";
constexpr StringView GalleryCaptionRow = "InspectorGalleryComponent/Basic/caption";
constexpr StringView GalleryTextCaptureFileName = "GalleryInspectorText.ppm";
constexpr StringView GalleryTextMenuCaptureFileName = "GalleryInspectorTextMenu.ppm";
constexpr StringView GalleryTextCodesCaptureFileName = "GalleryInspectorTextCodes.ppm";

// 버튼 줄 캡처다(Docs/Design/ScriptRuntime/55-EI13.ko.md "EI13b3 상세"): 넓은 폭, 여러 줄로
// 넘어가는 좁은 폭, 실패 알림(알림은 주 창에 뜨므로 주 창을 찍는다).
constexpr StringView GalleryButtonRow = "InspectorGalleryComponent/Buttons/EditorButtons";
constexpr StringView GalleryBatchButtonRow =
    "InspectorGalleryComponent/Buttons/EditorButtons|Batch";
constexpr StringView GalleryFailButtonLabel = "Always Fail";
constexpr StringView GalleryButtonsCaptureFileName = "GalleryInspectorButtons.ppm";
constexpr StringView GalleryButtonsNarrowCaptureFileName = "GalleryInspectorButtonsNarrow.ppm";
constexpr StringView GalleryButtonsFailCaptureFileName = "GalleryInspectorButtonsFail.ppm";
constexpr float GalleryNarrowViewWidth = 260.0f;

// 아래 범주 캡처다(그 행으로 스크롤해 찍는다 — 창 높이에 Basic 아래가 들지 않는다).
struct GalleryScrollCapture {
    StringView row;
    StringView fileName;
};

constexpr GalleryScrollCapture GalleryScrollCaptures[] = {
    {.row = "InspectorGalleryComponent/Containers/scores",
     .fileName = "GalleryInspectorMiddle.ppm"},
    {.row = "InspectorGalleryComponent/Units/duration", .fileName = "GalleryInspectorEnd.ppm"},
};

// 단일 속성 줄 하나의 설정이다(필드 도구 이름·이름 자리·이름 덮어쓰기·되돌리기).
struct GallerySingleSpec {
    StringView field;
    InspectorPropertyNamePlacement placement;
    bool overrideName;
    bool showReset;
};

constexpr GallerySingleSpec GallerySingles[] = {
    {.field = "location",
     .placement = InspectorPropertyNamePlacement::Left,
     .overrideName = false,
     .showReset = true},
    {.field = "glow",
     .placement = InspectorPropertyNamePlacement::Left,
     .overrideName = true,
     .showReset = true},
    {.field = "speed",
     .placement = InspectorPropertyNamePlacement::Right,
     .overrideName = false,
     .showReset = false},
};

// element 아래(자신 포함) 처음 T 요소다(없으면 null — self-test가 Text 칸 단추·메뉴 콤보를 찾는다).
template <class T>
T* FindDescendant(ui::Element* element) noexcept {
    if (element == nullptr) {
        return nullptr;
    }

    if (auto* found = ui::ElementCast<T>(element)) {
        return found;
    }

    for (usize index = 0; index < element->ChildCount(); ++index) {
        if (T* found = FindDescendant<T>(element->ChildAt(index))) {
            return found;
        }
    }

    return nullptr;
}

// element 아래에서 글이 label인 버튼이다(없으면 null).
ui::Button* FindLabeledButton(ui::Element* element, StringView label) noexcept {
    if (element == nullptr) {
        return nullptr;
    }

    if (auto* button = ui::ElementCast<ui::Button>(element)) {
        const auto* text = FindDescendant<ui::TextLabel>(button);
        return text != nullptr && text->GetText() == label ? button : nullptr;
    }

    for (usize index = 0; index < element->ChildCount(); ++index) {
        if (ui::Button* found = FindLabeledButton(element->ChildAt(index), label)) {
            return found;
        }
    }

    return nullptr;
}

ui::Brush GalleryPageNoBrush() noexcept {
    ui::Brush none;
    none.mode = ui::BrushMode::None;
    return none;
}

} // namespace

InspectorGalleryPage::InspectorGalleryPage(Allocator& allocator, SharedPtr<ui::TextShaper> shaper,
                                           ui::Platform platform,
                                           const InspectorValueEditors& editors,
                                           const InspectorClassLayouts& layouts,
                                           InspectorPreferences& preferences) noexcept
    : Element(allocator), allocator_(allocator), shaper_(Move(shaper)), platform_(platform),
      editors_(editors), layouts_(layouts), preferences_(preferences), scene_(allocator) {
}

InspectorGalleryPage::~InspectorGalleryPage() noexcept {
    // 보기·단일 속성 보기의 문서 구독을 장면(문서)보다 먼저 푼다.
    if (view_) {
        (void)view_->SetTargets({});
    }

    for (const SharedPtr<InspectorSinglePropertyView>& single : singles_) {
        if (single) {
            (void)single->SetObject({});
        }
    }
}

Result<void> InspectorGalleryPage::Initialize() noexcept {
    if (initialized_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    if (auto started = scene_.Start(); !started) {
        Log::Error(LogInspector, "The Inspector gallery scene could not be built ({Error})",
                   ErrorCodeName(started.Error()));
        return started;
    }

    auto root = SharedPtr<ui::VerticalStack>::TryMake(allocator_, allocator_);
    auto body = SharedPtr<ui::HorizontalStack>::TryMake(allocator_, allocator_);
    auto column = SharedPtr<ui::VerticalStack>::TryMake(allocator_, allocator_);
    auto columnBox = SharedPtr<ui::SizeBox>::TryMake(allocator_, allocator_);
    auto choiceRow = SharedPtr<ui::Frame>::TryMake(allocator_, allocator_);
    auto choice = SharedPtr<ui::TextComboBox>::TryMake(allocator_, allocator_, shaper_);
    auto view = SharedPtr<InspectorView>::TryMake(allocator_, allocator_, shaper_, platform_);
    if (!root || !body || !column || !columnBox || !choiceRow || !choice || !view) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    InspectorGalleryPage* self = this;
    auto built = choice.Value()->Initialize(
        {.options = GalleryChoiceIds,
         .selected = 0,
         .onSelectionChanged = ui::TextComboBox::SelectionHandler::CreateLambda(
             [self](int32 index, StringView, ui::SelectionCause) noexcept {
                 if (index < 0) {
                     return;
                 }

                 if (auto shown = self->ShowObjects(static_cast<usize>(index) + 1); !shown) {
                     Log::Warning(
                         LogInspector,
                         "The Inspector gallery could not show {Count} object(s) ({Error})",
                         index + 1, ErrorCodeName(shown.Error()));
                 }
             }),
         .labelFor = ui::TextComboBox::LabelFactory::CreateLambda(
             [self](usize index) noexcept { return self->ChoiceLabel(index); })});
    if (built) {
        built = choiceRow.Value()->Construct({.content = choice.Value(),
                                              .brush = GalleryPageNoBrush(),
                                              .padding = GalleryChoicePadding});
    }

    if (built) {
        built = view.Value()->Initialize({.editors = &editors_,
                                          .viewId = GalleryViewId,
                                          .state = nullptr,
                                          .layouts = &layouts_,
                                          .preferences = &preferences_,
                                          .lockable = false,
                                          .notifications = notifications_});
    }

    view_ = view.Value();
    choice_ = choice.Value();
    columnBox_ = columnBox.Value();
    if (built) {
        built = column.Value()->SetSpacing(GallerySingleSpacing);
    }

    if (built) {
        built = BuildSingles(*column.Value());
    }

    if (built) {
        built = columnBox.Value()->SetWidthOverride(GallerySingleColumnWidth);
    }

    if (built) {
        built = columnBox.Value()->TryAddChild(column.Value());
    }

    if (built) {
        built = body.Value()->TryAddSlot(view.Value(), ui::Fill(1));
    }

    if (built) {
        built = body.Value()->TryAddSlot(columnBox.Value(), ui::Auto);
    }

    if (built) {
        built = root.Value()->TryAddSlot(choiceRow.Value(), ui::Auto);
    }

    if (built) {
        built = root.Value()->TryAddSlot(body.Value(), ui::Fill(1));
    }

    if (built) {
        built = TryAddChild(root.Value());
    }

    if (!built) {
        Log::Error(LogInspector, "The Inspector gallery page could not be built ({Error})",
                   ErrorCodeName(built.Error()));
        return built;
    }

    root_ = root.Value();
    initialized_ = true;
    return ShowObjects(1);
}

Result<void> InspectorGalleryPage::BuildSingles(ui::VerticalStack& column) noexcept {
    for (usize index = 0; index < SingleCount; ++index) {
        const GallerySingleSpec& spec = GallerySingles[index];
        auto single = SharedPtr<InspectorSinglePropertyView>::TryMake(allocator_, allocator_,
                                                                      shaper_, platform_);
        if (!single) {
            return Result<void>::Failure(single.Error());
        }

        Text name;
        if (spec.overrideName) {
            name = GalleryGlowNameText;
        }

        auto ready = single.Value()->Initialize({.editors = &editors_,
                                                 .preferences = &preferences_,
                                                 .name = Move(name),
                                                 .namePlacement = spec.placement,
                                                 .showReset = spec.showReset});
        if (ready) {
            ready = single.Value()->SetObject({.document = &scene_.Document(),
                                               .commands = &scene_.Commands(),
                                               .object = scene_.ComponentAt(0),
                                               .field = spec.field});
        }

        if (ready) {
            ready = column.TryAddSlot(single.Value(), ui::Auto);
        }

        if (!ready) {
            return ready;
        }

        singles_[index] = single.Value();
    }

    return Result<void>::Success();
}

Result<void> InspectorGalleryPage::ShowObjects(usize count) noexcept {
    if (!initialized_) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    if (count == 0 || count > InspectorGalleryScene::ObjectCount) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (count == shown_) {
        return Result<void>::Success();
    }

    ObjectHandle objects[InspectorGalleryScene::ObjectCount]{};
    for (usize index = 0; index < count; ++index) {
        objects[index] = scene_.ComponentAt(index);
    }

    if (auto set = view_->SetTargets({.document = &scene_.Document(),
                                      .commands = &scene_.Commands(),
                                      .objects = Span<const ObjectHandle>(objects, count)});
        !set) {
        return set;
    }

    shown_ = count;
    // 고르기를 맞춘다(고름 사건이 되돌아오면 보이는 수라 바로 끝난다).
    const int32 index = static_cast<int32>(count - 1);
    if (choice_->SelectedIndex() != index) {
        return choice_->Select(index);
    }

    return Result<void>::Success();
}

InspectorSinglePropertyView* InspectorGalleryPage::SingleAt(usize index) const noexcept {
    return index < SingleCount ? singles_[index].Get() : nullptr;
}

bool InspectorGalleryPage::CaptureButtons(const PanelSelfCheckContext& context) noexcept {
    bool passed = true;
    const auto expect = [&passed](bool condition, StringView what) noexcept {
        if (!condition) {
            Log::Error(LogInspector, "Shell self-test check failed: {Check}", what);
            passed = false;
        }

        return condition;
    };

    ui::PropertyGrid* grid = view_->Grid();
    const uint64 buttons = view_->FindField(GalleryButtonRow).Key();
    const uint64 batch = view_->FindField(GalleryBatchButtonRow).Key();
    if (!expect(grid != nullptr && buttons != 0 && batch != 0,
                "the Inspector gallery has the editor button rows")) {
        return false;
    }

    // 가리킨 줄은 강조 색이 버튼을 덮는다. 스크롤만 하고 강조를 지운 뒤 찍는다.
    const auto captureRow = [&context, grid](uint64 row, StringView fileName) noexcept {
        return grid->HighlightItem(row).IsOk() && context.capture.Execute(fileName) &&
               grid->HighlightItem(0).IsOk() && context.capture.Execute(fileName);
    };

    // Batch 묶음은 처음에 접혀 있다. 그 줄을 가리켜 펼친다.
    expect(captureRow(batch, GalleryButtonsCaptureFileName),
           "the Inspector gallery editor buttons are captured");
    const ui::Element* wideRow = grid->RowElement(batch);
    const float wideHeight = wideRow != nullptr ? wideRow->GetGeometry().size.y : 0.0f;

    // 옆 열을 넓혀 보기를 좁힌다. 묶음 버튼이 다음 줄로 넘어가 행이 높아진다.
    const float columnWidth = GetGeometry().size.x - GalleryNarrowViewWidth;
    if (expect(columnWidth > GallerySingleColumnWidth && columnBox_->SetWidthOverride(columnWidth),
               "the Inspector gallery view gets narrow")) {
        expect(captureRow(batch, GalleryButtonsNarrowCaptureFileName),
               "the Inspector gallery narrow editor buttons are captured");
        const ui::Element* narrowRow = grid->RowElement(batch);
        expect(wideHeight > 0.0f && narrowRow != nullptr &&
                   narrowRow->GetGeometry().size.y > wideHeight,
               "the Inspector gallery editor buttons wrap to more lines");
    }

    expect(columnBox_->SetWidthOverride(GallerySingleColumnWidth).IsOk(),
           "the Inspector gallery view gets wide again");

    // 넓은 폭으로 다시 그려 버튼 줄이 화면에 있게 한 뒤 누른다.
    expect(captureRow(buttons, GalleryButtonsCaptureFileName),
           "the Inspector gallery editor buttons are shown again");
    ui::Button* fail = FindLabeledButton(grid->RowElement(buttons), GalleryFailButtonLabel);
    if (expect(fail != nullptr, "the Inspector gallery shows the failing editor button") &&
        expect(fail->PerformAccessibleAction(ui::AccessibleAction::Invoke, {}),
               "the Inspector gallery presses the failing editor button") &&
        context.captureNotifications.IsBound()) {
        expect(context.captureNotifications.Execute(GalleryButtonsFailCaptureFileName),
               "the Inspector gallery editor button failure is captured");
    }

    return passed;
}

bool InspectorGalleryPage::SelfCheck(const PanelSelfCheckContext& context) noexcept {
    bool passed = true;
    const auto expect = [&passed](bool condition, StringView what) noexcept {
        if (!condition) {
            Log::Error(LogInspector, "Shell self-test check failed: {Check}", what);
            passed = false;
        }

        return condition;
    };
    if (!expect(initialized_, "the Inspector gallery page is built")) {
        return false;
    }

    view_->FlushPending();
    expect(view_->IsShowingGrid() && view_->FindField(GalleryCountRow).IsValid(),
           "the Inspector gallery shows the Basic rows");
    for (usize index = 0; index < SingleCount; ++index) {
        expect(singles_[index] && singles_[index]->HasValidProperty(),
               "the Inspector gallery single property rows are valid");
    }

    // 두 객체: 달리 둔 행은 Multiple Values, 같은 행은 한 값이다.
    expect(choice_->Select(1).IsOk() && shown_ == 2,
           "the Inspector gallery target choice shows two objects");
    view_->FlushPending();
    FieldValue value(allocator_);
    auto count = view_->FindField(GalleryCountRow).Read(value);
    expect(count.IsOk() && count.Value() == InspectorValueState::Multiple,
           "the Inspector gallery shows Multiple Values for the differing row");
    auto level = view_->FindField(GalleryLevelRow).Read(value);
    expect(level.IsOk() && level.Value() == InspectorValueState::Single,
           "the Inspector gallery shows one value for the shared row");
    if (context.capture.IsBound()) {
        // 캡처는 프레임을 그린다 — 행과 값 칸이 생긴다.
        if (expect(context.capture.Execute(GalleryCaptureFileName),
                   "the Inspector gallery page is captured")) {
            expect(view_->LiveCellCount() != 0, "the Inspector gallery draws value cells");
        }
    }

    expect(ShowObjects(1).IsOk() && choice_->SelectedIndex() == 0,
           "the Inspector gallery goes back to one object");
    // 한 객체로 아래 범주까지 내려 찍는다(종류별 값 칸 모양 — 행으로 스크롤하는 강조를 쓰고
    // 지운다).
    if (context.capture.IsBound()) {
        view_->FlushPending();
        for (const GalleryScrollCapture& shot : GalleryScrollCaptures) {
            const uint64 key = view_->FindField(shot.row).Key();
            const bool scrolled =
                key != 0 && view_->Grid() != nullptr && view_->Grid()->HighlightItem(key).IsOk();
            expect(scrolled, "the Inspector gallery scrolls to a lower category");
            if (scrolled) {
                expect(context.capture.Execute(shot.fileName),
                       "the Inspector gallery lower categories are captured");
            }
        }

        passed = CaptureButtons(context) && passed;

        // Text 칸 고급 메뉴를 열어 찍는다(Docs/Design/Localization 6.4절 LZ5c1 — 메뉴 모양은 화면
        // 확인). 그 행으로 다시 올라간다.
        const uint64 caption = view_->FindField(GalleryCaptionRow).Key();
        const bool shown = caption != 0 && view_->Grid() != nullptr &&
                           view_->Grid()->HighlightItem(caption).IsOk();
        expect(shown && context.capture.Execute(GalleryTextCaptureFileName),
               "the Inspector gallery scrolls back to the Text field");
        InspectorTextOptions* options =
            shown ? FindDescendant<InspectorTextOptions>(view_->Grid()->RowElement(caption))
                  : nullptr;
        if (expect(options != nullptr, "the Inspector gallery shows the Text field menu button") &&
            expect(options->Open().IsOk(), "the Inspector gallery opens the Text field menu")) {
            expect(context.capture.Execute(GalleryTextMenuCaptureFileName),
                   "the Inspector gallery Text field menu is captured");
            // 메뉴 안 Code Text 콤보(메뉴 위의 목록)도 연다.
            auto* codes = FindDescendant<ui::SearchableComboBox>(options->MenuContent());
            if (expect(codes != nullptr && codes->Combo() != nullptr &&
                           codes->Combo()->Open().IsOk(),
                       "the Inspector gallery opens the Code Text list")) {
                expect(context.capture.Execute(GalleryTextCodesCaptureFileName),
                       "the Inspector gallery Code Text list is captured");
                codes->Combo()->Close();
            }

            options->Close();
        }

        if (view_->Grid() != nullptr) {
            (void)view_->Grid()->HighlightItem(0);
        }
    }

    return passed;
}

Vec2 InspectorGalleryPage::ComputeDesiredSize(float) const noexcept {
    return root_ ? root_->GetDesiredSize() : Vec2{};
}

Result<void> InspectorGalleryPage::Arrange(const ui::Geometry& geometry) noexcept {
    SetGeometry(geometry);
    if (!root_) {
        return Result<void>::Success();
    }

    return root_->ArrangeIfNeeded(geometry.MakeChild(geometry.size, {1, 0, 0, 1, 0, 0}, {}, {}));
}

Text InspectorGalleryPage::ChoiceLabel(usize index) noexcept {
    if (index < GalleryChoiceCount) {
        return GalleryChoiceTexts[index];
    }

    return Text();
}

} // namespace rocks::editor
