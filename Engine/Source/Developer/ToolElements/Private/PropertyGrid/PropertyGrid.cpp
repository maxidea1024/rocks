#include <ToolElements/PropertyGrid/PropertyGrid.h>

#include "PropertyGridAdvancedRow.h"
#include "PropertyGridPropertyRow.h"
#include "PropertyGridRow.h"
#include "PropertyGridRowSource.h"
#include "PropertyGridText.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <Core/Text/StringBuilder.h>
#include <Localization/Loc.h>
#include <ToolElements/ToolElementsLog.h>
#include <UiCore/PaintList.h>
#include <UiCore/Styles/CoreIcons.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiCore/Styles/ScrollBarStyle.h>
#include <UiCore/Styles/StyleBrush.h>
#include <UiCore/UiHostServices.h>
#include <UiFramework/Popups/TextToolTip.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Application/UiTimer.h>
#include <UiFramework/Controls/SearchBox.h>
#include <UiFramework/Layout/Frame.h>
#include <UiFramework/Layout/HorizontalStack.h>
#include <UiFramework/Layout/Overlay.h>
#include <UiFramework/Layout/VerticalStack.h>
#include <UiFramework/Layout/WrapStack.h>
#include <UiFramework/Lists/TreeView.h>
#include <UiFramework/Menus/MenuBuilder.h>
#include <UiFramework/Menus/MenuContext.h>
#include <UiFramework/Popups/MenuAnchor.h>
#include <UiFramework/Text/CommonText.h>
#include <UiFramework/Text/PlainLabel.h>
#include <UiFramework/Text/TextShaper.h>

namespace rocks::ui {

namespace {

// 보기 설정 버튼(톱니 — UE DetailsView.ViewOptions)과 수정 배지(UE Icons.BadgeModified)다.
constexpr VectorImageKey ViewOptionsIcon = VectorImageKey::FromPath("Common/Settings");
constexpr Vec2 ViewOptionsIconSize{16, 16};
constexpr Vec2 BadgeSize{6, 6};
constexpr TextLiteral ViewOptionsToolTip =
    Loc("ToolElements.PropertyGrid.ViewOptions", "View Options");
// 보기 메뉴·행 메뉴 글자다(UE SDetailsView·PropertyEditorModule 원문).
constexpr TextLiteral GridShowOnlyModified =
    Loc("ToolElements.PropertyGrid.ShowOnlyModified", "Show Only Modified Properties");
constexpr TextLiteral GridShowAllAdvanced =
    Loc("ToolElements.PropertyGrid.ShowAllAdvanced", "Show All Advanced Details");
constexpr TextLiteral GridShowChildOnCategoryMatch =
    Loc("ToolElements.PropertyGrid.ShowChildOnCategoryMatch", "Show Child On Category Match");
constexpr TextLiteral GridShowSections =
    Loc("ToolElements.PropertyGrid.ShowSections", "Show Sections");
constexpr TextLiteral GridShowHelperSections =
    Loc("ToolElements.PropertyGrid.ShowHelperSections", "Show Helper Sections");
constexpr TextLiteral GridCollapseAll =
    Loc("ToolElements.PropertyGrid.CollapseAll", "Collapse All");
constexpr TextLiteral GridExpandAll = Loc("ToolElements.PropertyGrid.ExpandAll", "Expand All");
constexpr TextLiteral GridExpansionHeading =
    Loc("ToolElements.PropertyGrid.ExpansionSection", "Expansion");
constexpr TextLiteral GridEditHeading = Loc("ToolElements.PropertyGrid.EditSection", "Edit");
constexpr TextLiteral GridCopyCategory =
    Loc("ToolElements.PropertyGrid.CopyCategory", "Copy All Properties in Category");
constexpr TextLiteral GridPasteCategory =
    Loc("ToolElements.PropertyGrid.PasteCategory", "Paste All Properties in Category");
constexpr TextLiteral GridCopyGroup =
    Loc("ToolElements.PropertyGrid.CopyGroup", "Copy All Properties in Group");
constexpr TextLiteral GridPasteGroup =
    Loc("ToolElements.PropertyGrid.PasteGroup", "Paste All Properties in Group");
constexpr TextLiteral GridCopy = ui::CommonText::Copy;
constexpr TextLiteral GridPaste = ui::CommonText::Paste;
constexpr TextLiteral GridCopyDisplayName =
    Loc("ToolElements.PropertyGrid.CopyDisplayName", "Copy Display Name");
constexpr TextLiteral GridCopyInternalName =
    Loc("ToolElements.PropertyGrid.CopyInternalName", "Copy Internal Name");

bool IsCategory(const PropertyGridItem& item) noexcept {
    return item.kind == PropertyGridItemKind::Category;
}

// 값을 바꿀 수 있는 항목인지다(붙여넣기 — UE CanPasteProperty: 읽기 전용·비활성·편집 조건 끔이면
// 못 한다).
bool IsEditable(const PropertyGridItem& item) noexcept {
    // 편집 조건은 꺼짐만 막는다(섞임은 편집 가능 — 35.12절).
    return !item.readOnly && item.enabled &&
           item.editConditionToggle.ValueOr(CheckState::Checked) != CheckState::Unchecked;
}

// 실패한 격자 동작을 원인과 함께 경고한다(사용자 조작 경로 — 돌려줄 곳이 없다).
void WarnGridFailure(const Result<void>& result, StringView action) noexcept {
    if (!result) {
        Log::Warning(LogToolElements, "The property grid could not {Action}: {Error}", action,
                     ErrorCodeName(result.Error()));
    }
}

} // namespace

PropertyGrid::PropertyGrid(Allocator& allocator, SharedPtr<TextShaper> shaper,
                           Platform platform) noexcept
    : Element(allocator), allocator_(allocator), shaper_(Move(shaper)), platform_(platform),
      viewId_(allocator), sectionIds_(allocator), selectedSections_(allocator),
      spacing_(ResolvePropertyGridSpacing(
          [](const auto& key) noexcept { return DefaultMetricValue(key); })),
      nodes_(allocator), roots_(allocator), visibleRoots_(allocator), advancedExpanded_(allocator),
      savedExpansion_(allocator), savedAdvanced_(allocator), searchText_(allocator),
      words_(allocator), seen_(allocator) {
    SetClipToBounds(true);
}

PropertyGrid::~PropertyGrid() noexcept = default;

Result<void> PropertyGrid::Initialize(Args&& args) noexcept {
    if (initialized_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    if (!args.source || !shaper_) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto ellipsis = MakeEllipsisMarker(allocator_, shaper_, PropertyGridFontSize);
    if (!ellipsis) {
        return Result<void>::Failure(ellipsis.Error());
    }

    ellipsis_ = ellipsis.Value();
    source_ = args.source;
    options_ = args.viewOptions;
    optionsChanged_ = Move(args.onViewOptionsChanged);
    customFilter_ = Move(args.customFilter);
    ratioChanged_ = Move(args.onValueRatioChanged);
    if (auto named = viewId_.TryAssign(args.viewId); !named) {
        return named;
    }

    columns_.SetValueRatio(args.valueRatio);
    columns_.SetMinRightWidth(args.rightColumnWidth);
    committedRatio_ = columns_.ValueRatio();
    spacing_ =
        ResolvePropertyGridSpacing([this](const auto& key) noexcept { return FindMetric(key); });
    PropertyGrid* self = this;
    // 비율·폭·올림이 바뀌면 보이는 행을 다시 배치한다(저장 알림은 끌기를 놓을 때 —
    // ColumnsResizeFinished).
    columns_.SetOnChanged(Delegate<void()>::CreateLambda([self]() noexcept {
        if (!self->tree_) {
            return;
        }

        for (usize i = 0; i < self->tree_->ChildCount(); ++i) {
            if (auto* row = ElementCast<PropertyGridPropertyRow>(self->tree_->ChildAt(i))) {
                row->ColumnsChanged();
            }
        }
    }));

    auto rows = SharedPtr<RowSource>::TryMake(allocator_, *this);
    auto stack = SharedPtr<VerticalStack>::TryMake(allocator_, allocator_);
    auto body = SharedPtr<Overlay>::TryMake(allocator_, allocator_);
    auto menu = MenuAnchor::MakeContextAnchor(allocator_);
    if (!rows || !stack || !body || !menu) {
        return Result<void>::Failure(!rows    ? rows.Error()
                                     : !stack ? stack.Error()
                                     : !body  ? body.Error()
                                              : menu.Error());
    }

    rows_ = rows.Value();
    stack_ = stack.Value();
    body_ = body.Value();
    rowMenu_ = menu.Value();
    rowMenu_->SetMenuFactory(MenuAnchor::MenuFactory::CreateRaw(this, &PropertyGrid::MakeRowMenu));
    auto tree = SharedPtr<TreeView>::TryMake(allocator_, allocator_, *rows_);
    auto empty = MakeGridLabel(allocator_, shaper_, PropertyGridNoResults, Typeface::Regular,
                               ColorRef{ColorSource::SubduedForeground});
    if (!tree || !empty) {
        return Result<void>::Failure(!tree ? tree.Error() : empty.Error());
    }

    tree_ = tree.Value();
    empty_ = empty.Value();
    // 펼침 바뀜은 모두 트리 알림 하나로 원본에 간다(화살표·키보드·모두 펼치기/접기 포함).
    tree_->SetOnExpansionChanged(
        Delegate<void(uint64, bool)>::CreateLambda([self](uint64 key, bool expanded) noexcept {
            self->ExpansionChanged(key, false, expanded);
        }));
    // 행이 바탕을 스스로 칠한다. 목록은 글자색만 준다.
    tree_->SetRowPainting(ListRowPainting::TextColor);
    tree_->SetSelectionMode(ListSelectionMode::None);
    tree_->SetSelectOnNavigation(false);
    tree_->SetRowHeightMode(ListRowHeightMode::Measured);
    auto built = tree_->SetRowHeight(PropertyGridRowMinHeight);

    if (built && args.showFilterArea) {
        built = BuildTopBar();
        if (built) {
            built = BuildSectionRow();
        }
    }

    if (built) {
        built = BuildBody();
    }

    if (built) {
        built = stack_->TryAddSlot(body_, {.rule = StackSizeRule::Fill});
    }

    if (built) {
        built = TryAddChild(stack_);
    }

    if (built) {
        built = TryAddChild(rowMenu_);
    }

    if (!built) {
        return built;
    }

    initialized_ = true;
    return Refresh();
}

Result<void> PropertyGrid::BuildTopBar() noexcept {
    auto bar = SharedPtr<HorizontalStack>::TryMake(allocator_, allocator_);
    auto search = SharedPtr<SearchBox>::TryMake(allocator_, allocator_, shaper_, platform_);
    auto button = SharedPtr<MenuAnchor>::TryMake(allocator_, allocator_);
    auto icon = SharedPtr<Frame>::TryMake(allocator_, allocator_);
    auto badge = SharedPtr<Frame>::TryMake(allocator_, allocator_);
    auto content = SharedPtr<Overlay>::TryMake(allocator_, allocator_);
    auto badgeSlot = SharedPtr<Frame>::TryMake(allocator_, allocator_);
    if (!bar || !search || !button || !icon || !badge || !content || !badgeSlot) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    search_ = search.Value();
    viewButton_ = button.Value();
    badge_ = badge.Value();
    PropertyGrid* self = this;
    auto built =
        search_->Initialize({.onTextChanged = Delegate<void(StringView)>::CreateLambda(
                                 [self](StringView text) noexcept { self->SearchChanged(text); })});
    icon.Value()->SetDesiredSize(ViewOptionsIconSize);
    icon.Value()->SetVisibility(Visibility::HitTestInvisible);
    badge.Value()->SetDesiredSize(BadgeSize);
    if (built) {
        built = icon.Value()->SetStyleBrush(
            StyleBrush::SvgForeground(ViewOptionsIcon, ViewOptionsIconSize));
    }

    if (built) {
        built = badge.Value()->SetStyleBrush(
            StyleBrush::RoundedBox(ThemeSlot::Primary, BadgeSize.x * 0.5f));
    }

    if (built) {
        built = badgeSlot.Value()->Construct({.content = badge.Value(),
                                              .brush = TransparentBrush(),
                                              .horizontalAlignment = StackAlignment::End,
                                              .verticalAlignment = StackAlignment::Start});
    }

    if (built) {
        badgeSlot.Value()->SetVisibility(Visibility::HitTestInvisible);
        built = content.Value()->TryAddChild(icon.Value());
    }

    if (built) {
        built = content.Value()->TryAddChild(badgeSlot.Value());
    }

    if (built) {
        built = viewButton_->Construct(
            {.content = content.Value(),
             .makeMenu = MenuAnchor::MenuFactory::CreateRaw(this, &PropertyGrid::MakeViewMenu)});
    }

    if (built) {
        built = viewButton_->SetThemeStyle(SimpleButtonStyleName, SimpleButtonStyle);
    }

    if (built) {
        built = SetTextToolTip(*viewButton_, allocator_, shaper_, ViewOptionsToolTip);
    }

    // 여백은 검색 상자에만 있고 단추는 줄 끝에 붙는다(UE SDetailsView::Construct).
    const float searchGap = spacing_.searchPadding;
    if (built) {
        built = bar.Value()->TryAddSlot(search_, {.rule = StackSizeRule::Fill,
                                                  .before = searchGap,
                                                  .after = searchGap,
                                                  .crossBefore = searchGap,
                                                  .crossAfter = searchGap,
                                                  .alignment = StackAlignment::Center});
    }

    if (built) {
        built = bar.Value()->TryAddSlot(viewButton_, {.alignment = StackAlignment::Center});
    }

    if (built) {
        built = stack_->TryAddSlot(bar.Value(), {});
    }

    if (built) {
        bar_ = bar.Value();
    }

    return built;
}

Result<void> PropertyGrid::BuildBody() noexcept {
    auto treeFrame = SharedPtr<Frame>::TryMake(allocator_, allocator_);
    auto emptyFrame = SharedPtr<Frame>::TryMake(allocator_, allocator_);
    if (!treeFrame || !emptyFrame) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    // 표 여백(UE DetailsViewStyle TablePadding)이다. 막대 칸은 목록이 스스로 비운다(38장).
    auto built = treeFrame.Value()->Construct({.content = tree_, .padding = spacing_.tablePadding});
    // 스크롤 막대 칸과 마지막 행 아래는 구분선과 같은 바탕이다(UE SDetailsView GridLine).
    if (built) {
        built = treeFrame.Value()->SetStyleBrush(StyleBrush::Color(ThemeSlot::Recessed));
    }

    if (built) {
        built = emptyFrame.Value()->Construct({.content = empty_,
                                               .brush = TransparentBrush(),
                                               .padding = spacing_.emptyMessagePadding,
                                               .horizontalAlignment = StackAlignment::Center,
                                               .verticalAlignment = StackAlignment::Start});
    }

    if (built) {
        emptyFrame.Value()->SetVisibility(Visibility::HitTestInvisible);
        empty_->SetVisibility(Visibility::Collapsed);
        built = body_->TryAddChild(treeFrame.Value());
    }

    if (built) {
        built = body_->TryAddChild(emptyFrame.Value());
    }

    if (built) {
        treeFrame_ = treeFrame.Value();
        emptyFrame_ = emptyFrame.Value();
    }

    return built;
}

Result<void> PropertyGrid::AddNode(HashMap<uint64, Node>& nodes, Array<uint64>& fresh, uint64 key,
                                   uint64 parent) noexcept {
    if (key == 0 || (key & PropertyGridAdvancedKeyBit) != 0) {
        Log::Error(LogToolElements, "A property grid source returned an invalid key {Key}", key);
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (nodes.Find(key)) {
        Log::Error(LogToolElements, "A property grid source repeated the key {Key}", key);
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    Node node(allocator_);
    if (!source_->Describe(key, node.item)) {
        Log::Error(LogToolElements, "A property grid source could not describe the key {Key}", key);
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    node.item.key = key;
    node.parent = parent;
    // 종류 자리 규칙이다(35.2절): 범주는 루트에만, 원소는 배열 머리 아래에만.
    const PropertyGridItemKind kind = node.item.kind;
    const Node* parentNode = parent != 0 ? nodes.Find(parent) : nullptr;
    if (kind == PropertyGridItemKind::Category && parent != 0) {
        Log::Error(LogToolElements,
                   "A property grid source placed the category {Key} below {Parent}", key, parent);
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (kind == PropertyGridItemKind::ArrayElement &&
        (!parentNode || parentNode->item.kind != PropertyGridItemKind::ArrayHeader)) {
        Log::Error(LogToolElements,
                   "A property grid source placed the array element {Key} outside an array header",
                   key);
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (auto stored = nodes.InsertOrAssign(key, Move(node)); !stored) {
        return Result<void>::Failure(stored.Error());
    }

    if (!seen_.Contains(key)) {
        if (auto noted = fresh.TryPushBack(key); !noted) {
            return noted;
        }
    }

    Array<uint64> children(allocator_);
    bool simple = false;
    bool advanced = false;
    const uint32 count = nodes.Find(key)->item.hidesChildren ? 0 : source_->ChildCount(key);
    for (uint32 i = 0; i < count; ++i) {
        const uint64 child = source_->ChildKey(key, i);
        if (auto added = AddNode(nodes, fresh, child, key); !added) {
            return added;
        }

        if (auto listed = children.TryPushBack(child); !listed) {
            return listed;
        }

        // 고급은 범주 바로 아래만 나눈다.
        if (nodes.Find(child)->item.advanced) {
            advanced = true;
        } else {
            simple = true;
        }
    }

    // 자식이 넣은 항목으로 표가 다시 잡혔을 수 있다 — 다시 찾는다.
    Node* stored = nodes.Find(key);
    stored->sourceChildren = Move(children);
    if (kind != PropertyGridItemKind::Category || !advanced) {
        return Result<void>::Success();
    }

    // 고급 펼침 행은 여기서 미리 만든다(거르기는 표를 바꾸지 않는다).
    stored->onlyAdvanced = !simple;
    Node toggle(allocator_);
    toggle.item = stored->item;
    toggle.item.key = key | PropertyGridAdvancedKeyBit;
    toggle.item.categoryColor.Reset();
    toggle.parent = key;
    toggle.advancedToggle = true;
    auto inserted = nodes.InsertOrAssign(key | PropertyGridAdvancedKeyBit, Move(toggle));
    return inserted ? Result<void>::Success() : Result<void>::Failure(inserted.Error());
}

Result<void> PropertyGrid::RebuildNodes() noexcept {
    // 새 표에 다 지은 뒤에만 바꾼다(중간 실패가 반쯤 지은 표를 남기지 않는다).
    HashMap<uint64, Node> nodes(allocator_);
    Array<uint64> roots(allocator_);
    Array<uint64> fresh(allocator_);
    const uint32 count = source_->RootCount();
    for (uint32 i = 0; i < count; ++i) {
        const uint64 key = source_->RootKey(i);
        if (auto added = AddNode(nodes, fresh, key, 0); !added) {
            return added;
        }

        if (auto root = roots.TryPushBack(key); !root) {
            return root;
        }
    }

    nodes_ = Move(nodes);
    roots_ = Move(roots);
    return ApplyInitialExpansion(fresh.View());
}

Result<void> PropertyGrid::ApplyInitialExpansion(Span<const uint64> fresh) noexcept {
    // 처음 펼침은 원본의 저장값이다 — 다시 알리지 않는다.
    const bool quiet = quietExpansion_;
    quietExpansion_ = true;
    Result<void> result = Result<void>::Success();
    for (uint64 key : fresh) {
        const Node* node = FindNode(key);
        if (!node) {
            continue;
        }

        if (auto marked = seen_.Add(key); !marked) {
            result = Result<void>::Failure(marked.Error());
            break;
        }

        const PropertyGridItem item = node->item;
        const bool category = IsCategory(item);
        // 범주는 펼침, 고급만 가진 범주는 접힘(UE DetailCategoryBuilderImpl.cpp 1080행).
        const bool defaultExpanded = category && !node->onlyAdvanced;
        // 자식이 없어도 묻는다(지금 빈 범주에 나중에 자식이 생겨도 처음 펼침을 따른다 — 자식 없는
        // 마디의 펼침은 트리가 쓰지 않는다).
        if (source_->InitialExpansion(item, false, defaultExpanded)) {
            if (result = tree_->SetExpanded(key, true); !result) {
                break;
            }
        }

        if (category && source_->InitialExpansion(item, true, false)) {
            if (result = SetAdvancedState(key, true); !result) {
                break;
            }
        }
    }

    quietExpansion_ = quiet;
    return result;
}

Result<void> PropertyGrid::Refresh() noexcept {
    if (!initialized_) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    if (auto rebuilt = RebuildNodes(); !rebuilt) {
        // 옛 서술의 글자는 원본이 이미 바꿨을 수 있다 — 격자를 비운다(다음 배치가 옛 키를 묶지
        // 않게 보이는 루트도 지운다).
        Log::Error(LogToolElements, "The property grid could not read its source: {Error}",
                   ErrorCodeName(rebuilt.Error()));
        nodes_.Clear();
        roots_.Clear();
        visibleRoots_.Clear();
        highlighted_.Reset();
        tree_->Refresh();
        InvalidateLayout();
        return rebuilt;
    }

    if (highlighted_ && !FindNode(*highlighted_)) {
        highlighted_.Reset();
    }

    WarnGridFailure(UpdateSections(), "show its sections");
    return ApplyFilter();
}

Result<void> PropertyGrid::UpdateItemStates() noexcept {
    if (!initialized_) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    for (auto entry : nodes_) {
        Node& node = entry.value;
        if (node.advancedToggle) {
            continue;
        }

        PropertyGridItem item{};
        if (!source_->Describe(entry.key, item)) {
            Log::Error(LogToolElements, "A property grid source could not describe the key {Key}",
                       entry.key);
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        item.key = entry.key;
        node.item = Move(item);
    }

    for (usize i = 0; i < tree_->ChildCount(); ++i) {
        auto* row = ElementCast<PropertyGridPropertyRow>(tree_->ChildAt(i));
        const Node* node = row ? FindNode(row->Key()) : nullptr;
        if (node) {
            if (auto applied = row->ApplyState(node->item); !applied) {
                return applied;
            }
        }
    }

    return Result<void>::Success();
}

SharedPtr<Element> PropertyGrid::SelfReference() const noexcept {
    if (Element* parent = Parent()) {
        return parent->FindChild(this);
    }

    const Application* app = Application::Find(*this);
    SharedPtr<Element> root = app ? app->GetRoot() : SharedPtr<Element>{};
    return root.Get() == this ? root : SharedPtr<Element>{};
}

const PropertyGrid::Node* PropertyGrid::FindNode(uint64 key) const noexcept {
    return nodes_.Find(key);
}

bool PropertyGrid::Matches(const PropertyGridItem& item, bool forCategory) noexcept {
    if (forCategory && !options_.showChildOnCategoryMatch) {
        return false;
    }

    // 이름은 행 label과 같은 언어로 푼 글자로 찾는다(번역한 이름 — 내부 이름은 영어 도구 이름).
    // 풀지 못하면 거르기 한 번에 Warning 하나를 남기고 이름 없이 나머지 글자로 찾는다.
    auto shown = ResolveGridText(*this, item.displayName.text);
    if (!shown && !searchNameWarned_) {
        searchNameWarned_ = true;
        Log::Warning(LogToolElements,
                     "The property grid could not resolve the name of row {Key} for search: "
                     "{Error}",
                     item.key, ErrorCodeName(shown.Error()));
    }

    const StringView name = shown ? shown.Value().value.View() : StringView();
    for (const String& word : words_) {
        const StringView text = word.View();
        if (!ContainsWord(name, text) && !ContainsWord(item.internalName, text) &&
            !ContainsWord(item.valueText, text) && !ContainsWord(item.filterText, text)) {
            return false;
        }
    }

    return true;
}

bool PropertyGrid::IsModified(uint64 key) const noexcept {
    const Node* node = FindNode(key);
    return node && (node->item.differsFromDefault || node->item.customResetVisible);
}

bool PropertyGrid::IsAdvancedForced(uint64 categoryKey) const noexcept {
    if (!words_.IsEmpty() || options_.showAllAdvanced) {
        return true;
    }

    // 고급 항목만 가진 범주는 고급을 늘 펼친다(UE DetailCategoryBuilderImpl.cpp 1336행
    // bForceAdvanced — 범주 자체는 처음 접힘, 1080행).
    const Node* node = FindNode(categoryKey);
    return node && node->onlyAdvanced;
}

Result<bool> PropertyGrid::Filter(uint64 key, bool ancestorMatched) noexcept {
    // 거르기는 표에 넣지 않는다 — node 포인터는 재귀 동안 그대로다.
    Node* node = nodes_.Find(key);
    if (!node) {
        return Result<bool>::Success(false);
    }

    const bool searching = !words_.IsEmpty();
    const bool category = IsCategory(node->item);
    const bool selfMatched = searching && Matches(node->item, category);
    node->matched = selfMatched;
    const bool passDown = ancestorMatched || selfMatched;
    node->children.Clear();

    // 일반 자식, 그 뒤 고급 펼침 행, 펼쳤으면 고급 자식이다(범주 바로 아래만 고급을 나눈다).
    Array<uint64> advanced(allocator_);
    for (uint64 child : node->sourceChildren) {
        auto visible = Filter(child, passDown);
        if (!visible) {
            return visible;
        }

        if (!visible.Value()) {
            continue;
        }

        const Node* childNode = FindNode(child);
        const bool isAdvanced = category && childNode && childNode->item.advanced;
        auto stored = isAdvanced ? advanced.TryPushBack(child) : node->children.TryPushBack(child);
        if (!stored) {
            return Result<bool>::Failure(stored.Error());
        }
    }

    if (category && !advanced.IsEmpty()) {
        if (auto toggle = node->children.TryPushBack(key | PropertyGridAdvancedKeyBit); !toggle) {
            return Result<bool>::Failure(toggle.Error());
        }

        if (IsAdvancedForced(key) || advancedExpanded_.Contains(key)) {
            if (auto appended = node->children.TryAppend(advanced.View()); !appended) {
                return Result<bool>::Failure(appended.Error());
            }
        }
    }

    const bool hasVisibleChildren = !node->children.IsEmpty();
    if (category) {
        // 범주는 보이는 자식이 있고 고른 구획에 들 때만 보인다.
        return Result<bool>::Success(hasVisibleChildren && PassesSections(key));
    }

    const bool searchOk = !searching || selfMatched || ancestorMatched || hasVisibleChildren;
    const bool modifiedOk = !ShowsOnlyModified() || IsModified(key) || hasVisibleChildren;
    if (searching && hasVisibleChildren && !ancestorMatched) {
        // 맞은 자손이 있으면 펼친다(검색이 끝나면 되돌린다).
        if (auto expanded = tree_->SetExpanded(key, true); !expanded) {
            return Result<bool>::Failure(expanded.Error());
        }
    }

    return Result<bool>::Success(searchOk && modifiedOk);
}

Result<void> PropertyGrid::ApplyFilter() noexcept {
    searchNameWarned_ = false;
    visibleRoots_.Clear();
    for (uint64 root : roots_) {
        auto visible = Filter(root, false);
        if (!visible) {
            // 반쯤 거른 목록을 보이지 않는다.
            visibleRoots_.Clear();
            tree_->Refresh();
            return Result<void>::Failure(visible.Error());
        }

        if (!visible.Value()) {
            continue;
        }

        if (!words_.IsEmpty()) {
            if (auto expanded = tree_->SetExpanded(root, true); !expanded) {
                return expanded;
            }
        }

        if (auto added = visibleRoots_.TryPushBack(root); !added) {
            return added;
        }
    }

    const bool filtering = !words_.IsEmpty() || ShowsOnlyModified() || FiltersSections();
    empty_->SetVisibility(visibleRoots_.IsEmpty() && filtering ? Visibility::HitTestInvisible
                                                               : Visibility::Collapsed);
    if (badge_) {
        const bool badged = options_.showOnlyModified || options_.showAllAdvanced ||
                            options_.showChildOnCategoryMatch || IsCustomFilterActive();
        badge_->SetVisibility(badged ? Visibility::HitTestInvisible : Visibility::Hidden);
    }

    tree_->Refresh();
    InvalidateLayout();
    return Result<void>::Success();
}

void PropertyGrid::SearchChanged(StringView text) noexcept {
    if (auto stored = searchText_.TryAssign(text); !stored) {
        Log::Warning(LogToolElements, "The property grid search text could not be stored: {Error}",
                     ErrorCodeName(stored.Error()));
        return;
    }

    words_.Clear();
    StringView rest = text.TrimAscii();
    while (!rest.IsEmpty()) {
        StringView word = rest;
        const bool more = rest.Split(" ", word, rest);
        word = word.TrimAscii();
        if (!word.IsEmpty()) {
            String copy(allocator_);
            if (!copy.TryAssign(word) || !words_.TryPushBack(Move(copy))) {
                Log::Warning(LogToolElements, "The property grid search words could not be stored");
                words_.Clear();
                break;
            }
        }

        if (!more) {
            break;
        }

        rest = rest.TrimAscii();
    }

    // 검색 시작에 펼침을 저장하고 끝에 되돌린다(UE SDetailsViewBase.cpp 1175행) — 저장한 것이
    // 비었어도(모두 접힌 채 검색) 끝은 늘 되돌린다.
    const bool searching = !words_.IsEmpty();
    const bool started = searching && !searching_;
    const bool ended = !searching && searching_;
    if (started) {
        SaveExpansionForSearch();
    }

    searching_ = searching;
    auto applied = ApplyFilter();
    if (ended) {
        RestoreExpansionAfterSearch();
        applied = ApplyFilter();
    }

    if (!applied) {
        Log::Warning(LogToolElements, "The property grid could not filter: {Error}",
                     ErrorCodeName(applied.Error()));
    }
}

void PropertyGrid::SaveExpansionForSearch() noexcept {
    savedExpansion_.Clear();
    savedAdvanced_.Clear();
    for (auto entry : nodes_) {
        if (entry.value.advancedToggle) {
            continue;
        }

        auto saved = savedExpansion_.InsertOrAssign(entry.key, tree_->IsExpanded(entry.key));
        if (saved && IsCategory(entry.value.item)) {
            saved = savedAdvanced_.InsertOrAssign(entry.key, advancedExpanded_.Contains(entry.key));
        }

        if (!saved) {
            // 저장하지 못한 키는 검색이 펼친 채 남는다 — 원인을 남긴다.
            Log::Warning(LogToolElements,
                         "The property grid expansion could not be saved before a search: {Error}",
                         ErrorCodeName(saved.Error()));
            return;
        }
    }
}

void PropertyGrid::RestoreExpansionAfterSearch() noexcept {
    // 검색 전 상태로 되돌린다(원본은 이미 그 값을 저장했다 — 알리지 않는다). 검색 중 새로 생긴
    // 키는 그대로 둔다.
    const bool quiet = quietExpansion_;
    quietExpansion_ = true;
    for (auto entry : savedExpansion_) {
        if (FindNode(entry.key) && tree_->IsExpanded(entry.key) != entry.value) {
            WarnGridFailure(tree_->SetExpanded(entry.key, entry.value), "restore an expansion");
        }
    }

    for (auto entry : savedAdvanced_) {
        if (FindNode(entry.key)) {
            WarnGridFailure(SetAdvancedState(entry.key, entry.value),
                            "restore an advanced expansion");
        }
    }

    quietExpansion_ = quiet;
    savedExpansion_.Clear();
    savedAdvanced_.Clear();
}

Result<void> PropertyGrid::SetSearchText(StringView text) noexcept {
    if (!initialized_) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    // 상자 글자를 바꾸고 바로 거른다(상자의 늦춘 알림이 오면 같은 글자로 한 번 더 거른다 — 결과는
    // 같다).
    auto set = search_ ? search_->SetText(text) : Result<void>::Success();
    SearchChanged(text);
    return set;
}

StringView PropertyGrid::SearchText() const noexcept {
    return searchText_.View();
}

Span<const String> PropertyGrid::SearchWords() const noexcept {
    return words_.View();
}

const PropertyGridViewOptions& PropertyGrid::ViewOptions() const noexcept {
    return options_;
}

Result<void> PropertyGrid::SetViewOptions(const PropertyGridViewOptions& options) noexcept {
    options_ = options;
    if (!initialized_) {
        return Result<void>::Success();
    }

    if (auto updated = UpdateSections(); !updated) {
        return updated;
    }

    return ApplyFilter();
}

void PropertyGrid::ViewOptionsChanged() noexcept {
    optionsChanged_.ExecuteIfBound(options_);
    WarnGridFailure(UpdateSections(), "show its sections");
    if (auto applied = ApplyFilter(); !applied) {
        Log::Warning(LogToolElements, "The property grid could not filter: {Error}",
                     ErrorCodeName(applied.Error()));
    }
}

bool PropertyGrid::IsCustomFilterActive() const noexcept {
    return customFilter_ && customFilter_->isActive.IsBound() && customFilter_->isActive.Execute();
}

void PropertyGrid::ToggleCustomFilter() noexcept {
    customFilter_->toggle.ExecuteIfBound();
    // 항목은 준 쪽이 다시 읽힌다. 여기서는 배지를 맞춘다.
    if (auto applied = ApplyFilter(); !applied) {
        Log::Warning(LogToolElements, "The property grid could not filter: {Error}",
                     ErrorCodeName(applied.Error()));
    }
}

Result<void> PropertyGrid::ExpandAll() noexcept {
    if (!tree_) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    return tree_->ExpandAll();
}

void PropertyGrid::CollapseAll() noexcept {
    if (tree_) {
        tree_->CollapseAll();
    }
}

Result<void> PropertyGrid::SetExpanded(uint64 key, bool expanded) noexcept {
    const Node* node = FindNode(key);
    if (!node || node->advancedToggle) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    return tree_->SetExpanded(key, expanded);
}

bool PropertyGrid::IsExpanded(uint64 key) const noexcept {
    return tree_ && tree_->IsExpanded(key);
}

Result<void> PropertyGrid::SetAdvancedExpanded(uint64 categoryKey, bool expanded) noexcept {
    const Node* node = FindNode(categoryKey);
    if (!node || node->advancedToggle || !IsCategory(node->item)) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    if (auto set = SetAdvancedState(categoryKey, expanded); !set) {
        return set;
    }

    return ApplyFilter();
}

Result<void> PropertyGrid::SetAdvancedState(uint64 categoryKey, bool expanded) noexcept {
    if (expanded == advancedExpanded_.Contains(categoryKey)) {
        return Result<void>::Success();
    }

    if (expanded) {
        if (auto added = advancedExpanded_.Add(categoryKey); !added) {
            return Result<void>::Failure(added.Error());
        }
    } else {
        advancedExpanded_.Erase(categoryKey);
    }

    ExpansionChanged(categoryKey, true, expanded);
    return Result<void>::Success();
}

void PropertyGrid::ExpansionChanged(uint64 key, bool advanced, bool expanded) noexcept {
    // 검색이 펼친 것·검색 끝 복원·처음 펼침은 사용자의 펼침이 아니다(저장하지 않는다).
    if (searching_ || quietExpansion_ || !source_) {
        return;
    }

    const Node* node = FindNode(key);
    if (!node || node->advancedToggle) {
        return;
    }

    const PropertyGridItem item = node->item;
    source_->OnExpansionChanged(item, advanced, expanded);
}

bool PropertyGrid::IsAdvancedExpanded(uint64 categoryKey) const noexcept {
    return advancedExpanded_.Contains(categoryKey);
}

void PropertyGrid::ToggleExpansion(uint64 key, bool recursive) noexcept {
    const Node* node = FindNode(key);
    if (!node || node->advancedToggle) {
        return;
    }

    // 알림은 트리 펼침 알림이 보낸다(ExpansionChanged).
    const bool next = !tree_->IsExpanded(key);
    WarnGridFailure(recursive ? tree_->SetExpandedRecursive(key, next)
                              : tree_->SetExpanded(key, next),
                    "toggle a row");
}

void PropertyGrid::ToggleAdvanced(uint64 categoryKey, Optional<uint32> focusUser) noexcept {
    const Node* node = FindNode(categoryKey);
    if (!node || node->advancedToggle || !IsCategory(node->item) || IsAdvancedForced(categoryKey)) {
        return;
    }

    auto toggled = SetAdvancedState(categoryKey, !advancedExpanded_.Contains(categoryKey));
    if (toggled) {
        toggled = ApplyFilter();
    }

    // 다시 채우면 행이 다시 묶인다 — 키보드 초점을 같은 고급 행으로 되돌린다.
    if (toggled && focusUser) {
        auto index = tree_->FindIndex(categoryKey | PropertyGridAdvancedKeyBit);
        toggled = index ? tree_->NavigateToIndex(index.Value(), *focusUser)
                        : Result<void>::Failure(index.Error());
    }

    WarnGridFailure(toggled, "toggle the advanced rows");
}

Result<void> PropertyGrid::HighlightItem(uint64 key) noexcept {
    if (key == 0) {
        highlighted_.Reset();
        InvalidatePaint();
        tree_->InvalidateLayout();
        return Result<void>::Success();
    }

    const Node* node = FindNode(key);
    if (!node || node->advancedToggle) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    // 조상을 펼치고(고급이면 고급도) 다시 거른 뒤 그 행으로 스크롤한다.
    for (uint64 parent = node->parent; parent != 0;) {
        const Node* up = FindNode(parent);
        if (!up) {
            break;
        }

        if (auto expanded = tree_->SetExpanded(parent, true); !expanded) {
            return expanded;
        }

        parent = up->parent;
    }

    // 범주 바로 아래 고급 항목이면 고급도 펼친다(묶음 안의 advanced는 나누지 않는다).
    const Node* category = node->item.advanced ? FindNode(node->parent) : nullptr;
    if (category && !category->advancedToggle && IsCategory(category->item)) {
        if (auto added = SetAdvancedState(node->parent, true); !added) {
            return added;
        }
    }

    if (auto applied = ApplyFilter(); !applied) {
        return applied;
    }

    auto index = tree_->FindIndex(key);
    if (!index) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    highlighted_ = key;
    return tree_->ScrollIndexIntoView(index.Value());
}

Optional<uint64> PropertyGrid::HighlightedItem() const noexcept {
    return highlighted_;
}

Element* PropertyGrid::RowElement(uint64 key) const noexcept {
    if (!tree_) {
        return nullptr;
    }

    for (usize i = 0; i < tree_->RowCount(); ++i) {
        if (tree_->ItemAtRow(i).key == key) {
            return tree_->ChildAt(i);
        }
    }

    return nullptr;
}

bool PropertyGrid::IsItemVisible(uint64 key) const noexcept {
    if (!tree_) {
        return false;
    }

    auto index = const_cast<TreeView&>(*tree_).FindIndex(key);
    return static_cast<bool>(index);
}

Result<void> PropertyGrid::OpenRowMenu(uint64 key, uint32 user,
                                       Optional<Vec2> windowPosition) noexcept {
    const Node* node = FindNode(key);
    Element* row = RowElement(key);
    if (!node || node->advancedToggle || !row) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    // 누른 자리(UE 문맥 메뉴는 커서 자리), 없으면 행 왼쪽 아래다 — 격자 로컬 좌표.
    AffineTransform2D inverse;
    if (!GetGeometry().render.TryInverse(inverse)) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    const Geometry& rowGeometry = row->GetGeometry();
    const Vec2 window =
        windowPosition ? *windowPosition : rowGeometry.render.Apply({0, rowGeometry.size.y});
    menuKey_ = key;
    return rowMenu_->OpenAt(inverse.Apply(window), user, FocusCause::Pointer);
}

Result<SharedPtr<Element>> PropertyGrid::MakeViewMenu() noexcept {
    auto context = MenuContext::ForElement(allocator_, *this, shaper_, *viewButton_);
    if (!context) {
        return Result<SharedPtr<Element>>::Failure(context.Error());
    }

    PropertyGrid* self = this;
    const auto toggle = [self](bool PropertyGridViewOptions::* field, const TextLiteral& label,
                               MenuBuilder& menu) noexcept {
        menu.AddEntry(label, {.execute = Delegate<void()>::CreateLambda([self, field]() noexcept {
                                  self->options_.*field = !(self->options_.*field);
                                  self->ViewOptionsChanged();
                              }),
                              .isChecked = Delegate<bool()>::CreateLambda(
                                  [self, field]() noexcept { return self->options_.*field; }),
                              .check = MenuCheckKind::Mark});
    };
    MenuBuilder menu(context.Value(), viewButton_.Get());
    menu.BeginSection();
    toggle(&PropertyGridViewOptions::showOnlyModified, GridShowOnlyModified, menu);
    if (customFilter_) {
        menu.AddEntry(customFilter_->label,
                      {.execute = Delegate<void()>::CreateLambda(
                           [self]() noexcept { self->ToggleCustomFilter(); }),
                       .isChecked = Delegate<bool()>::CreateLambda(
                           [self]() noexcept { return self->IsCustomFilterActive(); }),
                       .check = MenuCheckKind::Mark});
    }

    toggle(&PropertyGridViewOptions::showAllAdvanced, GridShowAllAdvanced, menu);
    toggle(&PropertyGridViewOptions::showChildOnCategoryMatch, GridShowChildOnCategoryMatch, menu);
    if (source_->OffersSections()) {
        toggle(&PropertyGridViewOptions::showSections, GridShowSections, menu);
        toggle(&PropertyGridViewOptions::showHelperSections, GridShowHelperSections, menu);
    }

    menu.BeginSection();
    menu.AddEntry(GridCollapseAll, {.execute = Delegate<void()>::CreateLambda(
                                        [self]() noexcept { self->CollapseAll(); })});
    menu.AddEntry(GridExpandAll,
                  {.execute = Delegate<void()>::CreateLambda([self]() noexcept {
                       if (auto expanded = self->ExpandAll(); !expanded) {
                           Log::Warning(LogToolElements,
                                        "The property grid could not expand: {Error}",
                                        ErrorCodeName(expanded.Error()));
                       }
                   })});
    auto panel = menu.MakePanel();
    return panel ? Result<SharedPtr<Element>>::Success(panel.Value())
                 : Result<SharedPtr<Element>>::Failure(panel.Error());
}

Result<SharedPtr<Element>> PropertyGrid::MakeRowMenu() noexcept {
    const Node* node = FindNode(menuKey_);
    if (!node) {
        return Result<SharedPtr<Element>>::Failure(ErrorCode::NotFound);
    }

    auto context = MenuContext::ForElement(allocator_, *this, shaper_, *rowMenu_);
    if (!context) {
        return Result<SharedPtr<Element>>::Failure(context.Error());
    }

    PropertyGrid* self = this;
    PropertyGridSource* source = source_;
    const uint64 key = menuKey_;
    const PropertyGridItem item = node->item;
    const bool hasChildren = !node->sourceChildren.IsEmpty();
    MenuBuilder menu(context.Value(), rowMenu_.Get());
    // 메뉴 묶음 순서는 UE PropertyEditorModule 776–783행: Expansion → Edit.
    if (hasChildren) {
        menu.BeginSection(GridExpansionHeading);
        menu.AddEntry(GridCollapseAll,
                      {.execute = Delegate<void()>::CreateLambda([self, key]() noexcept {
                           WarnGridFailure(self->tree_->SetExpandedRecursive(key, false),
                                           "collapse a row");
                       })});
        menu.AddEntry(GridExpandAll,
                      {.execute = Delegate<void()>::CreateLambda([self, key]() noexcept {
                           WarnGridFailure(self->tree_->SetExpandedRecursive(key, true),
                                           "expand a row");
                       })});
    }

    menu.BeginSection(GridEditHeading);
    const bool category = IsCategory(item);
    const bool group = item.kind == PropertyGridItemKind::Group;
    if (category) {
        menu.AddEntry(GridCopyCategory,
                      {.execute = Delegate<void()>::CreateLambda(
                           [source, key]() noexcept { source->OnCopyCategory(key); }),
                       .canExecute = Delegate<bool()>::CreateLambda(
                           [source, key]() noexcept { return source->CanCopy(key); })});
        menu.AddEntry(GridPasteCategory,
                      {.execute = Delegate<void()>::CreateLambda(
                           [source, key]() noexcept { source->OnPasteCategory(key); }),
                       .canExecute = Delegate<bool()>::CreateLambda(
                           [source, key]() noexcept { return source->CanPaste(key); })});
    } else {
        // 실행·가능 여부는 누를 때 그 키의 지금 서술로 본다(메뉴가 열린 채 Refresh될 수 있다).
        menu.AddEntry(group ? GridCopyGroup : GridCopy,
                      {.execute = Delegate<void()>::CreateLambda([self, key]() noexcept {
                           if (!self->RowPointerShortcut(key, false)) {
                               Log::Warning(LogToolElements,
                                            "The property grid row {Key} cannot be copied", key);
                           }
                       }),
                       .canExecute = Delegate<bool()>::CreateLambda([self, key]() noexcept {
                           return self->FindNode(key) && self->source_->CanCopy(key);
                       })});
        menu.AddEntry(
            group ? GridPasteGroup : GridPaste,
            {.execute = Delegate<void()>::CreateLambda([self, key]() noexcept {
                 if (!self->RowPointerShortcut(key, true)) {
                     Log::Warning(LogToolElements,
                                  "The property grid row {Key} cannot be pasted into", key);
                 }
             }),
             .canExecute = Delegate<bool()>::CreateLambda([self, key]() noexcept {
                 const Node* current = self->FindNode(key);
                 return current && IsEditable(current->item) && self->source_->CanPaste(key);
             })});
    }

    const auto copyText = [self](StringView text) noexcept {
        if (!self->platform_.writeClipboardText) {
            Log::Warning(LogToolElements, "The clipboard is not available to the property grid");
            return;
        }

        if (auto written = self->platform_.writeClipboardText(text); !written) {
            Log::Warning(LogToolElements, "The property grid could not copy text: {Error}",
                         ErrorCodeName(written.Error()));
        }
    };
    // 표시 이름은 행 label과 같은 언어로 푼 글자다(Docs/Design/Localization 6.2절 "LZ5a3 구현
    // 규칙"). 풀지 못하면 Warning만 남기고 복사하지 않는다.
    const auto copyDisplayName = [self, copyText](const PropertyGridItem& named) noexcept {
        auto shown = ResolveGridText(*self, named.displayName.text);
        if (!shown) {
            Log::Warning(LogToolElements,
                         "The property grid could not resolve the name of row "
                         "{Key}: {Error}",
                         named.key, ErrorCodeName(shown.Error()));
            return;
        }

        copyText(shown.Value().value.View());
    };
    // 이름 글자는 누를 때 그 키의 지금 서술에서 읽는다(원본 글자 수명 — 35.10.9).
    menu.AddEntry(GridCopyDisplayName, {.execute = Delegate<void()>::CreateLambda(
                                            [self, copyDisplayName, key]() noexcept {
                                                if (const Node* current = self->FindNode(key)) {
                                                    copyDisplayName(current->item);
                                                }
                                            })});
    menu.AddEntry(GridCopyInternalName, {.execute = Delegate<void()>::CreateLambda(
                                             [self, copyText, copyDisplayName, key]() noexcept {
                                                 const Node* current = self->FindNode(key);
                                                 if (current == nullptr) {
                                                     return;
                                                 }

                                                 if (current->item.internalName.IsEmpty()) {
                                                     copyDisplayName(current->item);
                                                     return;
                                                 }

                                                 copyText(current->item.internalName);
                                             })});
    source_->CustomMenuItems(key, menu);
    auto panel = menu.MakePanel();
    return panel ? Result<SharedPtr<Element>>::Success(panel.Value())
                 : Result<SharedPtr<Element>>::Failure(panel.Error());
}

bool PropertyGrid::RowPointerShortcut(uint64 key, bool paste) noexcept {
    // 범주 행에는 이 단축이 없다(UE 범주 행 — 메뉴의 범주 복사만).
    const Node* node = FindNode(key);
    if (!node || node->advancedToggle || IsCategory(node->item)) {
        return false;
    }

    if (paste) {
        if (!IsEditable(node->item) || !source_->CanPaste(key)) {
            return false;
        }

        source_->OnPaste(key);
    } else {
        if (!source_->CanCopy(key)) {
            return false;
        }

        source_->OnCopy(key);
    }

    StartPulse(key);
    return true;
}

void PropertyGrid::ArrayElementAdded(uint64 headerKey) noexcept {
    // 원본이 원소를 더했다 — 다시 읽고 그 머리와 조상을 펼쳐 새 원소가 보이게 한다(UE
    // FPropertyEditor::OnAddItem "Expand containers when an item is added to them").
    auto expanded = Refresh();
    for (uint64 key = headerKey; expanded && key != 0;) {
        const Node* node = FindNode(key);
        if (!node) {
            break;
        }

        const uint64 parent = node->parent;
        expanded = tree_->SetExpanded(key, true);
        key = parent;
    }

    WarnGridFailure(expanded, "show the added array element");
}

Button* PropertyGrid::ArrayAddButton(uint64 key) const noexcept {
    auto* row = ElementCast<PropertyGridPropertyRow>(RowElement(key));
    return row ? row->ArrayAddButton() : nullptr;
}

void PropertyGrid::ColumnsResizeFinished() noexcept {
    const float ratio = columns_.ValueRatio();
    if (ratio == committedRatio_) {
        return;
    }

    committedRatio_ = ratio;
    ratioChanged_.ExecuteIfBound(ratio);
}

void PropertyGrid::StartPulse(uint64 key) noexcept {
    Application* app = Application::Find(*this);
    if (!app) {
        return;
    }

    pulseKey_ = key;
    pulseStart_ = app->GetFrameTime().current;
    if (pulseTimer_) {
        return;
    }

    // 맥박이 끝날 때까지 프레임마다 다시 그린다(UE PulseAnimation 0.5초 CubicInOut).
    SharedPtr<Element> self = SelfReference();
    if (!self) {
        return;
    }

    PropertyGrid* grid = this;
    auto timer =
        app->StartFrameTimer(self, Delegate<void(double)>::CreateLambda([grid](double) noexcept {
                                 if (Element* row = grid->RowElement(grid->pulseKey_)) {
                                     row->InvalidatePaint();
                                 }

                                 if (grid->PulseAmount(grid->pulseKey_) <= 0) {
                                     grid->pulseKey_ = 0;
                                     grid->pulseTimer_.Reset();
                                 }
                             }));
    if (!timer) {
        Log::Warning(LogToolElements, "The property grid pulse could not start: {Error}",
                     ErrorCodeName(timer.Error()));
        return;
    }

    pulseTimer_ = timer.Value();
}

float PropertyGrid::PulseAmount(uint64 key) const noexcept {
    if (key == 0 || key != pulseKey_ || pulseStart_ < 0) {
        return 0;
    }

    const double elapsed = FindFrameTime().current - pulseStart_;
    if (elapsed < 0 || elapsed >= PropertyGridPulseSeconds) {
        return 0;
    }

    // CubicInOut으로 1 → 0이다.
    const double t = elapsed / PropertyGridPulseSeconds;
    const double eased = t < 0.5 ? 4 * t * t * t : 1 - (2 - 2 * t) * (2 - 2 * t) * (2 - 2 * t) / 2;
    return static_cast<float>(1.0 - eased);
}

Result<String> PropertyGrid::MakePersistKey(const PropertyGridItem& item,
                                            bool advanced) const noexcept {
    StringBuilder<> text(allocator_);
    if (auto written = text.TryAppendFormat("{}/{}{}", viewId_.View(), item.persistId,
                                            advanced ? "/Advanced" : "");
        !written) {
        return Result<String>::Failure(written.Error());
    }

    String key(allocator_);
    if (auto assigned = key.TryAssign(text.View()); !assigned) {
        return Result<String>::Failure(assigned.Error());
    }

    return Result<String>::Success(Move(key));
}

KeyReply PropertyGrid::OnKeyEvent(const KeyEvent& key) noexcept {
    const input::InputEvent& event = key.input;
    const Application* app = Application::Find(*this);
    if (event.type == input::InputEventType::KeyDown && app && app->IsControlDown(key.user) &&
        app->IsShiftDown(key.user)) {
        // Ctrl+Shift+X 모두 펼치기·Ctrl+Shift+C 모두 접기(UE PropertyEditorCommands 21–22행).
        if (event.key == input::Key::X) {
            if (auto expanded = ExpandAll(); !expanded) {
                Log::Warning(LogToolElements, "The property grid could not expand: {Error}",
                             ErrorCodeName(expanded.Error()));
            }

            return KeyReply::FromHandled(true);
        }

        if (event.key == input::Key::C) {
            CollapseAll();
            return KeyReply::FromHandled(true);
        }
    }

    if (event.type == input::InputEventType::KeyDown && app &&
        (event.key == input::Key::Enter || event.key == input::Key::F2 ||
         event.key == input::Key::Escape)) {
        if (MoveRowFocus(key.user, event.key != input::Key::Escape)) {
            return KeyReply::FromHandled(true);
        }
    }

    return Element::OnKeyEvent(key);
}

bool PropertyGrid::MoveRowFocus(uint32 user, bool intoValue) noexcept {
    Application* app = Application::Find(*this);
    SharedPtr<Element> focus = app ? app->GetFocus(user) : SharedPtr<Element>{};
    PropertyGridRow* row = nullptr;
    for (Element* node = focus.Get(); node && node != this; node = node->Parent()) {
        if (auto* found = ElementCast<PropertyGridRow>(node)) {
            row = found;
            break;
        }
    }

    if (!row) {
        return false;
    }

    // Enter·F2는 행에서 값 칸 첫 초점으로, Escape는 값 칸에서 행으로 간다(Rocks 추가 — 35.5절).
    const bool onRow = focus.Get() == row;
    if (intoValue != onRow) {
        return false;
    }

    SharedPtr<Element> rowReference = tree_->FindChild(row);
    if (!rowReference) {
        return false;
    }

    if (!intoValue) {
        return static_cast<bool>(app->SetFocus(user, rowReference, FocusCause::Navigation));
    }

    // 값 칸 안 첫 초점이 먼저다(편집 조건 체크 상자·이름 공장 요소가 아니라). 값 칸에 초점 받을
    // 것이 없으면 행 전체에서 찾는다.
    if (auto* property = ElementCast<PropertyGridPropertyRow>(row)) {
        if (const SharedPtr<Element>& value = property->ValueReference()) {
            auto moved = app->MoveFocusWithin(user, value, true, false, FocusCause::Navigation);
            if (moved && moved.Value()) {
                return true;
            }
        }
    }

    auto moved = app->MoveFocusWithin(user, rowReference, true, false, FocusCause::Navigation);
    return moved && moved.Value();
}

void PropertyGrid::SetOnItemDoubleClicked(Delegate<void(uint64)>&& callback) noexcept {
    itemDoubleClicked_ = Move(callback);
    if (!tree_) {
        return;
    }

    if (!itemDoubleClicked_.IsBound()) {
        tree_->SetOnItemDoubleClicked({});
        return;
    }

    tree_->SetOnItemDoubleClicked(Delegate<void(uint64)>::CreateLambda([this](uint64 key) noexcept {
        if ((key & PropertyGridAdvancedKeyBit) == 0) {
            itemDoubleClicked_.ExecuteIfBound(key);
        }
    }));
}

PropertyGridColumns& PropertyGrid::Columns() noexcept {
    return columns_;
}

PropertyGridSource& PropertyGrid::Source() const noexcept {
    return *source_;
}

const SharedPtr<TextShaper>& PropertyGrid::SharedShaper() const noexcept {
    return shaper_;
}

const SharedPtr<TextLabel>& PropertyGrid::EllipsisMarker() const noexcept {
    return ellipsis_;
}

Platform PropertyGrid::PlatformServices() const noexcept {
    return platform_;
}

Allocator& PropertyGrid::GridAllocator() const noexcept {
    return allocator_;
}

SearchBox* PropertyGrid::Search() const noexcept {
    return search_.Get();
}

Button* PropertyGrid::ViewOptionsButton() const noexcept {
    return viewButton_.Get();
}

TreeView* PropertyGrid::Tree() const noexcept {
    return tree_.Get();
}

TextLabel* PropertyGrid::EmptyMessage() const noexcept {
    return empty_.Get();
}

MenuAnchor* PropertyGrid::RowMenu() const noexcept {
    return rowMenu_.Get();
}

void PropertyGrid::ApplyStyles(const UiHostServices& host) noexcept {
    Element::ApplyStyles(host);
    if (!tree_) {
        return;
    }

    // 목록 막대(38장)를 16 칸에 둔다 — 막대는 스타일 두께이고 남는 폭을 좌우로 나눈다. 두께가
    // 칸보다 두꺼우면 칸이 두께만큼 넓어진다(여백 0).
    const ScrollBarStyle* style = host.FindStyle<ScrollBarStyle>("Scrollbar");
    const float thickness = (style ? *style : DefaultScrollBarStyle()).thickness;
    const float side = math::Max(0.0f, (PropertyGridScrollBarWidth - thickness) * 0.5f);
    WarnGridFailure(tree_->SetScrollbarPadding(Vec4(side, 0, side, 0)), "place the scroll bar");
    const PropertyGridSpacing spacing =
        ResolvePropertyGridSpacing([&host](const auto& key) noexcept { return host.Metric(key); });
    if (!initialized_ || spacing == spacing_) {
        return;
    }

    // 행 값은 다시 묶을 때만 쓰이므로 기억하기 전에 묶음 전체를 본다(잘못된 값이면 행이 못
    // 지어진 채 남는다).
    if (!IsValidPropertyGridSpacing(spacing)) {
        WarnGridFailure(Result<void>::Failure(ErrorCode::InvalidArgument),
                        "apply the theme spacing");
        return;
    }

    // 다 넣었을 때만 기억한다(실패하면 다음 revision에 다시 시도 — 넣은 칸은 setter가 비교한다).
    if (auto applied = ApplySpacing(spacing); !applied) {
        WarnGridFailure(applied, "apply the theme spacing");
        return;
    }

    spacing_ = spacing;
    // 행은 묶을 때 여백을 읽는다 — 보이는 행을 다시 묶는다.
    tree_->Refresh();
}

void PropertyGrid::ApplyTextContext(const UiHostServices& host) noexcept {
    Element::ApplyTextContext(host);
    if (!initialized_ || words_.IsEmpty()) {
        return;
    }

    // 넣은 항목이 같은 묶음에 살아 있으면(버림 세대가 같으면) 다시 넣지 않는다.
    const SharedPtr<UiHostServices> services = FindUiHostServicesRef();
    if (refilterQueued_ && services && services.Get() == refilterHost_ &&
        services->FrameActionEpoch() == refilterEpoch_) {
        return;
    }

    // 측정·배치 순회 안이라 표를 바로 다시 짓지 않고 프레임 시작으로 미룬다(UiToolkit 22.6절).
    const SharedPtr<Element> self = SelfReference();
    if (!services || !self) {
        Log::Warning(LogToolElements,
                     "The property grid could not update the search after a language change: it "
                     "is not in a host tree");
        return;
    }

    auto queued = services->DeferFrameAction(
        Delegate<void()>::CreateLambda([weak = WeakPtr<Element>(self)]() noexcept {
            if (const SharedPtr<Element> element = weak.Lock()) {
                StaticElementCast<PropertyGrid>(*element).RunQueuedRefilter();
            }
        }));
    if (!queued) {
        Log::Warning(LogToolElements,
                     "The property grid could not update the search after a language change: "
                     "{Error}",
                     ErrorCodeName(queued.Error()));
        return;
    }

    refilterQueued_ = true;
    refilterHost_ = services.Get();
    refilterEpoch_ = services->FrameActionEpoch();
}

void PropertyGrid::RunQueuedRefilter() noexcept {
    refilterQueued_ = false;
    if (words_.IsEmpty()) {
        return;
    }

    WarnGridFailure(ApplyFilter(), "update the search after a language change");
}

Result<void> PropertyGrid::ApplySpacing(const PropertyGridSpacing& spacing) noexcept {
    if (!treeFrame_ || !emptyFrame_) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    auto applied = treeFrame_->SetPadding(spacing.tablePadding);
    if (applied) {
        applied = emptyFrame_->SetPadding(spacing.emptyMessagePadding);
    }

    if (applied && bar_) {
        applied =
            StaticElementCast<StackPanel>(*bar_).SetSlotPadding(*search_, spacing.searchPadding);
    }

    if (applied && sectionFrame_) {
        applied = sectionFrame_->SetPadding(spacing.sectionPadding);
        if (applied) {
            applied = sectionRow_->SetSpacing({spacing.sectionGap, spacing.sectionGap});
        }
    }

    return applied;
}

const PropertyGridSpacing& PropertyGrid::Spacing() const noexcept {
    return spacing_;
}

ScrollBar* PropertyGrid::VerticalScrollBar() const noexcept {
    return tree_ ? tree_->GetScrollBar() : nullptr;
}

bool PropertyGrid::IsSearchBorderShown() const noexcept {
    return searching_;
}

Vec2 PropertyGrid::ComputeDesiredSize(float) const noexcept {
    return stack_ ? stack_->GetDesiredSize() : Vec2{};
}

Result<void> PropertyGrid::Arrange(const Geometry& geometry) noexcept {
    SetGeometry(geometry);
    if (!stack_) {
        return Result<void>::Success();
    }

    const Geometry content = geometry.MakeChild(geometry.size, {}, {}, {});
    auto arranged = stack_->ArrangeIfNeeded(content);

    if (arranged) {
        arranged = rowMenu_->ArrangeIfNeeded(geometry.MakeChild({}, {}, {}, {}));
    }

    return arranged;
}

Result<void> PropertyGrid::OnPaintOverlay(PaintList& list, int32 layer) const noexcept {
    if (!IsSearchBorderShown() || !body_) {
        return Element::OnPaintOverlay(list, layer);
    }

    // 검색 중 트리 전체 테두리(UE Searching.SearchActiveBorder — 투명 바탕·Primary 1 px).
    auto painted = list.TryAddBrush(body_->GetGeometry(),
                                    Brush::RoundedBox(LinearColor{0, 0, 0, 0}, 0,
                                                      list.Theme().Get(ThemeSlot::Primary),
                                                      PropertyGridSearchBorder),
                                    LinearColor{1, 1, 1, 1}, layer);
    if (!painted) {
        return painted;
    }

    return Element::OnPaintOverlay(list, layer);
}

} // namespace rocks::ui
