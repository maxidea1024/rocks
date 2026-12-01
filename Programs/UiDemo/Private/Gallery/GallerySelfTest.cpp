#include "GallerySelfTest.h"

#include <UiCore/ManualClock.h>
#include <Core/ScopeExit.h>
#include <UiCore/Styles/CoreStyles.h>

#include <UiFramework/Application/Application.h>
#include <UiFramework/Controls/Button.h>
#include <UiFramework/Controls/ComboBox.h>
#include <UiFramework/Layout/Overlay.h>
#include <UiFramework/Lists/TreeView.h>
#include <UiFramework/Menus/MenuPanel.h>
#include <UiFramework/Popups/MenuAnchor.h>
#include <UiFramework/Scrolling/ScrollView.h>
#include <UiFramework/Scrolling/ScrollBar.h>

namespace rocks::ui::gallery {

namespace {

// self-test 창 크기다(갤러리 기본 창과 같다).
constexpr Vec2 Viewport{1280, 800};
// 탭 끌기 판정 거리(5)를 넘기는 중간 이동 거리다.
constexpr float DragStep = 12;
// 정수 스핀을 끄는 거리와 수식 "10+5*2"의 값이다(24.8절).
constexpr float SpinDragDistance = 40;
constexpr double SpinExpressionResult = 20;
constexpr StringView SpinExpression = "10+5*2";
// 목록 행 오른쪽 끝에서 안쪽으로 들어가 누르는 거리다(단추가 없는 종류 칸 — 26.10절).
constexpr float OutlinerRowEdgeInset = 6;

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
    BrowserCollectionFailed = 203,
    OutlinerRenameFailed = 204,
    BrowserTileSizeFailed = 205,
    BrowserCheckStateFailed = 206,
    BrowserSplitterFailed = 207,
    BrowserTileRenameFailed = 208,
    BrowserTreeRenameFailed = 209,
    BrowserHeaderFailed = 210,
    BrowserListRenameFailed = 211,
    BrowserContextPositionFailed = 212,
    BrowserFormSpacingFailed = 213,
    BrowserToolbarLayoutFailed = 214,
    BrowserFolderRowFailed = 215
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

usize OutlinerIndex(TreeView& tree, StringView name) noexcept {
    for (usize i = 0; i < tree.ChildCount(); ++i) {
        if (FindLabel(*tree.ChildAt(i), name)) {
            return i;
        }
    }

    return tree.ChildCount();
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

bool VerifyOutlinerMenus(Application& app, TreeView& tree, const Geometry& viewport) noexcept {
    const auto open = [&](usize index) noexcept -> MenuPanel* {
        const auto point = Center(tree.ChildAt(index));
        if (!point) {
            return nullptr;
        }

        PointerEvent event{PointerEventType::Down, *point};
        event.button = input::MouseButton::Right;
        auto down = app.RoutePointer(event);
        event.type = PointerEventType::Up;
        auto up = app.RoutePointer(event);
        if (!down || !down.Value() || !up || !up.Value() || !app.UpdatePaintCache(viewport, 1) ||
            !tree.IsSelected(tree.ItemAtRow(index).key)) {
            return nullptr;
        }

        return FindActive<MenuPanel>(*app.GetRoot());
    };
    const auto close = [&]() noexcept {
        return app.RouteKey(0, input::InputEvent::KeyDown(input::Key::Escape)) &&
               app.UpdatePaintCache(viewport, 1);
    };

    auto* world = open(0);
    if (!world || !FindLabel(*world, "Collapse All") || !close()) {
        return false;
    }

    auto* actor = open(OutlinerIndex(tree, "Lighthouse"));
    if (!actor || !FindLabel(*actor, "Copy Actor Type") || !FindLabel(*actor, "Show Actor") ||
        FindLabel(*actor, "Copy Folder Name") || !close()) {
        return false;
    }

    const usize folderIndex = OutlinerIndex(tree, "Environment");
    auto* folder = open(folderIndex);
    if (!folder || !FindLabel(*folder, "Hide Actors in Folder") ||
        FindLabel(*folder, "Copy Actor Type")) {
        return false;
    }

    auto collapse = Center(FindLabel(*folder, "Collapse Folder"));
    return collapse && Click(app, *collapse) && app.UpdatePaintCache(viewport, 1) &&
           !tree.IsExpanded(tree.ItemAtRow(folderIndex).key) &&
           !FindActive<MenuPanel>(*app.GetRoot());
}

int VerifyOutliner(Application& app, DockManager& area, const Geometry& viewport) noexcept {
    if (!area.ActivateTab(GalleryWindow::OutlinerTab) || !app.UpdatePaintCache(viewport, 1)) {
        return OutlinerHierarchyFailed;
    }

    auto* tree = FindActive<TreeView>(area);
    auto* search = FindActive<EditableTextBox>(area);
    if (!tree || !search || tree->ChildCount() < 3 || tree->ItemAtRow(2).depth != 2) {
        return OutlinerHierarchyFailed;
    }

    const usize expandedCount = tree->ChildCount();
    const usize folderIndex = OutlinerIndex(*tree, "Environment");
    const usize actorIndex = OutlinerIndex(*tree, "Lighthouse");
    if (folderIndex >= tree->ChildCount() || actorIndex >= tree->ChildCount()) {
        return OutlinerHierarchyFailed;
    }

    const uint64 folder = tree->ItemAtRow(folderIndex).key;
    const uint64 actor = tree->ItemAtRow(actorIndex).key;
    auto* actorRow = tree->ChildAt(actorIndex);
    usize eyeIndex = 1;
    // 보이기 눈 누름은 선택을 바꾸지 않는다(UE Outliner 보이기 열 — 단추가 누름을 먹는다, 26.10절).
    const bool selectedBefore = tree->IsSelected(actor);
    auto point = Center(FindButton(*actorRow, eyeIndex));
    if (!point || !Click(app, *point) || !app.UpdatePaintCache(viewport, 1) ||
        tree->IsSelected(actor) != selectedBefore) {
        return OutlinerVisibilityFailed;
    }

    eyeIndex = 1;
    auto* eye = FindButton(*tree->ChildAt(actorIndex), eyeIndex);
    auto* image = eye ? ElementCast<Frame>(eye->ChildAt(0)) : nullptr;
    if (!image || !image->GetStyleBrush() || image->GetGeometry().size != Vec2{16, 16} ||
        image->GetStyleBrush()->vectorImage != VectorImageKey::FromPath("Outliner/Hidden")) {
        return OutlinerVisibilityFailed;
    }

    usize arrowIndex = 0;
    auto* expander = FindButton(*tree->ChildAt(folderIndex), arrowIndex);
    if (!expander || !expander->ChildAt(0) ||
        expander->ChildAt(0)->GetGeometry().size != Vec2{14, 14}) {
        return OutlinerHierarchyFailed;
    }

    // 펼침 화살표 누름은 접기만 하고 선택은 바꾸지 않는다(UE SExpanderArrow — 26.10절).
    const bool folderSelectedBefore = tree->IsSelected(folder);
    auto arrow = Center(expander);
    if (!arrow || !Click(app, *arrow) || !app.UpdatePaintCache(viewport, 1) ||
        tree->IsExpanded(folder) || tree->IsSelected(folder) != folderSelectedBefore ||
        tree->FindIndex(actor)) {
        return OutlinerHierarchyFailed;
    }

    // 키는 마지막으로 고른 항목(UE SelectorItem)에 적용된다 — 폴더 행의 단추가 아닌 자리(오른쪽 끝
    // 종류 칸)를 눌러 폴더를 고른 뒤 키를 본다.
    auto folderBounds = tree->ChildAt(folderIndex)->GetGeometry().WindowBounds();
    if (!folderBounds) {
        return OutlinerHierarchyFailed;
    }

    const Vec2 folderPoint{folderBounds.Value().max.x - OutlinerRowEdgeInset,
                           (folderBounds.Value().min.y + folderBounds.Value().max.y) * 0.5f};
    // 목록은 행 누름만 처리하고 놓음은 처리하지 않는다(UE STableRow) — Click 대신 직접 보낸다.
    (void)app.RoutePointer({PointerEventType::Down, folderPoint});
    (void)app.RoutePointer({PointerEventType::Up, folderPoint});
    if (!app.UpdatePaintCache(viewport, 1) || !tree->IsSelected(folder)) {
        return OutlinerHierarchyFailed;
    }

    const auto navigate = [&](input::Key key) noexcept {
        auto handled = app.RouteKey(0, input::InputEvent::KeyDown(key));
        return handled && handled.Value() && app.UpdatePaintCache(viewport, 1);
    };
    if (!navigate(input::Key::Right) || !tree->IsExpanded(folder) || !navigate(input::Key::Right) ||
        !tree->IsSelected(actor) || !navigate(input::Key::Left) || tree->IsExpanded(actor) ||
        !navigate(input::Key::Left) || !tree->IsSelected(folder) || !navigate(input::Key::Left) ||
        tree->IsExpanded(folder)) {
        return OutlinerHierarchyFailed;
    }

    auto searchPoint = Center(search);
    if (!searchPoint || !Click(app, *searchPoint)) {
        return OutlinerFilterFailed;
    }

    constexpr StringView query = "BEACON";
    for (char letter : query) {
        if (!app.RouteKey(0, input::InputEvent::Text(static_cast<uint8>(letter)))) {
            return OutlinerFilterFailed;
        }
    }

    // Main / Environment / Lighthouse / Beacon Light.
    if (!app.UpdatePaintCache(viewport, 1) || tree->ChildCount() != 4 ||
        tree->ItemAtRow(3).depth != 3 || !tree->IsExpanded(folder)) {
        return OutlinerFilterFailed;
    }

    const auto& field = search->GetGeometry();
    const auto clear = field.render.Apply({field.size.x - 12, field.size.y * 0.5f});
    if (!Click(app, clear) || !app.UpdatePaintCache(viewport, 1) ||
        !search->Editor().GetText().IsEmpty() || app.GetFocus(0).Get() != &search->Editor() ||
        tree->IsExpanded(folder) || tree->FindIndex(actor) || !Click(app, *arrow) ||
        !app.UpdatePaintCache(viewport, 1) || tree->ChildCount() + 1 != expandedCount) {
        return OutlinerFilterFailed;
    }

    if (!VerifyOutlinerMenus(app, *tree, viewport)) {
        return OutlinerMenuFailed;
    }

    auto pointToFolder = Center(FindLabel(*tree, "Environment"));
    if (!pointToFolder || !app.RoutePointer({PointerEventType::Down, *pointToFolder}) ||
        !app.RoutePointer({PointerEventType::Up, *pointToFolder}) || !tree->IsSelected(folder) ||
        !ExerciseRename(app, viewport, "Environment", "Exterior") ||
        !FindLabel(*tree, "Exterior")) {
        return OutlinerRenameFailed;
    }

    return 0;
}

// 경로 텍스트와 화살표는 도구줄 가운데에 놓이고, 검색 버튼의 클릭 영역만 아이콘보다 커야 한다.
bool BrowserToolbarAligned(DockManager& dock) noexcept {
    auto* firstCrumb = Ancestor<Button>(FindLabel(dock, "All"));
    const auto toolbarCenter = Center(FindLabel(dock, "Import"));
    if (!firstCrumb || !firstCrumb->Parent() || !toolbarCenter) {
        return false;
    }

    for (const auto& crumb : firstCrumb->Parent()->ActiveChildren()) {
        const Element* content = ElementCast<Button>(crumb.Get()) ? crumb->ChildAt(0) : crumb.Get();
        const auto center = Center(content);
        if (!center || math::Abs(center->y - toolbarCenter->y) > 0.5f ||
            content->GetGeometry().size.y != content->GetDesiredSize().y) {
            return false;
        }
    }

    auto* field = FindActive<EditableTextBox>(dock);
    auto* bar = field ? field->Parent() : nullptr;
    if (!bar || bar->ChildCount() != 5 || bar->ChildAt(2) != field) {
        return false;
    }

    const auto filter = bar->ChildAt(0)->GetGeometry().WindowBounds();
    const auto magnifier = bar->ChildAt(1)->GetGeometry().WindowBounds();
    const auto input = field->GetGeometry().WindowBounds();
    const auto* save = bar->ChildAt(3);
    const auto* icon = save->ChildAt(0);
    return filter && magnifier && input && magnifier.Value().min.x - filter.Value().max.x >= 8 &&
           input.Value().min.x - magnifier.Value().max.x >= 8 && icon &&
           icon->GetGeometry().size == Vec2(16, 16) && save->GetGeometry().size.x >= 28;
}

int VerifyContentBrowser(Application& app, DockManager& dock, const Geometry& viewport) noexcept {
    const auto layout = [&]() noexcept {
        return static_cast<bool>(app.UpdatePaintCache(viewport, 1));
    };
    if (!dock.ActivateTab(GalleryWindow::ContentBrowserTab) || !layout()) {
        return BrowserTabFailed;
    }

    if (!BrowserToolbarAligned(dock) || !app.UpdatePaintCache(Geometry::Root({800, 600}, {}), 1) ||
        !BrowserToolbarAligned(dock) || !layout()) {
        return BrowserToolbarLayoutFailed;
    }

    auto root = app.GetRoot();
    const auto click = [&](StringView name) noexcept {
        auto point = Center(FindLabel(*root, name));
        return point && Click(app, *point) && layout();
    };
    // Compare arranged positions across selection changes and route actual drags through both
    // splitters.
    auto* map = FindLabel(*root, "StarterMap");
    auto* card = Ancestor<Button>(map);
    if (!card || card->GetGeometry().size.y < card->GetGeometry().size.x * 1.45f) {
        return BrowserTileSizeFailed;
    }

    const auto mapBounds = map->GetGeometry();
    auto* check = Ancestor<CheckBox>(FindLabel(*root, "Level"));
    if (!check || check->GetState() != CheckState::Unchecked) {
        return BrowserCheckStateFailed;
    }

    auto* body = check->Parent();
    while (body && !(body->ChildCount() == 5 && body->ChildAt(2) &&
                     body->ChildAt(1)->GetGeometry().size.x == 6 &&
                     body->ChildAt(3)->GetGeometry().size.x == 6)) {
        body = body->Parent();
    }

    if (!body) {
        return BrowserSplitterFailed;
    }

    for (int i = 1; i <= 3; i += 2) {
        auto handle = Center(body->ChildAt(i));
        const auto width = body->ChildAt(i - 1)->GetGeometry().size.x;
        if (!handle || !Drag(app, *handle, *handle + Vec2{35, 0}) || !layout() ||
            body->ChildAt(i - 1)->GetGeometry().size.x != width + 35 ||
            !Drag(app, *handle + Vec2{35, 0}, *handle) || !layout() ||
            body->ChildAt(i - 1)->GetGeometry().size.x != width) {
            return BrowserSplitterFailed;
        }
    }

    if (!FindLabel(*root, "6 items") || !click("StarterMap") ||
        !FindLabel(*root, "6 items  (1 selected)")) {
        return BrowserSelectionFailed;
    }

    if (FindLabel(*root, "StarterMap")->GetGeometry() != mapBounds ||
        !ExerciseRename(app, viewport, "StarterMap", "Cancelled", true) ||
        !FindLabel(*root, "StarterMap")) {
        return BrowserTileRenameFailed;
    }

    if (!click("Level") || check->GetState() != CheckState::Checked ||
        !FindLabel(*root, "3 items  (1 selected)") || !click("Level")) {
        return BrowserFilterFailed;
    }

    auto* leaf = Ancestor<Button>(FindLabel(*root, "Materials"));
    if (!leaf || !leaf->Parent()) {
        return BrowserFolderRowFailed;
    }

    auto* folders = leaf->Parent();
    auto* branch = Ancestor<Button>(FindLabel(*folders, "StarterContent"));
    const auto leafBounds = leaf->GetGeometry().WindowBounds();
    const auto listBounds = folders->GetGeometry().WindowBounds();
    if (!branch || !branch->ChildAt(0) || !leafBounds || !listBounds ||
        leafBounds.Value().min.x - listBounds.Value().min.x < 3 ||
        listBounds.Value().max.x - leafBounds.Value().max.x < 3) {
        return BrowserFolderRowFailed;
    }

    // 행 안의 화살표를 눌러도 현재 폴더와 에셋 선택은 바뀌지 않는다.
    const auto caret = Center(branch->ChildAt(0)->ChildAt(0));
    if (!caret || !Click(app, *caret) || !layout() || FindLabel(*folders, "Materials") ||
        !FindLabel(*root, "6 items  (1 selected)") || !Click(app, *caret) || !layout()) {
        return BrowserFolderRowFailed;
    }

    auto* sourceLabel = FindLabel(*folders, "Materials");
    if (!sourceLabel) {
        return BrowserTreeRenameFailed;
    }

    auto indent = sourceLabel->GetGeometry().render.Apply({});
    if (!click("Materials") || !app.GetFocus(0) || !FindLabel(*app.GetFocus(0), "Materials") ||
        FindLabel(*app.GetFocus(0), "Materials")->GetGeometry().render.Apply({}) != indent ||
        !ExerciseRename(app, viewport, "Materials", "Surfaces") || !FindLabel(*root, "Surfaces")) {
        return BrowserTreeRenameFailed;
    }

    if (!FindLabel(*root, "M_Brick_Clay") || !click("‹") || !FindLabel(*root, "StarterMap")) {
        return BrowserNavigationFailed;
    }

    if (!click("Add") || !click("Folder")) {
        return BrowserCreateFailed;
    }

    const auto* apply = Ancestor<Button>(FindLabel(*root, "Apply"));
    const auto* cancel = Ancestor<Button>(FindLabel(*root, "Cancel"));
    if (!apply || !cancel) {
        return BrowserFormSpacingFailed;
    }

    const auto applyBounds = apply->GetGeometry().WindowBounds();
    const auto cancelBounds = cancel->GetGeometry().WindowBounds();
    if (!applyBounds || !cancelBounds ||
        cancelBounds.Value().min.x - applyBounds.Value().max.x < 8 ||
        applyBounds.Value().min.y != cancelBounds.Value().min.y ||
        applyBounds.Value().max.y != cancelBounds.Value().max.y) {
        return BrowserFormSpacingFailed;
    }

    if (!click("Apply") || !FindLabel(*root, "Folder *") || !click("Folder *") ||
        !ExerciseRename(app, viewport, "Folder", "Props") || !FindLabel(*root, "Props *") ||
        !click("Save All") || !FindLabel(*root, "Props")) {
        return BrowserCreateFailed;
    }

    if (!click("Import") || !click("Marble.png") || !click("Cancel") || FindLabel(*root, "Apply") ||
        FindLabel(*root, "T_Marble *")) {
        return BrowserImportFailed;
    }

    if (!click("Import") || !click("Marble.png") || !click("Apply") ||
        !FindLabel(*root, "T_Marble *")) {
        return BrowserImportFailed;
    }

    auto* query = FindActive<EditableTextBox>(dock);
    auto field = Center(query);
    if (!field || !Click(app, *field)) {
        return BrowserSearchFailed;
    }

    constexpr StringView search = "Marble";
    for (char letter : search) {
        if (!app.RouteKey(0, input::InputEvent::Text(static_cast<uint8>(letter)))) {
            return BrowserSearchFailed;
        }
    }

    if (!layout() || FindLabel(*root, "StarterMap") || !FindLabel(*root, "1 item  (1 selected)")) {
        return BrowserSearchFailed;
    }

    for (usize i = 0; i < search.ByteCount(); ++i) {
        (void)app.RouteKey(0, input::InputEvent::KeyDown(input::Key::Backspace));
    }

    if (!layout() || !click("Settings") || !click("List") || !FindLabel(*root, "StarterMap")) {
        return BrowserViewFailed;
    }

    if (!FindLabel(*root, "Name") || !FindLabel(*root, "Type") || !click("Name")) {
        return BrowserHeaderFailed;
    }

    const auto first = Center(FindLabel(*root, "StarterMap"));
    const auto last = Center(FindLabel(*root, "Advanced_Lighting"));
    if (!first || !last || first->y >= last->y || !click("Name")) {
        return BrowserHeaderFailed;
    }

    if (!click("T_Marble *") || !ExerciseRename(app, viewport, "T_Marble", "T_Granite") ||
        !FindLabel(*root, "T_Granite *")) {
        return BrowserListRenameFailed;
    }

    auto* row = Ancestor<Button>(FindLabel(*root, "Minimal_Default"));
    if (!row) {
        return BrowserContextActionFailed;
    }

    const auto rowBounds = row->GetGeometry();
    const auto asset = rowBounds.render.Apply({12, rowBounds.size.y * .5f});
    PointerEvent right{PointerEventType::Down, asset};
    right.button = input::MouseButton::Right;
    if (!app.RoutePointer(right)) {
        return BrowserContextActionFailed;
    }

    right.type = PointerEventType::Up;
    if (!app.RoutePointer(right) || !layout()) {
        return BrowserContextActionFailed;
    }

    auto* menu = FindActive<MenuPanel>(*root);
    if (!menu || row->GetStyle().normal != StyleBrush::Color(ThemeSlot::Primary) ||
        row->GetGeometry() != rowBounds) {
        return BrowserContextPositionFailed;
    }

    auto bounds = menu->GetGeometry().WindowBounds();
    if (!bounds || math::Abs(bounds.Value().min.x - asset.x) > 2 ||
        (math::Abs(bounds.Value().min.y - asset.y) > 2 &&
         math::Abs(bounds.Value().max.y - asset.y) > 2)) {
        return BrowserContextPositionFailed;
    }

    if (!layout() || !click("Add to Favorites")) {
        return BrowserContextActionFailed;
    }

    if (!click("Settings") || !click("Columns") || !FindLabel(*root, "Folder")) {
        return BrowserHeaderFailed;
    }

    if (!click("Blueprints   2") || !FindLabel(*root, "BP_Player") ||
        !FindLabel(*root, "2 items")) {
        return BrowserCollectionFailed;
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

} // namespace

int VerifyGallery(Allocator& allocator, GalleryWindow& gallery,
                  const SharedPtr<DockManager>& area) noexcept {
    // 시험 전체가 수동 시계다(Docs/Design/UiToolkit 20.3절 — 툴팁 지연을 기다리지 않고 결정적으로).
    ManualClock clock;
    Application app(allocator);
    app.SetClock(clock.Function());
    // 실제 창처럼 Overlay(팝업 호스트)로 감싼다 — 오류 팝업·메뉴가 열린다(22.6절).
    auto host = SharedPtr<Overlay>::TryMake(allocator, allocator);
    if (!host || !host.Value()->TryAddChild(area)) {
        return LayoutFailed;
    }

    app.SetRoot(host.Value());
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

    if (int checked = VerifyOutliner(app, *area, viewport); checked != 0) {
        return checked;
    }

    if (int checked = VerifyContentBrowser(app, *area, viewport); checked != 0) {
        return checked;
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

    // Tool Tip 행의 첫 버튼("Hover me")에 올리면 지연 뒤 밝은 글자 툴팁이 열린다(UW4t).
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

    bool bright = false;
    if (cache) {
        for (const PaintBox& box : cache.Value()->List().Boxes()) {
            bright = bright || (box.roundedBox && box.color == BrightToolTipFill);
        }
    }

    const bool tipOpen = app.IsToolTipOpen(0);
    app.CloseToolTip(0);
    if (!tipOpen || !bright) {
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

    return 0;
}

} // namespace rocks::ui::gallery
