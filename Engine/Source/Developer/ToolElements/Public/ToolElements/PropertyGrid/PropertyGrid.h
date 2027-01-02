#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/HashMap.h>
#include <Core/Containers/HashSet.h>
#include <Core/Text/String.h>
#include <ToolElements/PropertyGrid/PropertyGridColumns.h>
#include <ToolElements/PropertyGrid/PropertyGridSource.h>
#include <ToolElements/PropertyGrid/PropertyGridSpacing.h>
#include <ToolElements/PropertyGrid/PropertyGridCustomFilter.h>
#include <ToolElements/PropertyGrid/PropertyGridViewOptions.h>
#include <UiFramework/Application/Platform.h>
#include <UiFramework/Lists/TableRowSource.h>

namespace rocks::ui {

class Button;
class CheckBox;
class Frame;
class MenuAnchor;
class Overlay;
class ScrollBar;
class SearchBox;
class TextLabel;
class TextShaper;
class TreeView;
class UiTimer;
class VerticalStack;
class WrapStack;

// 고급 펼침 행의 키 표지다(범주 키 | 이 bit — 원본 키는 이 bit를 쓰면 안 된다, Refresh가
// InvalidArgument).
inline constexpr uint64 PropertyGridAdvancedKeyBit = uint64{1} << 63;

// 디테일 패널의 이름·값 격자다(Docs/Design/UiToolkit 35장 — UE SDetailsView). Object 모델 없이 원본
// (PropertyGridSource)이 주는 항목을 범주·묶음·속성·배열 행으로 보이고, 이름|값|되돌리기 열은 모든
// 행이 한 분할선(PropertyGridColumns)을 함께 끈다. 위 줄은 검색 상자와 보기 설정 버튼(톱니)이다.
// 검색은 공백으로 나눈 낱말 전부(대소문자 무시)를 표시 이름·내부 이름·값 글자·검색 글자·묶음
// 이름(·범주 이름 — 보기 설정)에서 찾고, 맞은 행은 자식 전부와 함께 보이며 조상은 펼친다(끝나면
// 펼침 복원). 이름 칸에서 맞은 글자를 강조한다(Rocks 추가). 행은 가상화된 측정 높이 트리(TreeView
// Measured)라 여러 줄 값 칸도 된다. 내용이 넘치면 오른쪽에 스크롤 막대(폭 16 — 표 여백
// (0, 0, 16, 1))가 보이고, 검색 중에는 트리 전체에 검색 테두리(Primary 1 px)를 두른다. 원본은
// 격자보다 오래 살아야 한다.
//
// 사용 예:
//   auto grid = SharedPtr<PropertyGrid>::TryMake(allocator, allocator, shaper, platform);
//   (void)grid.Value()->Initialize({.source = &settings, .viewId = "ProjectSettings"});
//   // 원본이 바뀌면:
//   (void)grid.Value()->Refresh();
class ROCKS_TOOLELEMENTS_API PropertyGrid final : public Element {
    ROCKS_UI_ELEMENT(PropertyGrid, Element)

public:
    struct Args {
        PropertyGridSource* source = nullptr;
        // 저장 키 앞에 붙는 보기 식별자다(UE DetailsView 식별자 — 펼침·열 폭 저장).
        StringView viewId{};
        PropertyGridViewOptions viewOptions{};
        // 보기 설정이 바뀌면 부른다(저장).
        Delegate<void(const PropertyGridViewOptions&)> onViewOptionsChanged{};
        // 보기 메뉴의 Show Only Modified 다음에 더하는 거르기다(비면 없음).
        SharedPtr<PropertyGridCustomFilter> customFilter{};
        // 값 열 비율이 바뀌면 부른다(저장 — 분할선 끌기를 놓을 때, 비율이 실제로 바뀌었을 때만).
        Delegate<void(float)> onValueRatioChanged{};
        float valueRatio = PropertyGridValueColumnRatio;
        // 오른쪽(되돌리기) 열의 최소 폭이다(UE FDetailsViewArgs::RightColumnMinWidth).
        float rightColumnWidth = PropertyGridRightColumnMinWidth;
        // 위 줄(검색 상자·보기 설정)을 둔다. 거짓이면 호출자가 자기 검색 상자 글자를
        // SetSearchText로 넘긴다(UE bCustomFilterAreaLocation — 프로젝트 설정 창, 35.11.32).
        bool showFilterArea = true;
    };

    PropertyGrid(Allocator& allocator, SharedPtr<TextShaper> shaper, Platform platform) noexcept;
    ~PropertyGrid() noexcept override;

    // 검색 줄·트리·메뉴를 만들고 원본을 읽는다. 한 번만 부른다(AlreadyExists). 원본이 없으면
    // InvalidArgument, 원본 오류는 Refresh와 같다.
    Result<void> Initialize(Args&& args) noexcept;
    // 원본을 다시 읽는다(검색·보기 설정·펼침은 유지). 항목 서술은 바로 다시 읽고 행은 다음 배치에서
    // 다시 묶으므로 행 안 콜백(배열 더하기·원소 메뉴·되돌리기)에서 불러도 된다 — 누른 행은 그
    // 콜백이 끝날 때까지 그대로다. 키 중복·0 키·고급 bit 키·잘못 놓인 종류(범주가 루트 밖, 원소가
    // 배열 머리 밖)는 InvalidArgument와 Error 로그, 할당 실패는 OutOfMemory다 — 실패하면 격자를
    // 비운다(옛 서술의 글자는 원본이 이미 바꿨을 수 있다).
    Result<void> Refresh() noexcept;
    // 항목 서술을 다시 읽어 행 상태(되돌리기 다름·편집 조건·활성·읽기 전용)만 고친다 — 값 칸은
    // 다시 만들지 않으므로 값 콜백 안에서 불러도 된다(UE 디테일 행이 IsResetToDefaultVisible·
    // IsEnabled를 매 프레임 묻는 것과 같은 결과). 계층·이름·배열 수가 바뀌면 Refresh다(값 칸을
    // 다시 만들어 편집 중인 글자 상자의 초점이 빠진다). 보기 설정의 거름(Show Only Modified)은 다시
    // 하지 않는다(편집 중인 행이 사라지지 않게). 원본이 아는 키를 서술하지 못하면 InvalidArgument와
    // Error 로그다.
    Result<void> UpdateItemStates() noexcept;

    // 검색어다(검색 상자와 같다).
    Result<void> SetSearchText(StringView text) noexcept;
    StringView SearchText() const noexcept;
    // 보기 설정이다(바꾸면 다시 거른다 — 알림은 사용자가 메뉴로 바꿀 때만).
    const PropertyGridViewOptions& ViewOptions() const noexcept;
    Result<void> SetViewOptions(const PropertyGridViewOptions& options) noexcept;
    // 모두 펼치기·접기다(Ctrl+Shift+X·Ctrl+Shift+C). 행 초점 이동(Rocks 추가 — 35.5절): ↑/↓ 행,
    // ←/→ 접기·펼치기(TreeView), Enter·F2 값 칸 첫 초점, 값 칸에서 Escape 행으로(값 칸이 먼저
    // 처리한 키 — 편집 글자 Escape 되돌리기 — 는 오지 않는다).
    Result<void> ExpandAll() noexcept;
    void CollapseAll() noexcept;
    // 범주·묶음·속성의 펼침이다(고급 펼침은 SetAdvancedExpanded — 고급 행 키는 NotFound).
    Result<void> SetExpanded(uint64 key, bool expanded) noexcept;
    bool IsExpanded(uint64 key) const noexcept;
    Result<void> SetAdvancedExpanded(uint64 categoryKey, bool expanded) noexcept;
    bool IsAdvancedExpanded(uint64 categoryKey) const noexcept;
    // 조상을 펼치고 그 행으로 스크롤한 뒤 강조 테두리를 보인다(UE HighlightProperty — 검증 오류로
    // 이동). 없는(또는 걸러진) 키는 NotFound다. 다른 키를 강조하거나 0을 주면 지운다.
    Result<void> HighlightItem(uint64 key) noexcept;
    Optional<uint64> HighlightedItem() const noexcept;
    // 행 문맥 메뉴를 연다. windowPosition(창 좌표 — 오른쪽 누름 자리)이 있으면 그 자리, 없으면 행
    // 왼쪽 아래(키보드 메뉴 키·시험)다. 없는(또는 화면에 없는) 행·고급 행은 NotFound, 창
    // 루트(Overlay)가 없으면 MenuAnchor의 NotFound다.
    Result<void> OpenRowMenu(uint64 key, uint32 user = 0,
                             Optional<Vec2> windowPosition = {}) noexcept;

    // 행을 두 번 누를 때 그 항목의 키로 부른다(고급 펼침 행은 부르지 않는다). 콜백이 있으면 모든
    // 행에 접근성 동작 Invoke가 생기므로 쓰는 행이 있을 때만 준다(빈 콜백이면 떼어진다). Initialize
    // 뒤에 부른다.
    //
    // 사용 예:
    //   grid.SetOnItemDoubleClicked(Delegate<void(uint64)>::CreateLambda(
    //       [this](uint64 key) noexcept { JumpTo(key); }));
    void SetOnItemDoubleClicked(Delegate<void(uint64)>&& callback) noexcept;

    PropertyGridColumns& Columns() noexcept;
    // 펼침 저장 키다: "{viewId}/{persistId}"(고급 펼침은 끝에 "/Advanced" — UE DetailCategories·
    // DetailCategoriesAdvanced). 원본은 OnExpansionChanged·InitialExpansion에서 이 키로 저장·
    // 복원한다. 할당 실패는 OutOfMemory다.
    Result<String> MakePersistKey(const PropertyGridItem& item, bool advanced) const noexcept;
    // 보이는(걸러진 뒤) 항목이다 — 화면 행 순서(펼친 것만).
    bool IsItemVisible(uint64 key) const noexcept;
    // 지금 붙은 행 Element다(없으면 nullptr — 시험·접근성).
    Element* RowElement(uint64 key) const noexcept;
    // 시험 접근자다(위 줄을 숨겼으면 Search·ViewOptionsButton은 nullptr).
    SearchBox* Search() const noexcept;
    Button* ViewOptionsButton() const noexcept;
    TreeView* Tree() const noexcept;
    TextLabel* EmptyMessage() const noexcept;
    MenuAnchor* RowMenu() const noexcept;
    ScrollBar* VerticalScrollBar() const noexcept;
    // 구획 단추 줄과 그 단추다(35.24절 — 위 줄을 숨겼거나 없는 id면 nullptr).
    WrapStack* SectionRow() const noexcept;
    CheckBox* SectionButton(StringView id) const noexcept;
    // 지금 붙은 배열 머리 행의 더하기 단추다(없으면 nullptr — 시험용).
    Button* ArrayAddButton(uint64 key) const noexcept;
    // 검색 테두리(검색 중 트리 전체 — UE Searching.SearchActiveBorder)를 그리는지다.
    bool IsSearchBorderShown() const noexcept;

    Vec2 ComputeDesiredSize(float scale) const noexcept override;
    Result<void> Arrange(const Geometry& geometry) noexcept override;
    KeyReply OnKeyEvent(const KeyEvent& key) noexcept override;
    Result<void> OnPaintOverlay(PaintList& list, int32 layer) const noexcept override;

    // 행이 쓰는 내부 상태다(PropertyGrid 행 클래스 — 공개 API 아님).
    struct Node {
        explicit Node(Allocator& allocator) noexcept
            : sourceChildren(allocator), children(allocator) {
        }

        PropertyGridItem item{};
        uint64 parent = 0;
        // 원본 자식(Refresh 때 읽은 순서 — 거르기·메뉴는 이것만 본다)이다.
        Array<uint64> sourceChildren;
        // 걸러진 자식(화면 순서 — 범주는 일반 항목, 고급 펼침 행, 고급 항목)이다.
        Array<uint64> children;
        // 고급 펼침 행(키 = 범주 키 | PropertyGridAdvancedKeyBit)인지다.
        bool advancedToggle = false;
        // 범주의 자식이 모두 고급인지다(UE ContainsOnlyAdvanced — 처음 접힘, 펼치면 고급 강제).
        bool onlyAdvanced = false;
        // 검색 낱말이 이 항목 자체에 맞았는지(이름 강조)다.
        bool matched = false;
    };

    const Node* FindNode(uint64 key) const noexcept;
    PropertyGridSource& Source() const noexcept;
    const SharedPtr<TextShaper>& SharedShaper() const noexcept;
    // 이름·문구 글자가 함께 쓰는 말줄임 표("…" — 넘치면 끝을 줄인다, 35.3절)다.
    const SharedPtr<TextLabel>& EllipsisMarker() const noexcept;
    Platform PlatformServices() const noexcept;
    Allocator& GridAllocator() const noexcept;
    // 검색 낱말(소문자 아님 — 대소문자 무시 비교)이다.
    Span<const String> SearchWords() const noexcept;
    // 행이 부르는 동작이다.
    void ToggleExpansion(uint64 key, bool recursive) noexcept;
    // 범주의 고급 펼침을 바꾼다(강제 펼침이면 하지 않는다). focusUser가 있으면 다시 채운 뒤 그
    // 사용자 초점을 고급 행에 둔다(키보드 토글).
    void ToggleAdvanced(uint64 categoryKey, Optional<uint32> focusUser = {}) noexcept;
    bool IsAdvancedForced(uint64 categoryKey) const noexcept;
    // Shift+오른쪽(복사)·Shift+왼쪽(붙여넣기) 누름이다. 범주·고급 행이거나 붙여넣을 수 없으면(읽기
    // 전용·비활성·편집 조건 끔·CanPaste 거짓) 하지 않고 거짓이다.
    bool RowPointerShortcut(uint64 key, bool paste) noexcept;
    // 행 분할선 끌기를 놓았다(값 열 비율이 바뀌었으면 onValueRatioChanged).
    void ColumnsResizeFinished() noexcept;
    // 배열 머리의 더하기가 원소를 더했다 — 다시 읽고 머리·조상을 펼친다(35.11.34).
    void ArrayElementAdded(uint64 headerKey) noexcept;
    // 복사·붙여넣기 맥박의 남은 비율(1 → 0, 없으면 0)이다.
    float PulseAmount(uint64 key) const noexcept;
    // 테마 키에서 푼 여백 묶음이다(행은 묶을 때 읽는다 — 42.7절 UWS3b2).
    const PropertyGridSpacing& Spacing() const noexcept;

private:
    class RowSource;

    // 앱 스타일 "Scrollbar" 두께의 막대를 16 칸 가운데에 둔다(35.13 — UE SBox WidthOverride 16).
    // 여백 키가 바뀌면 검색 줄·표·빈 결과 칸에 다시 넣고 보이는 행을 다시 묶는다(42.7절 UWS3b2).
    void ApplyStyles(const UiHostServices& host) noexcept override;
    // 언어가 바뀌면(또는 처음 붙으면) 검색 중일 때 다음 프레임에 다시 거른다 — 맞음은 번역한
    // 이름으로 정하므로 옛 언어의 결과가 남지 않게 한다(배치 도중에 표를 다시 짓지 않는다,
    // Docs/Design/Localization 6.2절 "LZ5a3 구현 규칙").
    void ApplyTextContext(const UiHostServices& host) noexcept override;
    // 미룬 다시 거르기다(프레임 시작 — 검색이 끝났으면 하지 않는다).
    void RunQueuedRefilter() noexcept;
    // 검색 줄·구획 단추 줄·표·빈 결과 칸에 spacing을 넣는다(행은 다시 묶을 때 읽는다).
    Result<void> ApplySpacing(const PropertyGridSpacing& spacing) noexcept;

    Result<void> BuildTopBar() noexcept;
    Result<void> BuildBody() noexcept;
    // 구획 단추 줄이다(PropertyGridSections.cpp). 만들 때는 비어 있고 접혀 있다.
    Result<void> BuildSectionRow() noexcept;
    // 원본의 구획과 기억한 고름을 다시 읽고, 구획이 바뀌었으면 단추를 다시 만든다.
    Result<void> UpdateSections() noexcept;
    Result<void> MakeSectionButtons(Span<const PropertyGridSection> sections) noexcept;
    void ClearSectionButtons() noexcept;
    // 단추를 눌렀다. additive(Ctrl)면 그 구획을 더하거나 빼고, 아니면 그 구획만 남긴다.
    void SectionPressed(usize index, bool additive) noexcept;
    // 고른 구획으로 거르는 중인지다(보이는 단추에 고른 것이 있다).
    bool FiltersSections() const noexcept;
    // id 단추가 켜진 모양인지다.
    bool IsSectionShown(StringView id) const noexcept;
    // 범주 루트가 지금 구획에서 보이는지다.
    bool PassesSections(uint64 categoryKey) const noexcept;
    // 바뀐 속성만 보이는지다(보기 설정이나 Modified 단추).
    bool ShowsOnlyModified() const noexcept;
    Result<void> RebuildNodes() noexcept;
    // key와 자손을 nodes에 넣는다(처음 보는 키는 fresh에 — 성공한 뒤 처음 펼침을 묻는다).
    Result<void> AddNode(HashMap<uint64, Node>& nodes, Array<uint64>& fresh, uint64 key,
                         uint64 parent) noexcept;
    // 처음 보는 항목의 펼침을 원본에 묻는다(알림 없음).
    Result<void> ApplyInitialExpansion(Span<const uint64> fresh) noexcept;
    // 걸러 자식 목록을 다시 만든다(검색·보기 설정·고급 펼침).
    Result<void> ApplyFilter() noexcept;
    // key 항목(조상 맞음 여부 포함)이 보이는지 정하고 보이는 자식을 node.children에 넣는다. 할당
    // 실패는 그 오류다.
    Result<bool> Filter(uint64 key, bool ancestorMatched) noexcept;
    // 범주의 고급 펼침을 바꾼다(바뀌면 알림 — 다시 거르지 않는다).
    Result<void> SetAdvancedState(uint64 categoryKey, bool expanded) noexcept;
    // 펼침 바뀜을 원본에 알린다(검색 중·조용한 구간이면 하지 않는다).
    void ExpansionChanged(uint64 key, bool advanced, bool expanded) noexcept;
    // 항목이 검색 낱말에 모두 맞는지다(번역한 표시 이름·내부 이름·값·검색 글자). 이름을 풀지
    // 못하면 거르기 한 번에 Warning 하나만 남기고 이름 없이 찾는다.
    bool Matches(const PropertyGridItem& item, bool forCategory) noexcept;
    bool IsModified(uint64 key) const noexcept;
    void SearchChanged(StringView text) noexcept;
    void ViewOptionsChanged() noexcept;
    bool IsCustomFilterActive() const noexcept;
    void ToggleCustomFilter() noexcept;
    Result<SharedPtr<Element>> MakeViewMenu() noexcept;
    Result<SharedPtr<Element>> MakeRowMenu() noexcept;
    void StartPulse(uint64 key) noexcept;
    // 이 격자의 SharedPtr이다(타이머 owner — 트리에 붙지 않았으면 비어 있다).
    SharedPtr<Element> SelfReference() const noexcept;
    void SaveExpansionForSearch() noexcept;
    void RestoreExpansionAfterSearch() noexcept;
    // 포커스가 든 행에서 Enter·F2면 값 칸 첫 초점으로, 값 칸에서 Escape면 행으로 옮긴다.
    bool MoveRowFocus(uint32 user, bool intoValue) noexcept;

    Allocator& allocator_;
    SharedPtr<TextShaper> shaper_;
    Platform platform_;
    PropertyGridSource* source_ = nullptr;
    String viewId_;
    PropertyGridViewOptions options_{};
    Delegate<void(const PropertyGridViewOptions&)> optionsChanged_;
    SharedPtr<PropertyGridCustomFilter> customFilter_;
    Delegate<void(float)> ratioChanged_;
    Delegate<void(uint64)> itemDoubleClicked_;
    PropertyGridColumns columns_;
    SharedPtr<RowSource> rows_;
    SharedPtr<VerticalStack> stack_;
    SharedPtr<SearchBox> search_;
    SharedPtr<MenuAnchor> viewButton_;
    SharedPtr<TreeView> tree_;
    SharedPtr<TextLabel> empty_;
    SharedPtr<TextLabel> ellipsis_;
    SharedPtr<MenuAnchor> rowMenu_;
    // 목록 칸(검색 테두리 자리 — 트리 칸과 빈 결과 문구를 겹친다)이다. 스크롤 막대는 트리 목록
    // 막대다(38장).
    SharedPtr<Overlay> body_;
    // 검색 줄(없을 수 있다)·트리 칸·빈 결과 칸이다(여백을 다시 넣는다).
    SharedPtr<Element> bar_;
    SharedPtr<Frame> treeFrame_;
    SharedPtr<Frame> emptyFrame_;
    // 구획 단추 줄과 그 칸이다(위 줄이 없으면 null). sectionIds_는 단추 차례대로의 id다.
    SharedPtr<WrapStack> sectionRow_;
    SharedPtr<Frame> sectionFrame_;
    Array<String> sectionIds_;
    Array<String> selectedSections_;
    PropertyGridSpacing spacing_;
    HashMap<uint64, Node> nodes_;
    Array<uint64> roots_;
    Array<uint64> visibleRoots_;
    HashSet<uint64> advancedExpanded_;
    // 검색을 시작할 때의 펼침(키 → 펼침 — 검색이 끝나면 되돌린다, 그 뒤 생긴 키는 그대로)이다.
    HashMap<uint64, bool> savedExpansion_;
    HashMap<uint64, bool> savedAdvanced_;
    bool searching_ = false;
    // 펼침 알림을 막는 구간(처음 펼침·검색 끝 복원)이다.
    bool quietExpansion_ = false;
    // 마지막으로 알린 값 열 비율이다.
    float committedRatio_ = PropertyGridValueColumnRatio;
    String searchText_;
    Array<String> words_;
    Optional<uint64> highlighted_{};
    uint64 menuKey_ = 0;
    uint64 pulseKey_ = 0;
    double pulseStart_ = -1;
    SharedPtr<UiTimer> pulseTimer_;
    // 언어가 바뀐 뒤 프레임 시작에 다시 거르는 항목을 넣었는지와 넣은 묶음·버림 세대다(버려졌으면
    // 다시 넣는다 — UiToolkit 22.6절).
    bool refilterQueued_ = false;
    const UiHostServices* refilterHost_ = nullptr;
    uint64 refilterEpoch_ = 0;
    // 이번 거르기에서 이름 풀기 실패를 이미 알렸는지다(거르기마다 Warning 하나).
    bool searchNameWarned_ = false;
    // 거르는 보기 설정이 켜졌음을 알리는 배지(보기 설정 버튼 위)다.
    SharedPtr<Element> badge_;
    // 한 번이라도 본 키다(처음 볼 때만 원본의 처음 펼침을 묻는다).
    HashSet<uint64> seen_;
    bool initialized_ = false;
};

} // namespace rocks::ui
