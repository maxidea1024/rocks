#include "GallerySelfTest.h"

#include "ContentBrowser/BrowserAssetRow.h"
#include "ContentBrowser/BrowserDetails.h"
#include "ContentBrowser/BrowserFolderRow.h"
#include "ContentBrowser/BrowserView.h"
#include "DragDrop/GalleryDragOperation.h"
#include "GameUi/GameUiMoreRows.h"
#include "Outliner/OutlinerRow.h"
#include "Outliner/OutlinerView.h"
#include "OutputLog/OutputLogView.h"
#include "ProjectSettings/ProjectSettingsView.h"
#include "RichText/GalleryRichTextSamples.h"
#include "WebImages/WebImagesStateSelfTest.h"

#include <UiScreens/ScreenTabListWidget.generated.h>
#include <UiWidget/Controls/ProgressBarWidget.generated.h>
#include <UiWidget/Controls/SliderWidget.generated.h>
#include <UiWidget/Core/UserWidget.generated.h>
#include <UiWidget/Layout/SafeZoneWidget.generated.h>
#include <UiWidget/Layout/WidgetSwitcherWidget.generated.h>
#include <UiWidget/Lists/CarouselWidget.generated.h>
#include <UiWidget/Lists/DynamicEntryBoxWidget.generated.h>
#include <UiWidget/Lists/ListViewWidget.generated.h>
#include <UiWidget/Text/TextLabelWidget.generated.h>

#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <Core/ScopeExit.h>
#include <Localization/TextContext.h>
#include <Platform/Clock.h>
#include <Platform/Path.h>
#include <PlatformWindow/Clipboard.h>
#include <ToolElements/Colors/ColorPicker.h>
#include <ToolElements/Logs/OutputLog.h>
#include <ToolElements/Colors/ColorPickerButton.h>
#include <UiFramework/Colors/ColorBlock.h>
#include <ToolElements/Colors/ColorSpectrum.h>
#include <ToolElements/Controls/Breadcrumb.h>
#include <ToolElements/Controls/CheckBoxList.h>
#include <ToolElements/Dialogs/MessageDialog.h>
#include <ToolElements/Controls/InlineEditableText.h>
#include <ToolElements/Controls/ResetToDefaultButton.h>
#include <ToolElements/Controls/SearchableComboBox.h>
#include <ToolElements/Filtering/FilterBar.h>
#include <ToolElements/PropertyGrid/PropertyGrid.h>
#include <ToolElements/ToolBars/ToolBarButton.h>
#include <ToolElements/ToolBars/ToolBarComboButton.h>
#include <UiCore/LinkService.h>
#include <UiCore/ManualClock.h>
#include <UiCore/OsFileDragOperation.h>
#include <UiCore/Styles/CoreIcons.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Controls/Button.h>
#include <UiFramework/Controls/CheckBox.h>
#include <UiFramework/Controls/ComboBox.h>
#include <UiFramework/Controls/EditableText.h>
#include <UiFramework/Controls/EditableTextBox.h>
#include <UiFramework/Controls/Hyperlink.h>
#include <UiFramework/Controls/TextComboBox.h>
#include <UiFramework/Controls/SearchBox.h>
#include <UiFramework/Controls/SpinBox.h>
#include <UiFramework/Layout/ExpandableArea.h>
#include <UiFramework/Layout/HorizontalStack.h>
#include <UiFramework/Layout/Overlay.h>
#include <UiFramework/Layout/RolloutBox.h>
#include <UiFramework/Layout/Splitter.h>
#include <UiFramework/Lists/HeaderRow.h>
#include <UiFramework/Lists/ListView.h>
#include <UiFramework/Lists/TreeView.h>
#include <UiFramework/Menus/MenuPanel.h>
#include <UiFramework/Menus/MenuRow.h>
#include <UiFramework/Notifications/NotificationList.h>
#include <UiFramework/Popups/MenuAnchor.h>
#include <UiFramework/Scrolling/ScrollBar.h>
#include <UiFramework/Scrolling/ScrollView.h>

namespace rocks::ui::gallery {

namespace {

// self-test 창 크기다(갤러리 기본 창과 같다).
constexpr LogCategory LogGallerySelfTest{"UiDemo.SelfTest"};
// 열 경계를 맞춰 본 디테일 격자 행 수의 하한이다(깊이 1–4가 모두 든 수).
constexpr usize DetailsAlignedRowsMinimum = 20;
constexpr Vec2 Viewport{1280, 800};
// 탭 끌기 판정 거리(5)를 넘기는 중간 이동 거리다.
constexpr float DragStep = 12;
// 정수 스핀을 끄는 거리와 수식 "10+5*2"의 값이다(24.8절).
constexpr float SpinDragDistance = 40;
constexpr double SpinExpressionResult = 20;
constexpr StringView SpinExpression = "10+5*2";
// Content Browser 시험의 프레임 진행(초 — 미룬 이름 편집 타이머)과 메뉴 자리 허용 오차(px)다.
constexpr double BrowserFrameStepSeconds = 0.01;
constexpr float BrowserPositionTolerance = 0.5f;

enum Failure : int {
    LayoutFailed = 40,
    WidgetsNotForeground = 41,
    RowNotDisabled = 42,
    DisabledBrushMissing = 43,
    RowNotRestored = 44,
    HoverForegroundMissing = 45,
    TabSwitchFailed = 46,
    DockingMissing = 47,
    TabDragFailed = 48,
    FocusOutlineMissing = 49,
    FocusOutlineNotCleared = 50,
    ToolTipMissing = 51,
    TabHeaderMissing = 52,
    TabClickIgnored = 53,
    TextInputMissing = 54,
    ErrorPopupMissing = 55,
    TextScrollBarMissing = 56,
    TextBoxNotFocused = 57,
    TextBoxFocusMissing = 58,
    TextTypingFailed = 59,
    TextCommitFailed = 60,
    CheckSamplesMissing = 61,
    ToggleBackgroundMissing = 62,
    RadioGroupBroken = 63,
    NumericSamplesMissing = 64,
    SpinDragFailed = 65,
    SpinExpressionFailed = 66,
    ComboRowHoverMissing = 67,
    OutlinerHierarchyFailed = 190,
    OutlinerFilterFailed = 191,
    OutlinerVisibilityFailed = 192,
    OutlinerMenuFailed = 193,
    BrowserTabFailed = 194,
    BrowserSelectionFailed = 195,
    BrowserFilterFailed = 196,
    BrowserNavigationFailed = 197,
    BrowserCreateFailed = 198,
    BrowserImportFailed = 199,
    BrowserSearchFailed = 200,
    BrowserViewFailed = 201,
    BrowserContextActionFailed = 202,
    OutlinerRenameFailed = 204,
    BrowserSplitterFailed = 207,
    BrowserTileRenameFailed = 208,
    BrowserHeaderFailed = 210,
    BrowserContextPositionFailed = 212,
    BrowserFolderRowFailed = 215,
    RichTextBaselineFailed = 220,
    RichTextElementFailed = 221,
    RichTextIconFailed = 222,
    RichTextLinkHoverFailed = 223,
    RichTextLinkCallbackFailed = 224,
    RichTextLinkServiceFailed = 225,
    RichTextLinkFocusFailed = 226,
    RichTextSelectionDragFailed = 227,
    RichTextSelectionCopyFailed = 228,
    RichTextSelectionEscapeFailed = 229,
    MarkdownBlocksFailed = 230,
    MarkdownTableFailed = 231,
    MarkdownAnchorFailed = 232,
    MarkdownCodeBackgroundFailed = 233,
    MarkdownTaskFailed = 234,
    MarkdownScrollHeightFailed = 235,
    DragDetectFailed = 236,
    DragHighlightFailed = 237,
    DragDropResultFailed = 238,
    DragRejectFailed = 239,
    DragCancelFailed = 240,
    ThemeBarDragFailed = 241,
    ChartLineFailed = 242,
    ChartZoomFailed = 243,
    ChartPanFailed = 244,
    ChartLegendFailed = 245,
    FlameHoverFailed = 246,
    FlameMergeFailed = 247,
    // 248은 LinePixelsFailed(LineSelfTest.cpp), 249는
    // UiMaterialPixelsFailed(UiMaterialSelfTest.cpp)다. 250–257은 에디터 기본 부품(31.8절 — 255를
    // 넘는 번호는 종료 코드가 255로 잘리고 로그에 남는다).
    SegmentedFailed = 250,
    HyperlinkFailed = 251,
    ErrorTextFailed = 252,
    ActionButtonFailed = 253,
    ExpandableFailed = 254,
    ExpanderFailed = 255,
    SuggestionFailed = 256,
    EditableComboFailed = 257,
    // 258–262는 툴바(32.5절)다.
    ToolBarCommandFailed = 258,
    ToolBarToggleFailed = 259,
    ToolBarComboFailed = 260,
    ToolBarOverflowFailed = 261,
    ToolBarKeyboardFailed = 262,
    // 263–267은 회전·변환 입력·색 속성·명령 표(34.8절)다.
    RotatorInputFailed = 263,
    TransformInputFailed = 264,
    ColorPropertyFailed = 265,
    BindingTableFailed = 266,
    BindingConflictFailed = 267,
    // 268–272는 이름·값 격자(35.7절 — UW4d3d)다.
    PropertyGridLayoutFailed = 268,
    PropertyGridSearchFailed = 269,
    PropertyGridResetFailed = 270,
    PropertyGridAdvancedFailed = 271,
    PropertyGridArrayFailed = 272,
    // 273–285는 사용자 브랜치 병합분 검사다(Docs/Design/UiToolkit 16.8절 — 병합 검증에서 고유
    // 번호를 줌).
    BrowserViewSelectionFailed = 273,
    BrowserRowBackgroundFailed = 274,
    BrowserColumnResizeFailed = 275,
    BrowserScrollFailed = 276,
    BrowserDetailsFailed = 277,
    BrowserDetailsDockFailed = 278,
    ProjectSettingsFailed = 279,
    SpectrumEdgeFailed = 280,
    OutputLogFailed = 281,
    TabCloseFailed = 282,
    OutlinerHoverFailed = 283,
    BrowserOsDropFailed = 284,
    DropCandidateFailed = 285,
    WindowFlashFailed = 286,
    ListsFailed = 287,
    GameUiFailed = 288,
    GameUiMoreFailed = 289,
    FilteringFailed = 290,
    NotificationsFailed = 291,
    DialogsFailed = 292,
    UiMaterialRowsFailed = 293,
    WebImagesStateFailed = 295
};

// 끌기 문턱(5)을 넘는 이동과 넘지 않는 이동이다(self-test 236–241).
constexpr float DragDropStep = 10.0f;
constexpr float DragDropSmallStep = 3.0f;
// 테마 막대에서 옮길 자리다(맨 앞 견본을 넷째 자리로).
constexpr usize ThemeBarDragTarget = 3;

// 차트 시험 값이다(self-test 242–247): 휠·끌기 지점(그림 영역 로컬), 당김 프레임 간격(초)과 최대
// 프레임 수, 커서 고정 허용 오차(값 크기 비율), 시간 재기 단위.
constexpr Vec2 ChartWheelPoint{100, 50};
constexpr float ChartPanInset = 20;
constexpr float ChartPanY = 60;
constexpr double ChartFrameStepSeconds = 1.0 / 60.0;
constexpr int ChartPullFrames = 64;
constexpr double ChartCursorTolerance = 1e-9;
constexpr double MillisecondsPerNanosecond = 1e-6;

// 에디터 기본 부품 애니메이션 프레임 걸음(초 — self-test 252·254)이다.
constexpr double BasicsFrameStepSeconds = 1.0 / 60.0;

// 줄바꿈 없는 높이를 잴 때의 폭이다(self-test 235).
constexpr float MarkdownSelfTestUnboundedWidth = 1.0e6f;

// 선택 견본 복사를 받는 가짜 클립보드다(self-test는 OS 클립보드를 건드리지 않는다 — 함수 포인터라
// 캡처가 없다).
constexpr usize SelfTestClipboardBytes = 512;
char SelfTestClipboard[SelfTestClipboardBytes] = {};
usize SelfTestClipboardLength = 0;

Result<void> SelfTestWriteClipboard(StringView text) noexcept {
    if (text.ByteCount() > SelfTestClipboardBytes) {
        return Result<void>::Failure(ErrorCode::CapacityExceeded);
    }

    for (usize i = 0; i < text.ByteCount(); ++i) {
        SelfTestClipboard[i] = text.Data()[i];
    }

    SelfTestClipboardLength = text.ByteCount();
    return Result<void>::Success();
}

// 링크 견본이 연 URL을 기록하는 가짜 서비스다(self-test는 실제 브라우저를 띄우지 않는다).
class SelfTestLinkService final : public LinkService {
public:
    explicit SelfTestLinkService(Allocator& allocator) noexcept : last(allocator) {
    }

    Result<void> OpenLink(StringView url) noexcept override {
        ++calls;
        (void)last.TryAssign(url);
        return Result<void>::Success();
    }

    String last;
    uint32 calls = 0;
};

Optional<Vec2> Center(const Element* element) noexcept {
    if (!element) {
        return {};
    }

    auto bounds = element->GetGeometry().WindowBounds();
    if (!bounds) {
        return {};
    }

    return (bounds.Value().min + bounds.Value().max) * 0.5f;
}

bool Click(Application& app, Vec2 point) noexcept {
    auto down = app.RoutePointer({PointerEventType::Down, point});
    auto up = app.RoutePointer({PointerEventType::Up, point});
    return down && down.Value() && up && up.Value();
}

bool Drag(Application& app, Vec2 from, Vec2 to) noexcept {
    // 누름이 처리되지 않으면 끌기가 시작되지 않은 것이다.
    auto down = app.RoutePointer({PointerEventType::Down, from});
    if (!down || !down.Value()) {
        return false;
    }

    auto step = app.RoutePointer({PointerEventType::Move, from + Vec2{DragStep, DragStep}});
    auto move = app.RoutePointer({PointerEventType::Move, to});
    auto up = app.RoutePointer({PointerEventType::Up, to});
    return step && move && up && up.Value();
}

Button* FindButton(Element& root, usize& index) noexcept;

template <typename T>
T* FindActive(Element& root) noexcept {
    if (root.GetVisibility() == Visibility::Collapsed ||
        root.GetVisibility() == Visibility::Hidden) {
        return nullptr;
    }

    if (auto* match = ElementCast<T>(&root)) {
        return match;
    }

    for (const auto& child : root.ActiveChildren()) {
        if (auto* found = FindActive<T>(*child)) {
            return found;
        }
    }

    return nullptr;
}

TextLabel* FindLabel(Element& root, StringView text) noexcept {
    if (root.GetVisibility() == Visibility::Collapsed ||
        root.GetVisibility() == Visibility::Hidden) {
        return nullptr;
    }

    if (auto* label = ElementCast<TextLabel>(&root); label && label->GetText() == text) {
        return label;
    }

    for (const auto& child : root.ActiveChildren()) {
        if (auto* found = FindLabel(*child, text)) {
            return found;
        }
    }

    return nullptr;
}

template <typename T>
T* Ancestor(Element* node) noexcept {
    for (; node; node = node->Parent()) {
        if (auto* value = ElementCast<T>(node)) {
            return value;
        }
    }

    return nullptr;
}

bool ExerciseRename(Application& app, const Geometry& viewport, StringView existing,
                    StringView replacement, bool cancel = false) noexcept {
    auto run = [&](input::Key key) noexcept {
        auto handled = app.RouteKey(0, input::InputEvent::KeyDown(key));
        return handled && handled.Value() && app.UpdatePaintCache(viewport, 1);
    };
    if (!run(input::Key::F2)) {
        return false;
    }

    auto focus = app.GetFocus(0);
    auto* editor = ElementCast<EditableText>(focus.Get());
    if (!editor || editor->SelectedText() != existing) {
        return false;
    }

    for (char letter : replacement) {
        if (!app.RouteKey(0, input::InputEvent::Text(static_cast<uint8>(letter)))) {
            return false;
        }
    }

    return editor->GetText() == replacement && run(cancel ? input::Key::Escape : input::Key::Enter);
}

uint64 OutlinerKey(OutlinerView& view, StringView label) noexcept {
    for (const OutlinerItem& item : view.Model().Items()) {
        if (item.label.View() == label) {
            return item.id;
        }
    }

    return OutlinerNoItem;
}

// 행 이름 칸 가운데다(단추가 아닌 자리 — 누르면 목록이 고른다).
Optional<Vec2> OutlinerLabelPoint(const OutlinerView& view, uint64 key) noexcept {
    OutlinerRow* row = view.RowFor(key);
    return row ? Center(row->Label()) : Optional<Vec2>{};
}

bool PressOutlinerRow(Application& app, const OutlinerView& view, uint64 key,
                      const Geometry& viewport,
                      input::MouseButton button = input::MouseButton::Left) noexcept {
    const auto point = OutlinerLabelPoint(view, key);
    if (!point) {
        return false;
    }

    PointerEvent event{PointerEventType::Down, *point};
    event.button = button;
    // 배달 실패(Result 오류)는 확인 실패다 — 처리 여부는 호출한 쪽이 결과로 본다(26.14절).
    auto down = app.RoutePointer(event);
    event.type = PointerEventType::Up;
    auto up = app.RoutePointer(event);
    return down && up && static_cast<bool>(app.UpdatePaintCache(viewport, 1));
}

// 문맥 메뉴(26.11절): World·액터·폴더 항목, 메뉴 Collapse All·Expand All.
bool VerifyOutlinerMenus(Application& app, OutlinerView& view, const Geometry& viewport) noexcept {
    MenuAnchor& menu = *view.ContextMenu();
    const auto open = [&](uint64 key) noexcept -> Element* {
        if (!PressOutlinerRow(app, view, key, viewport, input::MouseButton::Right) ||
            !view.Tree()->IsSelected(key) || !menu.IsOpen()) {
            return nullptr;
        }

        return menu.MenuContent();
    };
    const auto close = [&]() noexcept {
        auto closed = app.RouteKey(0, input::InputEvent::KeyDown(input::Key::Escape));
        return closed && closed.Value() && app.UpdatePaintCache(viewport, 1) && !menu.IsOpen();
    };
    const auto choose = [&](Element& content, StringView entry) noexcept {
        const auto point = Center(FindLabel(content, entry));
        return point && Click(app, *point) && app.UpdatePaintCache(viewport, 1) && !menu.IsOpen();
    };

    const uint64 world = view.Model().WorldId();
    Element* worldMenu = open(world);
    if (!worldMenu || !FindLabel(*worldMenu, "Create Folder") ||
        !FindLabel(*worldMenu, "Collapse All") || FindLabel(*worldMenu, "Rename") || !close()) {
        return false;
    }

    Element* actorMenu = open(OutlinerKey(view, "SkyLight"));
    if (!actorMenu || !FindLabel(*actorMenu, "Rename") || !FindLabel(*actorMenu, "Delete") ||
        !FindLabel(*actorMenu, "Hide") || FindLabel(*actorMenu, "Create Sub Folder") || !close()) {
        return false;
    }

    Element* folderMenu = open(OutlinerKey(view, "Lighting"));
    if (!folderMenu || !FindLabel(*folderMenu, "Create Sub Folder") ||
        !choose(*folderMenu, "Collapse All") || view.Tree()->IsExpanded(world) ||
        view.Tree()->RowCount() != 1) {
        return false;
    }

    // 모두 접으면 World만 보인다 — World 메뉴로 다시 모두 펼친다.
    worldMenu = open(world);
    return worldMenu && choose(*worldMenu, "Expand All") &&
           view.Tree()->IsExpanded(OutlinerKey(view, "Lighting"));
}

bool HasRowBackground(const CacheRoot& cache, const Element& row, LinearColor color) noexcept {
    auto bounds = row.GetGeometry().WindowBounds();
    if (!bounds) {
        return false;
    }

    for (const PaintBox& box : cache.List().Boxes()) {
        auto painted = box.geometry.WindowBounds();
        if (painted && painted.Value().min == bounds.Value().min &&
            painted.Value().max == bounds.Value().max && box.color == color) {
            return true;
        }
    }

    return false;
}

int VerifyOutliner(Application& app, DockManager& area, OutlinerView* view,
                   const Geometry& viewport) noexcept {
    if (!view || !area.ActivateTab(GalleryWindow::OutlinerTab) ||
        !app.UpdatePaintCache(viewport, 1)) {
        return OutlinerHierarchyFailed;
    }

    TreeView& tree = *view->Tree();
    const uint64 world = view->Model().WorldId();
    const uint64 geometry = OutlinerKey(*view, "Geometry");
    const uint64 lighthouse = OutlinerKey(*view, "Lighthouse");
    const uint64 cube = OutlinerKey(*view, "Cube");
    // 처음은 모두 펼침·이름 순(폴더 먼저)이고 바닥 줄은 액터 수다(26.11절).
    if (tree.RowCount() < 3 || tree.ItemAtRow(0).key != world || tree.ItemAtRow(1).depth != 1 ||
        view->FooterText() != "11 actors" || !view->RowFor(lighthouse) || !view->RowFor(geometry)) {
        return OutlinerHierarchyFailed;
    }

    OutlinerRow* hoveredRow = view->RowFor(lighthouse);
    const Geometry& rowGeometry = hoveredRow->GetGeometry();
    const Vec2 hoverPoint =
        rowGeometry.render.Apply({rowGeometry.size.x - 10, rowGeometry.size.y * 0.5f});
    if (!app.RoutePointer({PointerEventType::Move, hoverPoint})) {
        return OutlinerHoverFailed;
    }

    auto hoverCache = app.UpdatePaintCache(viewport, 1);
    LinearColor hoverColor = app.Theme().Get(ThemeSlot::Hover);
    hoverColor.a *= GalleryHoveredRowOpacity;
    if (!hoverCache || !HasRowBackground(*hoverCache.Value(), *hoveredRow, hoverColor) ||
        !app.RoutePointer({PointerEventType::Move, {0, 0}})) {
        return OutlinerHoverFailed;
    }

    hoverCache = app.UpdatePaintCache(viewport, 1);
    if (!hoverCache || HasRowBackground(*hoverCache.Value(), *hoveredRow, hoverColor)) {
        return OutlinerHoverFailed;
    }

    // 보이기 눈 누름은 선택을 바꾸지 않고 숨긴다(26.10·26.11절).
    const bool selectedBefore = tree.IsSelected(lighthouse);
    auto eye = Center(view->RowFor(lighthouse)->EyeButton());
    if (!eye || !Click(app, *eye) || !app.UpdatePaintCache(viewport, 1) ||
        tree.IsSelected(lighthouse) != selectedBefore || !view->Model().IsHidden(lighthouse) ||
        !view->RowFor(lighthouse)) {
        return OutlinerVisibilityFailed;
    }

    // 펼침 화살표 누름은 접기만 하고 선택은 바꾸지 않는다.
    const bool folderSelectedBefore = tree.IsSelected(geometry);
    auto arrow = view->RowFor(geometry)->ExpanderPoint();
    if (!arrow || !Click(app, *arrow) || !app.UpdatePaintCache(viewport, 1) ||
        tree.IsExpanded(geometry) || tree.IsSelected(geometry) != folderSelectedBefore ||
        tree.FindIndex(lighthouse)) {
        return OutlinerHierarchyFailed;
    }

    // 폴더를 고르고 키: 오른쪽 = 펼침 → 첫 자식(이름 순 Cube), 왼쪽 = 부모 → 접기.
    const auto navigate = [&](input::Key key) noexcept {
        auto handled = app.RouteKey(0, input::InputEvent::KeyDown(key));
        return handled && handled.Value() && app.UpdatePaintCache(viewport, 1);
    };
    if (!PressOutlinerRow(app, *view, geometry, viewport) || !tree.IsSelected(geometry) ||
        !navigate(input::Key::Right) || !tree.IsExpanded(geometry) ||
        !navigate(input::Key::Right) || !tree.IsSelected(cube) || !navigate(input::Key::Left) ||
        !tree.IsSelected(geometry) || !navigate(input::Key::Left) || tree.IsExpanded(geometry)) {
        return OutlinerHierarchyFailed;
    }

    // 검색: "light"를 넣고 Enter(늦춘 바뀜을 바로 알린다) — 맞는 액터 넷(DirectionalLight·
    // SkyLight·PointLight·Lighthouse)과 조상만, 모두 펼친다.
    SearchBox& search = *view->Search();
    auto searchPoint = Center(search.Box());
    if (!searchPoint || !Click(app, *searchPoint)) {
        return OutlinerFilterFailed;
    }

    constexpr StringView query = "light";
    for (char letter : query) {
        if (!app.RouteKey(0, input::InputEvent::Text(static_cast<uint8>(letter)))) {
            return OutlinerFilterFailed;
        }
    }

    auto entered = app.RouteKey(0, input::InputEvent::KeyDown(input::Key::Enter));
    if (!entered || !entered.Value() || !app.UpdatePaintCache(viewport, 1) ||
        view->FooterText() != "Showing 4 of 11 actors" || !tree.IsExpanded(geometry) ||
        !tree.FindIndex(lighthouse) || tree.FindIndex(cube)) {
        return OutlinerFilterFailed;
    }

    // 지우기(X): 바로 알리고 검색 전 펼침(접힌 Geometry)으로 돌아간다.
    auto clear = Center(search.ClearButton());
    if (!clear || !Click(app, *clear) || !app.UpdatePaintCache(viewport, 1) ||
        !search.GetText().IsEmpty() || view->FooterText() != "11 actors" ||
        tree.IsExpanded(geometry) || tree.FindIndex(lighthouse)) {
        return OutlinerFilterFailed;
    }

    if (!VerifyOutlinerMenus(app, *view, viewport)) {
        return OutlinerMenuFailed;
    }

    // F2 이름 편집: 폴더 Gameplay → Spawn(폴더 먼저·이름 순으로 Lighting 뒤에 놓인다).
    const uint64 gameplay = OutlinerKey(*view, "Gameplay");
    const uint64 lighting = OutlinerKey(*view, "Lighting");
    if (!PressOutlinerRow(app, *view, gameplay, viewport) || !tree.IsSelected(gameplay) ||
        !ExerciseRename(app, viewport, "Gameplay", "Spawn") ||
        OutlinerKey(*view, "Spawn") != gameplay) {
        return OutlinerRenameFailed;
    }

    auto spawnIndex = tree.FindIndex(gameplay);
    auto lightingIndex = tree.FindIndex(lighting);
    if (!spawnIndex || !lightingIndex || spawnIndex.Value() < lightingIndex.Value()) {
        return OutlinerRenameFailed;
    }

    return 0;
}

uint64 BrowserKey(BrowserView& view, StringView name) noexcept {
    for (const BrowserItem& item : view.Model().Items()) {
        if (item.name.View() == name) {
            return item.id;
        }
    }

    return BrowserNoItem;
}

// 자산 보기 항목 이름 칸을 누른다(clicks 2면 두 번 누르기). 누름·놓음 결과는 목록이 정한다.
bool PressBrowserItem(Application& app, BrowserView& view, uint64 key, const Geometry& viewport,
                      uint8 clicks = 1,
                      input::MouseButton button = input::MouseButton::Left) noexcept {
    BrowserAssetRow* row = view.AssetRowFor(key);
    const auto point = row ? Center(row->Label()) : Optional<Vec2>{};
    if (!point) {
        return false;
    }

    PointerEvent event{PointerEventType::Down, *point};
    event.button = button;
    event.clickCount = clicks;
    // 배달 실패(Result 오류)는 확인 실패다 — 처리 여부는 호출한 쪽이 결과로 본다(26.14절).
    auto down = app.RoutePointer(event);
    event.type = PointerEventType::Up;
    auto up = app.RoutePointer(event);
    return down && up && static_cast<bool>(app.UpdatePaintCache(viewport, 1));
}

bool VerifyBrowserColumnResize(Application& app, HeaderRow& header, const Geometry& viewport,
                               usize resized, float delta) noexcept {
    const HeaderColumnLayout before[] = {header.ColumnLayout(BrowserNameColumn),
                                         header.ColumnLayout(BrowserTypeColumn),
                                         header.ColumnLayout(BrowserPathColumn)};
    const Geometry& geometry = header.GetGeometry();
    const Vec2 edge{before[resized].x + before[resized].width, geometry.size.y * 0.5f};
    if (!Drag(app, geometry.render.Apply(edge), geometry.render.Apply(edge + Vec2{delta, 0})) ||
        !app.UpdatePaintCache(viewport, 1)) {
        return false;
    }

    // 앞 열은 제자리에 있고, 뒤 열은 폭을 유지한 채 끈 거리만큼 이동해야 한다.
    for (usize i = 0; i < sizeof(before) / sizeof(before[0]); ++i) {
        const HeaderColumnLayout after = header.ColumnLayout(i);
        const float expectedX = before[i].x + (i > resized ? delta : 0);
        const float expectedWidth = before[i].width + (i == resized ? delta : 0);
        if (math::Abs(after.x - expectedX) > BrowserPositionTolerance ||
            math::Abs(after.width - expectedWidth) > BrowserPositionTolerance) {
            return false;
        }
    }

    return true;
}

bool VerifyBrowserColumnAutoFit(Application& app, HeaderRow& header, const Geometry& viewport,
                                usize column) noexcept {
    const auto doubleClickGrip = [&]() noexcept {
        const Geometry& geometry = header.GetGeometry();
        const HeaderColumnLayout cell = header.ColumnLayout(column);
        const Vec2 grip = geometry.render.Apply({cell.x + cell.width, geometry.size.y * 0.5f});
        if (!Click(app, grip)) {
            return false;
        }

        PointerEvent event{PointerEventType::Down, grip};
        event.clickCount = 2;
        auto down = app.RoutePointer(event);
        event.type = PointerEventType::Up;
        auto up = app.RoutePointer(event);
        return down && down.Value() && up && app.UpdatePaintCache(viewport, 1);
    };

    const float original = header.ColumnLayout(column).width;
    const ColumnSortMode sortMode = header.GetSortMode(column);
    if (!doubleClickGrip()) {
        return false;
    }

    // 넓은 열을 내용에 맞춰 줄인 뒤, 다시 수동으로 조절해도 같은 내용 폭으로 돌아와야 한다.
    const float fitted = header.ColumnLayout(column).width;
    const float drag = column == BrowserNameColumn ? -16.0f : 16.0f;
    return fitted < original && VerifyBrowserColumnResize(app, header, viewport, column, drag) &&
           doubleClickGrip() &&
           math::Abs(header.ColumnLayout(column).width - fitted) <= BrowserPositionTolerance &&
           header.GetSortMode(column) == sortMode;
}

bool BrowserCellTextFits(Element& root) noexcept {
    if (root.GetVisibility() == Visibility::Collapsed ||
        root.GetVisibility() == Visibility::Hidden) {
        return true;
    }

    if (auto* label = ElementCast<TextLabel>(&root)) {
        return label->GetDesiredSize().x <= label->GetGeometry().size.x + BrowserPositionTolerance;
    }

    for (const auto& child : root.ActiveChildren()) {
        if (!BrowserCellTextFits(*child)) {
            return false;
        }
    }

    return true;
}

int VerifyContentBrowser(Allocator& allocator, Application& app, DockManager& dock,
                         DockManager& browserDock, BrowserView* view, ManualClock& clock,
                         const Geometry& viewport) noexcept {
    const auto layout = [&]() noexcept {
        return static_cast<bool>(app.UpdatePaintCache(viewport, 1));
    };
    // 다음 프레임 시작(미룬 이름 편집 타이머)까지 진행한다.
    const auto nextFrame = [&]() noexcept {
        clock.Advance(BrowserFrameStepSeconds);
        app.BeginFrame();
        return layout();
    };
    if (!view || !dock.ActivateTab(GalleryWindow::ContentBrowserTab) || !layout()) {
        return BrowserTabFailed;
    }

    if (dock.IsOpen(GalleryWindow::DetailsTab) || !browserDock.IsOpen(GalleryWindow::DetailsTab)) {
        return BrowserTabFailed;
    }

    BrowserModel& model = view->Model();
    // 처음은 Content: 하위 폴더 넷, 경로 All › Content, 뒤로 없음(26.12절).
    if (view->CurrentFolder() != model.ContentId() || view->FooterText() != "6 items" ||
        view->Path()->CrumbCount() != 2 || view->BackButton()->IsEnabled() ||
        view->ViewMode() != BrowserViewMode::Tiles) {
        return BrowserTabFailed;
    }

    // 분할 막대 왼쪽 폴더 트리는 고른 폴더를 표시한다.
    TreeView& folders = *view->FolderTree();
    if (!folders.IsSelected(model.ContentId()) || folders.GetGeometry().size.x <= 0 ||
        folders.GetGeometry().size.x >= view->GetGeometry().size.x * 0.5f) {
        return BrowserSplitterFailed;
    }

    // 이동: 폴더 두 번 누르기 → 경로·바닥 줄, 뒤로·앞으로, 경로 조각.
    const uint64 starter = BrowserKey(*view, "StarterContent");
    const uint64 materials = BrowserKey(*view, "Materials");
    const uint64 audio = BrowserKey(*view, "Audio");
    if (!PressBrowserItem(app, *view, audio, viewport)) {
        return BrowserSelectionFailed;
    }

    BrowserAssetRow* audioRow = view->AssetRowFor(audio);
    auto selectionCache = app.UpdatePaintCache(viewport, 1);
    if (!audioRow || !selectionCache) {
        return BrowserSelectionFailed;
    }

    auto rowBounds = audioRow->GetGeometry().WindowBounds();
    bool selectedCard = false;
    if (rowBounds) {
        for (const PaintBox& box : selectionCache.Value()->List().Boxes()) {
            auto bounds = box.geometry.WindowBounds();
            if (bounds && box.color == app.Theme().Get(ThemeSlot::SelectInactive) &&
                bounds.Value().min == rowBounds.Value().min + Vec2{4, 4} &&
                bounds.Value().max == rowBounds.Value().max - Vec2{4, 4}) {
                selectedCard = true;
                break;
            }
        }
    }

    if (!selectedCard) {
        return BrowserSelectionFailed;
    }

    if (!PressBrowserItem(app, *view, starter, viewport) ||
        !PressBrowserItem(app, *view, starter, viewport, 2) || view->CurrentFolder() != starter ||
        view->Path()->CrumbCount() != 3 || view->FooterText() != "4 items" ||
        !PressBrowserItem(app, *view, materials, viewport) ||
        !PressBrowserItem(app, *view, materials, viewport, 2) ||
        view->CurrentFolder() != materials || view->FooterText() != "3 items" ||
        !folders.IsSelected(materials)) {
        return BrowserNavigationFailed;
    }

    auto backPoint = Center(view->BackButton());
    auto forwardPoint = Center(view->ForwardButton());
    if (!backPoint || !forwardPoint || !Click(app, *backPoint) || !layout() ||
        view->CurrentFolder() != starter || !Click(app, *forwardPoint) || !layout() ||
        view->CurrentFolder() != materials || view->ForwardButton()->IsEnabled()) {
        return BrowserNavigationFailed;
    }

    // 선택: 누르기 하나, Ctrl 누르기로 더하기(바닥 줄에 선택 수).
    const uint64 brick = BrowserKey(*view, "M_Brick");
    const uint64 marble = BrowserKey(*view, "M_Marble");
    auto controlDown = app.RouteKey(0, input::InputEvent::KeyDown(input::Key::LeftControl));
    const bool added = controlDown && PressBrowserItem(app, *view, brick, viewport) &&
                       PressBrowserItem(app, *view, marble, viewport);
    auto controlUp = app.RouteKey(0, input::InputEvent::KeyUp(input::Key::LeftControl));
    if (!added || !controlUp || view->FooterText() != "3 items (2 selected)") {
        return BrowserSelectionFailed;
    }

    // 문맥 메뉴: 자산 항목 메뉴는 누른 자리에 열린다.
    MenuAnchor& menu = *view->ContextMenu();
    BrowserAssetRow* brickRow = view->AssetRowFor(brick);
    const auto brickPoint = brickRow ? Center(brickRow->Label()) : Optional<Vec2>{};
    if (!brickPoint ||
        !PressBrowserItem(app, *view, brick, viewport, 1, input::MouseButton::Right) ||
        !menu.IsOpen() || !menu.MenuContent()) {
        return BrowserContextActionFailed;
    }

    const auto menuAt = menu.MenuPosition();
    if (!menuAt || math::Abs(menuAt->x - brickPoint->x) > BrowserPositionTolerance ||
        math::Abs(menuAt->y - brickPoint->y) > BrowserPositionTolerance) {
        return BrowserContextPositionFailed;
    }

    if (!FindLabel(*menu.MenuContent(), "Show in Folder View") ||
        !FindLabel(*menu.MenuContent(), "Copy Reference") ||
        !FindLabel(*menu.MenuContent(), "Copy File Path") ||
        FindLabel(*menu.MenuContent(), "New Folder")) {
        return BrowserContextActionFailed;
    }

    auto closed = app.RouteKey(0, input::InputEvent::KeyDown(input::Key::Escape));
    if (!closed || !closed.Value() || !layout() || menu.IsOpen()) {
        return BrowserContextActionFailed;
    }

    // 이름 편집(F2 — 하나만 골랐을 때): M_Brick → M_Stone.
    if (!PressBrowserItem(app, *view, marble, viewport) || !view->AssetView()->IsSelected(marble) ||
        view->AssetView()->SelectedKeys().Size() != 1 ||
        !ExerciseRename(app, viewport, "M_Marble", "M_Stone") ||
        BrowserKey(*view, "M_Stone") != marble) {
        return BrowserTileRenameFailed;
    }

    // Add > Material: 새 항목(저장 전)을 고르고 다음 프레임에 이름 편집이 열린다 — Esc로 둔다.
    auto addPoint = Center(view->AddButton());
    if (!addPoint || !Click(app, *addPoint) || !layout() || !view->AddButton()->IsOpen()) {
        return BrowserCreateFailed;
    }

    auto materialEntry = Center(FindLabel(*view->AddButton()->MenuContent(), "Material"));
    if (!materialEntry || !Click(app, *materialEntry) || !layout() || !nextFrame()) {
        return BrowserCreateFailed;
    }

    const uint64 created = BrowserKey(*view, "NewMaterial");
    const BrowserItem* createdItem = model.Find(static_cast<uint32>(created));
    BrowserAssetRow* createdRow = view->AssetRowFor(created);
    if (!createdItem || !createdItem->dirty || !view->AssetView()->IsSelected(created) ||
        !createdRow || !createdRow->Label()->IsInEditMode()) {
        return BrowserCreateFailed;
    }

    auto escaped = app.RouteKey(0, input::InputEvent::KeyDown(input::Key::Escape));
    if (!escaped || !layout() || createdRow->Label()->IsInEditMode()) {
        return BrowserCreateFailed;
    }

    // Import는 지금 폴더에 Texture를 더하고, Save All은 저장 전 표시를 지운다.
    auto importPoint = Center(view->ImportButton());
    if (!importPoint || !Click(app, *importPoint) || !layout() ||
        BrowserKey(*view, "NewTexture") == BrowserNoItem ||
        view->FooterText() != "5 items (1 selected)") {
        return BrowserImportFailed;
    }

    auto savePoint = Center(view->SaveAllButton());
    if (!savePoint || !Click(app, *savePoint) || !layout() || model.AnyDirty()) {
        return BrowserImportFailed;
    }

    // Delete 키는 고른 항목(가져온 Texture)을 지운다.
    auto deleted = app.RouteKey(0, input::InputEvent::KeyDown(input::Key::Delete));
    if (!deleted || !deleted.Value() || !layout() ||
        BrowserKey(*view, "NewTexture") != BrowserNoItem || view->FooterText() != "4 items") {
        return BrowserImportFailed;
    }

    // 검색: StarterContent 아래 모든 자산 중 "brick"(M_Brick·T_Brick), 폴더는 숨긴다.
    view->Navigate(static_cast<uint32>(starter), true);
    SearchBox& search = *view->Search();
    auto searchPoint = Center(search.Box());
    if (!layout() || !searchPoint || !Click(app, *searchPoint)) {
        return BrowserSearchFailed;
    }

    constexpr StringView query = "brick";
    for (char letter : query) {
        if (!app.RouteKey(0, input::InputEvent::Text(static_cast<uint8>(letter)))) {
            return BrowserSearchFailed;
        }
    }

    auto entered = app.RouteKey(0, input::InputEvent::KeyDown(input::Key::Enter));
    if (!entered || !layout() || view->FooterText() != "2 items") {
        return BrowserSearchFailed;
    }

    auto clear = Center(search.ClearButton());
    if (!clear || !Click(app, *clear) || !layout() || view->FooterText() != "4 items") {
        return BrowserSearchFailed;
    }

    // 필터: Material만(StarterContent 아래 넷 — M_Brick·M_Concrete·M_Stone·NewMaterial).
    const Optional<usize> materialBit = BrowserModel::FilterIndex(browser_types::Material);
    if (!materialBit) {
        return BrowserFilterFailed;
    }

    view->SetFilter(*materialBit, true);
    if (!layout() || view->FooterText() != "4 items") {
        return BrowserFilterFailed;
    }

    view->SetFilter(*materialBit, false);
    if (!layout() || view->FooterText() != "4 items") {
        return BrowserFilterFailed;
    }

    // 목록 보기: 열 머리(Name·Type·Path)와 Type 정렬, 타일로 돌아가면 Name 오름차순(D14).
    // 작은 창에서 모든 열 경계를 조작할 수 있도록 Details를 잠시 닫는다.
    if (!browserDock.CloseTab(GalleryWindow::DetailsTab) || !layout()) {
        return BrowserViewFailed;
    }

    // 뷰 전환은 선택을 바꾸지 않으며, 이전 뷰의 오래된 선택을 되살리지 않는다.
    if (view->Shown().Size() < 2) {
        return BrowserViewSelectionFailed;
    }

    const uint64 firstSelected = view->Shown()[0];
    const uint64 secondSelected = view->Shown()[1];
    view->AssetView()->ClearSelection();
    if (!PressBrowserItem(app, *view, firstSelected, viewport)) {
        return BrowserViewSelectionFailed;
    }

    view->SetViewMode(BrowserViewMode::List);
    if (!layout() || !view->AssetView()->IsSelected(firstSelected) ||
        view->AssetView()->SelectedKeys().Size() != 1) {
        return BrowserViewSelectionFailed;
    }

    auto shiftDown = app.RouteKey(0, input::InputEvent::KeyDown(input::Key::LeftShift));
    const bool rangeSelected = shiftDown && PressBrowserItem(app, *view, secondSelected, viewport);
    auto shiftUp = app.RouteKey(0, input::InputEvent::KeyUp(input::Key::LeftShift));
    if (!rangeSelected || !shiftUp || view->AssetView()->SelectedKeys().Size() != 2 ||
        !view->AssetView()->IsSelected(firstSelected) ||
        !view->AssetView()->IsSelected(secondSelected)) {
        return BrowserViewSelectionFailed;
    }

    view->SetViewMode(BrowserViewMode::Tiles);
    if (!view->AssetView()->IsSelected(firstSelected) ||
        !view->AssetView()->IsSelected(secondSelected) ||
        view->AssetView()->SelectedKeys().Size() != 2) {
        return BrowserViewSelectionFailed;
    }

    view->AssetView()->ClearSelection();
    view->SetViewMode(BrowserViewMode::List);
    if (!view->AssetView()->SelectedKeys().IsEmpty()) {
        return BrowserViewSelectionFailed;
    }

    HeaderRow& header = *view->Header();
    if (!layout() || view->AssetView()->RowCount() < 2) {
        return BrowserViewFailed;
    }

    ListView& list = *view->AssetView();
    Element& firstRow = *list.ChildAt(0);
    Element& secondRow = *list.ChildAt(1);
    LinearColor alternate = app.Theme().Get(ThemeSlot::Header);
    alternate.a *= GalleryAlternateRowOpacity;
    auto rowCache = app.UpdatePaintCache(viewport, 1);
    if (!rowCache || HasRowBackground(*rowCache.Value(), firstRow, alternate) ||
        !HasRowBackground(*rowCache.Value(), secondRow, alternate) ||
        !list.SetItemSelection(list.ItemAtRow(1).key, true) || !layout()) {
        return BrowserRowBackgroundFailed;
    }

    rowCache = app.UpdatePaintCache(viewport, 1);
    if (!rowCache ||
        !HasRowBackground(*rowCache.Value(), secondRow, app.Theme().Get(ThemeSlot::Select))) {
        return BrowserRowBackgroundFailed;
    }

    list.ClearSelection();
    if (!layout() || view->AssetView() == nullptr ||
        !header.ColumnLayout(BrowserPathColumn).visible ||
        !VerifyBrowserColumnResize(app, header, viewport, BrowserNameColumn, -32) ||
        !VerifyBrowserColumnResize(app, header, viewport, BrowserTypeColumn, 48) ||
        !VerifyBrowserColumnResize(app, header, viewport, BrowserPathColumn, -24) ||
        !VerifyBrowserColumnAutoFit(app, header, viewport, BrowserNameColumn) ||
        !VerifyBrowserColumnAutoFit(app, header, viewport, BrowserTypeColumn) ||
        !VerifyBrowserColumnAutoFit(app, header, viewport, BrowserPathColumn) ||
        !BrowserCellTextFits(*view->AssetView())) {
        return BrowserColumnResizeFailed;
    }

    header.RequestSort(BrowserTypeColumn);
    if (header.GetSortMode(BrowserTypeColumn) != ColumnSortMode::Ascending ||
        header.GetSortMode(BrowserNameColumn) != ColumnSortMode::None) {
        return BrowserViewFailed;
    }

    view->SetViewMode(BrowserViewMode::Tiles);
    if (!layout() || header.GetSortMode(BrowserNameColumn) != ColumnSortMode::Ascending ||
        header.GetSortMode(BrowserTypeColumn) != ColumnSortMode::None) {
        return BrowserViewFailed;
    }

    if (!browserDock.Dock(GalleryWindow::DetailsTab, GalleryWindow::BrowserAssetsTab,
                          DockSide::Right, 0.25f) ||
        !layout()) {
        return BrowserViewFailed;
    }

    // 경로 조각: Content로 간다.
    view->Path()->ClickCrumb(1);
    if (!layout() || view->CurrentFolder() != model.ContentId() ||
        !folders.IsSelected(model.ContentId())) {
        return BrowserFolderRowFailed;
    }

    view->Navigate(static_cast<uint32>(BrowserKey(*view, "Foliage")), true);
    if (!layout() || view->FooterText() != "48 items") {
        return BrowserNavigationFailed;
    }

    view->Navigate(static_cast<uint32>(BrowserKey(*view, "Props")), true);
    if (!layout() || view->FooterText() != "256 items") {
        return BrowserNavigationFailed;
    }

    view->Navigate(static_cast<uint32>(BrowserKey(*view, "Surfaces")), true);
    constexpr BrowserViewMode modes[] = {BrowserViewMode::Tiles, BrowserViewMode::List};
    for (BrowserViewMode mode : modes) {
        view->SetViewMode(mode);
        ListView* assets = view->AssetView();
        ScrollBar* bar = view->AssetScrollBar();
        if (!layout() || view->FooterText() != "2048 items" || !assets || !bar ||
            bar->GetVisibility() != Visibility::Visible || bar->ThumbSize() >= 1 ||
            !assets->SetScrollOffset(0) || !layout()) {
            return BrowserScrollFailed;
        }

        const Geometry& barGeometry = bar->GetGeometry();
        const Vec2 top = barGeometry.render.Apply({barGeometry.size.x * 0.5f, 5});
        const Vec2 bottom =
            barGeometry.render.Apply({barGeometry.size.x * 0.5f, barGeometry.size.y - 5});
        if (!Drag(app, top, bottom) || !layout() ||
            !assets->IsItemVisible(BrowserKey(*view, "T_WeatheredWood_Roughness_256")) ||
            assets->IsItemVisible(BrowserKey(*view, "M_Granite_001")) ||
            math::Abs(assets->MaxScrollOffset() - assets->ScrollOffset()) > 1.0 ||
            math::Abs(bar->Offset() + bar->ThumbSize() - 1.0f) > 0.001f) {
            return BrowserScrollFailed;
        }

        const Geometry& itemGeometry = assets->GetGeometry();
        const Vec2 itemPoint = itemGeometry.render.Apply({itemGeometry.size.x * 0.5f, 5});
        if (!app.RoutePointer(
                {.type = PointerEventType::Wheel, .position = itemPoint, .wheel = 1}) ||
            !layout() || assets->ScrollOffset() >= assets->MaxScrollOffset() ||
            bar->Offset() + bar->ThumbSize() >= 1.0f) {
            return BrowserScrollFailed;
        }
    }

    view->SetFilter(*materialBit, true);
    if (!layout() || view->FooterText() != "512 items") {
        return BrowserFilterFailed;
    }

    view->SetFilter(*materialBit, false);
    view->Navigate(static_cast<uint32>(BrowserKey(*view, "Showcase")), true);
    if (!layout() || view->Shown().Size() != browser_types::FilterableCount) {
        return BrowserNavigationFailed;
    }

    for (const BrowserAssetType* type : browser_types::Filterable) {
        const Optional<usize> bit = BrowserModel::FilterIndex(*type);
        if (!bit) {
            return BrowserFilterFailed;
        }

        view->SetFilter(*bit, true);
        if (!layout() || view->Shown().Size() != 1 || model.Find(view->Shown()[0])->type != type) {
            return BrowserFilterFailed;
        }

        view->SetFilter(*bit, false);
    }

    ListView* showcase = view->AssetView();
    const uint64 mesh = BrowserKey(*view, "SM_Column");
    const uint64 texture = BrowserKey(*view, "T_Stone_BaseColor");
    if (!layout() || !showcase->SetItemSelection(mesh, true) || !layout() ||
        !FindLabel(dock, "LOD Count") || !FindLabel(dock, "Material Slots")) {
        return BrowserDetailsFailed;
    }

    // Details는 이름·값 격자다(16.14절 — PGM): 배열 머리·원소, 펼침·더하기, 값 편집 유지, 검색,
    // 묶음 펼침, 색 선택기.
    BrowserDetails& details = *view->Details();
    PropertyGrid* detailGrid = details.Grid();
    const BrowserDetailsSource& detailSource = details.Source();
    const uint64 slots = detailSource.PropertyKey("Material Slots");
    if (!detailGrid || slots == 0 || !FindLabel(details, "2 Array elements") ||
        !detailGrid->IsItemVisible(detailSource.ElementKey("Material Slots", 0)) ||
        !detailGrid->IsItemVisible(detailSource.ElementKey("Material Slots", 1)) ||
        detailGrid->IsItemVisible(detailSource.ElementKey("Material Slots", 2))) {
        return BrowserDetailsFailed;
    }

    if (!detailGrid->SetExpanded(slots, false) || !layout() ||
        detailGrid->IsItemVisible(detailSource.ElementKey("Material Slots", 0)) ||
        !detailGrid->SetExpanded(slots, true) || !layout() ||
        !detailGrid->IsItemVisible(detailSource.ElementKey("Material Slots", 0))) {
        return BrowserDetailsFailed;
    }

    // 더하기는 원본에 원소를 더하고 새 원소를 보인다.
    Button* addSlot =
        detailGrid->HighlightItem(slots) && layout() ? detailGrid->ArrayAddButton(slots) : nullptr;
    const auto addElement = Center(addSlot);
    if (!addElement || !Click(app, *addElement) || !layout() ||
        !FindLabel(details, "3 Array elements") ||
        !detailGrid->IsItemVisible(detailSource.ElementKey("Material Slots", 2)) ||
        !detailGrid->HighlightItem(0)) {
        return BrowserDetailsFailed;
    }

    // 숫자(↑ 한 단계)·체크 상자(누름)를 사용자처럼 고치면 원본 값 글자가 바뀌고, 보기를 바꿔 다시
    // 찾은 행도 같은 값이다.
    const uint64 lodCount = detailSource.PropertyKey("LOD Count");
    const uint64 collision = detailSource.PropertyKey("Collision");
    const auto spinOf = [detailGrid](uint64 key) noexcept -> SpinBox* {
        Element* row = detailGrid->RowElement(key);
        return row ? FindActive<SpinBox>(*row) : nullptr;
    };
    const auto checkOf = [detailGrid](uint64 key) noexcept -> CheckBox* {
        Element* row = detailGrid->RowElement(key);
        return row ? FindActive<CheckBox>(*row) : nullptr;
    };
    SearchBox* detailSearch = detailGrid->Search();
    SpinBox* detailNumber = spinOf(lodCount);
    if (!detailSearch || !detailNumber || !app.SetFocus(0, *detailNumber) ||
        !app.RouteKey(0, input::InputEvent::KeyDown(input::Key::Up)) || !layout() ||
        detailSource.DisplayText("LOD Count") != "4") {
        return BrowserDetailsFailed;
    }

    CheckBox* detailCheck = checkOf(collision);
    const auto checkPoint = Center(detailCheck);
    if (!checkPoint || detailSource.DisplayText("Collision") != "True" ||
        !Click(app, *checkPoint) || !layout() || detailSource.DisplayText("Collision") != "False") {
        return BrowserDetailsFailed;
    }

    const auto editedKept = [&]() noexcept {
        SpinBox* number = spinOf(lodCount);
        CheckBox* check = checkOf(collision);
        return number && number->Value() == 4 && check &&
               check->GetState() == CheckState::Unchecked &&
               FindLabel(details, "3 Array elements") &&
               detailSource.DisplayText("LOD Count") == "4";
    };
    const BrowserViewMode originalMode = view->ViewMode();
    view->SetViewMode(originalMode == BrowserViewMode::Tiles ? BrowserViewMode::List
                                                             : BrowserViewMode::Tiles);
    if (!layout() || !view->AssetView()->IsSelected(mesh) || !editedKept()) {
        return BrowserDetailsFailed;
    }

    view->SetViewMode(originalMode);
    if (!layout() || !view->AssetView()->IsSelected(mesh) || !editedKept()) {
        return BrowserDetailsFailed;
    }

    const auto detailSearchPoint = Center(detailSearch->Box());
    if (!detailSearchPoint || !Click(app, *detailSearchPoint)) {
        return BrowserDetailsFailed;
    }

    for (char letter : StringView("LOD")) {
        if (!app.RouteKey(0, input::InputEvent::Text(static_cast<uint8>(letter)))) {
            return BrowserDetailsFailed;
        }
    }

    if (!app.RouteKey(0, input::InputEvent::KeyDown(input::Key::Enter)) || !layout() ||
        !FindLabel(details, "LOD Count") || FindLabel(details, "Material Slots")) {
        return BrowserDetailsFailed;
    }

    detailSearch->Clear(0);
    if (!layout() || !FindLabel(details, "Material Slots")) {
        return BrowserDetailsFailed;
    }

    showcase->ClearSelection();
    const uint64 character = BrowserKey(*view, "DA_Character");
    if (!showcase->SetItemSelection(character, true) || !layout()) {
        return BrowserDetailsFailed;
    }

    // 안 묶음 키는 자산을 고른 뒤 정해진다(범주·묶음 이름으로).
    const uint64 collisionSettings = detailSource.NestedGroupKey(0);
    const uint64 collisionResponses = detailSource.NestedGroupKey(1);
    if (!FindLabel(details, "Character Base") || !detailGrid->IsItemVisible(collisionSettings) ||
        !detailGrid->IsItemVisible(collisionResponses) ||
        !detailGrid->IsItemVisible(detailSource.PropertyKey("Possessed Pickups")) ||
        !detailGrid->IsExpanded(collisionSettings)) {
        return BrowserDetailsFailed;
    }

    if (!detailGrid->SetExpanded(collisionSettings, false) || !layout() ||
        detailGrid->IsItemVisible(collisionResponses) ||
        !detailGrid->SetExpanded(collisionSettings, true) || !layout() ||
        !detailGrid->IsItemVisible(collisionResponses)) {
        return BrowserDetailsFailed;
    }

    const auto searchColor = Center(detailSearch->Box());
    if (!searchColor || !Click(app, *searchColor)) {
        return BrowserDetailsFailed;
    }

    for (char letter : StringView("Display Color")) {
        if (!app.RouteKey(0, input::InputEvent::Text(static_cast<uint8>(letter)))) {
            return BrowserDetailsFailed;
        }
    }

    if (!app.RouteKey(0, input::InputEvent::KeyDown(input::Key::Enter)) || !layout()) {
        return BrowserDetailsFailed;
    }

    ColorPickerButton* color = FindActive<ColorPickerButton>(details);
    const auto colorPoint = Center(color);
    if (!colorPoint || !Click(app, *colorPoint) || !layout() || !color->IsOpen() ||
        !color->Picker()) {
        return BrowserDetailsFailed;
    }

    if (!app.RouteKey(0, input::InputEvent::KeyDown(input::Key::Escape)) || !layout()) {
        return BrowserDetailsFailed;
    }

    detailSearch->Clear(0);
    showcase->ClearSelection();
    if (!showcase->SetItemSelection(texture, true) || !layout() || !FindLabel(dock, "Dimensions") ||
        !FindLabel(dock, "Compression")) {
        return BrowserDetailsFailed;
    }

    if (!browserDock.CloseTab(GalleryWindow::DetailsTab) ||
        browserDock.IsOpen(GalleryWindow::DetailsTab) || !layout()) {
        return BrowserDetailsDockFailed;
    }

    MenuAnchor& settings = *view->SettingsButton();
    const auto settingsPoint = Center(&settings);
    if (!settingsPoint || !Click(app, *settingsPoint) || !layout() || !settings.IsOpen() ||
        !settings.MenuContent()) {
        return BrowserDetailsDockFailed;
    }

    const auto detailsMenuPoint = Center(FindLabel(*settings.MenuContent(), "Details"));
    if (!detailsMenuPoint || !Click(app, *detailsMenuPoint) || !layout() ||
        !browserDock.IsOpen(GalleryWindow::DetailsTab) || !FindLabel(dock, "Compression")) {
        return BrowserDetailsDockFailed;
    }

    const auto detailsHeader = Center(browserDock.TabHeader(GalleryWindow::DetailsTab));
    if (!detailsHeader || !Drag(app, *detailsHeader, {20, 40}) || !layout() ||
        !browserDock.IsOpen(GalleryWindow::DetailsTab) || dock.IsOpen(GalleryWindow::DetailsTab)) {
        return BrowserDetailsDockFailed;
    }

    const auto assetsHeader = Center(browserDock.TabHeader(GalleryWindow::BrowserAssetsTab));
    const auto currentDetailsHeader = Center(browserDock.TabHeader(GalleryWindow::DetailsTab));
    if (!assetsHeader || !currentDetailsHeader ||
        !Drag(app, *currentDetailsHeader, *assetsHeader) || !layout()) {
        Log::Error(
            LogGallerySelfTest,
            "Details tab drag did not complete. Assets header: {Assets}, details header: {Details}",
            assetsHeader.HasValue(), currentDetailsHeader.HasValue());
        return BrowserDetailsDockFailed;
    }

    const auto movedHeader = Center(browserDock.TabHeader(GalleryWindow::DetailsTab));
    if (!movedHeader || movedHeader->x >= detailsHeader->x ||
        !browserDock.Dock(GalleryWindow::DetailsTab, GalleryWindow::BrowserAssetsTab,
                          DockSide::Right, 0.18f) ||
        !layout()) {
        Log::Error(LogGallerySelfTest, "Details tab did not move into the assets stack");
        return BrowserDetailsDockFailed;
    }

    Array<uint8> savedLayout(allocator);
    if (!browserDock.SaveLayout(1, savedLayout) ||
        !browserDock.CloseTab(GalleryWindow::DetailsTab) ||
        !browserDock.RestoreLayout(1, savedLayout.View()) ||
        !browserDock.IsOpen(GalleryWindow::DetailsTab) || !layout()) {
        return BrowserDetailsDockFailed;
    }

    if (!dock.ActivateTab(GalleryWindow::WidgetsTab) || !layout() ||
        FindActive<BrowserDetails>(dock) || !dock.ActivateTab(GalleryWindow::ContentBrowserTab) ||
        !layout() || !FindActive<BrowserDetails>(dock)) {
        return BrowserDetailsDockFailed;
    }

    return 0;
}

// within 안에 초점 외곽선(투명 채움 + Primary 또는 흰 외곽선 둥근 상자)이 있는지 본다.
bool HasFocusOutline(const CacheRoot& cache, const Element& within,
                     const ThemeColors& theme) noexcept {
    auto bounds = within.GetGeometry().WindowBounds();
    if (!bounds) {
        return false;
    }

    for (const PaintBox& box : cache.List().Boxes()) {
        auto boxBounds = box.geometry.WindowBounds();
        // Primary 바탕 버튼은 흰 외곽선이다(FocusOutlineOnAccentStyle).
        const bool outlined = box.outlineColor == theme.Get(ThemeSlot::Primary) ||
                              box.outlineColor == theme.Get(ThemeSlot::White);
        if (box.roundedBox && box.color.a == 0 && outlined && boxBounds &&
            boxBounds.Value().min.x >= bounds.Value().min.x &&
            boxBounds.Value().max.x <= bounds.Value().max.x) {
            return true;
        }
    }

    return false;
}

// within 안에 텍스처 없는 흰 단색 상자가 있는지 본다(바탕 brush를 주지 않은 Frame이 그리는 기본
// 상자 — 툴바 여백 Frame 결함을 잡는다).
bool HasPlainWhiteBox(const CacheRoot& cache, const Element& within) noexcept {
    auto bounds = within.GetGeometry().WindowBounds();
    if (!bounds) {
        return false;
    }

    constexpr LinearColor White{1, 1, 1, 1};
    for (const PaintBox& box : cache.List().Boxes()) {
        auto boxBounds = box.geometry.WindowBounds();
        if (!boxBounds || box.kind != PaintBoxKind::Box || box.roundedBox ||
            !box.resource.IsNull() || !(box.color == White)) {
            continue;
        }

        const Vec2 middle = (boxBounds.Value().min + boxBounds.Value().max) * 0.5f;
        if (middle.x >= bounds.Value().min.x && middle.x <= bounds.Value().max.x &&
            middle.y >= bounds.Value().min.y && middle.y <= bounds.Value().max.y) {
            return true;
        }
    }

    return false;
}

// bounds 안에 color(알파까지 같은) 상자가 있는지 본다.
bool HasBox(const CacheRoot& cache, const Element& within, LinearColor color) noexcept {
    auto bounds = within.GetGeometry().WindowBounds();
    if (!bounds) {
        return false;
    }

    for (const PaintBox& box : cache.List().Boxes()) {
        auto boxBounds = box.geometry.WindowBounds();
        if (!boxBounds) {
            continue;
        }

        const Vec2 middle = (boxBounds.Value().min + boxBounds.Value().max) * 0.5f;
        const bool inside = middle.x >= bounds.Value().min.x && middle.x <= bounds.Value().max.x &&
                            middle.y >= bounds.Value().min.y && middle.y <= bounds.Value().max.y;
        if (inside && box.color == color) {
            return true;
        }
    }

    return false;
}

// root 아래 index번째(깊이 우선) 버튼이다(콤보 펼침 목록의 행 — 행은 Button 파생).
Button* FindButton(Element& root, usize& index) noexcept {
    for (usize i = 0; i < root.ChildCount(); ++i) {
        Element* child = root.ChildAt(i);
        if (!child) {
            continue;
        }

        if (auto* button = ElementCast<Button>(child)) {
            if (index == 0) {
                return button;
            }

            --index;
            continue;
        }

        if (Button* found = FindButton(*child, index)) {
            return found;
        }
    }

    return nullptr;
}

// target을 감싼 스크롤 영역을 target이 보이게 옮기고 다시 배치한다(행이 많아 창 아래로 밀린 견본을
// 누르기 전에).
bool Reveal(Application& app, const Element& target, const Geometry& viewport) noexcept {
    for (Element* node = target.Parent(); node; node = node->Parent()) {
        if (auto* scroll = ElementCast<ScrollView>(node)) {
            if (!scroll->ScrollIntoView(target, ScrollIntoViewAlignment::Nearest)) {
                return false;
            }

            break;
        }
    }

    return static_cast<bool>(app.UpdatePaintCache(viewport, 1));
}

// within 안에 outline 색 외곽선을 가진 둥근 상자가 있는지 본다(채움과 무관 — 편집 상자 초점 바탕).
bool HasOutline(const CacheRoot& cache, const Element& within, LinearColor outline) noexcept {
    auto bounds = within.GetGeometry().WindowBounds();
    if (!bounds) {
        return false;
    }

    for (const PaintBox& box : cache.List().Boxes()) {
        auto boxBounds = box.geometry.WindowBounds();
        if (box.roundedBox && box.outlineColor == outline && boxBounds &&
            boxBounds.Value().min.x >= bounds.Value().min.x &&
            boxBounds.Value().max.x <= bounds.Value().max.x &&
            boxBounds.Value().min.y >= bounds.Value().min.y &&
            boxBounds.Value().max.y <= bounds.Value().max.y) {
            return true;
        }
    }

    return false;
}

int VerifyMarkdown(Application& app, GalleryRichTextSamples& samples,
                   const Geometry& viewport) noexcept;

// 리치 텍스트 선택(27.13절 — 227–229): 첫 단어를 끌어 고르고, Ctrl+A·C가 전체(아이콘은 alt)를
// 가짜 클립보드에 쓰고, Esc가 선택을 지운다.
int VerifyRichTextSelection(Allocator& allocator, Application& app, GalleryRichTextSamples& samples,
                            const Geometry& viewport) noexcept {
    RichText* rich = samples.selectable.Get();
    if (!rich || !rich->IsSelectable() || !Reveal(app, *rich, viewport)) {
        return RichTextSelectionDragFailed;
    }

    // 227: 두 번 누름은 첫 단어("Select"), 끌기는 앞쪽 글자를 고른다(누르면 초점을 얻는다).
    if (!rich->Select(0, 0)) {
        return RichTextSelectionDragFailed;
    }

    const AffineTransform2D& toWindow = rich->GetGeometry().render;
    const Vec2 from = toWindow.Apply({1, 4});
    PointerEvent twice{PointerEventType::Down, from};
    twice.clickCount = 2;
    if (!app.RoutePointer(twice) || !app.RoutePointer({PointerEventType::Up, from})) {
        return RichTextSelectionDragFailed;
    }

    String word(allocator);
    if (!rich->SelectedText(word) || word.View() != "Select" || app.GetFocus(0).Get() != rich) {
        return RichTextSelectionDragFailed;
    }

    const Vec2 start = toWindow.Apply({0.5f, 4});
    if (!rich->Select(0, 0) || !app.RoutePointer({PointerEventType::Down, start}) ||
        !app.RoutePointer({PointerEventType::Move, toWindow.Apply({60, 4})}) ||
        !app.RoutePointer({PointerEventType::Up, toWindow.Apply({60, 4})})) {
        return RichTextSelectionDragFailed;
    }

    String dragged(allocator);
    if (!rich->SelectedText(dragged) || dragged.IsEmpty() ||
        !StringView("Select and copy this")
             .StartsWith(dragged.View(), StringComparison::CaseSensitive)) {
        return RichTextSelectionDragFailed;
    }

    // 228: Ctrl+A·C(가짜 클립보드 — 끝나면 원래 서비스로 되돌린다).
    const Platform original{.readClipboardText = &platform::ReadClipboardText,
                            .writeClipboardText = &platform::WriteClipboardText};
    rich->SetPlatform({.writeClipboardText = &SelfTestWriteClipboard});
    ROCKS_ON_SCOPE_EXIT {
        rich->SetPlatform(original);
    };
    SelfTestClipboardLength = 0;
    KeyChord command;
    command.control = true;
    String all(allocator);
    if (!rich->SendKey(0, input::InputEvent::KeyDown(input::Key::A), command).IsHandled() ||
        !rich->SendKey(0, input::InputEvent::KeyDown(input::Key::C), command).IsHandled() ||
        !rich->SelectedText(all) || !all.View().Contains("(info)") ||
        StringView(SelfTestClipboard, SelfTestClipboardLength) != all.View()) {
        return RichTextSelectionCopyFailed;
    }

    // 229: Esc가 선택을 지운다.
    if (!rich->SendKey(0, input::InputEvent::KeyDown(input::Key::Escape)).IsHandled()) {
        return RichTextSelectionEscapeFailed;
    }

    usize begin = 0;
    usize end = 0;
    rich->GetSelection(begin, end);
    if (begin != end) {
        return RichTextSelectionEscapeFailed;
    }

    return VerifyMarkdown(app, samples, viewport);
}

// 마크다운 견본(28.8절 — 230–235): 블록 종류, 표 열 정렬·머리 줄, "#조각" 링크 스크롤, 코드 바탕
// 상자, 작업 목록 체크 상자 자리, ScrollView 안 줄바꿈 높이.
int VerifyMarkdown(Application& app, GalleryRichTextSamples& samples,
                   const Geometry& viewport) noexcept {
    MarkdownView* view = samples.markdown.Get();
    ScrollView* scroll = samples.markdownScroll.Get();
    if (!view || !view->Document() || !scroll || !Reveal(app, *scroll, viewport) ||
        !app.UpdatePaintCache(viewport, 1)) {
        return MarkdownBlocksFailed;
    }

    // 230: 견본의 블록 종류가 모두 있다.
    const MarkdownBlockKind kinds[] = {
        MarkdownBlockKind::Heading,      MarkdownBlockKind::Paragraph, MarkdownBlockKind::List,
        MarkdownBlockKind::CodeBlock,    MarkdownBlockKind::Quote,     MarkdownBlockKind::Table,
        MarkdownBlockKind::ThematicBreak};
    for (const MarkdownBlockKind kind : kinds) {
        bool found = false;
        for (usize i = 0; i < view->BlockCount(); ++i) {
            found = found || view->BlockKind(i) == kind;
        }

        if (!found) {
            return MarkdownBlocksFailed;
        }
    }

    // 231: 머리 줄 셀 정렬이 왼쪽·가운데·오른쪽이다.
    const MarkdownAlignment alignments[] = {MarkdownAlignment::Left, MarkdownAlignment::Center,
                                            MarkdownAlignment::Right};
    usize header = 0;
    for (const MarkdownBlock& block : view->Document()->Blocks()) {
        if (block.kind == MarkdownBlockKind::TableCell && block.header) {
            if (header >= 3 || block.alignment != alignments[header]) {
                return MarkdownTableFailed;
            }

            ++header;
        }
    }

    if (header != 3) {
        return MarkdownTableFailed;
    }

    // 233: 코드 블록 바탕(Input 슬롯) 상자가 그려졌다(위로 맞춘 상태).
    auto cache = app.UpdatePaintCache(viewport, 1);
    if (!cache || !HasBox(*cache.Value(), *scroll, app.Theme().Get(ThemeSlot::Input))) {
        return MarkdownCodeBackgroundFailed;
    }

    // 234: 작업 항목 둘은 체크 상자 크기의 표지 자리다.
    usize tasks = 0;
    for (usize i = 0; i < view->BlockCount(); ++i) {
        if (view->BlockKind(i) == MarkdownBlockKind::ListItem &&
            view->Document()->Blocks()[i].task) {
            const Optional<Box2<float>> box = view->MarkerBounds(i);
            if (!box || box->max.x - box->min.x != view->Style().taskBoxSize) {
                return MarkdownTaskFailed;
            }

            ++tasks;
        }
    }

    if (tasks != 2) {
        return MarkdownTaskFailed;
    }

    // 235: 원하는 높이가 배치 폭의 줄바꿈 높이이고(줄바꿈 없는 높이보다 크다), 그것이 스크롤 범위를
    // 만든다(28.3절 — ScrollView는 GetDesiredSize만 본다).
    const float wrapped = view->MeasureForWidth(view->GetGeometry().size.x).y;
    const float unwrapped = view->MeasureForWidth(MarkdownSelfTestUnboundedWidth).y;
    if (scroll->GetMaxScrollOffset() <= 0 || view->ComputeDesiredSize(1).y != wrapped ||
        wrapped <= unwrapped) {
        Log::Error(LogGallerySelfTest,
                   "Markdown scroll height check failed: max offset {Offset}, desired {Desired}, "
                   "wrapped {Wrapped} at width {Width}, unwrapped {Unwrapped}",
                   scroll->GetMaxScrollOffset(), view->ComputeDesiredSize(1).y, wrapped,
                   view->GetGeometry().size.x, unwrapped);
        return MarkdownScrollHeightFailed;
    }

    // 232: "#table" 링크가 표 제목으로 스크롤한다.
    if (!scroll->SetScrollOffset(0) || !app.UpdatePaintCache(viewport, 1)) {
        return MarkdownAnchorFailed;
    }

    bool clicked = false;
    for (usize i = 0; i < view->BlockCount() && !clicked; ++i) {
        const SharedPtr<RichText> text = view->BlockElement(i);
        for (usize link = 0; text && link < text->LinkCount() && !clicked; ++link) {
            if (text->Link(link).Href() == "#table") {
                clicked = static_cast<bool>(text->ActivateLink(link));
            }
        }
    }

    if (!clicked || scroll->GetScrollOffset() <= 0) {
        return MarkdownAnchorFailed;
    }

    return 0;
}

// 링크 견본의 index번 링크 첫 조각 가운데(창 좌표)다.
Optional<Vec2> LinkPoint(const RichText& rich, usize index) noexcept {
    const Optional<Box2<float>> bounds = rich.LinkBounds(index);
    if (!bounds) {
        return {};
    }

    return rich.GetGeometry().render.Apply((bounds->min + bounds->max) * 0.5f);
}

// 레이블 장식 중 실선 밑줄 수다(링크 hover·초점 표시).
usize SolidUnderlines(const RichText& rich) noexcept {
    usize count = 0;
    for (const LabelDecoration& decoration : rich.Label()->Decorations()) {
        count += decoration.underline == LabelUnderline::Solid ? 1 : 0;
    }

    return count;
}

// 리치 텍스트 링크(27.13절 — 223–226): hover면 커서 Hand·실선 밑줄, id 링크는 콜백(누른 횟수),
// href 링크는 LinkService(가짜 — 브라우저를 띄우지 않는다), Tab이 첫 링크 초점 자식으로 간다.
int VerifyRichTextLinks(Allocator& allocator, Application& app, GalleryRichTextSamples& samples,
                        const Geometry& viewport) noexcept {
    if (!samples.links || samples.links->LinkCount() != 2 ||
        !Reveal(app, *samples.links, viewport)) {
        return RichTextLinkHoverFailed;
    }

    auto made = SharedPtr<SelfTestLinkService>::TryMake(allocator, allocator);
    if (!made || !app.SetLinkService(made.Value())) {
        return RichTextLinkServiceFailed;
    }

    const SharedPtr<SelfTestLinkService> service = made.Value();
    ROCKS_ON_SCOPE_EXIT {
        (void)app.SetLinkService({});
    };
    const Optional<Vec2> href = LinkPoint(*samples.links, 0);
    if (!href || !app.RoutePointer({PointerEventType::Move, *href}) ||
        samples.links->HoveredLink() != 0 ||
        app.QueryMouseCursor(*href, 0) != input::MouseCursor::Hand ||
        SolidUnderlines(*samples.links) == 0) {
        return RichTextLinkHoverFailed;
    }

    // 링크 밖으로 나가면 점선으로 돌아온다.
    const Vec2 outside =
        samples.links->GetGeometry().render.Apply({samples.links->GetGeometry().size.x + 1, 1});
    if (!app.RoutePointer({PointerEventType::Move, outside}) ||
        SolidUnderlines(*samples.links) != 0) {
        return RichTextLinkHoverFailed;
    }

    // 224: id 링크는 콜백이 처리한다(서비스로 가지 않는다).
    const Optional<Vec2> counter = LinkPoint(*samples.links, 1);
    const uint32 before = samples.linkClicks;
    if (!counter || !Click(app, *counter) || samples.linkClicks != before + 1 ||
        service->calls != 0) {
        return RichTextLinkCallbackFailed;
    }

    // 225: href 링크는 LinkService로 연다(콜백 안 SetText로 링크가 새로 만들어졌다 — 다시 잰다).
    if (!app.UpdatePaintCache(viewport, 1)) {
        return RichTextLinkServiceFailed;
    }

    const Optional<Vec2> again = LinkPoint(*samples.links, 0);
    if (!again || !Click(app, *again) || service->calls != 1 ||
        service->last.View() != samples.links->Link(0).Href()) {
        return RichTextLinkServiceFailed;
    }

    // 226: 견본 안 Tab은 첫 링크 초점 자식으로 간다(외곽선이 켜진다).
    auto moved = app.MoveFocusWithin(0, samples.links, true, false, FocusCause::Navigation);
    const SharedPtr<Element> target = samples.links->LinkTarget(0);
    if (!moved || !moved.Value() || app.GetFocus(0) != target || !target->IsFocusOutlineVisible() ||
        SolidUnderlines(*samples.links) == 0) {
        return RichTextLinkFocusFailed;
    }

    return VerifyRichTextSelection(allocator, app, samples, viewport);
}

// 리치 텍스트(Docs/Design/UiToolkit 27.13절): 한 줄의 크기가 다른 글자는 같은 기준선(배치 데이터 —
// 줄 기준선 − 클러스터 ascent + ascent), 인라인 버튼은 자식으로 누름을 받고, 아이콘은 글자 사이
// 자리에 놓인다.
// 끌어 놓기 견본(29.6절 — 236–241): 문턱 전 놓기는 클릭, 놓을 곳 강조·장식 아이콘, 놓기 결과(이동·
// Ctrl 복사), 받지 않는 곳(거부 → NotHandled), Escape 취소(장식 떼기), 테마 막대 끌어 옮기기·취소.
int VerifyDragDrop(Application& app, DockManager& area, const DragDropPage& page,
                   const Geometry& viewport) noexcept {
    DragDropSample* sample = page.sample.Get();
    if (!sample || !sample->chips[2] || !sample->colorZone || !sample->anyZone || !sample->list ||
        !page.themeBar || !page.themes || !area.ActivateTab(GalleryWindow::DragDropTab) ||
        !app.UpdatePaintCache(viewport, 1) || !Reveal(app, *sample->list, viewport)) {
        return DragDetectFailed;
    }

    if (!app.RegisterDragCandidate(sample->colorZone) ||
        !app.RegisterDragCandidate(sample->anyZone)) {
        return DragDetectFailed;
    }

    const auto pointer = [&app](PointerEventType type, Vec2 at) noexcept {
        return static_cast<bool>(app.RoutePointer({type, at}));
    };
    const auto paint = [&app, &viewport]() noexcept {
        return static_cast<bool>(app.UpdatePaintCache(viewport, 1));
    };

    // 236: 문턱 전에 놓으면 끌기가 아니라 클릭이다.
    DragChip& red = *sample->chips[0];
    const Optional<Vec2> redAt = Center(&red);
    const Vec2 small{DragDropSmallStep, 0};
    if (!redAt || !pointer(PointerEventType::Down, *redAt) ||
        !pointer(PointerEventType::Move, *redAt + small) || app.IsDragging(0) ||
        !pointer(PointerEventType::Up, *redAt + small) ||
        !sample->status->Text().StartsWith("Clicked Red", StringComparison::CaseSensitive)) {
        return DragDetectFailed;
    }

    // 237: 받는 곳 위에서는 테두리가 받음이고 장식 아이콘이 확인이다.
    const Vec2 step{DragDropStep, 0};
    const Optional<Vec2> colorAt = Center(sample->colorZone.Get());
    const Optional<Vec2> anyAt = Center(sample->anyZone.Get());
    if (!colorAt || !anyAt || !pointer(PointerEventType::Down, *redAt) ||
        !pointer(PointerEventType::Move, *redAt + step) || !app.IsDragging(0) ||
        !sample->colorZone->IsDragCandidate() || !sample->anyZone->IsDragCandidate() || !paint() ||
        !pointer(PointerEventType::Move, *colorAt)) {
        return DragHighlightFailed;
    }

    const auto* operation = DragOperationCast<GalleryDragOperation>(app.ActiveDrag(0));
    const Optional<bool> verdict = sample->colorZone->Verdict();
    const Optional<VectorImageKey> icon = operation && operation->Decorator()
                                              ? operation->Decorator()->GetIcon()
                                              : Optional<VectorImageKey>{};
    if (!verdict || !verdict.Value() || !icon || !(icon.Value() == icons::MenuCheck)) {
        return DragHighlightFailed;
    }

    // 238: 놓으면 받은 곳에 이름이 들고 칩이 빠진다(이동). Ctrl이면 칩이 남는다(복사).
    if (!pointer(PointerEventType::Up, *colorAt) || app.IsDragging(0) ||
        sample->colorZone->DropCount() != 1 || sample->colorZone->IsDragCandidate() ||
        sample->anyZone->IsDragCandidate() || red.GetVisibility() != Visibility::Collapsed) {
        return DragDropResultFailed;
    }

    DragChip& green = *sample->chips[1];
    const Optional<Vec2> greenAt = Center(&green);
    if (!greenAt || !app.RouteKey(0, input::InputEvent::KeyDown(input::Key::LeftControl)) ||
        !pointer(PointerEventType::Down, *greenAt) ||
        !pointer(PointerEventType::Move, *greenAt + step) || !paint() ||
        !pointer(PointerEventType::Move, *anyAt) || !pointer(PointerEventType::Up, *anyAt) ||
        !app.RouteKey(0, input::InputEvent::KeyUp(input::Key::LeftControl)) ||
        sample->anyZone->DropCount() != 1 || green.GetVisibility() != Visibility::Visible ||
        !sample->status->Text().EndsWith("(copy)", StringComparison::CaseSensitive)) {
        return DragDropResultFailed;
    }

    // 239: 행은 "Colors only"가 거부하고, 놓으면 아무도 받지 않는다(NotHandled).
    ReorderList& list = *sample->list;
    const Vec2 rowAt = list.RowCenter(0);
    if (!pointer(PointerEventType::Down, rowAt) || !pointer(PointerEventType::Move, rowAt + step) ||
        !app.IsDragging(0) || !paint() || !pointer(PointerEventType::Move, *colorAt)) {
        return DragRejectFailed;
    }

    const Optional<bool> rejected = sample->colorZone->Verdict();
    if (!rejected || rejected.Value() || !pointer(PointerEventType::Up, *colorAt) ||
        app.IsDragging(0) || sample->colorZone->DropCount() != 1 || list.RowCount() != 5 ||
        list.RowName(0) != "Alpha" ||
        !sample->status->Text().StartsWith("Not handled: Alpha", StringComparison::CaseSensitive)) {
        return DragRejectFailed;
    }

    // 240: Escape는 끌기를 취소하고(키 소비) 장식 층을 뗀다.
    DragChip& blue = *sample->chips[2];
    const Optional<Vec2> blueAt = Center(&blue);
    const SharedPtr<Element> root = app.GetRoot();
    const usize layers = root ? root->ChildCount() : 0;
    if (!blueAt || !pointer(PointerEventType::Down, *blueAt) ||
        !pointer(PointerEventType::Move, *blueAt + step) || !app.IsDragging(0) || !root ||
        root->ChildCount() != layers + 1) {
        return DragCancelFailed;
    }

    auto escaped = app.RouteKey(0, input::InputEvent::KeyDown(input::Key::Escape));
    if (!escaped || !escaped.Value() || app.IsDragging(0) || root->ChildCount() != layers ||
        blue.GetVisibility() != Visibility::Visible ||
        !sample->status->Text().StartsWith("Cancelled Blue", StringComparison::CaseSensitive)) {
        return DragCancelFailed;
    }

    // 241: 테마 막대 — 맨 앞 견본을 넷째 자리로 옮기고, 취소는 그대로 둔다.
    ColorThemeBar& bar = *page.themeBar;
    const Optional<usize> theme = page.themes->CurrentTheme();
    if (!theme || !Reveal(app, bar, viewport) || bar.SwatchCount() <= ThemeBarDragTarget) {
        return ThemeBarDragFailed;
    }

    const auto swatchAt = [&bar](usize index) noexcept {
        const Box2<float> bounds = bar.SwatchBounds(index);
        return bar.GetGeometry().render.Apply((bounds.min + bounds.max) * 0.5f);
    };
    const auto& colors = page.themes->Theme(theme.Value()).colors;
    const usize count = colors.Size();
    const float firstHue = colors[0].hsv.r;
    const Vec2 from = swatchAt(0);
    const Vec2 to = swatchAt(ThemeBarDragTarget);
    if (!pointer(PointerEventType::Down, from) || !pointer(PointerEventType::Move, from + step) ||
        !app.IsDragging(0) || !paint() || !pointer(PointerEventType::Move, to) ||
        !pointer(PointerEventType::Up, to) || !paint()) {
        return ThemeBarDragFailed;
    }

    const auto& moved = page.themes->Theme(theme.Value()).colors;
    if (moved.Size() != count || moved[ThemeBarDragTarget].hsv.r != firstHue) {
        return ThemeBarDragFailed;
    }

    const float frontHue = moved[0].hsv.r;
    const Vec2 front = swatchAt(0);
    if (!pointer(PointerEventType::Down, front) || !pointer(PointerEventType::Move, front + step) ||
        !app.IsDragging(0) || !app.RouteKey(0, input::InputEvent::KeyDown(input::Key::Escape)) ||
        app.IsDragging(0)) {
        return ThemeBarDragFailed;
    }

    const auto& restored = page.themes->Theme(theme.Value()).colors;
    if (restored.Size() != count || restored[0].hsv.r != frontHue) {
        return ThemeBarDragFailed;
    }

    sample->Reset();
    return paint() ? 0 : ThemeBarDragFailed;
}

// 차트 탭(Docs/Design/UiToolkit 30.5절): 줄이기(10만 점 → 4W + 2 이하 — 시간을 로그로 남긴다), 휠
// 확대 커서 고정, 끌기 이동 뒤 주입 시계 프레임으로 한도 당김, 범례 누름·Space, flame hover 툴팁·
// 누름 고름(상태 글자)·→ 이웃 고름, 작은 구간 병합.
int VerifyCharts(Application& app, DockManager& area, const ChartsPage& page, ManualClock& clock,
                 const Geometry& viewport) noexcept {
    if (!page.line || !page.flame || !page.status || !page.data ||
        !area.ActivateTab(GalleryWindow::ChartsTab) || !app.UpdatePaintCache(viewport, 1) ||
        !Reveal(app, *page.line, viewport)) {
        return ChartLineFailed;
    }

    const auto paint = [&app, &viewport]() noexcept {
        return static_cast<bool>(app.UpdatePaintCache(viewport, 1));
    };
    const auto pointer = [&app](PointerEventType type, Vec2 at, float wheel = 0) noexcept {
        PointerEvent event{type, at};
        event.wheel = wheel;
        return static_cast<bool>(app.RoutePointer(event));
    };

    // 242: 다시 줄이고 그리는 시간을 재고(단언하지 않는다 — 진단 로그), 줄인 점 수를 단언한다.
    XYChart& line = *page.line;
    const uint64 started = platform::MonotonicNanoseconds();
    line.Refresh();
    if (!paint()) {
        return ChartLineFailed;
    }

    const double elapsed =
        static_cast<double>(platform::MonotonicNanoseconds() - started) * MillisecondsPerNanosecond;
    const Box2<float> plot = line.PlotBounds();
    const float width = plot.max.x - plot.min.x;
    const usize reduced = line.ReducedPointCount(0);
    Log::Info(LogGallerySelfTest,
              "Chart reduction: {Points} points to {Reduced} in {Width} px took {Milliseconds} ms",
              page.data->wave.Size(), reduced, width, elapsed);
    if (width <= 0 || reduced == 0 || static_cast<float>(reduced) > 4 * width + 2) {
        return ChartLineFailed;
    }

    // 243: 휠 한 칸은 커서 아래 값을 고정한다.
    const auto plotPoint = [&line](Vec2 local) noexcept {
        return line.GetGeometry().render.Apply(line.PlotBounds().min + local);
    };
    const double under = line.XAxis().FromPixel(ChartWheelPoint.x);
    const double scale = line.XAxis().Scale();
    if (!pointer(PointerEventType::Wheel, plotPoint(ChartWheelPoint), 1) || !paint() ||
        !(line.XAxis().Scale() > scale) ||
        math::Abs(line.XAxis().FromPixel(ChartWheelPoint.x) - under) >
            ChartCursorTolerance * math::Max(1.0, math::Abs(under))) {
        return ChartZoomFailed;
    }

    // 244: 오른쪽 끝 가까이에서 왼쪽 밖까지 끌면 한도 밖으로 나가고, 놓은 뒤 주입 시계 프레임마다
    // 당겨 한도에 붙는다.
    line.Fit();
    if (!paint()) {
        return ChartPanFailed;
    }

    const Vec2 panFrom = plotPoint({width * 0.5f, ChartPanY});
    const Vec2 panTo = plotPoint({ChartPanInset - width * 1.5f, ChartPanY});
    const double before = line.XAxis().Start();
    if (!pointer(PointerEventType::Down, panFrom) || !pointer(PointerEventType::Move, panTo) ||
        !(line.XAxis().Start() > before) || !pointer(PointerEventType::Up, panTo)) {
        return ChartPanFailed;
    }

    double low = 0;
    double high = 0;
    line.XAxis().ScrollLimits(low, high);
    if (!(line.XAxis().Start() > high)) {
        return ChartPanFailed;
    }

    for (int i = 0; i < ChartPullFrames && line.XAxis().Start() != high; ++i) {
        clock.Advance(ChartFrameStepSeconds);
        app.BeginFrame();
        if (!paint()) {
            return ChartPanFailed;
        }
    }

    if (line.XAxis().Start() != high) {
        return ChartPanFailed;
    }

    line.Fit();
    if (!paint()) {
        return ChartPanFailed;
    }

    // 245: 범례 항목 누름은 숨기고, 초점을 받아 Space로 다시 보인다.
    Element* legend = line.LegendItem(0);
    const Optional<Vec2> legendAt = Center(legend);
    // 범례 항목은 누름(Down)에서 바꾼다 — 올림은 처리하지 않으니 경로 성공만 본다.
    if (!legendAt || !pointer(PointerEventType::Down, *legendAt) ||
        !pointer(PointerEventType::Up, *legendAt) || line.IsSeriesVisible(0) ||
        !app.SetFocus(0, *legend) ||
        !app.RouteKey(0, input::InputEvent::KeyDown(input::Key::Space)) ||
        !line.IsSeriesVisible(0) || !paint()) {
        return ChartLegendFailed;
    }

    // 246: 첫 트랙 깊이 0의 둘째 구간(프레임) 위 — hover 툴팁, 누름 고름(상태 글자), → 다음 프레임.
    FlameChart& flame = *page.flame;
    if (!Reveal(app, flame, viewport) || !paint()) {
        return FlameHoverFailed;
    }

    const FlameSelection second{0, 0, 1};
    const FlameSelection third{0, 0, 2};
    const FlameEvent* frame = flame.Event(second);
    if (!frame) {
        return FlameHoverFailed;
    }

    const double middle = (frame->start + frame->end) * 0.5;
    const Vec2 frameAt = flame.GetGeometry().render.Apply(
        {flame.PlotBounds().min.x + static_cast<float>(flame.TimeAxis().ToPixel(middle)),
         flame.RowTop(0, 0) + flame.RowHeight() * 0.5f});
    const Optional<FlameSelection> hit = flame.HitTest(frameAt);
    const uint64 revision = flame.ToolTipRevision();
    if (!hit || !(hit.Value() == second) || !pointer(PointerEventType::Move, frameAt) ||
        flame.ToolTipRevision() == revision || !Click(app, frameAt) || !flame.Selected() ||
        !(flame.Selected().Value() == second) ||
        !page.status->Text().StartsWith("Selected Frame", StringComparison::CaseSensitive) ||
        !app.SetFocus(0, flame) ||
        !app.RouteKey(0, input::InputEvent::KeyDown(input::Key::Right)) || !flame.Selected() ||
        !(flame.Selected().Value() == third)) {
        return FlameHoverFailed;
    }

    // 247: 맞춤 상태에서 아래 깊이는 화소보다 작은 구간이 많다 — 같은 색 작은 구간을 이은 병합
    // 상자가 있고 그린 상자가 구간 수보다 적다. 다시 계산하고 그리는 시간은 진단 로그다(30.4절
    // 프레임 예산 — 단언하지 않는다).
    const uint64 flameStarted = platform::MonotonicNanoseconds();
    flame.Fit();
    if (!paint()) {
        return FlameMergeFailed;
    }

    const double flameElapsed =
        static_cast<double>(platform::MonotonicNanoseconds() - flameStarted) *
        MillisecondsPerNanosecond;
    usize merged = 0;
    for (const FlameDrawBox& drawn : flame.DrawnBoxes()) {
        merged += drawn.kind == FlameBoxKind::Merged ? 1 : 0;
    }

    Log::Info(LogGallerySelfTest,
              "Flame chart: {Events} events drew {Boxes} boxes ({Merged} merged, {Visited} "
              "visited) in {Milliseconds} ms",
              flame.EventCount(), flame.DrawnBoxes().Size(), merged, flame.VisitedEventCount(),
              flameElapsed);
    if (merged == 0 || flame.DrawnBoxes().Size() >= flame.EventCount()) {
        return FlameMergeFailed;
    }

    if (!flame.SetSelected({})) {
        return FlameMergeFailed;
    }

    return paint() ? 0 : FlameMergeFailed;
}

// 툴바 견본 블록 번호다(EditorPartsPage — Save, 구분선, Undo, Redo, 구분선, Grid, Play, Options,
// 구분선, Search).
constexpr usize ToolBarSaveBlock = 0;
constexpr usize ToolBarUndoBlock = 2;
constexpr usize ToolBarGridBlock = 5;
constexpr usize ToolBarOptionsBlock = 7;
// 좁은 툴바를 넓혀 넘침이 사라지는지 볼 폭이다(블록 전부가 드는 폭).
constexpr float ToolBarWideWidth = 1000.0f;

// 열린 메뉴의 첫 항목을 누른다(메뉴 내용이 MenuPanel이어야 한다).
bool ClickFirstMenuRow(Application& app, const MenuAnchor& anchor) noexcept {
    auto* panel =
        anchor.MenuContent() ? StaticElementCast<MenuPanel>(anchor.MenuContent()) : nullptr;
    if (!panel || panel->ChildCount() == 0) {
        return false;
    }

    const Optional<Vec2> row = Center(panel->ChildAt(0));
    return row && Click(app, *row);
}

// 툴바(Docs/Design/UiToolkit 32.5절): 명령 버튼(누름·비활성·툴팁 단축키), 체크 명령 토글(누름·실제
// 단축키 Ctrl+G로 모양이 따라옴), 콤보 메뉴 항목, 좁은 툴바 넘침 메뉴(항목 실행·넓히면 사라짐),
// 키보드(↓·↑ 블록 이동·Space 실행·→·← 방향 이동·Slim은 초점 없음).
int VerifyEditorParts(Allocator& allocator, Application& app, DockManager& area,
                      EditorPartsPage& page, const Geometry& viewport) noexcept {
    if (!page.data || !page.toolbar || !page.slim || !page.narrow || !page.narrowBox ||
        !area.ActivateTab(GalleryWindow::EditorPartsTab) || !app.UpdatePaintCache(viewport, 1) ||
        !Reveal(app, *page.toolbar, viewport)) {
        return ToolBarCommandFailed;
    }

    const auto paint = [&app, &viewport]() noexcept {
        return static_cast<bool>(app.UpdatePaintCache(viewport, 1));
    };
    EditorPartsData& data = *page.data;
    ToolBar& bar = *page.toolbar;

    // 258: 흰 단색 상자 없음(여백 Frame은 바탕을 그리지 않는다), 명령 버튼 누름 실행, 실행 불가
    // 명령 비활성, 툴팁 단축키.
    auto painted = app.UpdatePaintCache(viewport, 1);
    if (!painted || HasPlainWhiteBox(*painted.Value(), bar) ||
        HasPlainWhiteBox(*painted.Value(), *page.slim)) {
        return ToolBarCommandFailed;
    }

    auto* save = ElementCast<ToolBarButton>(bar.BlockElement(ToolBarSaveBlock));
    const Optional<Vec2> savePoint = Center(save);
    if (!save || bar.IsBlockClipped(ToolBarSaveBlock) || !savePoint || !Click(app, *savePoint) ||
        data.saves != 1) {
        return ToolBarCommandFailed;
    }

    data.canSave = false;
    if (!paint() || save->IsEnabled()) {
        return ToolBarCommandFailed;
    }

    data.canSave = true;
    String tip(allocator);
    if (!paint() || !save->IsEnabled() || !save->BuildToolTipText(tip) ||
        tip.View() != "Save the current level (Ctrl+S)") {
        return ToolBarCommandFailed;
    }

    // 259: 체크 명령 토글 → 모양, 단축키(Ctrl+G — 툴바 범위 명령 목록, 실제 키 경로) 토글 → 툴바
    // 모양이 따라온다.
    auto* grid = ElementCast<ToolBarButton>(bar.BlockElement(ToolBarGridBlock));
    const Optional<Vec2> gridPoint = Center(grid);
    if (!grid || !gridPoint || !Click(app, *gridPoint) || !paint() || !data.grid ||
        !grid->IsChecked()) {
        return ToolBarToggleFailed;
    }

    if (!app.SetCommands(page.toolbar, data.commands) ||
        !app.SetFocus(0, *grid, FocusCause::Navigation) ||
        !app.RouteKey(0, input::InputEvent::KeyDown(input::Key::LeftControl)) ||
        !app.RouteKey(0, input::InputEvent::KeyDown(input::Key::G)) ||
        !app.RouteKey(0, input::InputEvent::KeyUp(input::Key::G)) ||
        !app.RouteKey(0, input::InputEvent::KeyUp(input::Key::LeftControl)) || !paint() ||
        data.grid || grid->IsChecked()) {
        return ToolBarToggleFailed;
    }

    // 260: 콤보 → 메뉴 항목 실행.
    auto* options = ElementCast<ToolBarComboButton>(bar.BlockElement(ToolBarOptionsBlock));
    const Optional<Vec2> optionsPoint = Center(options);
    if (!options || !optionsPoint || !Click(app, *optionsPoint) || !paint() || !paint() ||
        !options->IsOpen() || !ClickFirstMenuRow(app, *options) || !paint() || data.options != 1) {
        return ToolBarComboFailed;
    }

    // 261: 좁은 툴바 넘침 버튼 → 숨긴 블록 메뉴 항목 실행, 넓히면 넘침 버튼이 사라진다(연쇄 접힘
    // 없음).
    ToolBar& narrow = *page.narrow;
    ToolBarComboButton* overflow = narrow.OverflowButton();
    if (!Reveal(app, narrow, viewport) || !narrow.IsOverflowing() || !overflow) {
        return ToolBarOverflowFailed;
    }

    const int before = data.saves + data.undos + data.redos + data.options + (data.grid ? 1 : 0) +
                       (data.playing ? 1 : 0);
    const Optional<Vec2> overflowPoint = Center(overflow);
    if (!overflowPoint || !Click(app, *overflowPoint) || !paint() || !paint() ||
        !overflow->IsOpen() || !ClickFirstMenuRow(app, *overflow) || !paint()) {
        return ToolBarOverflowFailed;
    }

    const int after = data.saves + data.undos + data.redos + data.options + (data.grid ? 1 : 0) +
                      (data.playing ? 1 : 0);
    if (after == before || !page.narrowBox->SetWidthOverride(ToolBarWideWidth) || !paint() ||
        !paint() || narrow.IsOverflowing() ||
        !page.narrowBox->SetWidthOverride(NarrowToolBarWidth) || !paint() || !paint() ||
        !narrow.IsOverflowing()) {
        return ToolBarOverflowFailed;
    }

    // 262: Normal은 초점을 받고 ↓·↑로 블록을 옮긴다(구분선 건너뜀), Slim은 초점을 받지 않는다.
    Element* undo = bar.BlockElement(ToolBarUndoBlock);
    Element* slimSave = page.slim->BlockElement(ToolBarSaveBlock);
    if (!Reveal(app, bar, viewport) || !undo || !slimSave || !save->SupportsKeyboardFocus() ||
        slimSave->SupportsKeyboardFocus() || !app.SetFocus(0, *save, FocusCause::Navigation) ||
        !app.RouteKey(0, input::InputEvent::KeyDown(input::Key::Down)) ||
        app.GetFocus(0).Get() != undo ||
        !app.RouteKey(0, input::InputEvent::KeyDown(input::Key::Up)) ||
        app.GetFocus(0).Get() != save) {
        return ToolBarKeyboardFailed;
    }

    // Space는 초점 버튼을 실행하고(누름 → 뗌), →·←는 일반 방향 이동으로 옆 블록에 간다.
    const int savesBefore = data.saves;
    if (!app.RouteKey(0, input::InputEvent::KeyDown(input::Key::Space)) ||
        !app.RouteKey(0, input::InputEvent::KeyUp(input::Key::Space)) ||
        data.saves != savesBefore + 1 ||
        !app.RouteKey(0, input::InputEvent::KeyDown(input::Key::Right)) ||
        app.GetFocus(0).Get() != undo ||
        !app.RouteKey(0, input::InputEvent::KeyDown(input::Key::Left)) ||
        app.GetFocus(0).Get() != save) {
        return ToolBarKeyboardFailed;
    }

    return 0;
}

// 회전·변환 입력과 명령 표(Docs/Design/UiToolkit 34.8절): 회전 툴팁 앞말·° 표시·끌기·확정 콜백·섞인
// 값에서 Rotator 콜백 안 부름, 변환 배율 잠금 끌기 비율(0을 지나도)·다른 축 알림·섞인 값 되돌리기·
// 되돌리기, 색 속성 피커 열기, 명령 표 검색·다시 지정 → 그 키로 실행, 충돌 팝업(Escape 닫힘은
// 그대로·Override 버튼은 다른 명령의 그 칸만 비움)·Reset All 버튼 → 확인 OK.
int VerifyEditorInputs(Application& app, DockManager& area, EditorPartsPage& page,
                       const Geometry& viewport) noexcept {
    if (!page.data || !page.rotator || !page.transform || !page.color || !page.bindingTable ||
        !area.ActivateTab(GalleryWindow::EditorPartsTab) || !app.UpdatePaintCache(viewport, 1)) {
        return RotatorInputFailed;
    }

    const auto paint = [&app, &viewport]() noexcept {
        return static_cast<bool>(app.UpdatePaintCache(viewport, 1));
    };
    // 스핀 칸을 문턱(5) 뒤 dx만큼 끈다.
    const auto dragSpin = [&app](SpinBox& spin, float dx) noexcept {
        const Vec2 size = spin.GetGeometry().size;
        const Vec2 at = spin.GetGeometry().render.Apply({size.x * 0.5f, size.y * 0.5f});
        return app.RoutePointer({.type = PointerEventType::Down,
                                 .position = at,
                                 .source = PointerSource::Mouse})
                   .IsOk() &&
               app.RoutePointer({.type = PointerEventType::Move,
                                 .position = at + Vec2{6, 0},
                                 .source = PointerSource::Mouse})
                   .IsOk() &&
               app.RoutePointer({.type = PointerEventType::Move,
                                 .position = at + Vec2{6 + dx, 0},
                                 .source = PointerSource::Mouse})
                   .IsOk() &&
               app.RoutePointer({.type = PointerEventType::Up,
                                 .position = at + Vec2{6 + dx, 0},
                                 .source = PointerSource::Mouse})
                   .IsOk();
    };

    // 263: 회전 — ° 표시, Roll 끌기 → 값 바뀜·확정 콜백.
    RotatorInputBox& rotator = *page.rotator;
    int rotatorCommits = 0;
    rotator.SetOnRotatorCommitted(
        Delegate<void(const Rotator<double>&, SpinCommitReason)>::CreateLambda(
            [&rotatorCommits](const Rotator<double>&, SpinCommitReason) noexcept {
                ++rotatorCommits;
            }));
    NumericEntryBox* rollEntry = rotator.Vector()->Entry(RotatorRollComponent);
    SpinBox* roll = rollEntry ? rollEntry->Spin() : nullptr;
    const double rollBefore = rotator.GetComponent(RotatorRollComponent).ValueOr(0.0);
    // 이름은 툴팁 앞말("Roll: "), 칸 글자는 ° 단위다.
    auto rollPrefix = rollEntry
                          ? ResolveText(rollEntry->ToolTipPrefix(), TextContextSnapshot::Source())
                          : Result<ResolvedText>::Failure(ErrorCode::NotFound);
    if (!rollEntry || !rollPrefix || rollPrefix.Value().value.View() != "Roll: " ||
        !rollEntry->TextBox() || !rollEntry->TextBox()->Editor().GetText().Contains("\xC2\xB0")) {
        rotator.SetOnRotatorCommitted({});
        return RotatorInputFailed;
    }

    if (!Reveal(app, rotator, viewport) || !roll || !dragSpin(*roll, 12) || !paint() ||
        rotator.GetComponent(RotatorRollComponent).ValueOr(0.0) == rollBefore ||
        rotatorCommits == 0 || !rotator.GetComponent(RotatorYawComponent) ||
        rotator.GetComponent(RotatorYawComponent).Value() != 90.0) {
        rotator.SetOnRotatorCommitted({});
        return RotatorInputFailed;
    }

    // 섞인 값(Yaw 비움)이면 성분 콜백만 오고 Rotator 콜백은 오지 않는다.
    int componentCommits = 0;
    rotator.SetOnComponentCommitted(Delegate<void(uint32, double, SpinCommitReason)>::CreateLambda(
        [&componentCommits](uint32, double, SpinCommitReason) noexcept { ++componentCommits; }));
    const int rotatorBefore = rotatorCommits;
    const bool mixed = rotator.SetComponent(RotatorYawComponent, {}).IsOk() && paint() &&
                       dragSpin(*roll, 12) && paint() && componentCommits > 0 &&
                       rotatorCommits == rotatorBefore;
    rotator.SetOnComponentCommitted({});
    rotator.SetOnRotatorCommitted({});
    if (!mixed || !rotator.SetComponent(RotatorYawComponent, 90.0) || !paint()) {
        return RotatorInputFailed;
    }

    // 264: 변환 — 배율 잠금 끌기는 끌기 시작 비율(1:2:3)을 지키고, 위치를 바꾸면 되돌리기가 보이며
    // 누르면 기본값이다.
    TransformInputBox& transform = *page.transform;
    TransformRowValue* scale = transform.RowValue(TransformRow::Scale);
    if (!scale || !scale->SetPreserveScaleRatio(true) ||
        !transform.SetComponent(TransformRow::Scale, 0, 1.0) ||
        !transform.SetComponent(TransformRow::Scale, 1, 2.0) ||
        !transform.SetComponent(TransformRow::Scale, 2, 3.0) || !Reveal(app, transform, viewport) ||
        !paint()) {
        return TransformInputFailed;
    }

    SpinBox* scaleX = scale->Vector()->Entry(0)->Spin();
    if (!scaleX || !dragSpin(*scaleX, 40) || !paint()) {
        return TransformInputFailed;
    }

    const double x = transform.GetComponent(TransformRow::Scale, 0).ValueOr(0.0);
    const double y = transform.GetComponent(TransformRow::Scale, 1).ValueOr(0.0);
    const double z = transform.GetComponent(TransformRow::Scale, 2).ValueOr(0.0);
    if (x <= 1.0 || math::Abs(y - 2.0 * x) > 1e-6 || math::Abs(z - 3.0 * x) > 1e-6) {
        return TransformInputFailed;
    }

    // 0을 지나는 끌기도 시작 비율을 지키고, 비율로 바뀐 다른 축도 알린다.
    int otherAxes = 0;
    transform.SetOnComponentChanged(Delegate<void(TransformRow, uint32, double)>::CreateLambda(
        [&otherAxes](TransformRow row, uint32 component, double) noexcept {
            otherAxes += row == TransformRow::Scale && component != 0 ? 1 : 0;
        }));
    const bool crossed = transform.SetComponent(TransformRow::Scale, 0, 1.0).IsOk() &&
                         transform.SetComponent(TransformRow::Scale, 1, 2.0).IsOk() &&
                         transform.SetComponent(TransformRow::Scale, 2, 3.0).IsOk() && paint() &&
                         dragSpin(*scaleX, -606) && paint();
    transform.SetOnComponentChanged({});
    const double negativeX = transform.GetComponent(TransformRow::Scale, 0).ValueOr(0.0);
    const double negativeY = transform.GetComponent(TransformRow::Scale, 1).ValueOr(0.0);
    const double negativeZ = transform.GetComponent(TransformRow::Scale, 2).ValueOr(0.0);
    if (!crossed || negativeX >= 0.0 || math::Abs(negativeY - 2.0 * negativeX) > 1e-6 ||
        math::Abs(negativeZ - 3.0 * negativeX) > 1e-6 || otherAxes < 2) {
        return TransformInputFailed;
    }

    // 섞인 값도 되돌리기를 보인다(UE).
    ResetToDefaultButton* resetLocation = transform.RowReset(TransformRow::Location);
    if (!resetLocation || !transform.SetComponent(TransformRow::Location, 1, {}) || !paint() ||
        !resetLocation->Differs() || !transform.SetComponent(TransformRow::Location, 1, 0.0)) {
        return TransformInputFailed;
    }

    if (!transform.SetComponent(TransformRow::Location, 0, 25.0) || !paint() ||
        !resetLocation->Differs()) {
        return TransformInputFailed;
    }

    const Optional<Vec2> resetPoint = Center(resetLocation);
    if (!resetPoint || !Click(app, *resetPoint) || !paint() ||
        transform.GetComponent(TransformRow::Location, 0).ValueOr(-1.0) != 0.0 ||
        resetLocation->Differs()) {
        return TransformInputFailed;
    }

    (void)scale->SetPreserveScaleRatio(false);

    // 265: 색 속성 — 누르면 피커가 열리고 지금 색을 보인다, OK로 닫힌다.
    ColorPickerButton& color = *page.color;
    const Optional<Vec2> colorPoint = Center(&color);
    if (!Reveal(app, color, viewport) || !colorPoint || !Click(app, *colorPoint) || !paint() ||
        !paint() || !color.IsOpen() || !color.Picker() ||
        !(color.Picker()->CurrentColor() == color.GetColor())) {
        return ColorPropertyFailed;
    }

    color.Picker()->Ok();
    if (!paint() || color.IsOpen()) {
        return ColorPropertyFailed;
    }

    // 266: 명령 표 — keybind 검색, Save 주 칸을 F5로 다시 지정하면 F5가 Save를 실행한다.
    CommandBindingTable& table = *page.bindingTable;
    if (!table.SetSearchText("keybind:\"Ctrl+S\"") || table.VisibleRows().Size() != 1 ||
        table.VisibleRows()[0].command != EditorPartsSaveId || !table.SetSearchText({}) ||
        !Reveal(app, table, viewport) || !paint()) {
        return BindingTableFailed;
    }

    const CommandBindingTable::CommandRow* save = table.FindRow(EditorPartsSaveId);
    const Optional<Vec2> savePoint = save ? Center(save->primary.Get()) : Optional<Vec2>{};
    if (!save || !savePoint || !Click(app, *savePoint) || !save->primary->IsEditing() ||
        !app.RouteKey(0, input::InputEvent::KeyDown(input::Key::F5)) ||
        save->primary->IsEditing() ||
        !(page.data->bindings.Chords(*page.data->definitions.Find(EditorPartsSaveId)).primary ==
          KeyChord{.key = input::Key::F5})) {
        return BindingTableFailed;
    }

    const int savesBefore = page.data->saves;
    if (!page.data->commands->Process({.key = input::Key::F5}, false) ||
        page.data->saves != savesBefore + 1 || !paint()) {
        return BindingTableFailed;
    }

    // 267: 충돌 — Undo 주 칸에 Redo의 Ctrl+Y를 치면 팝업, 닫으면 그대로, Override면 Redo 주 칸만
    // 비우고 Undo에 지정한다. Reset All은 모두 되돌린다.
    const CommandBindingTable::CommandRow* undo = table.FindRow(EditorPartsUndoId);
    const KeyChord ctrlY{.key = input::Key::Y, .control = true};
    const auto chordsOf = [&page](Guid id) noexcept {
        return page.data->bindings.Chords(*page.data->definitions.Find(id));
    };
    const auto typeCtrlY = [&app]() noexcept {
        return app.RouteKey(0, input::InputEvent::KeyDown(input::Key::LeftControl)).IsOk() &&
               app.RouteKey(0, input::InputEvent::KeyDown(input::Key::Y)).IsOk() &&
               app.RouteKey(0, input::InputEvent::KeyUp(input::Key::LeftControl)).IsOk();
    };
    const Optional<Vec2> undoPoint = undo ? Center(undo->primary.Get()) : Optional<Vec2>{};
    if (!undo || !undoPoint || !Click(app, *undoPoint) || !typeCtrlY() || !paint() ||
        !undo->primary->IsOpen() || !(chordsOf(EditorPartsRedoId).primary == ctrlY)) {
        return BindingConflictFailed;
    }

    // 팝업은 초점을 받아 열리고 Escape는 팝업 닫기다(바뀌지 않음).
    if (!app.RouteKey(0, input::InputEvent::KeyDown(input::Key::Escape)) || !paint() ||
        undo->primary->IsOpen() || undo->primary->IsEditing() ||
        chordsOf(EditorPartsRedoId).primary != ctrlY) {
        return BindingConflictFailed;
    }

    if (!Click(app, *undoPoint) || !typeCtrlY() || !paint() || !undo->primary->IsOpen()) {
        return BindingConflictFailed;
    }

    const Optional<Vec2> overridePoint = Center(undo->primary->OverrideButton());
    if (!overridePoint || !Click(app, *overridePoint) || !paint() ||
        !(chordsOf(EditorPartsUndoId).primary == ctrlY) ||
        !(chordsOf(EditorPartsRedoId).primary == KeyChord{})) {
        return BindingConflictFailed;
    }

    // Reset All 버튼 → 확인 팝업 OK.
    const Optional<Vec2> resetAllPoint = Center(table.ResetAllButton());
    if (!resetAllPoint || !Click(app, *resetAllPoint) || !paint() || !paint()) {
        return BindingConflictFailed;
    }

    const Optional<Vec2> okPoint = Center(table.ResetAllConfirmButton());
    if (!okPoint || !Click(app, *okPoint) || !paint() ||
        page.data->bindings.DiffersFromDefault(*page.data->definitions.Find(EditorPartsUndoId)) ||
        page.data->bindings.DiffersFromDefault(*page.data->definitions.Find(EditorPartsSaveId))) {
        return BindingConflictFailed;
    }

    return 0;
}

// 알림(41.2절 — 291): 띄우기 단추가 창 목록에 알림을 더하고, Info는 지속 뒤 사라지며, Pending의
// 안 단추(Complete·Fail·Retry·Dismiss)가 상태를 바꾸고, Details의 하이퍼링크·체크 상자가 알리며,
// Manual은 Dismiss 전까지 남는다.
bool VerifyNotifications(Application& app, DockManager& area, EditorPartsPage& page,
                         ManualClock& clock, const Geometry& viewport) noexcept {
    constexpr double NotificationStepSeconds = 0.05;
    NotificationsSample* sample = page.notifications.Get();
    NotificationList* list = app.GetNotificationList();
    const auto fail = [](StringView step) noexcept {
        Log::Error(LogGallerySelfTest, "Notifications {Step} check failed", step);
        return false;
    };
    const auto run = [&](double seconds) noexcept {
        for (double done = 0; done < seconds - 1e-9; done += NotificationStepSeconds) {
            clock.Advance(NotificationStepSeconds);
            app.BeginFrame();
            if (!app.UpdatePaintCache(viewport, 1)) {
                return false;
            }
        }

        return true;
    };
    const auto press = [&](Element* element) noexcept {
        const auto at = element ? Center(element) : Optional<Vec2>{};
        return at && Click(app, *at) && run(NotificationStepSeconds);
    };
    const auto show = [&](Button* button) noexcept {
        return button && Reveal(app, *button, viewport) && press(button);
    };
    if (!sample || !list || !area.ActivateTab(GalleryWindow::EditorPartsTab) || !run(0.1)) {
        return fail("tab");
    }

    // Info: 나타나고(0.5) 지속(1) 뒤 사라진다(2) — 목록에서 빠진다.
    if (!show(sample->InfoButton()) || list->Count() != 1 || sample->Status() != "Info shown" ||
        !run(4.0) || list->Count() != 0) {
        return fail("info");
    }

    // Pending: Complete는 Success 뒤 사라진다.
    if (!show(sample->PendingButton()) || !sample->PendingItem() || !run(0.6) ||
        sample->PendingItem()->GetCompletionState() != NotificationCompletionState::Pending ||
        !press(sample->PendingItem()->ButtonAt(0)) || sample->Status() != "Completed" ||
        sample->PendingItem()->GetCompletionState() != NotificationCompletionState::Success ||
        !run(4.0) || list->Count() != 0) {
        return fail("pending complete");
    }

    // Pending: Fail → Retry(다시 Pending) → Fail → Dismiss.
    if (!show(sample->PendingButton()) || !run(0.6)) {
        return fail("pending again");
    }

    NotificationItem* pending = sample->PendingItem();
    if (!pending || !press(pending->ButtonAt(1)) ||
        pending->GetCompletionState() != NotificationCompletionState::Fail || !run(0.1) ||
        pending->ButtonAt(2)->GetVisibility() != Visibility::Visible ||
        !press(pending->ButtonAt(2)) ||
        pending->GetCompletionState() != NotificationCompletionState::Pending || !run(0.1) ||
        !press(pending->ButtonAt(1)) || !run(0.1) || !press(pending->ButtonAt(3)) ||
        sample->Status() != "Dismissed" || !run(2.5) || list->Count() != 0) {
        return fail("pending retry");
    }

    // Pending 둘: 첫 알림의 Fail은 첫 알림만 바꾼다(알림마다 자기 대상).
    if (!show(sample->PendingButton()) || !show(sample->PendingButton()) || list->Count() != 2 ||
        !run(0.6)) {
        return fail("two pending");
    }

    NotificationItem* first = list->Item(0);
    NotificationItem* second = list->Item(1);
    if (!first || !second || !press(first->ButtonAt(1)) ||
        first->GetCompletionState() != NotificationCompletionState::Fail ||
        second->GetCompletionState() != NotificationCompletionState::Pending || !run(0.1) ||
        !press(first->ButtonAt(3)) || !press(second->ButtonAt(0)) ||
        second->GetCompletionState() != NotificationCompletionState::Success || !run(4.0) ||
        list->Count() != 0) {
        return fail("two pending actions");
    }

    // Details: 하이퍼링크·체크 상자가 알린다.
    if (!show(sample->DetailsButton()) || list->Count() != 1 || !run(0.6)) {
        return fail("details");
    }

    NotificationItem* details = list->Item(0);
    if (!details || !press(details->HyperlinkElement()) || sample->Status() != "Show Log clicked" ||
        !press(details->CheckBoxElement()) || sample->Status() != "Don't show again: on" ||
        !run(4.0) || list->Count() != 0) {
        return fail("details actions");
    }

    // Manual: 사라지지 않다가 Dismiss로 사라진다.
    if (!show(sample->ManualButton()) || !run(3.0) || list->Count() != 1 || !sample->ManualItem() ||
        !press(sample->ManualItem()->ButtonAt(0)) || sample->Status() != "Manual dismissed" ||
        !run(2.5) || list->Count() != 0) {
        return fail("manual");
    }

    return true;
}

// self-test의 모달 창 서비스다(41.3절 — 292). 실제 창 대신 내용을 갤러리 Overlay 위 층에 두고,
// 닫으면 다음 Flush에서 뗀다(창 호스트처럼 다음 프레임에 빠진다 — 키·누름 처리 중에 떼지 않는다).
class SelfTestModalService final : public ModalWindowService {
public:
    explicit SelfTestModalService(Overlay& host) noexcept : host_(host) {
    }

    Result<ModalWindowId> OpenModal(ModalWindowRequest&& request,
                                    const SharedPtr<Element>& content) noexcept override {
        if (!content || content->Parent() || open_ != 0) {
            return Result<ModalWindowId>::Failure(ErrorCode::InvalidArgument);
        }

        Flush();
        // 실제 창 호스트처럼 다른 창에 붙은 내용은 받지 않는다.
        if (content->FindUiHostServices()) {
            return Result<ModalWindowId>::Failure(ErrorCode::InvalidArgument);
        }

        if (auto added = host_.TryAddSlot(content, ModalLayer); !added) {
            return Result<ModalWindowId>::Failure(added.Error());
        }

        onCloseRequested_ = Move(request.onCloseRequested);
        content_ = content;
        open_ = ++nextId_;
        return Result<ModalWindowId>::Success(open_);
    }

    Result<void> CloseModal(ModalWindowId id) noexcept override {
        if (id == 0 || id != open_) {
            return Result<void>::Failure(ErrorCode::NotFound);
        }

        open_ = 0;
        onCloseRequested_.Unbind();
        ++closes;
        return Result<void>::Success();
    }

    // 닫힌 내용을 Overlay에서 뗀다.
    void Flush() noexcept {
        if (open_ == 0 && content_) {
            (void)host_.RemoveChild(*content_);
            content_ = nullptr;
        }
    }

    bool IsOpen() const noexcept {
        return open_ != 0;
    }

    int32 closes = 0;

private:
    // 알림 목록(1) 위 층이다.
    static constexpr int32 ModalLayer = 2;

    Overlay& host_;
    SharedPtr<Element> content_;
    Delegate<void()> onCloseRequested_{};
    ModalWindowId open_ = 0;
    ModalWindowId nextId_ = 0;
};

// 대화상자(41.3절 a3b — 292): 갤러리 Dialogs 단추가 모달 대화상자를 열고, 단추·Escape·Enter·Apply
// to All·체크 목록 머리 체크로 닫은 결과가 상태 글자에 남는다.
bool VerifyDialogs(Application& app, DockManager& area, EditorPartsPage& page, Overlay& host,
                   const Geometry& viewport) noexcept {
    Allocator& allocator = page.data->allocator;
    DialogsSample* sample = page.dialogs.Get();
    auto service = SharedPtr<SelfTestModalService>::TryMake(allocator, host);
    const auto fail = [](StringView step) noexcept {
        Log::Error(LogGallerySelfTest, "Dialogs {Step} check failed", step);
        return false;
    };
    if (!sample || !service || !app.SetModalWindowService(service.Value())) {
        return fail("setup");
    }

    // 끝나면 서비스를 뗀다(뒤 시험은 모달 없이).
    auto detach = MakeScopeExit([&]() noexcept {
        service.Value()->Flush();
        (void)app.SetModalWindowService({});
    });
    const auto paint = [&]() noexcept {
        service.Value()->Flush();
        app.BeginFrame();
        return static_cast<bool>(app.UpdatePaintCache(viewport, 1));
    };
    const auto press = [&](Element* element) noexcept {
        const auto at = element ? Center(element) : Optional<Vec2>{};
        return at && Click(app, *at) && paint();
    };
    const auto key = [&](input::Key pressed) noexcept {
        return app.RouteKey(0, input::InputEvent::KeyDown(pressed)).IsOk() &&
               app.RouteKey(0, input::InputEvent::KeyUp(pressed)).IsOk() && paint();
    };
    // 단추로 열고 한 번 그린다(대화상자 배치).
    const auto open = [&](Button* button) noexcept {
        return button && Reveal(app, *button, viewport) && press(button) &&
               service.Value()->IsOpen() && sample->LastDialog() &&
               sample->LastDialog()->IsOpen() && paint();
    };
    if (!area.ActivateTab(GalleryWindow::EditorPartsTab) || !paint()) {
        return fail("tab");
    }

    // Message Info: OK 단추.
    if (!open(sample->MessageInfoButton()) || sample->LastDialog()->ButtonCount() != 1 ||
        !press(sample->LastDialog()->ButtonAt(0)) || service.Value()->IsOpen() ||
        sample->Status() != "Message: OK") {
        return fail("message info");
    }

    // Message Warning: Escape는 Cancel이다(처음 초점은 Yes 단추).
    if (!open(sample->MessageWarningButton()) || sample->LastDialog()->ButtonCount() != 3 ||
        app.GetFocus(0).Get() != sample->LastDialog()->ButtonAt(0) || !key(input::Key::Escape) ||
        service.Value()->IsOpen() || sample->Status() != "Message: Cancel") {
        return fail("message warning");
    }

    // Message Error: Apply to All을 켜고 Yes는 Yes All이다.
    if (!open(sample->MessageErrorButton())) {
        return fail("message error open");
    }

    auto* message = ElementCast<MessageDialog>(sample->LastDialog());
    if (!message || !message->ApplyToAllCheckBox() ||
        message->ApplyToAllCheckBox()->GetVisibility() != Visibility::Visible ||
        !press(message->ApplyToAllCheckBox()) ||
        message->ApplyToAllCheckBox()->GetState() != CheckState::Checked ||
        !press(message->ButtonAt(0)) || sample->Status() != "Message: Yes All") {
        return fail("message error");
    }

    // Custom: Enter는 초점(primary Save) 단추다.
    if (!open(sample->CustomButton()) || sample->LastDialog()->ButtonCount() != 3 ||
        !key(input::Key::Enter) || service.Value()->IsOpen() ||
        sample->Status() != "Custom: Save") {
        return fail("custom");
    }

    // Check List: 머리 체크(섞임 → 모두 켬) 뒤 OK.
    if (!open(sample->CheckListButton()) || !sample->CheckList() ||
        sample->CheckList()->HeaderState() != CheckState::Indeterminate ||
        !press(sample->CheckList()->HeaderCheckBox()) ||
        sample->CheckList()->HeaderState() != CheckState::Checked ||
        !press(sample->LastDialog()->ButtonAt(0)) ||
        sample->Status() != "Check List: OK (4 of 4 checked)" || service.Value()->closes != 5) {
        return fail("check list");
    }

    return paint();
}

// 거르기(41.1절 — 290): 검색 상자에 친 식이 견본 자산을 거르고(이름 포함·OR·키 비교·수 비교), 필터
// 막대 칩은 형식 OR·크기 AND로 더 거르며, 틀린 식은 상자 오류 표시와 빈 목록이고, 검색 콤보는 친
// 글자로 거른 항목을 Enter로 원본 번호로 고른다.
bool VerifyFiltering(Application& app, DockManager& area, EditorPartsPage& page,
                     const Geometry& viewport) noexcept {
    FilteringSample* sample = page.filtering.Get();
    const auto fail = [](StringView step) noexcept {
        Log::Error(LogGallerySelfTest, "Filtering {Step} check failed", step);
        return false;
    };
    const auto paint = [&app, &viewport]() noexcept {
        return static_cast<bool>(app.UpdatePaintCache(viewport, 1));
    };
    const auto type = [&app](StringView text) noexcept {
        for (const char letter : text) {
            if (!app.RouteKey(0, input::InputEvent::Text(static_cast<uint8>(letter)))) {
                return false;
            }
        }

        return true;
    };
    if (!sample || !sample->Search() || !sample->Bar() || !sample->Combo() ||
        !area.ActivateTab(GalleryWindow::EditorPartsTab) || !paint()) {
        return fail("tab");
    }

    // 꺼진 칩(Mesh·Sound)은 거르지 않는다.
    FilterBar& bar = *sample->Bar();
    if (sample->VisibleCount() != FilteringAssetCount || !bar.IsAdded(FilteringMeshChip) ||
        bar.IsEnabled(FilteringMeshChip) || !bar.IsAdded(FilteringSoundChip)) {
        return fail("initial list");
    }

    // 친 글자는 늦춤 없이 거른다: "rock"은 이름에 rock이 든 8개다.
    SearchBox& search = *sample->Search();
    const auto at = Reveal(app, search, viewport) ? Center(search.Box()) : Optional<Vec2>{};
    if (!at || !Click(app, *at) || !type("rock") || !paint() || sample->VisibleCount() != 8) {
        return fail("typed search");
    }

    // OR와 키 비교: 소리 6개 중 S_Footstep_Rock은 이미 들었다.
    const auto apply = [&](StringView text) noexcept {
        if (!search.SetText(text)) {
            return false;
        }

        sample->ApplySearch(text);
        return paint();
    };
    if (!apply("rock OR type=sound") || sample->VisibleCount() != 13) {
        return fail("or search");
    }

    // 칩: Texture만 켜면 rock 텍스처 둘, Large를 더해도 둘(4 MB), Mesh를 켜면 같은 범주 OR라
    // rock 메시 둘이 맞지만 크기 AND로 빠진다.
    if (!bar.AddFilter(FilteringTextureChip) || !paint() || sample->VisibleCount() != 2 ||
        !bar.AddFilter(FilteringLargeChip) || sample->VisibleCount() != 2 ||
        !bar.AddFilter(FilteringMeshChip) || sample->VisibleCount() != 2) {
        return fail("filter chips");
    }

    // 크기 칩을 끄면 rock 메시 둘이 들어온다. 모두 지우면 식만 남는다.
    if (!bar.SetFilterEnabled(FilteringLargeChip, false) || sample->VisibleCount() != 4) {
        return fail("chip toggle");
    }

    bar.RemoveAll();
    if (!paint() || sample->VisibleCount() != 13) {
        return fail("chip removal");
    }

    // 수 비교: 2 MB 넘는 텍스처는 셋(T_Rock_Albedo·T_Rock_Normal·T_Sky_HDR)이다.
    if (!apply("type=texture size>2048") || sample->VisibleCount() != 3) {
        return fail("size comparison");
    }

    // 틀린 식(닫히지 않은 따옴표)은 오류 표시이고 아무것도 맞지 않으며(UE), 고치면 오류가 사라진다.
    if (!apply("\"rock") || !search.Box()->HasError() || sample->VisibleCount() != 0) {
        return fail("parse error");
    }

    if (!apply({}) || search.Box()->HasError()) {
        return fail("error clear");
    }

    // 검색 콤보: 펼치고 "snow_n"을 치면 T_Snow_Normal(원본 16)이 강조되고 Enter가 고른다.
    ComboBox& combo = *sample->Combo()->Combo();
    if (!Reveal(app, combo, viewport) || !combo.OpenFocused(0) || !paint() || !type("snow_n") ||
        !paint() || combo.HighlightedIndex() != 16 ||
        !app.RouteKey(0, input::InputEvent::KeyDown(input::Key::Enter)) || !paint() ||
        sample->ComboSelection() != 16 || combo.IsOpen()) {
        return fail("searchable combo");
    }

    return true;
}

// 디테일 패널(Docs/Design/UiToolkit 35.7절): 범주·들여쓰기·공유 분할선 끌기·가변 높이 행(268),
// 검색 AND·조상 펼침·빈 결과·강조·펼침 복원(269), 되돌리기 열·편집 조건(270), 고급 행·검색 강제
// 펼침·수정된 것만 보기(271), 배열 머리 문구·더하기·비우기·원소 메뉴(272).
int VerifyDetailsPanel(Application& app, DockManager& area, EditorPartsPage& page,
                       const Geometry& viewport) noexcept {
    if (!page.details || !page.detailsGrid || !area.ActivateTab(GalleryWindow::EditorPartsTab) ||
        !app.UpdatePaintCache(viewport, 1)) {
        return PropertyGridLayoutFailed;
    }

    PropertyGrid& grid = *page.detailsGrid;
    DetailsSampleData& data = page.details->Data();
    // 프레임을 열고 그린다(타이머는 프레임 시작에 돌고, Refresh한 행은 이 배치에서 다시 묶인다).
    const auto paint = [&app, &viewport]() noexcept {
        app.BeginFrame();
        return static_cast<bool>(app.UpdatePaintCache(viewport, 1));
    };
    const auto row = [&grid](uint64 key) noexcept { return grid.RowElement(key); };
    const auto left = [](const Element* element) noexcept {
        auto bounds = element ? element->GetGeometry().WindowBounds()
                              : Result<Box2<float>>::Failure(ErrorCode::NotFound);
        return bounds ? bounds.Value().min.x : -1.0f;
    };
    if (!Reveal(app, grid, viewport) || !paint()) {
        return PropertyGridLayoutFailed;
    }

    // 268: 범주가 펼쳐져 있고 범주·속성 이름이 보인다(깊이 1은 범주 이름과 같은 자리 — UE, 더 깊은
    // 들여쓰기는 272가 본다).
    Element* category = row(DetailsTransformCategory);
    Element* location = row(DetailsLocationKey);
    Element* rotation = row(DetailsRotationKey);
    TextLabel* categoryName = category ? FindLabel(*category, "Transform") : nullptr;
    TextLabel* locationName = location ? FindLabel(*location, "Location") : nullptr;
    if (!grid.IsExpanded(DetailsTransformCategory) || !categoryName || !locationName || !rotation) {
        return PropertyGridLayoutFailed;
    }

    // 한 행의 이름|값 손잡이를 끌면 모든 행의 나눔이 같이 움직인다(끌 행을 창 안으로 옮긴다).
    if (!Reveal(app, *location, viewport) || !paint()) {
        return PropertyGridLayoutFailed;
    }

    Splitter* locationColumns = FindActive<Splitter>(*location);
    Splitter* rotationColumns = FindActive<Splitter>(*rotation);
    Element* locationNameColumn = locationColumns ? locationColumns->ChildAt(0) : nullptr;
    Element* rotationNameColumn = rotationColumns ? rotationColumns->ChildAt(0) : nullptr;
    auto nameBounds = locationNameColumn ? locationNameColumn->GetGeometry().WindowBounds()
                                         : Result<Box2<float>>::Failure(ErrorCode::NotFound);
    if (!rotationNameColumn || !nameBounds) {
        return PropertyGridLayoutFailed;
    }

    const float ratioBefore = grid.Columns().ValueRatio();
    const float handleX = nameBounds.Value().max.x + PropertyGridSplitterThickness * 0.5f;
    const float handleY = (nameBounds.Value().min.y + nameBounds.Value().max.y) * 0.5f;
    if (!Drag(app, {handleX, handleY}, {handleX + 40.0f, handleY}) || !paint() ||
        !(grid.Columns().ValueRatio() < ratioBefore) ||
        locationNameColumn->GetGeometry().size.x != rotationNameColumn->GetGeometry().size.x) {
        return PropertyGridLayoutFailed;
    }

    grid.Columns().SetValueRatio(ratioBefore);
    if (!paint()) {
        return PropertyGridLayoutFailed;
    }

    // 값|되돌리기 손잡이도 모든 행이 함께 쓴다(오른쪽 열 폭).
    Element* locationValueColumn =
        locationColumns->ChildCount() > 2 ? locationColumns->ChildAt(1) : nullptr;
    Element* locationRightColumn =
        locationColumns->ChildCount() > 2 ? locationColumns->ChildAt(2) : nullptr;
    Element* rotationRightColumn =
        rotationColumns->ChildCount() > 2 ? rotationColumns->ChildAt(2) : nullptr;
    auto valueBounds = locationValueColumn ? locationValueColumn->GetGeometry().WindowBounds()
                                           : Result<Box2<float>>::Failure(ErrorCode::NotFound);
    if (!locationRightColumn || !rotationRightColumn || !valueBounds) {
        return PropertyGridLayoutFailed;
    }

    const float rightBefore = grid.Columns().RightWidth();
    const float rightHandleX = valueBounds.Value().max.x + PropertyGridSplitterThickness * 0.5f;
    if (!Drag(app, {rightHandleX, handleY}, {rightHandleX - 30.0f, handleY}) || !paint() ||
        !(grid.Columns().RightWidth() > rightBefore) ||
        locationRightColumn->GetGeometry().size.x != rotationRightColumn->GetGeometry().size.x) {
        return PropertyGridLayoutFailed;
    }

    grid.Columns().SetRightWidth(rightBefore);
    // 열 경계는 깊이·편집 조건 체크 상자·이름 뒤 확장과 상관없이 모든 행이 같다(들여쓰기는 이름 칸
    // 안 — UE NameColumnBox). 깊이 4(Collision 중첩 배열 원소)까지 모두 펼쳐 본다.
    if (!grid.SetExpanded(DetailsArraysCategory, true) || !grid.SetExpanded(DetailsTagsKey, true) ||
        !grid.SetAdvancedExpanded(DetailsRenderingCategory, true) || !paint() ||
        !grid.IsItemVisible(DetailsChannelsElementBase) || !grid.IsItemVisible(DetailsGlowKey) ||
        !grid.IsItemVisible(DetailsTagsElementBase) || !grid.Tree()) {
        return PropertyGridLayoutFailed;
    }

    Optional<float> valueStart;
    Optional<float> rightStart;
    usize checkedRows = 0;
    for (usize i = 0; i < grid.Tree()->ChildCount(); ++i) {
        Splitter* columns = FindActive<Splitter>(*grid.Tree()->ChildAt(i));
        if (!columns || columns->ChildCount() < 3) {
            continue;
        }

        auto value = columns->ChildAt(1)->GetGeometry().WindowBounds();
        auto right = columns->ChildAt(2)->GetGeometry().WindowBounds();
        if (!value || !right) {
            return PropertyGridLayoutFailed;
        }

        if (!valueStart) {
            valueStart = value.Value().min.x;
            rightStart = right.Value().min.x;
        }

        if (value.Value().min.x != *valueStart || right.Value().min.x != *rightStart) {
            return PropertyGridLayoutFailed;
        }

        ++checkedRows;
    }

    // 색 견본은 테두리 안 여백(테두리 1 + 띠 1)만 남기고 폭을 채운다(UE 디테일 색 속성 + Rocks 띠).
    Element* tint = row(DetailsTintKey);
    ColorPickerButton* tintButton = tint ? FindActive<ColorPickerButton>(*tint) : nullptr;
    ColorBlock* tintSwatch = tintButton ? FindActive<ColorBlock>(*tintButton) : nullptr;
    if (checkedRows < DetailsAlignedRowsMinimum || !row(DetailsChannelsElementBase) ||
        !tintSwatch ||
        tintSwatch->GetGeometry().size.x != tintButton->GetGeometry().size.x -
                                                tintButton->GetStyle().normalPadding.x -
                                                tintButton->GetStyle().normalPadding.z) {
        return PropertyGridLayoutFailed;
    }

    if (!grid.SetAdvancedExpanded(DetailsRenderingCategory, false) ||
        !grid.SetExpanded(DetailsTagsKey, false) ||
        !grid.SetExpanded(DetailsArraysCategory, false) || !paint()) {
        return PropertyGridLayoutFailed;
    }

    // 두 줄 값 행은 한 줄 행보다 높고, 다음 행은 그 아래에 붙는다.
    if (!grid.SetExpanded(DetailsArraysCategory, true) || !paint()) {
        return PropertyGridLayoutFailed;
    }

    Element* notes = row(DetailsNotesKey);
    Element* tags = row(DetailsTagsKey);
    auto notesBounds = notes ? notes->GetGeometry().WindowBounds()
                             : Result<Box2<float>>::Failure(ErrorCode::NotFound);
    auto tagsBounds = tags ? tags->GetGeometry().WindowBounds()
                           : Result<Box2<float>>::Failure(ErrorCode::NotFound);
    if (!notesBounds || !tagsBounds ||
        !(notes->GetGeometry().size.y > tags->GetGeometry().size.y) ||
        !(notesBounds.Value().min.y >= tagsBounds.Value().max.y)) {
        return PropertyGridLayoutFailed;
    }

    // 269: 낱말 AND·조상 펼침·맞은 글자 강조·빈 결과·검색 끝 펼침 복원.
    if (!grid.SetExpanded(DetailsRenderingCategory, false) || !grid.SetSearchText("shadow bias") ||
        !paint() || !grid.IsItemVisible(DetailsShadowBiasKey) ||
        grid.IsItemVisible(DetailsCastShadowKey) || grid.IsItemVisible(DetailsLocationKey) ||
        !grid.IsExpanded(DetailsRenderingCategory)) {
        return PropertyGridSearchFailed;
    }

    Element* bias = row(DetailsShadowBiasKey);
    TextLabel* biasName = bias ? FindLabel(*bias, "Shadow Bias") : nullptr;
    bool highlighted = false;
    if (biasName) {
        for (const LabelDecoration& decoration : biasName->Decorations()) {
            highlighted |= static_cast<bool>(decoration.highlight);
        }
    }

    if (!highlighted || !grid.SetSearchText("shadow zebra") || !paint() ||
        grid.IsItemVisible(DetailsShadowBiasKey) || !grid.EmptyMessage() ||
        grid.EmptyMessage()->GetVisibility() == Visibility::Collapsed) {
        return PropertyGridSearchFailed;
    }

    if (!grid.SetSearchText({}) || !paint() || grid.IsExpanded(DetailsRenderingCategory) ||
        !grid.IsItemVisible(DetailsLocationKey) ||
        grid.EmptyMessage()->GetVisibility() != Visibility::Collapsed ||
        !grid.SetExpanded(DetailsRenderingCategory, true) || !paint()) {
        return PropertyGridSearchFailed;
    }

    // 270: 다른 값의 되돌리기 → 원본 콜백, 다시 묶인 행은 같음. 편집 조건 끔 → 이름·값 비활성.
    rotation = row(DetailsRotationKey);
    ResetToDefaultButton* reset = rotation ? FindActive<ResetToDefaultButton>(*rotation) : nullptr;
    const Optional<Vec2> resetPoint = Center(reset);
    if (!reset || !reset->Differs() || !reset->IsEnabled() || !resetPoint ||
        !Click(app, *resetPoint) || data.rotation[1] != 0.0 || !paint()) {
        return PropertyGridResetFailed;
    }

    // 같아진 행의 되돌리기는 자리만 남는다(빈 아이콘·비활성 — 열 맞춤).
    rotation = row(DetailsRotationKey);
    reset = rotation ? FindActive<ResetToDefaultButton>(*rotation) : nullptr;
    if (!reset || reset->Differs() || reset->IsEnabled()) {
        return PropertyGridResetFailed;
    }

    if (!grid.SetExpanded(DetailsAppearanceCategory, true) || !paint()) {
        return PropertyGridResetFailed;
    }

    Element* glow = row(DetailsGlowKey);
    CheckBox* glowCondition = glow ? FindActive<CheckBox>(*glow) : nullptr;
    SpinBox* glowValue = glow ? FindActive<SpinBox>(*glow) : nullptr;
    TextLabel* glowName = glow ? FindLabel(*glow, "Glow Amount") : nullptr;
    if (!glowCondition || !glowValue || !glowName || glowValue->IsEnabled() ||
        !(glowName->GetRenderOpacity() < 1.0f)) {
        return PropertyGridResetFailed;
    }

    const Optional<Vec2> conditionPoint = Center(glowCondition);
    if (!conditionPoint || !Click(app, *conditionPoint) || !paint() || !data.glowEnabled ||
        !glowValue->IsEnabled() || glowName->GetRenderOpacity() != 1.0f) {
        return PropertyGridResetFailed;
    }

    // 271: 고급 행 누름 → 고급 항목, 검색 중 강제 펼침, 수정된 것만 보기.
    // 다른 범주를 접어 Rendering 행들이 격자 안에 보이게 하고 그 행을 창 안으로 옮긴다.
    const uint64 advancedRow = DetailsRenderingCategory | PropertyGridAdvancedKeyBit;
    if (!grid.SetExpanded(DetailsTransformCategory, false) ||
        !grid.SetExpanded(DetailsAppearanceCategory, false) ||
        !grid.SetExpanded(DetailsArraysCategory, false) || !paint() || !row(advancedRow) ||
        !Reveal(app, *row(advancedRow), viewport)) {
        return PropertyGridAdvancedFailed;
    }

    // 펼침 행은 누름(Down)에서 바뀐다 — 뗌은 처리하지 않는다(UE 범주 행과 같다).
    const auto press = [&app](Vec2 point) noexcept {
        auto down = app.RoutePointer({PointerEventType::Down, point});
        auto up = app.RoutePointer({PointerEventType::Up, point});
        return down && down.Value() && up;
    };
    const Optional<Vec2> advancedPoint = Center(row(advancedRow));
    if (grid.IsItemVisible(DetailsCastShadowKey) || !advancedPoint || !press(*advancedPoint) ||
        !paint() || !grid.IsItemVisible(DetailsCastShadowKey) ||
        !grid.IsAdvancedExpanded(DetailsRenderingCategory)) {
        return PropertyGridAdvancedFailed;
    }

    if (!grid.SetAdvancedExpanded(DetailsRenderingCategory, false) ||
        !grid.SetSearchText("level of detail") || !paint() ||
        !grid.IsItemVisible(DetailsLodScaleKey) ||
        !grid.IsAdvancedForced(DetailsRenderingCategory) || !grid.SetSearchText({}) || !paint() ||
        grid.IsItemVisible(DetailsLodScaleKey)) {
        return PropertyGridAdvancedFailed;
    }

    PropertyGridViewOptions modified{};
    modified.showOnlyModified = true;
    if (!grid.SetExpanded(DetailsTransformCategory, true) || !grid.SetViewOptions(modified) ||
        !paint() || !grid.IsItemVisible(DetailsLocationKey) ||
        grid.IsItemVisible(DetailsRotationKey) || grid.IsItemVisible(DetailsVisibleKey) ||
        !grid.SetViewOptions({}) || !paint() || !grid.IsItemVisible(DetailsRotationKey)) {
        return PropertyGridAdvancedFailed;
    }

    // "Go to error"는 고급 LOD Scale을 펼쳐 보이고 강조한다(단추를 창 안으로 옮긴다).
    if (!page.detailsGoToError || !Reveal(app, *page.detailsGoToError, viewport) || !paint()) {
        return PropertyGridAdvancedFailed;
    }

    const Optional<Vec2> errorPoint = Center(page.detailsGoToError.Get());
    if (!errorPoint || !Click(app, *errorPoint) || !paint() ||
        !grid.IsItemVisible(DetailsLodScaleKey) || !grid.HighlightedItem() ||
        *grid.HighlightedItem() != DetailsErrorKey || !grid.HighlightItem(0) ||
        !grid.SetAdvancedExpanded(DetailsRenderingCategory, false) || !paint()) {
        return PropertyGridAdvancedFailed;
    }

    // 272: 머리 문구 복수형, 더하기(원소 넷), 원소 메뉴 Duplicate(원소 다섯), 비우기(원소 0).
    if (!grid.SetExpanded(DetailsTransformCategory, false) ||
        !grid.SetExpanded(DetailsRenderingCategory, false) ||
        !grid.SetExpanded(DetailsArraysCategory, true) || !grid.SetExpanded(DetailsTagsKey, true) ||
        !Reveal(app, grid, viewport) || !paint()) {
        return PropertyGridArrayFailed;
    }

    // 원소 이름 "Index"는 배열 머리 이름보다 안쪽이다(들여쓰기 띠). 누를 행을 창 안으로 옮긴다.
    if (!row(DetailsTagsKey) || !Reveal(app, *row(DetailsTagsKey), viewport) || !paint()) {
        return PropertyGridArrayFailed;
    }

    tags = row(DetailsTagsKey);
    Element* firstTag = row(DetailsTagsElementBase);
    TextLabel* tagsName = tags ? FindLabel(*tags, "Tags") : nullptr;
    TextLabel* indexName = firstTag ? FindLabel(*firstTag, PropertyGridIndexLabel) : nullptr;
    if (!tags || !FindLabel(*tags, "3 Array elements") || !tagsName || !indexName ||
        !(left(indexName) > left(tagsName)) || !grid.IsItemVisible(DetailsTagsElementBase + 2)) {
        return PropertyGridArrayFailed;
    }

    // 값 칸(분할 막대의 둘째 칸 — 원소 메뉴·비우기 단추를 찾는다)이다. 더하기는 격자 접근자다.
    const auto valueColumn = [](Element* line) noexcept -> Element* {
        Splitter* columns = line ? FindActive<Splitter>(*line) : nullptr;
        return columns && columns->ChildCount() > 1 ? columns->ChildAt(1) : nullptr;
    };
    const Optional<Vec2> addPoint = Center(grid.ArrayAddButton(DetailsTagsKey));
    if (!addPoint || !Click(app, *addPoint) || data.tags.Size() != 4 || !paint() ||
        !grid.IsItemVisible(DetailsTagsElementBase + 3)) {
        return PropertyGridArrayFailed;
    }

    tags = row(DetailsTagsKey);
    if (!tags || !FindLabel(*tags, "4 Array elements")) {
        return PropertyGridArrayFailed;
    }

    Element* firstValue = valueColumn(row(DetailsTagsElementBase));
    MenuAnchor* elementMenu = firstValue ? FindActive<MenuAnchor>(*firstValue) : nullptr;
    const Optional<Vec2> menuPoint = Center(elementMenu);
    if (!menuPoint || !Click(app, *menuPoint) || !paint() || !elementMenu->IsOpen()) {
        return PropertyGridArrayFailed;
    }

    // 원소 메뉴의 Duplicate를 누른다(Insert·Delete·Duplicate 순서).
    auto* elementPanel = elementMenu->MenuContent()
                             ? StaticElementCast<MenuPanel>(elementMenu->MenuContent())
                             : nullptr;
    MenuRow* duplicate = nullptr;
    for (usize i = 0; elementPanel && i < elementPanel->ChildCount(); ++i) {
        auto* entry = ElementCast<MenuRow>(elementPanel->ChildAt(i));
        if (entry && entry->LabelText() == "Duplicate") {
            duplicate = entry;
        }
    }

    const Optional<Vec2> duplicatePoint = Center(duplicate);
    if (!duplicatePoint || !Click(app, *duplicatePoint) || data.tags.Size() != 5 || !paint() ||
        !grid.IsItemVisible(DetailsTagsElementBase + 4) || !row(DetailsTagsKey) ||
        !FindLabel(*row(DetailsTagsKey), "5 Array elements")) {
        return PropertyGridArrayFailed;
    }

    // 비우기(값 칸 둘째 버튼)는 원소를 모두 지운다.
    usize clearIndex = 1;
    Element* tagsValue = valueColumn(row(DetailsTagsKey));
    Button* clear = tagsValue ? FindButton(*tagsValue, clearIndex) : nullptr;
    const Optional<Vec2> clearPoint = Center(clear);
    if (!clearPoint || !Click(app, *clearPoint) || !data.tags.IsEmpty() || !paint() ||
        grid.IsItemVisible(DetailsTagsElementBase) || !row(DetailsTagsKey) ||
        !FindLabel(*row(DetailsTagsKey), "0 Array elements")) {
        return PropertyGridArrayFailed;
    }

    // 여러 대상 흉내: 배열 머리가 "Multiple Values"를 보이고 원소를 숨긴다.
    if (!page.detailsMultiple || !Reveal(app, *page.detailsMultiple, viewport) || !paint()) {
        return PropertyGridArrayFailed;
    }

    const Optional<Vec2> multiplePoint = Center(page.detailsMultiple.Get());
    if (!multiplePoint || !Click(app, *multiplePoint) || !paint() || !data.multiple ||
        !row(DetailsTagsKey) || !FindLabel(*row(DetailsTagsKey), PropertyGridMultipleValues) ||
        grid.IsItemVisible(DetailsTagsElementBase) || !Click(app, *multiplePoint) || !paint() ||
        data.multiple) {
        return PropertyGridArrayFailed;
    }

    if (!page.details->Initialize() || !grid.Refresh() || !paint()) {
        return PropertyGridArrayFailed;
    }

    return 0;
}

// 창 주의 행(39.1절)을 거친다: Window Flash는 창 주의 서비스의 제목 막대 반짝임을, Request
// Attention은 지연 뒤 작업 표시줄 주의(UntilActivated)를 부른다. 실제 창 대신 기록 서비스를 단다.
bool VerifyWindowFlash(Allocator& allocator, Application& app, const WidgetsPage& page,
                       ManualClock& clock, const Geometry& viewport) noexcept {
    class RecordingAttention final : public WindowAttentionService {
    public:
        Result<void> FlashTitleBar() noexcept override {
            ++flashes;
            return Result<void>::Success();
        }

        Result<void> DrawAttention(WindowAttentionRequest request) noexcept override {
            last = request;
            ++requests;
            return Result<void>::Success();
        }

        uint32 flashes = 0;
        uint32 requests = 0;
        WindowAttentionRequest last = WindowAttentionRequest::Stop;
    };

    const WindowFlashSamples& samples = page.windowFlash;
    auto probe = SharedPtr<RecordingAttention>::TryMake(allocator);
    if (!probe || !samples.flash || !samples.attention ||
        !app.SetWindowAttentionService(probe.Value())) {
        return false;
    }

    RecordingAttention& record = *probe.Value();
    bool ok = Reveal(app, *samples.flash, viewport);
    const auto flashAt = ok ? Center(samples.flash.Get()) : Optional<Vec2>{};
    ok = flashAt && Click(app, *flashAt) && record.flashes == 1;
    const auto attentionAt = ok ? Center(samples.attention.Get()) : Optional<Vec2>{};
    ok = ok && attentionAt && Click(app, *attentionAt) && record.requests == 0;
    // 지연(3초)이 지나면 한 번 부른다.
    constexpr double AttentionWaitSeconds = 3.2;
    constexpr double AttentionStepSeconds = 0.1;
    for (double done = 0; ok && done < AttentionWaitSeconds; done += AttentionStepSeconds) {
        clock.Advance(AttentionStepSeconds);
        app.BeginFrame();
        ok = static_cast<bool>(app.UpdatePaintCache(viewport, 1));
    }

    ok = ok && record.requests == 1 && record.last == WindowAttentionRequest::UntilActivated;
    // 실제 창 서비스가 없는 시험 앱이라 떼어 둔다.
    if (!app.SetWindowAttentionService({})) {
        return false;
    }

    return ok;
}

// Lists 탭(39.2절)을 거친다: Add·Remove 뒤 세 보기 항목, Multi에서 SelectAll, 열 머리 정렬(내림차순
// 첫 행), Always 막대 보임. 끝나면 Widgets 탭으로 돌아간다.
bool VerifyLists(Application& app, DockManager& area, const ListsPage& page,
                 const Geometry& viewport) noexcept {
    ListsSample* sample = page.sample.Get();
    const auto paint = [&app, &viewport]() noexcept {
        return static_cast<bool>(app.UpdatePaintCache(viewport, 1));
    };
    const auto press = [&app](const Element* element) noexcept {
        const auto at = Center(element);
        return at && Click(app, *at);
    };
    if (!sample || !area.ActivateTab(GalleryWindow::ListsTab) || !paint()) {
        return false;
    }

    // Add는 끝에 하나 더하고 세 보기가 그 항목을 찾는다. Remove는 하나 뺀다.
    const usize before = sample->numbers.Size();
    if (!press(sample->add.Get()) || !paint() || sample->numbers.Size() != before + 1) {
        return false;
    }

    const uint64 added = sample->numbers.At(before).key;
    for (usize i = 0; i < sample->ViewCount(); ++i) {
        if (!sample->ViewAt(i)->FindIndex(added)) {
            return false;
        }
    }

    // Remove는 가운데 항목을 빼고 세 보기 어디에도 그 항목이 남지 않는다.
    const uint64 removed = sample->numbers.At(sample->numbers.Size() / 2).key;
    if (!press(sample->remove.Get()) || !paint() || sample->numbers.Size() != before) {
        return false;
    }

    for (usize i = 0; i < sample->ViewCount(); ++i) {
        if (sample->ViewAt(i)->FindIndex(removed)) {
            return false;
        }
    }

    // Multi(콤보 3번)면 SelectAll이 모두 고른다.
    constexpr int32 MultiIndex = 3;
    if (!sample->selection->Select(MultiIndex) || !sample->list->SelectAll() || !paint() ||
        sample->list->SelectedKeys().Size() != sample->numbers.Size()) {
        return false;
    }

    // 값 열을 두 번 정렬 요청하면 내림차순이다 — 첫 행은 값이 가장 큰 행이다.
    constexpr usize ValueColumn = static_cast<usize>(ColumnTableColumn::Value);
    sample->header->RequestSort(ValueColumn);
    sample->header->RequestSort(ValueColumn);
    if (!paint() || sample->header->GetSortMode(ValueColumn) != ColumnSortMode::Descending) {
        return false;
    }

    uint32 largest = 0;
    for (uint32 row = 1; row < ColumnTableRowCount; ++row) {
        if (ColumnTable::ValueOf(row) > ColumnTable::ValueOf(largest)) {
            largest = row;
        }
    }

    if (sample->columns->RowCount() == 0 ||
        sample->columns->ItemAtRow(0).key != ColumnTable::KeyOf(largest)) {
        return false;
    }

    // Always Show Scroll Bar를 켜면 넘치지 않는 타일 보기도 막대가 보인다. 다시 끈다.
    if (!press(sample->alwaysShowBar.Get()) || !paint() || !sample->tiles->IsScrollbarVisible() ||
        !press(sample->alwaysShowBar.Get()) || !paint() || sample->tiles->IsScrollbarVisible()) {
        return false;
    }

    return area.ActivateTab(GalleryWindow::WidgetsTab) && paint();
}

// Game UI 탭(39.3.3절)을 거친다: 화면 스택 Push 둘·Back 하나, 대기열 Enqueue 둘·Dismiss, 탭 바꿈 뒤
// 페이지, 캐러셀 다음 페이지, 원형 상자 Add, safe zone inset 뒤 내용 자리. 끝나면 Widgets 탭으로.
bool VerifyGameUi(Application& app, DockManager& area, const GameUiPage& page,
                  const Geometry& viewport) noexcept {
    GameUiSample* sample = page.sample.Get();
    const auto paint = [&app, &viewport]() noexcept {
        return static_cast<bool>(app.UpdatePaintCache(viewport, 1));
    };
    const auto press = [&](const SharedPtr<Button>& button) noexcept {
        if (!button || !Reveal(app, *button, viewport)) {
            return false;
        }

        const auto at = Center(button.Get());
        return at && Click(app, *at) && paint();
    };
    if (!sample || !area.ActivateTab(GalleryWindow::GameUiTab) || !paint()) {
        return false;
    }

    if (!press(sample->push) || !press(sample->push) || sample->stack->ScreenCount() != 2 ||
        !press(sample->back) || sample->stack->ScreenCount() != 1) {
        return false;
    }

    // 대기열은 먼저 넣은 화면을 보이고, Dismiss 뒤에는 다음 화면을 보인다.
    if (!press(sample->enqueue) || !press(sample->enqueue) || sample->queue->ScreenCount() != 2) {
        return false;
    }

    const ObjectHandle firstNotice = sample->queue->ScreenAt(0);
    const ObjectHandle secondNotice = sample->queue->ScreenAt(1);
    if (sample->queue->ActiveScreen() != firstNotice || !press(sample->dismiss) ||
        sample->queue->ScreenCount() != 1 || sample->queue->ActiveScreen() != secondNotice) {
        return false;
    }

    GalleryWidgetHost& host = sample->host;
    ObjectRegistry& objects = host.Objects();
    // 탭 막대의 둘째 단추(Controls)를 누르면 둘째 페이지다.
    usize tabButton = 1;
    Button* controls = sample->tabElement ? FindButton(*sample->tabElement, tabButton) : nullptr;
    uint32 tabIndex = 0;
    const bool revealed = controls && Reveal(app, *controls, viewport);
    const auto tabAt = revealed ? Center(controls) : Optional<Vec2>{};
    if (!tabAt || !Click(app, *tabAt) || !paint() ||
        !host.Edit<WidgetSwitcherWidget>(sample->tabPages,
                                         [&tabIndex](WidgetSwitcherWidget& pages) noexcept {
                                             tabIndex = pages.ActiveIndex();
                                             return Result<void>::Success();
                                         }) ||
        tabIndex != 1) {
        return false;
    }

    uint32 carouselIndex = 0;
    if (!press(sample->nextPage) ||
        !host.Edit<CarouselWidget>(sample->carousel,
                                   [&carouselIndex](CarouselWidget& pages) noexcept {
                                       carouselIndex = pages.ActiveIndex();
                                       return Result<void>::Success();
                                   }) ||
        carouselIndex != 1) {
        return false;
    }

    const uint32 entriesBefore = sample->entries;
    if (!press(sample->addEntry) || sample->entries != entriesBefore + 1 ||
        !host.Edit<DynamicEntryBoxWidget>(
            sample->entryBox, [&](DynamicEntryBoxWidget& box) noexcept {
                auto last = box.EntryAt(objects, entriesBefore);
                return last ? Result<void>::Success() : Result<void>::Failure(last.Error());
            })) {
        return false;
    }

    // inset을 주면 안쪽 내용이 그만큼 비켜난다.
    constexpr float SafeInset = 24.0f;
    if (!sample->safeContent || !sample->safeZoneElement ||
        !Reveal(app, *sample->safeZoneElement, viewport)) {
        return false;
    }

    const float before = sample->safeContent->GetGeometry().layout.Apply({}).x;
    if (!host.Edit<SafeZoneWidget>(sample->safeZone,
                                   [](SafeZoneWidget& zone) noexcept {
                                       return zone.SetSafeInsets(
                                           Vec4{SafeInset, SafeInset, SafeInset, SafeInset});
                                   }) ||
        !paint() || sample->safeContent->GetGeometry().layout.Apply({}).x < before + SafeInset) {
        return false;
    }

    return area.ActivateTab(GalleryWindow::WidgetsTab) && paint();
}

// Game UI 탭 GL1d 행(39.7절)을 거친다: Gamepad 단추 뒤 게임패드 안내만 보임, 객체 목록 Add(새
// 항목을 고름)·Remove, 모델 슬라이더를 누르면 묶인 진행 막대가 모델 값과 같음, Play 뒤 애니메이션이
// 끝나면 불투명도 끝 값·글자 이동 끝 값·재생 끝남.
bool VerifyGameUiMore(Application& app, DockManager& area, const GameUiPage& page,
                      ManualClock& clock, const Geometry& viewport) noexcept {
    GameUiSample* sample = page.sample.Get();
    const auto fail = [](StringView step) noexcept {
        Log::Error(LogGallerySelfTest, "Game UI {Step} check failed", step);
        return false;
    };
    const auto paint = [&app, &viewport]() noexcept {
        return static_cast<bool>(app.UpdatePaintCache(viewport, 1));
    };
    const auto press = [&](const SharedPtr<Button>& button) noexcept {
        if (!button || !Reveal(app, *button, viewport)) {
            return false;
        }

        const auto at = Center(button.Get());
        return at && Click(app, *at) && paint();
    };
    if (!sample || !area.ActivateTab(GalleryWindow::GameUiTab) || !paint()) {
        return fail("tab");
    }

    // 장치: Gamepad를 고르면 게임패드 안내만 보인다.
    constexpr usize GamepadIndex = static_cast<usize>(ScreenInputDevice::Gamepad);
    if (!press(sample->deviceButtons[GamepadIndex])) {
        return fail("device button");
    }

    for (usize device = 0; device < ScreenInputDeviceCount; ++device) {
        const bool shown = sample->deviceHints[device]->GetVisibility() != Visibility::Collapsed;
        if (shown != (device == GamepadIndex)) {
            return fail("device hint");
        }
    }

    // 객체 목록: Add는 새 항목을 더하고 고르며, Remove Last는 하나 뺀다.
    GalleryWidgetHost& host = sample->host;
    usize count = 0;
    ObjectHandle last{};
    ObjectHandle selected{};
    const auto readList = [&]() noexcept {
        return static_cast<bool>(
            host.Edit<ListViewWidget>(sample->objectList, [&](ListViewWidget& list) noexcept {
                const Span<const ObjectHandle> items = list.Items();
                count = items.Size();
                last = count != 0 ? items[count - 1] : ObjectHandle{};
                selected = list.SelectedItem();
                return Result<void>::Success();
            }));
    };
    if (!readList() || count == 0) {
        return fail("object list");
    }

    const usize items = count;
    if (!press(sample->addItem) || !readList() || count != items + 1 || selected != last) {
        return fail("object list add");
    }

    if (!press(sample->removeItem) || !readList() || count != items) {
        return fail("object list remove");
    }

    // 값 바인딩: 모델 슬라이더 오른쪽 끝 가까이를 누르면 모델 값이 바뀌고 진행 막대가 같은 값이다.
    if (!sample->modelSlider || !Reveal(app, *sample->modelSlider, viewport)) {
        return fail("binding slider");
    }

    constexpr float SliderPressFraction = 0.9f;
    constexpr float SliderPressMiddle = 0.5f;
    const Geometry& track = sample->modelSlider->GetGeometry();
    const Vec2 near =
        track.render.Apply({track.size.x * SliderPressFraction, track.size.y * SliderPressMiddle});
    float modelValue = 0;
    float boundValue = -1;
    const bool pressed = Click(app, near) && paint();
    const bool readModel =
        pressed &&
        host.Edit<SliderWidget>(sample->model, [&modelValue](SliderWidget& slider) noexcept {
            modelValue = slider.Value();
            return Result<void>::Success();
        });
    const bool readBar =
        readModel && host.Edit<ProgressBarWidget>(sample->boundProgress,
                                                  [&boundValue](ProgressBarWidget& bar) noexcept {
                                                      boundValue = bar.Value();
                                                      return Result<void>::Success();
                                                  });
    if (!readBar || modelValue <= 0 || boundValue != modelValue) {
        return fail("value binding");
    }

    // 애니메이션: Play 뒤 길이보다 조금 더 지나면 끝 값이고 재생이 끝났다.
    constexpr double AnimationSlackSeconds = 0.2;
    constexpr double AnimationStepSeconds = 1.0 / 30.0;
    if (!press(sample->playForward)) {
        return fail("animation play");
    }

    for (double done = 0; done < GameUiAnimationSeconds + AnimationSlackSeconds;
         done += AnimationStepSeconds) {
        clock.Advance(AnimationStepSeconds);
        app.BeginFrame();
        if (!paint()) {
            return fail("animation frame");
        }
    }

    float moved = 0;
    float opacity = 0;
    const bool readLabel = static_cast<bool>(host.Edit<TextLabelWidget>(
        sample->animatedLabel, [&moved](TextLabelWidget& label) noexcept {
            moved = label.GetRenderTransform().translation.x;
            return Result<void>::Success();
        }));
    const bool readOwner =
        readLabel &&
        host.Edit<UserWidget>(sample->animated, [&opacity](UserWidget& owner) noexcept {
            opacity = owner.GetRenderOpacity();
            return Result<void>::Success();
        });
    if (!readOwner || moved != GameUiAnimationTravel || opacity != GameUiAnimationEndOpacity ||
        !sample->player || sample->player->Status() != WidgetAnimationStatus::Ended) {
        return fail("animation end");
    }

    return area.ActivateTab(GalleryWindow::WidgetsTab) && paint();
}

// UI Material 묶음(Docs/Design/UiToolkit 41.15절 b7b1): Effects 탭을 띄우면 ticker가 걸리고 진행
// 막대 트랙이 재생되며, 1초 뒤 Progress가 절반이다(트랙 이름이 위젯 호스트 pool에서 찾아졌다). 다른
// 탭으로 옮기면 ticker·재생이 멈추고(숨은 탭이 창을 다시 그리지 않는다), 다시 띄우면 다시 건다.
// 쿠킹이 없으면 안내 글자다.
bool VerifyUiMaterialRows(Application& app, DockManager& area, const EffectsPage& page,
                          ManualClock& clock, const Geometry& viewport) noexcept {
    constexpr double TrackStepSeconds = 1.0 / 30.0;
    constexpr double TrackCheckSeconds = 1.0;
    constexpr double TrackHalfTolerance = 0.05;
    const UiMaterialSample* sample = page.materials.Get();
    const auto fail = [](StringView step) noexcept {
        Log::Error(LogGallerySelfTest, "UI Material rows {Step} check failed", step);
        return false;
    };
    const auto frame = [&app, &clock, &viewport](double seconds) noexcept {
        clock.Advance(seconds);
        app.BeginFrame();
        return static_cast<bool>(app.UpdatePaintCache(viewport, 1));
    };
    if (!sample) {
        return fail("sample");
    }

    if (!sample->ticker) {
        return sample->notice ? true : fail("notice");
    }

    if (!area.ActivateTab(GalleryWindow::EffectsTab) || !frame(0)) {
        return fail("tab");
    }

    if (!sample->ticker->IsTicking() || !sample->progressPlayer) {
        return fail("ticker attach");
    }

    for (double done = 0; done < TrackCheckSeconds; done += TrackStepSeconds) {
        if (!frame(TrackStepSeconds)) {
            return fail("track frame");
        }
    }

    // 트랙이 넣은 Progress(0 -> 1, 2초)를 brush 인스턴스에서 읽는다.
    double progress = -1;
    if (sample->host != nullptr && sample->progressBrush) {
        auto name = sample->host->Names().TryIntern("Progress");
        auto slot = name ? sample->progressBrush->FindSlot(name.Value())
                         : Result<uint32>::Failure(name.Error());
        if (slot) {
            progress = sample->progressBrush->Instance().Parameters()[slot.Value()].defaults[0];
        }
    }

    const double half = TrackCheckSeconds / static_cast<double>(UiMaterialProgressSeconds);
    if (progress < half - TrackHalfTolerance || progress > half + TrackHalfTolerance) {
        Log::Error(LogGallerySelfTest, "UI Material progress track value {Value} after 1 s",
                   progress);
        return fail("progress track");
    }

    // 숨은 탭은 멈춘다(다음 프레임 시작의 ticker가 놓는다).
    if (!area.ActivateTab(GalleryWindow::WidgetsTab) || !frame(0) || !frame(TrackStepSeconds) ||
        sample->ticker->IsTicking() || sample->progressPlayer) {
        return fail("hidden tab stop");
    }

    // 다시 보이면 숨은 동안의 간격 타이머가 다시 건다(배치 캐시로 Arrange가 오지 않아도).
    if (!area.ActivateTab(GalleryWindow::EffectsTab) ||
        !frame(MaterialTickerHiddenPollSeconds + TrackStepSeconds) ||
        !sample->ticker->IsTicking() || !sample->progressPlayer) {
        return fail("tab reattach");
    }

    return area.ActivateTab(GalleryWindow::WidgetsTab) && frame(0) && frame(TrackStepSeconds) &&
           !sample->ticker->IsTicking();
}

// 에디터 기본 부품(Docs/Design/UiToolkit 31.8절): 세그먼트(누름·다시 누름·→), 링크(올림 실선·Hand·
// 누름), 오류 글자(펼침 0.15초 주입 시계·오류 아이콘 자리), 동작 버튼(콤보 메뉴), 펼침 영역(누름·
// 애니메이션·Space), 트리 화살표(Shift 재귀·다시 펼침 — Outliner), 제안 상자(목록·↓·Escape), 편집
// 콤보(이름 바꾸기 확인).
int VerifyEditorBasics(Application& app, DockManager& area, const WidgetsPage& page,
                       OutlinerView* outliner, ManualClock& clock,
                       const Geometry& viewport) noexcept {
    const EditorBasicsSamples& basics = page.editorBasics;
    const auto paint = [&app, &viewport]() noexcept {
        return static_cast<bool>(app.UpdatePaintCache(viewport, 1));
    };
    const auto frame = [&](double seconds) noexcept {
        clock.Advance(seconds);
        app.BeginFrame();
        return paint();
    };
    // 애니메이션을 끝까지 돌린다(Application이 프레임 간격을 자르므로 작은 걸음으로).
    const auto settle = [&](double seconds) noexcept {
        for (double done = 0; done <= seconds; done += BasicsFrameStepSeconds) {
            if (!frame(BasicsFrameStepSeconds)) {
                return false;
            }
        }

        return true;
    };
    const auto pointer = [&app](PointerEventType type, Vec2 at) noexcept {
        return static_cast<bool>(app.RoutePointer({type, at}));
    };
    const auto press = [&](Vec2 at) noexcept {
        return pointer(PointerEventType::Down, at) && pointer(PointerEventType::Up, at);
    };
    const auto key = [&app](input::Key pressed) noexcept {
        return static_cast<bool>(app.RouteKey(0, input::InputEvent::KeyDown(pressed))) &&
               static_cast<bool>(app.RouteKey(0, input::InputEvent::KeyUp(pressed)));
    };
    if (!basics.segmented || !basics.hyperlink || !basics.errorText || !basics.actions[2] ||
        !basics.expandable || !basics.suggestion || !basics.editableCombo || !outliner ||
        !area.ActivateTab(GalleryWindow::WidgetsTab) || !paint()) {
        return SegmentedFailed;
    }

    // 250: 둘째 칸 누름 → 그 값, 다시 눌러도 그대로, 초점을 받고 → 는 셋째 칸.
    SegmentedControl& segmented = *basics.segmented;
    const auto segmentAt = [&segmented](usize index) noexcept {
        return Center(segmented.Segment(index));
    };
    const auto valueIs = [&segmented](uint64 value) noexcept {
        return segmented.Value().HasValue() && *segmented.Value() == value;
    };
    if (!Reveal(app, segmented, viewport) || !segmentAt(1) || !press(*segmentAt(1)) ||
        !valueIs(1) || !press(*segmentAt(1)) || !valueIs(1) || !app.SetFocus(0, segmented) ||
        !key(input::Key::Right) || !valueIs(2)) {
        return SegmentedFailed;
    }

    // 251: 올림 실선 밑줄·Hand 커서, 누름은 콜백을 부른다.
    Hyperlink& link = *basics.hyperlink;
    const Optional<Vec2> linkAt = Center(&link);
    const uint32 navigations = *basics.navigations;
    if (!Reveal(app, link, viewport) || !linkAt ||
        link.CurrentUnderline() != LabelUnderline::Dotted ||
        !pointer(PointerEventType::Move, *Center(&link)) ||
        link.CurrentUnderline() != LabelUnderline::Solid ||
        app.QueryMouseCursor(*Center(&link)) != input::MouseCursor::Hand ||
        !press(*Center(&link)) || *basics.navigations != navigations + 1) {
        return HyperlinkFailed;
    }

    // 252: 오류를 지웠다 다시 정하면 0.15초 펼친다. 오류 아이콘은 지워도 자리를 둔다(Hidden).
    InlineErrorText& error = *basics.errorText;
    ErrorHint& hint = *basics.errorHint;
    if (!error.SetError(Text()) || error.GetVisibility() != Visibility::Collapsed ||
        !error.SetError(Text::FromValue("Name is required")) || !error.Rollout()->IsAnimating() ||
        !frame(0) || !settle(ErrorRolloutSeconds) || error.Rollout()->Scale() != 1 ||
        !hint.SetError(Text()) || hint.GetVisibility() != Visibility::Hidden ||
        !hint.SetError(Text::FromValue("Invalid character")) ||
        hint.GetVisibility() != Visibility::Visible) {
        return ErrorTextFailed;
    }

    // 253: Positive 버튼은 메뉴를 여는 콤보다.
    ActionButton& add = *basics.actions[2];
    if (!Reveal(app, add, viewport) || !add.IsCombo() || !add.Icon() || !Center(&add) ||
        !press(*Center(&add)) || !add.IsOpen()) {
        return ActionButtonFailed;
    }

    add.Close();
    // 254: 머리 누름은 접고(애니메이션 끝에 본문 접힘), Space는 다시 펼친다.
    ExpandableArea& expandable = *basics.expandable;
    if (!paint() || !Reveal(app, expandable, viewport) || !expandable.IsExpanded() ||
        !Center(expandable.HeaderButton()) || !press(*Center(expandable.HeaderButton())) ||
        expandable.IsExpanded() || !frame(0) ||
        !settle(DefaultExpandableAreaStyle().rolloutSeconds) ||
        expandable.Rollout()->GetVisibility() != Visibility::Collapsed ||
        !app.SetFocus(0, *expandable.HeaderButton()) || !key(input::Key::Space) ||
        !expandable.IsExpanded() || !frame(0) ||
        !settle(DefaultExpandableAreaStyle().rolloutSeconds) ||
        expandable.Rollout()->Scale() != 1) {
        return ExpandableFailed;
    }

    // 256: 'S'를 치면 목록이 열리고, ↓는 첫 제안, Escape는 원문으로 닫는다.
    SuggestionTextBox& suggestion = *basics.suggestion;
    if (!paint() || !Reveal(app, suggestion, viewport) || !app.SetFocus(0, *suggestion.Box()) ||
        !app.RouteKey(0, input::InputEvent::Text('S')) || !suggestion.IsShowingSuggestions() ||
        !key(input::Key::Down) || suggestion.GetText() != "Stat FPS" || !key(input::Key::Escape) ||
        suggestion.GetText() != "S" || suggestion.IsShowingSuggestions()) {
        return SuggestionFailed;
    }

    // 257: 이름 바꾸기 버튼 → 편집 상자, 확인 버튼 → 알림 한 번.
    EditableComboBox& presets = *basics.editableCombo;
    const uint32 renames = *basics.renames;
    if (!suggestion.SetText({}) || !paint() || !Reveal(app, presets, viewport) ||
        !Center(presets.RenameButton()) || !press(*Center(presets.RenameButton())) ||
        !presets.IsRenaming() || !paint() || !Center(presets.ConfirmButton()) ||
        !press(*Center(presets.ConfirmButton())) || presets.IsRenaming() ||
        *basics.renames != renames + 1) {
        return EditableComboFailed;
    }

    // 255: Outliner의 World 화살표 — Shift+누름은 World와 모든 자손을 접고, 다시 누르면 World만
    // 펼친다.
    if (!area.ActivateTab(GalleryWindow::OutlinerTab) || !paint()) {
        return ExpanderFailed;
    }

    TreeView& tree = *outliner->Tree();
    const uint64 world = outliner->Model().WorldId();
    const uint64 lighting = OutlinerKey(*outliner, "Lighting");
    OutlinerRow* worldRow = outliner->RowFor(world);
    const Optional<Vec2> arrow = worldRow ? worldRow->ExpanderPoint() : Optional<Vec2>{};
    if (!arrow || !tree.IsExpanded(world) || !tree.IsExpanded(lighting) ||
        !app.RouteKey(0, input::InputEvent::KeyDown(input::Key::LeftShift)) || !press(*arrow) ||
        !app.RouteKey(0, input::InputEvent::KeyUp(input::Key::LeftShift)) ||
        tree.IsExpanded(world) || tree.IsExpanded(lighting) || !paint()) {
        return ExpanderFailed;
    }

    worldRow = outliner->RowFor(world);
    const Optional<Vec2> again = worldRow ? worldRow->ExpanderPoint() : Optional<Vec2>{};
    if (!again || !press(*again) || !tree.IsExpanded(world) || tree.IsExpanded(lighting) ||
        !tree.SetExpandedRecursive(world, true) || !paint()) {
        return ExpanderFailed;
    }

    // 뒤 Widgets 시험(행 0 비활성)이 보는 자리로 스크롤을 되돌린다.
    const SharedPtr<Element> firstToggle =
        page.grid ? page.grid->RowToggle(0) : SharedPtr<Element>{};
    return area.ActivateTab(GalleryWindow::WidgetsTab) && paint() && firstToggle &&
                   Reveal(app, *firstToggle, viewport) && paint()
               ? 0
               : ExpanderFailed;
}

int VerifyRichText(Allocator& allocator, Application& app, DockManager& area,
                   GalleryRichTextSamples& samples, const Geometry& viewport) noexcept {
    if (!area.ActivateTab(GalleryWindow::TextTab) || !app.UpdatePaintCache(viewport, 1) ||
        !samples.styles || !samples.icons || !samples.element || !samples.button) {
        return RichTextBaselineFailed;
    }

    // 스타일 견본 첫 줄: 모든 클러스터의 기준선(줄 위 + 기준선)이 같은 줄 값이고, 크기가 다른
    // 클러스터(ascent가 다름)가 둘 이상이다.
    const TextLabel* label = samples.styles->Label();
    const auto lines = label->Layout().Lines();
    const auto clusters = label->ShapedClusters();
    if (lines.IsEmpty() || clusters.IsEmpty()) {
        return RichTextBaselineFailed;
    }

    float lowest = clusters[0].ascent;
    float highest = clusters[0].ascent;
    for (usize i = 0; i < lines[0].visualCount; ++i) {
        const auto& visual = label->Layout().VisualClusters()[lines[0].firstVisual + i];
        const text::TextCluster& cluster = clusters[visual.logicalIndex];
        const float top = lines[0].baseline - cluster.ascent;
        if (!cluster.hasMetrics || math::Abs(top + cluster.ascent - lines[0].baseline) > 0.5f) {
            return RichTextBaselineFailed;
        }

        lowest = math::Min(lowest, cluster.ascent);
        highest = math::Max(highest, cluster.ascent);
    }

    if (highest - lowest < 1.0f) {
        return RichTextBaselineFailed;
    }

    // 인라인 버튼: 보이게 스크롤한 뒤 누르면 누른 횟수가 오른다.
    if (!Reveal(app, *samples.button, viewport)) {
        return RichTextElementFailed;
    }

    const auto buttonPoint = Center(samples.button.Get());
    const uint32 before = samples.clicks;
    if (!buttonPoint || !Click(app, *buttonPoint) || samples.clicks != before + 1) {
        return RichTextElementFailed;
    }

    // 아이콘: 두 개가 글자 줄 안, 서로 겹치지 않고 왼쪽부터 놓인다.
    if (samples.icons->ObjectCount() != 2) {
        return RichTextIconFailed;
    }

    const Optional<Box2<float>> first = samples.icons->ObjectBounds(0);
    const Optional<Box2<float>> second = samples.icons->ObjectBounds(1);
    const Vec2 size = samples.icons->GetGeometry().size;
    if (!first || !second || first->max.x > second->min.x || first->min.y < -0.5f ||
        first->max.y > size.y + 0.5f || first->max.x - first->min.x <= 0) {
        return RichTextIconFailed;
    }

    return VerifyRichTextLinks(allocator, app, samples, viewport);
}

bool VerifySpectrumEdgeDrag(Allocator& allocator) noexcept {
    auto spectrum = SharedPtr<ColorSpectrum>::TryMake(allocator, allocator);
    if (!spectrum || !spectrum.Value()->SetSelectedColor({180, 1, 1, 0.5f})) {
        return false;
    }

    Application app(allocator);
    ROCKS_ON_SCOPE_EXIT {
        app.Shutdown();
    };
    app.SetRoot(spectrum.Value());
    if (!app.PrepareLayout(Geometry::Root(ColorSpectrumSize, {}), 1) ||
        !app.RoutePointer({.type = PointerEventType::Down, .position = {128, 128}}) ||
        !app.RoutePointer({.type = PointerEventType::Move, .position = {500, 128}})) {
        return false;
    }

    PaintList rightPaint(allocator);
    if (!spectrum.Value()->OnPaint(rightPaint, 0) || rightPaint.Boxes().IsEmpty()) {
        return false;
    }

    const PaintBox& selector = rightPaint.Boxes()[rightPaint.Boxes().Size() - 1];
    const Vec2 center = selector.geometry.render.Apply(selector.geometry.size * 0.5f);
    if (math::Abs(center.x - ColorSpectrumSize.x) > BrowserPositionTolerance ||
        math::Abs(spectrum.Value()->SelectedColor().r - HueSliderEnd) > 0.001f ||
        spectrum.Value()->SelectedColor().a != 0.5f ||
        !app.RoutePointer({.type = PointerEventType::Move, .position = {-100, 128}}) ||
        math::Abs(spectrum.Value()->SelectedColor().r) > 0.001f ||
        !app.RoutePointer({.type = PointerEventType::Up, .position = {-100, 128}}) ||
        spectrum.Value()->IsDragging()) {
        return false;
    }

    return true;
}

bool VerifyProjectSettings(Allocator& allocator, GalleryWindow& gallery) noexcept {
    ProjectSettingsView* settingsView = nullptr;
    // 편집한 프로젝트 이름(원본 값)이다 — 창을 닫았다 열어도 남는지 본다.
    String editedName(allocator);
    {
        auto dock = gallery.CreateProjectSettings();
        if (!dock) {
            return false;
        }

        Application app(allocator);
        ROCKS_ON_SCOPE_EXIT {
            app.Shutdown();
        };
        app.SetRoot(dock.Value());
        const Geometry viewport = Geometry::Root({1100, 760}, {});
        const auto paint = [&app, &viewport]() noexcept {
            return static_cast<bool>(app.UpdatePaintCache(viewport, 1));
        };
        if (!paint()) {
            return false;
        }

        const auto tab = Center(dock.Value()->TabHeader("Project Settings"));
        const Vec2 outside{-40, 80};
        FloatingTabPreview preview{};
        if (!tab || !app.RoutePointer({PointerEventType::Down, *tab}) ||
            app.HasAnyPointerCapture() || !app.RoutePointer({PointerEventType::Move, outside}) ||
            dock.Value()->GetFloatingPreview(preview) ||
            !app.RoutePointer({PointerEventType::Up, outside}) ||
            !dock.Value()->IsActive("Project Settings")) {
            return false;
        }

        settingsView = FindActive<ProjectSettingsView>(*dock.Value());
        PropertyGrid* grid = settingsView ? settingsView->Grid() : nullptr;
        if (!settingsView || !grid || settingsView->SelectedSection() != 1) {
            return false;
        }

        ProjectSettingsSource& source = settingsView->Source();
        // 속성 행의 값 부품이다(격자 행은 다시 묶일 수 있어 매번 찾는다).
        const auto field = [grid, &source](StringView name) noexcept -> Element* {
            return grid->RowElement(source.FieldKey(name));
        };
        if (!grid->IsItemVisible(source.FieldKey("Default Game Director")) ||
            !grid->IsItemVisible(source.FieldKey("Editor Template Map Overrides")) ||
            !grid->IsItemVisible(source.FieldKey("Default Pawn Class"))) {
            return false;
        }

        // 프로젝트 이름을 사용자처럼 고친다(끝에 글자를 친다 — 원본이 바뀜 알림으로 받는다).
        settingsView->SelectSection(0);
        Element* nameRow = paint() ? field("Project Name") : nullptr;
        auto* projectName = nameRow ? FindActive<EditableTextBox>(*nameRow) : nullptr;
        if (!projectName || !app.SetFocus(0, projectName->Editor()) ||
            !app.RouteKey(0, input::InputEvent::KeyDown(input::Key::End))) {
            return false;
        }

        for (char letter : StringView(" Review")) {
            if (!app.RouteKey(0, input::InputEvent::Text(static_cast<uint8>(letter)))) {
                return false;
            }
        }

        if (source.FieldText("Project Name") != projectName->Editor().GetText() ||
            !editedName.TryAssign(source.FieldText("Project Name")) ||
            !editedName.View().Contains("Review")) {
            return false;
        }

        // 다른 섹션에 갔다 와도 원본 값과 새로 묶인 행의 값이 같다.
        settingsView->SelectSection(1);
        settingsView->SelectSection(0);
        nameRow = paint() ? field("Project Name") : nullptr;
        projectName = nameRow ? FindActive<EditableTextBox>(*nameRow) : nullptr;
        if (!projectName || projectName->Editor().GetText() != editedName.View()) {
            return false;
        }

        settingsView->SelectSection(4);
        Element* priorityRow = paint() ? field("Priority") : nullptr;
        auto* priority = priorityRow ? FindActive<SpinBox>(*priorityRow) : nullptr;
        if (!priority || priority->GetNumericKind() != NumericKind::Int32 ||
            !priority->SetValue(-1) || priority->Value() != -1) {
            return false;
        }

        settingsView->SelectSection(8);
        Element* sampleRateRow = paint() ? field("Sample Rate") : nullptr;
        auto* sampleRate = sampleRateRow ? FindActive<SpinBox>(*sampleRateRow) : nullptr;
        if (!sampleRate || sampleRate->GetNumericKind() != NumericKind::UInt32 ||
            !sampleRate->SetValue(-1) || sampleRate->Value() != 1 || !sampleRate->SetValue(2.7) ||
            sampleRate->Value() != 3 || !sampleRate->SetValue(48000)) {
            return false;
        }

        // 섹션 하나를 볼 때도 묶음(범주) 이름으로 찾는다. 접힌 배열에 더하면 펼쳐 새 원소를 보인다.
        settingsView->SelectSection(1);
        const uint64 overrides = source.FieldKey("Editor Template Map Overrides");
        if (!paint() || !grid->SetSearchText("local multiplayer") || !paint() ||
            !grid->IsItemVisible(source.FieldKey("Use Splitscreen")) ||
            grid->IsItemVisible(overrides) || !grid->SetSearchText("") || !paint() ||
            !grid->HighlightItem(overrides) || !paint() || !grid->ArrayAddButton(overrides)) {
            return false;
        }

        const Optional<Vec2> addPoint = Center(grid->ArrayAddButton(overrides));
        if (!addPoint || !Click(app, *addPoint) || !paint() || !grid->IsExpanded(overrides) ||
            !grid->IsItemVisible(overrides) || source.ChildCount(overrides) != 1 ||
            !grid->IsItemVisible(source.ChildKey(overrides, 0))) {
            return false;
        }

        // 분할 화면을 끄면 배치 행이 꺼진다(UE EditCondition).
        settingsView->SelectSection(1);
        if (!paint() || !grid->HighlightItem(source.FieldKey("Four Player Splitscreen Layout")) ||
            !paint()) {
            return false;
        }

        Element* splitRow = field("Use Splitscreen");
        auto* splitscreen = splitRow ? FindActive<CheckBox>(*splitRow) : nullptr;
        const Optional<Vec2> splitPoint = Center(splitscreen);
        Element* layoutRow = field("Two Player Splitscreen Layout");
        auto* layout = layoutRow ? FindActive<TextComboBox>(*layoutRow) : nullptr;
        // 끄기는 누름, 다시 켜기는 Space다(시계가 서 있어 같은 자리 두 번째 누름은 두 번 누름).
        const auto space = [&app]() noexcept {
            return app.RouteKey(0, input::InputEvent::KeyDown(input::Key::Space)) &&
                   app.RouteKey(0, input::InputEvent::KeyUp(input::Key::Space));
        };
        if (!splitPoint || !layout || !layout->IsEnabled() || !Click(app, *splitPoint) ||
            !paint() || layout->IsEnabled() || !app.SetFocus(0, *splitscreen) || !space() ||
            !paint() || !layout->IsEnabled() || !grid->HighlightItem(0)) {
            return false;
        }

        // 모든 설정은 섹션이 범주다. 검색 결과가 없으면 격자 빈 결과 문구가 보이고 범주가 사라진다.
        settingsView->SelectSection(-1);
        if (!paint() || !settingsView->Search() ||
            !FindLabel(*settingsView, "Project - Description") ||
            !app.SetFocus(0, settingsView->Search()->Box()->Editor())) {
            return false;
        }

        for (char letter : StringView("zznomatch")) {
            if (!app.RouteKey(0, input::InputEvent::Text(static_cast<uint8>(letter)))) {
                return false;
            }
        }

        // 검색 상자는 늦춘 알림이다(UE DelayChangeNotificationsWhileTyping) — Enter로 바로 넘긴다.
        if (!app.RouteKey(0, input::InputEvent::KeyDown(input::Key::Enter))) {
            return false;
        }

        if (!paint() || !grid->EmptyMessage() ||
            grid->EmptyMessage()->GetVisibility() == Visibility::Collapsed ||
            FindLabel(*settingsView, "Project - Description")) {
            return false;
        }

        settingsView->Search()->Clear(0);
        settingsView->SelectSection(0);
    }

    // 다시 연 창은 같은 보기이고 편집한 값이 남아 있다.
    auto reopened = gallery.CreateProjectSettings();
    return reopened && FindActive<ProjectSettingsView>(*reopened.Value()) == settingsView &&
           settingsView->Source().FieldText("Project Name") == editedName.View();
}

// OS가 끌어다 놓는 파일 경로처럼 쓰는 이 호스트 경로 문법의 표본 경로(표본 폴더 + name)를 out에
// 둔다(루트·구분자가 플랫폼마다 다르다).
Result<void> AssignDroppedSample(String& out, StringView name) noexcept {
    const StringView folder = platform::HostPathStyle() == platform::PathStyle::Windows
                                  ? StringView("C:\\Samples\\")
                                  : StringView("/Samples/");
    if (auto assigned = out.TryAssign(folder); !assigned) {
        return assigned;
    }

    return out.TryAppend(name);
}

} // namespace

int VerifyGallery(Allocator& allocator, GalleryWindow& gallery,
                  const SharedPtr<DockManager>& area) noexcept {
    if (!VerifyProjectSettings(allocator, gallery)) {
        Log::Error(LogGallerySelfTest, "Project Settings verification failed");
        return ProjectSettingsFailed;
    }

    if (!VerifySpectrumEdgeDrag(allocator)) {
        Log::Error(LogGallerySelfTest, "Color spectrum edge drag failed");
        return SpectrumEdgeFailed;
    }

    // 시험 전체가 수동 시계다(Docs/Design/UiToolkit 20.3절 — 툴팁 지연을 기다리지 않고 결정적으로).
    ManualClock clock;
    Application app(allocator);
    app.SetClock(clock.Function());
    // 실제 창처럼 Overlay(팝업 호스트)로 감싼다 — 오류 팝업·메뉴가 열린다(22.6절).
    auto host = SharedPtr<Overlay>::TryMake(allocator, allocator);
    if (!host || !host.Value()->TryAddChild(area)) {
        return LayoutFailed;
    }

    // 창처럼 알림 목록을 맨 위에 둔다(41.2절).
    auto notifications = gallery.MakeNotificationList();
    if (!notifications || !host.Value()->TryAddSlot(notifications.Value(), 1)) {
        return LayoutFailed;
    }

    app.SetRoot(host.Value());
    app.SetNotificationList(notifications.Value());
    if (!app.SetCommands({}, gallery.Commands())) {
        return LayoutFailed;
    }

    const auto viewport = Geometry::Root(Viewport, {});
    auto cache = app.UpdatePaintCache(viewport, 1);
    if (!cache) {
        return LayoutFailed;
    }

    if (!area->IsActive(GalleryWindow::WidgetsTab)) {
        return WidgetsNotForeground;
    }

    const TextInputSamples& samples = gallery.TextInput();
    if (!samples.box || !samples.value || !samples.error || !samples.multiLine) {
        return TextInputMissing;
    }

    app.BeginFrame();
    const MenuAnchor* marker = samples.error->ErrorMarker();
    if (!marker || marker->IsOpen()) {
        return ErrorPopupMissing;
    }

    if (int checked = VerifyOutliner(app, *area, gallery.Outliner(), viewport); checked != 0) {
        return checked;
    }

    if (int checked = VerifyContentBrowser(allocator, app, *area, *gallery.BrowserDocking(),
                                           gallery.ContentBrowser(), clock, viewport);
        checked != 0) {
        return checked;
    }

    String droppedFiles[] = {String(allocator), String(allocator), String(allocator),
                             String(allocator)};
    if (!AssignDroppedSample(droppedFiles[0], "T_Demo.PNG") ||
        !AssignDroppedSample(droppedFiles[1], "SM_Demo.fbx") ||
        !AssignDroppedSample(droppedFiles[2], "T_Demo.PNG") ||
        !AssignDroppedSample(droppedFiles[3], "Readme")) {
        return BrowserOsDropFailed;
    }

    // OS 파일 끌기는 창 호스트처럼 Application 외부 끌기로 보낸다(36.10절 DT3 — 요소가 판정한다).
    auto osFiles = SharedPtr<OsFileDragOperation>::TryMake(allocator, allocator);
    if (!osFiles) {
        return BrowserOsDropFailed;
    }

    // OS Enter·Over다(세션이 없으면 연다). 받아들임을 돌려준다.
    const auto osOver = [&](Vec2 point) noexcept {
        if (app.IsExternalDragging()) {
            return app.UpdateExternalDrag(point);
        }

        auto began = app.BeginExternalDrag(osFiles.Value(), point);
        return began && began.Value();
    };
    // OS Drop이다(경로를 넣어 놓고, 처리했으면 참).
    const auto osDrop = [&](Vec2 point, Span<const String> paths) noexcept {
        // 드롭만 오는 경로처럼 세션을 연다(받아들임은 아래 Drop이 다시 판정한다).
        if (!app.IsExternalDragging()) {
            (void)osOver(point);
        }

        if (!osFiles.Value()->SetPaths(paths)) {
            app.LeaveExternalDrag();
            return false;
        }

        const bool handled = app.DropExternalDrag(point);
        (void)osFiles.Value()->SetPaths({});
        return handled;
    };
    BrowserView& browser = *gallery.ContentBrowser();
    const auto assetActive = [&]() noexcept {
        return browser.AssetDropHint() == DropHintState::Active;
    };
    const auto assetShown = [&]() noexcept {
        return browser.AssetDropHint() != DropHintState::None;
    };
    const auto assetPoint = Center(browser.AssetView());
    if (!assetPoint || !osOver(*assetPoint) || !assetActive() || osOver({-100, -100}) ||
        assetActive() || !osOver(*assetPoint)) {
        return BrowserOsDropFailed;
    }

    app.LeaveExternalDrag();
    if (assetShown() || !osDrop(*assetPoint, droppedFiles) ||
        BrowserKey(browser, "T_Demo") == BrowserNoItem ||
        BrowserKey(browser, "T_Demo_1") == BrowserNoItem ||
        BrowserKey(browser, "SM_Demo") == BrowserNoItem ||
        BrowserKey(browser, "Readme") == BrowserNoItem) {
        return BrowserOsDropFailed;
    }

    const BrowserItem* droppedTexture =
        browser.Model().Find(static_cast<uint32>(BrowserKey(browser, "T_Demo")));
    const BrowserItem* droppedMesh =
        browser.Model().Find(static_cast<uint32>(BrowserKey(browser, "SM_Demo")));
    if (!droppedTexture || droppedTexture->type != &browser_types::Texture || !droppedMesh ||
        droppedMesh->type != &browser_types::StaticMesh) {
        return BrowserOsDropFailed;
    }

    // 타일, 목록과 폴더 트리의 대상 폴더에 추가하고 그 위치로 이동한다. 폴더 행 위에서는 그 행만
    // 강조하고 자산 판 강조는 끈다(36.2.2).
    const uint32 content = browser.Model().ContentId();
    const uint32 folders[] = {static_cast<uint32>(BrowserKey(browser, "Audio")),
                              static_cast<uint32>(BrowserKey(browser, "Curves"))};
    const BrowserViewMode folderModes[] = {BrowserViewMode::Tiles, BrowserViewMode::List};
    String folderFiles[] = {String(allocator), String(allocator), String(allocator)};
    if (!AssignDroppedSample(folderFiles[0], "TileDrop.png") ||
        !AssignDroppedSample(folderFiles[1], "ListDrop.png") ||
        !AssignDroppedSample(folderFiles[2], "TreeDrop.png")) {
        return BrowserOsDropFailed;
    }

    for (usize i = 0; i < 2; ++i) {
        browser.Navigate(content, true);
        browser.SetViewMode(folderModes[i]);
        if (!app.UpdatePaintCache(viewport, 1)) {
            return BrowserOsDropFailed;
        }

        const Geometry& assetGeometry = browser.AssetView()->GetGeometry();
        const Vec2 emptyPoint =
            assetGeometry.render.Apply({assetGeometry.size.x - 8.0f, assetGeometry.size.y - 8.0f});
        if (!osOver(emptyPoint) || !assetActive() || browser.OsFileDropFolder() != BrowserNoItem) {
            return BrowserOsDropFailed;
        }

        // 강조 전환은 다시 그리기를 부른다(창 호스트의 바로 그리기 판정 — 그리기 revision).
        const auto point = Center(browser.AssetRowFor(folders[i]));
        const uint64 beforeFolder = browser.SubtreePaintRevision();
        if (!point || !osOver(*point) || browser.SubtreePaintRevision() == beforeFolder ||
            assetShown() || !browser.IsOsFileDropTarget(folders[i], false) ||
            browser.IsOsFileDropTarget(folders[i], true)) {
            return BrowserOsDropFailed;
        }

        if (!osOver(emptyPoint) || !assetActive() || browser.OsFileDropFolder() != BrowserNoItem ||
            !osOver(*point) || assetShown() || !browser.IsOsFileDropTarget(folders[i], false)) {
            return BrowserOsDropFailed;
        }

        if (i == 0) {
            const auto other = Center(browser.AssetRowFor(folders[1]));
            const uint64 beforeOther = browser.SubtreePaintRevision();
            if (!other || !osOver(*other) || browser.SubtreePaintRevision() == beforeOther ||
                browser.OsFileDropFolder() != folders[1] || !osOver(*point) ||
                browser.OsFileDropFolder() != folders[i]) {
                return BrowserOsDropFailed;
            }
        }

        if (!osDrop(*point, Span<const String>(&folderFiles[i], 1)) ||
            browser.CurrentFolder() != folders[i] || browser.OsFileDropFolder() != BrowserNoItem) {
            return BrowserOsDropFailed;
        }

        const uint64 created = BrowserKey(browser, i == 0 ? "TileDrop" : "ListDrop");
        if (created == BrowserNoItem ||
            browser.Model().ParentOf(static_cast<uint32>(created)) != folders[i]) {
            return BrowserOsDropFailed;
        }
    }

    browser.Navigate(content, true);
    if (!app.UpdatePaintCache(viewport, 1)) {
        return BrowserOsDropFailed;
    }

    BrowserFolderRow* treeRow = nullptr;
    for (usize i = 0; i < browser.FolderTree()->ChildCount(); ++i) {
        auto* row = ElementCast<BrowserFolderRow>(browser.FolderTree()->ChildAt(i));
        if (row && row->Key() == folders[0]) {
            treeRow = row;
            break;
        }
    }

    // 같은 폴더가 자산 보기와 트리에 함께 보여도 포인터가 있는 행만 강조한다.
    const auto treePoint = Center(treeRow);
    const auto sameFolderAsset = Center(browser.AssetRowFor(folders[0]));
    if (!sameFolderAsset || !osOver(*sameFolderAsset) ||
        !browser.IsOsFileDropTarget(folders[0], false) ||
        browser.IsOsFileDropTarget(folders[0], true)) {
        return BrowserOsDropFailed;
    }

    if (!treePoint || !osOver(*treePoint) || assetShown() ||
        !browser.IsOsFileDropTarget(folders[0], true) ||
        browser.IsOsFileDropTarget(folders[0], false) ||
        !osDrop(*treePoint, Span<const String>(&folderFiles[2], 1)) ||
        browser.CurrentFolder() != folders[0]) {
        return BrowserOsDropFailed;
    }

    const uint64 treeDrop = BrowserKey(browser, "TreeDrop");
    if (treeDrop == BrowserNoItem ||
        browser.Model().ParentOf(static_cast<uint32>(treeDrop)) != folders[0]) {
        return BrowserOsDropFailed;
    }

    if (int checked = VerifyRichText(allocator, app, *area, gallery.RichText(), viewport);
        checked != 0) {
        return checked;
    }

    if (int checked = VerifyDragDrop(app, *area, gallery.DragDrop(), viewport); checked != 0) {
        return checked;
    }

    // OS 파일 칸: 세션 동안 후보, 위에서 받음 판정, 나가면 판정 지움, 놓으면 경로를 보인다. 받지
    // 않는 곳에 놓으면 거짓이다.
    const auto& sample = gallery.DragDrop().sample;
    if (!sample || !sample->fileZone || !Reveal(app, *sample->fileZone, viewport)) {
        return DropCandidateFailed;
    }

    const auto dropPoint = Center(sample->fileZone.Get());
    if (osOver({-100, -100}) || !sample->fileZone->IsDragCandidate()) {
        return DropCandidateFailed;
    }

    if (!dropPoint || !osOver(*dropPoint) || !sample->fileZone->Verdict() ||
        !sample->fileZone->Verdict().Value() || osOver({-100, -100}) ||
        sample->fileZone->Verdict() || !osOver(*dropPoint)) {
        return DropCandidateFailed;
    }

    app.LeaveExternalDrag();
    if (sample->fileZone->Verdict() || sample->fileZone->IsDragCandidate() ||
        !osDrop(*dropPoint, droppedFiles) || sample->fileZone->DropCount() != 4 ||
        sample->status->Text().Find("T_Demo.PNG", StringComparison::CaseSensitive) == IndexNone ||
        osDrop({-100, -100}, droppedFiles) || sample->fileZone->IsDragCandidate()) {
        return DropCandidateFailed;
    }

    if (int checked = VerifyCharts(app, *area, gallery.Charts(), clock, viewport); checked != 0) {
        return checked;
    }

    if (int checked = VerifyEditorBasics(app, *area, gallery.WidgetsSamples(), gallery.Outliner(),
                                         clock, viewport);
        checked != 0) {
        return checked;
    }

    if (!VerifyWindowFlash(allocator, app, gallery.WidgetsSamples(), clock, viewport)) {
        Log::Error(LogGallerySelfTest, "Window flash verification failed");
        return WindowFlashFailed;
    }

    if (!VerifyLists(app, *area, gallery.Lists(), viewport)) {
        Log::Error(LogGallerySelfTest, "Lists verification failed");
        return ListsFailed;
    }

    if (!VerifyGameUi(app, *area, gallery.GameUi(), viewport)) {
        Log::Error(LogGallerySelfTest, "Game UI verification failed");
        return GameUiFailed;
    }

    if (!VerifyGameUiMore(app, *area, gallery.GameUi(), clock, viewport)) {
        Log::Error(LogGallerySelfTest, "Game UI hardware, list, binding or animation failed");
        return GameUiMoreFailed;
    }

    if (!VerifyUiMaterialRows(app, *area, gallery.Effects(), clock, viewport)) {
        Log::Error(LogGallerySelfTest, "UI Material rows verification failed");
        return UiMaterialRowsFailed;
    }

    if (!VerifyWebImagesState(gallery.Context())) {
        Log::Error(LogGallerySelfTest, "Web images state verification failed");
        return WebImagesStateFailed;
    }

    // 아래 행 시험이 맨 위 행을 누르므로 표를 다시 올린다.
    if (const GalleryGrid* grid = gallery.Widgets();
        !grid || grid->RowCount() == 0 || !Reveal(app, *grid->RowToggle(0), viewport)) {
        Log::Error(LogGallerySelfTest, "The Widgets grid could not scroll back to its first row");
        return LayoutFailed;
    }

    if (int checked = VerifyEditorParts(allocator, app, *area, gallery.EditorParts(), viewport);
        checked != 0) {
        return checked;
    }

    if (int checked = VerifyEditorInputs(app, *area, gallery.EditorParts(), viewport);
        checked != 0) {
        return checked;
    }

    if (int checked = VerifyDetailsPanel(app, *area, gallery.EditorParts(), viewport);
        checked != 0) {
        return checked;
    }

    if (!VerifyFiltering(app, *area, gallery.EditorParts(), viewport)) {
        Log::Error(LogGallerySelfTest, "Filtering search, chips or searchable combo failed");
        return FilteringFailed;
    }

    if (!VerifyNotifications(app, *area, gallery.EditorParts(), clock, viewport)) {
        Log::Error(LogGallerySelfTest, "Notifications show, buttons, links or expiry failed");
        return NotificationsFailed;
    }

    if (!VerifyDialogs(app, *area, gallery.EditorParts(), *host.Value(), viewport)) {
        Log::Error(LogGallerySelfTest, "Dialogs open, buttons, keys or results failed");
        return DialogsFailed;
    }

    if (!area->ActivateTab(GalleryWindow::WidgetsTab) || !app.UpdatePaintCache(viewport, 1)) {
        return TabSwitchFailed;
    }

    // 행 0(Primary Button)의 활성 체크 상자를 끄면 행이 비활성이고, 버튼은 비활성 전용 brush
    // RB(Dropdown)를 효과 없이(알파 1) 그린다.
    const GalleryGrid* widgets = gallery.Widgets();
    if (!widgets || widgets->RowCount() < 3) {
        return LayoutFailed;
    }

    const auto toggle = Center(widgets->RowToggle(0).Get());
    if (!toggle || !Click(app, *toggle) || widgets->RowContent(0)->IsEnabled()) {
        return RowNotDisabled;
    }

    cache = app.UpdatePaintCache(viewport, 1);
    const ThemeColors& theme = app.Theme();
    if (!cache ||
        !HasBox(*cache.Value(), *widgets->RowContent(0), theme.Get(ThemeSlot::Dropdown))) {
        return DisabledBrushMissing;
    }

    if (!Click(app, *toggle) || !widgets->RowContent(0)->IsEnabled()) {
        return RowNotRestored;
    }

    // 행 2(Simple Button)에 올리면 레이블이 ForegroundHover로 그려진다(보통은 Foreground).
    const SharedPtr<Element> simpleRow = widgets->RowContent(2);
    const auto simple = Center(simpleRow ? simpleRow->ChildAt(0) : nullptr);
    if (!simple || !app.RoutePointer({PointerEventType::Move, *simple})) {
        return HoverForegroundMissing;
    }

    cache = app.UpdatePaintCache(viewport, 1);
    if (!cache || !HasBox(*cache.Value(), *simpleRow, theme.Get(ThemeSlot::ForegroundHover))) {
        return HoverForegroundMissing;
    }

    // 행 0 안으로 Tab 이동하면 Primary Button에 초점 외곽선이 보이고, 누르면 사라진다(UW4f1).
    const SharedPtr<Element> primaryRow = widgets->RowContent(0);
    auto moved = app.MoveFocusWithin(0, primaryRow, true, true, FocusCause::Navigation);
    cache = app.UpdatePaintCache(viewport, 1);
    if (!moved || !moved.Value() || !cache ||
        !HasFocusOutline(*cache.Value(), *primaryRow, theme)) {
        return FocusOutlineMissing;
    }

    const auto primary = Center(app.GetFocus(0).Get());
    if (!primary || !Click(app, *primary)) {
        return FocusOutlineNotCleared;
    }

    cache = app.UpdatePaintCache(viewport, 1);
    if (!cache || HasFocusOutline(*cache.Value(), *primaryRow, theme)) {
        return FocusOutlineNotCleared;
    }

    // Tool Tip 행의 첫 버튼("Hover me")에 올리면 지연 뒤 테마색 둥근 툴팁이 열린다(UW4t 정정).
    Element* tipOwner = nullptr;
    for (usize row = 0; row < widgets->RowCount() && !tipOwner; ++row) {
        const SharedPtr<Element> content = widgets->RowContent(row);
        Element* first = content ? content->ChildAt(0) : nullptr;
        tipOwner = first && first->HasToolTip() ? first : nullptr;
    }

    if (tipOwner && !Reveal(app, *tipOwner, viewport)) {
        return ToolTipMissing;
    }

    const auto tipPoint = Center(tipOwner);
    // 툴팁 예약은 프레임 시각을 본다 — 지금 시각으로 프레임을 연다.
    app.BeginFrame();
    // 나타나기(fade)를 끄고 연 첫 프레임의 바탕을 그대로 본다(앱 설정은 끝에 되돌린다).
    const double savedDelay = app.ToolTipDelay();
    const double savedFade = app.ToolTipFade();
    (void)app.SetToolTipTiming(savedDelay, 0);
    ROCKS_ON_SCOPE_EXIT {
        (void)app.SetToolTipTiming(savedDelay, savedFade);
    };
    if (!tipPoint || !app.RoutePointer({PointerEventType::Move, *tipPoint})) {
        return ToolTipMissing;
    }

    clock.Advance(1);
    app.BeginFrame();
    cache = app.UpdatePaintCache(viewport, 1);
    if (cache) {
        cache = app.UpdatePaintCache(viewport, 1);
    }

    const Vec4 tipRadius{ToolTipCornerRadius, ToolTipCornerRadius, ToolTipCornerRadius,
                         ToolTipCornerRadius};
    bool themedTip = false;
    if (cache) {
        for (const PaintBox& box : cache.Value()->List().Boxes()) {
            themedTip =
                themedTip || (box.roundedBox && box.color == theme.Get(ThemeSlot::Dropdown) &&
                              box.cornerRadius == tipRadius);
        }
    }

    const bool tipOpen = app.IsToolTipOpen(0);
    app.CloseToolTip(0);
    if (!tipOpen || !themedTip) {
        return ToolTipMissing;
    }

    // 툴팁 층을 닫으면 Application이 감싸개를 풀고 캐시를 비우므로 다시 배치한다.
    if (!app.UpdatePaintCache(viewport, 1)) {
        return LayoutFailed;
    }

    // 오류 표지는 누르면 문구를 열고, 다시 누르면 닫는다(22.9절).
    if (!Reveal(app, *marker, viewport) || marker->IsOpen()) {
        return ErrorPopupMissing;
    }

    const auto markerPoint = Center(marker);
    if (!markerPoint || !Click(app, *markerPoint)) {
        return ErrorPopupMissing;
    }

    cache = app.UpdatePaintCache(viewport, 1);
    Element* popup = marker->MenuContent();
    if (!cache || !marker->IsOpen() || !popup || !FindLabel(*popup, "Name is already in use") ||
        !HasBox(*cache.Value(), *popup, theme.Get(ThemeSlot::Error)) || !Click(app, *markerPoint) ||
        marker->IsOpen()) {
        return ErrorPopupMissing;
    }

    // 긴 글 여러 줄 상자는 세로 스크롤 막대가 보인다(22.7절).
    const ScrollBar* bar = samples.multiLine->VerticalScrollBar();
    if (!bar || bar->GetVisibility() != Visibility::Visible) {
        return TextScrollBarMissing;
    }

    // 상자를 누르면 안쪽 편집기가 초점을 받고(22.2절), 초점 바탕(Primary 외곽선)과 흰 caret이
    // 보인다(caret은 누른 직후라 깜박임 0.1초 안 — 22.5절).
    if (!Reveal(app, *samples.box, viewport)) {
        return TextBoxNotFocused;
    }

    const auto boxPoint = Center(samples.box.Get());
    if (!boxPoint || !Click(app, *boxPoint) || app.GetFocus(0).Get() != &samples.box->Editor()) {
        return TextBoxNotFocused;
    }

    cache = app.UpdatePaintCache(viewport, 1);
    if (!cache || !HasOutline(*cache.Value(), *samples.box, theme.Get(ThemeSlot::Primary)) ||
        !HasBox(*cache.Value(), samples.box->Editor(), theme.Get(ThemeSlot::White))) {
        return TextBoxFocusMissing;
    }

    // 타자는 값 레이블에 바뀐 값으로, Enter는 확정 사유로 보인다.
    if (!app.RouteKey(0, input::InputEvent::Text('H')) ||
        !app.RouteKey(0, input::InputEvent::Text('i')) || samples.box->Editor().GetText() != "Hi" ||
        samples.value->GetText() != "Changed: Hi") {
        return TextTypingFailed;
    }

    if (!app.RouteKey(0, input::InputEvent::KeyDown(input::Key::Enter)) ||
        samples.value->GetText() != "Committed (Enter): Hi") {
        return TextCommitFailed;
    }

    // 체크 상자 형식(23.3절): 켠 토글은 Primary 바탕이고, 라디오 묶음은 누른 것 하나만 체크된다.
    const CheckSamples& checks = gallery.Checks();
    if (!checks.toggle || !checks.radios[0] || !checks.radios[1] || !checks.radios[2]) {
        return CheckSamplesMissing;
    }

    if (!Reveal(app, *checks.toggle, viewport)) {
        return ToggleBackgroundMissing;
    }

    cache = app.UpdatePaintCache(viewport, 1);
    if (!cache || !HasBox(*cache.Value(), *checks.toggle, theme.Get(ThemeSlot::Primary))) {
        return ToggleBackgroundMissing;
    }

    if (!Reveal(app, *checks.radios[2], viewport)) {
        return RadioGroupBroken;
    }

    const auto third = Center(checks.radios[2].Get());
    if (!third || !Click(app, *third) || checks.radios[2]->GetState() != CheckState::Checked ||
        checks.radios[0]->GetState() != CheckState::Unchecked ||
        checks.radios[1]->GetState() != CheckState::Unchecked) {
        return RadioGroupBroken;
    }

    // 콤보(23.7절): 펼친 목록에서 고르지 않은 행(두 번째)에 포인터를 올리면 Primary 바탕이다(UE
    // "ComboBox.Row" 올림).
    const SharedPtr<ComboBox>& combo = gallery.ComboSample();
    if (!combo || !Reveal(app, *combo, viewport)) {
        return ComboRowHoverMissing;
    }

    const auto comboPoint = Center(combo.Get());
    if (!comboPoint || !Click(app, *comboPoint) || !combo->IsOpen() || !combo->MenuContent() ||
        !app.UpdatePaintCache(viewport, 1)) {
        return ComboRowHoverMissing;
    }

    usize rowIndex = 1;
    Button* row = FindButton(*combo->MenuContent(), rowIndex);
    const auto rowPoint = Center(row);
    if (!rowPoint || !app.RoutePointer({PointerEventType::Move, *rowPoint})) {
        return ComboRowHoverMissing;
    }

    cache = app.UpdatePaintCache(viewport, 1);
    if (!cache || !HasBox(*cache.Value(), *row, theme.Get(ThemeSlot::Primary))) {
        return ComboRowHoverMissing;
    }

    combo->Close();
    if (!app.UpdatePaintCache(viewport, 1)) {
        return ComboRowHoverMissing;
    }

    // 숫자 입력(24.8절): 정수 스핀을 오른쪽으로 끌면 값이 커지고, 실수 스핀을 눌러 글자 모드에서
    // "10+5*2"를 치고 Enter면 20이다(UE 수식 입력).
    const NumericInputSamples& numeric = gallery.NumericInput();
    if (!numeric.integer || !numeric.decimal) {
        return NumericSamplesMissing;
    }

    if (!Reveal(app, *numeric.integer, viewport)) {
        return SpinDragFailed;
    }

    const double before = numeric.integer->Value();
    const auto spinPoint = Center(numeric.integer.Get());
    if (!spinPoint || !Drag(app, *spinPoint, *spinPoint + Vec2{SpinDragDistance, 0}) ||
        !(numeric.integer->Value() > before)) {
        return SpinDragFailed;
    }

    if (!Reveal(app, *numeric.decimal, viewport)) {
        return SpinExpressionFailed;
    }

    const auto decimalPoint = Center(numeric.decimal.Get());
    if (!decimalPoint || !Click(app, *decimalPoint)) {
        return SpinExpressionFailed;
    }

    for (usize i = 0; i < SpinExpression.ByteCount(); ++i) {
        if (!app.RouteKey(0,
                          input::InputEvent::Text(static_cast<uint8>(SpinExpression.Data()[i])))) {
            return SpinExpressionFailed;
        }
    }

    if (!app.RouteKey(0, input::InputEvent::KeyDown(input::Key::Enter)) ||
        numeric.decimal->Value() != SpinExpressionResult) {
        return SpinExpressionFailed;
    }

    // 탭 머리를 실제 위치로 눌러 배치 탭으로 간다.
    const auto layoutTab = Center(area->TabHeader(GalleryWindow::LayoutTab));
    if (!layoutTab) {
        return TabHeaderMissing;
    }

    if (!Click(app, *layoutTab)) {
        return TabClickIgnored;
    }

    if (!app.UpdatePaintCache(viewport, 1) || !area->IsActive(GalleryWindow::LayoutTab)) {
        return TabSwitchFailed;
    }

    // 배치 탭 도킹 영역: "Outliner" 탭을 "Viewport" 탭 머리 위로 끌어 같은 묶음에 넣는다.
    const SharedPtr<DockManager>& docking = gallery.LayoutDocking();
    if (!docking || !docking->IsActive("Viewport") || !docking->IsActive("Outliner")) {
        return DockingMissing;
    }

    const auto from = Center(docking->TabHeader("Outliner"));
    const auto to = Center(docking->TabHeader("Viewport"));
    if (!from || !to || !Drag(app, *from, *to) || !app.UpdatePaintCache(viewport, 1)) {
        return TabDragFailed;
    }

    if (docking->IsActive("Viewport") || !docking->IsActive("Outliner")) {
        return TabDragFailed;
    }

    constexpr StringView layoutTabs[] = {"Viewport", "Outliner", "Details", "Output Log",
                                         "Content"};
    for (StringView id : layoutTabs) {
        if (!docking->OpenTab(id) || !app.UpdatePaintCache(viewport, 1)) {
            return DockingMissing;
        }

        auto* header = const_cast<Element*>(docking->TabHeader(id));
        Button* close = header ? FindActive<Button>(*header) : nullptr;
        const auto point = Center(close);
        if (!point || !Click(app, *point)) {
            return TabCloseFailed;
        }

        app.BeginFrame();
        if (!app.UpdatePaintCache(viewport, 1)) {
            return TabCloseFailed;
        }

        if (docking->IsOpen(id) || !docking->OpenTab(id)) {
            return TabCloseFailed;
        }
    }

    OutputLogView* outputLog = gallery.OutputLog();
    if (!outputLog || !area->ActivateTab(GalleryWindow::OutputLogTab) ||
        !app.UpdatePaintCache(viewport, 1)) {
        return OutputLogFailed;
    }

    outputLog->Execute("clear");
    Log::Info(LogGallerySelfTest, "Output log sink verification");
    // 새로 읽기 타이머 한 바퀴 뒤다.
    clock.Advance(OutputLogRefreshSeconds);
    app.BeginFrame();
    if (!app.UpdatePaintCache(viewport, 1) || !outputLog->HasLine("Output log sink verification")) {
        return OutputLogFailed;
    }

    // 수준 거르기: Messages None이면 정보 줄이 사라지고 Filtered로 돌아온다(37.4절).
    OutputLog* part = outputLog->LogPart();
    if (!part) {
        return OutputLogFailed;
    }

    part->SetLevelFilter(OutputLogVerbosity::Messages, OutputLogLevelFilter::None);
    const bool hidden = !outputLog->HasLine("Output log sink verification");
    part->SetLevelFilter(OutputLogVerbosity::Messages, OutputLogLevelFilter::Filtered);
    if (!hidden || !outputLog->HasLine("Output log sink verification")) {
        return OutputLogFailed;
    }

    auto inputPoint = Center(part->Input());
    if (!inputPoint || !Click(app, *inputPoint)) {
        return OutputLogFailed;
    }

    for (char letter : StringView("help")) {
        if (!app.RouteKey(0, input::InputEvent::Text(static_cast<uint8>(letter)))) {
            return OutputLogFailed;
        }
    }

    if (!app.RouteKey(0, input::InputEvent::KeyDown(input::Key::Enter)) ||
        !outputLog->HasLine("Commands: help")) {
        return OutputLogFailed;
    }

    // log 명령은 줄을 더하고, Warnings None은 경고 줄을 숨기며, 검색은 거르고, clear는 이 보기를
    // 비운다(37.4절).
    outputLog->Execute("log Output log command verification");
    Log::Warning(LogGallerySelfTest, "Output log warning verification");
    part->Refresh();
    if (!outputLog->HasLine("Output log command verification") ||
        !outputLog->HasLine("Output log warning verification")) {
        return OutputLogFailed;
    }

    part->SetLevelFilter(OutputLogVerbosity::Warnings, OutputLogLevelFilter::None);
    const bool warningHidden = !outputLog->HasLine("Output log warning verification");
    part->SetLevelFilter(OutputLogVerbosity::Warnings, OutputLogLevelFilter::Filtered);
    if (!warningHidden || !part->SetSearchText("warning verification") ||
        part->VisibleLineCount() != 1 || !part->SetSearchText("")) {
        return OutputLogFailed;
    }

    outputLog->Execute("clear");
    if (part->VisibleLineCount() != 0) {
        return OutputLogFailed;
    }

    for (StringView id : GalleryWindow::TopLevelTabs) {
        if (!area->OpenTab(id) || !app.UpdatePaintCache(viewport, 1)) {
            return TabHeaderMissing;
        }

        auto* header = const_cast<Element*>(area->TabHeader(id));
        Button* close = header ? FindActive<Button>(*header) : nullptr;
        const auto point = Center(close);
        if (!point || !Click(app, *point)) {
            return TabCloseFailed;
        }

        app.BeginFrame();
        if (!app.UpdatePaintCache(viewport, 1)) {
            return TabCloseFailed;
        }

        if (area->IsOpen(id) || !area->OpenTab(id)) {
            return TabCloseFailed;
        }
    }

    if (!area->ActivateTab(GalleryWindow::ContentBrowserTab) ||
        !app.UpdatePaintCache(viewport, 1)) {
        return BrowserTabFailed;
    }

    DockManager& nested = *gallery.BrowserDocking();
    constexpr StringView nestedTabs[] = {GalleryWindow::DetailsTab,
                                         GalleryWindow::BrowserAssetsTab};
    for (StringView id : nestedTabs) {
        if (!nested.OpenTab(id) || !app.UpdatePaintCache(viewport, 1)) {
            return BrowserTabFailed;
        }

        auto* header = const_cast<Element*>(nested.TabHeader(id));
        Button* close = header ? FindActive<Button>(*header) : nullptr;
        const auto point = Center(close);
        if (!point || !Click(app, *point)) {
            return TabCloseFailed;
        }

        app.BeginFrame();
        if (!app.UpdatePaintCache(viewport, 1)) {
            return TabCloseFailed;
        }

        if (nested.IsOpen(id) || !nested.OpenTab(id)) {
            return TabCloseFailed;
        }
    }

    auto floating = SharedPtr<DockManager>::TryMake(allocator, allocator);
    if (!floating || !area->TransferTabTo(GalleryWindow::ColorsTab, *floating.Value())) {
        return DockingMissing;
    }

    app.SetRoot(floating.Value());
    if (!app.UpdatePaintCache(viewport, 1)) {
        return DockingMissing;
    }

    auto* floatingHeader =
        const_cast<Element*>(floating.Value()->TabHeader(GalleryWindow::ColorsTab));
    Button* floatingClose = floatingHeader ? FindActive<Button>(*floatingHeader) : nullptr;
    const auto floatingClosePoint = Center(floatingClose);
    if (!floatingClosePoint || !Click(app, *floatingClosePoint)) {
        return TabCloseFailed;
    }

    app.BeginFrame();
    if (!app.UpdatePaintCache(viewport, 1) || floating.Value()->IsOpen(GalleryWindow::ColorsTab) ||
        !floating.Value()->TransferTabTo(GalleryWindow::ColorsTab, *area)) {
        return TabCloseFailed;
    }

    app.SetRoot(area);
    if (!area->OpenTab(GalleryWindow::ColorsTab) || !app.UpdatePaintCache(viewport, 1)) {
        return TabHeaderMissing;
    }

    return 0;
}

} // namespace rocks::ui::gallery
