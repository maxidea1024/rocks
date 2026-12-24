#pragma once

#include <Core/Containers/SlotArray.h>
#include <Core/Delegate.h>
#include <Core/Text/String.h>
#include <Localization/Text.h>
#include <UiCore/Element.h>
#include <UiCore/Styles/CoreStyles.h>

namespace rocks::ui {

class MenuAnchor;
class TextShaper;
class UiTimer;

// 도킹 트리 깊이 상한이다(저장 배치 읽기·분할이 이보다 깊으면 거부한다).
inline constexpr uint32 MaxDockTreeDepth = 64;
// 분할 한쪽이 차지할 수 있는 비율 범위다(Dock·DockAtEdge·SetClosedPlace의 share, 분할선 끌기).
inline constexpr float MinDockShare = 0.05f;
inline constexpr float MaxDockShare = 0.95f;

enum class DockSide : uint8 {
    Center,
    Left,
    Right,
    Top,
    Bottom
};
enum class DockRole : uint8 {
    Major,
    Panel,
    Global,
    Document
};

// 도킹 영역의 탭 동작이다. Dockable은 탭 끌기·도킹·창 밖으로 띄우기를 허용하고(UE 기본), Fixed는
// 탭 선택과 닫기만 두고 끌기·창 사이 이동을 막는다(UE FTabManager::SetCanDoDragOperation(false) —
// TabManager.h 1168행, 설정 창처럼 배치가 고정된 탭 묶음 — Docs/Design/UiToolkit 33.13절).
enum class DockTabMode : uint8 {
    Dockable,
    Fixed
};

struct DockTab {
    StringView id;
    SharedPtr<Element> header;
    SharedPtr<Element> content;
    DockRole role = DockRole::Panel;
    bool closable = true;
};

struct DockTabViews {
    SharedPtr<Element> header;
    SharedPtr<Element> content;
};

using DockTabSpawner = Delegate<Result<DockTabViews>(Allocator&)>;
class DockManager;
// 포인터 아래 최상위 도킹 영역과 그 창의 클라이언트 좌표를 구한다.
using DockWindowHitTest = Delegate<SharedPtr<DockManager>(Vec2, Vec2&)>;

struct DockTabInfo {
    StringView id;
    // 등록한 표시 이름이다(Docs/Design/Localization 9.2d절 LZ2d3). 이름 없이 등록한 탭은 null이고,
    // 등록이 바뀔 때(등록·옮기기·빼기)까지 유효하다.
    const Text* displayName;
    StringView group;
    DockRole role;
    bool listed;
    bool open;
};

struct FloatingTabPreview {
    Vec2 origin; // 원래 창 기준으로 잡은 지점을 보정한 미리보기 좌상단이다.
    Vec2 size;
    uint64 gesture;
};

// 에디터 창 하나의 도킹 영역이다. 묶음의 모든 탭 머리와 선택한 탭의 내용만 트리에 노출한다.
// 등록 ID는 레이아웃을 저장하고 다시 여는 데 쓰므로 지역화된 표시 문자열과 분리한다.
class ROCKS_TOOLELEMENTS_API DockManager final : public Element {
    ROCKS_UI_ELEMENT(DockManager, Element)

public:
    // tabMode는 만든 뒤 바뀌지 않는다. Fixed 영역으로 다른 영역의 탭을 옮기거나(Dock·탭 끌기) Fixed
    // 영역에서 탭을 끌어내면 Unsupported다.
    //
    // 사용 예:
    //   auto settings = SharedPtr<DockManager>::TryMake(allocator, allocator, DockTabMode::Fixed);
    explicit DockManager(Allocator& allocator,
                         DockTabMode tabMode = DockTabMode::Dockable) noexcept;
    ~DockManager() noexcept override;

    // 탭 머리 글자(닫기 버튼 툴팁 "Close Tab")에 쓸 셰이퍼다(Docs/Design/UiToolkit 6.1절). 탭을
    // 열기 전에 준다 — 없으면 툴팁이 없다. 떼어 낸 창의 영역은 원래 영역의 셰이퍼를 물려받는다.
    void SetTextShaper(SharedPtr<TextShaper> shaper) noexcept;
    const SharedPtr<TextShaper>& GetTextShaper() const noexcept;
    Result<void> RegisterTab(const DockTab& tab) noexcept;
    // 생성기 탭을 등록한다. displayName은 탭 목록·떠 있는 탭 창 제목의 표시 이름이다(복제해 쥔다 —
    // 무효 Text면 이름 없음, 제목은 id). 오류: 빈 id·잘못된 UTF-8·생성기 없음·범위 밖 role
    // InvalidArgument, 같은 id AlreadyExists, 탭 수 한도 Overflow, 생성 중 Busy.
    //
    // 사용 예:
    //   (void)area.RegisterSpawner("Log", Loc("Shell.Panel.Log", "Output Log"), {},
    //                              DockRole::Panel, true, true, Move(spawner));
    Result<void> RegisterSpawner(StringView id, const Text& displayName, StringView group,
                                 DockRole role, bool listed, bool closable,
                                 DockTabSpawner&& spawn) noexcept;
    usize RegisteredCount() const noexcept;
    Result<DockTabInfo> TabInfo(usize index) const noexcept;
    // 등록한 탭의 표시 이름이다. 모르는 id이거나 이름 없이 등록했으면 null이다(수명은
    // DockTabInfo::displayName과 같다).
    const Text* DisplayName(StringView id) const noexcept;
    // 탭을 연다(이미 열렸으면 앞으로). 닫힌 탭은 닫힌 자리(SetClosedPlace·CloseTab이 기억한 자리 —
    // UE ETabState::ClosedTab)를 되살린다: 같은 자리를 가진 열린 탭이 있으면 그 묶음에, 아니면 기준
    // 탭 옆 side에 연다. 되살릴 수 없으면(CanRestoreTab 거짓) 첫 묶음이다(Docs/Design/UiToolkit
    // 33.19절). 오류: 모르는 id NotFound, 탭 생성 중 Busy, 그 밖은 배치 오류.
    Result<void> OpenTab(StringView id) noexcept;
    Result<void> ActivateTab(StringView id) noexcept;
    // 탭 머리를 TabItem으로 알린다(고른 탭인지, 묶음 안 순서, 고르는 동작). 탭 머리는 이 화면의
    // 직접 자식이라 이 화면이 탭 묶음(TabList)이다.
    AccessibleRole GetAccessibleRole() const noexcept override;
    AccessibleState GetAccessibleState() const noexcept override;
    void DescribeAccessibleChild(const Element& child,
                                 AccessibleItem& item) const noexcept override;
    bool PerformAccessibleChildAction(Element& child, AccessibleAction action,
                                      const AccessibleArgument& argument) noexcept override;
    // 탭을 닫고 그 자리를 기억한다(같은 묶음의 남은 탭과 같은 묶음, 묶음이 비면 형제 가지 첫 묶음
    // 옆 — 분할 방향·몫 그대로, 루트 혼자였으면 앞 기억을 둔다).
    Result<void> CloseTab(StringView id) noexcept;
    // 탭의 닫힌 자리를 정한다(기본 배치 선언 — UE 배치의 ClosedTab). relativeTo는 아직 등록되지
    // 않아도 된다. 같은 자리(relativeTo·side)를 정한 탭끼리는 한 묶음으로 되살아난다.
    //
    // 사용 예:
    //   (void)area.SetClosedPlace("OutputLog", "LevelViewport", DockSide::Bottom, 0.35f);
    //   (void)area.OpenTab("OutputLog");   // 뷰포트가 열려 있으면 그 아래
    //
    // 오류: 모르는 id NotFound, 빈 relativeTo·id 자신·범위 밖 side·0.05–0.95 밖 share
    // InvalidArgument, 할당 실패 OutOfMemory.
    Result<void> SetClosedPlace(StringView id, StringView relativeTo, DockSide side,
                                float share = 0.5f) noexcept;
    // 닫힌 탭을 닫힌 자리에 되살릴 수 있는지다(자리가 있고, 같은 자리 탭이나 기준 탭이 열려 있음).
    // 열린 탭·모르는 id·자리 없음은 거짓이다.
    bool CanRestoreTab(StringView id) const noexcept;
    // 창 자체를 닫을 때는 개별 탭의 닫기 버튼 유무와 관계없이 모두 닫는다.
    void CloseWindowTabs() noexcept;
    // 분할 도킹 시 새 탭이 차지할 초기 비율이다. 기존 배치를 복원하면 저장된 비율을 쓴다.
    Result<void> Dock(StringView id, StringView relativeTo, DockSide side,
                      float share = 0.5f) noexcept;
    // 탭을 영역 가장자리(side)에 붙인다 — 지금 트리 전체를 새 분할로 감싸 그 옆에 둔다(편집기 기본
    // 배치의 오른쪽 기둥처럼 영역 높이·너비 전체, Docs/Design/RocksStrata 20.9절 — UE 맨 위 분할).
    // 영역이 비었으면 그 탭이 루트다. 오류: 모르는 id NotFound, Center·잘못된 share
    // InvalidArgument, 탭 생성 중 Busy, 트리 깊이 상한 CapacityExceeded.
    Result<void> DockAtEdge(StringView id, DockSide side, float share = 0.5f) noexcept;
    // 같은 할당자를 쓰는 창 사이에서 등록·내용·생성기를 함께 옮긴다. 닫힌 탭은 닫힌 채로 옮긴다.
    // 옮긴 탭은 닫힌 자리를 잊는다(다른 트리의 자리다).
    Result<void> TransferTabTo(StringView id, DockManager& destination, StringView relativeTo = {},
                               DockSide side = DockSide::Center) noexcept;
    Result<void> AcceptDrop(DockManager& source, StringView id, Vec2 windowPoint) noexcept;
    // 영역 밖에 놓으면 호스트가 창을 찾거나 만들 수 있도록 탭 ID와 창 좌표를 전달한다.
    void SetOnExternalDrop(Delegate<void(StringView, Vec2)>&& callback) noexcept;
    void SetWindowHitTest(DockWindowHitTest&& callback) noexcept;
    bool GetFloatingPreview(FloatingTabPreview& preview) const noexcept;
    // 끄는 탭(머리와 내용)을 list에 그린다. 테마·전경색·벡터 해석기는 list의 것을 쓰므로 창과 같은
    // 모습이 되려면 먼저 Application::PreparePaintList로 준비한다. 오류: 창 밖으로 끄는 중이 아니면
    // NotReady, 기록 오류.
    Result<void> PaintFloatingPreview(PaintList& list) const noexcept;
    bool IsOpen(StringView id) const noexcept;
    bool IsActive(StringView id) const noexcept;
    // 열린 탭의 머리 요소(탭 여백·brush를 맡는 감싼 요소 — 그 첫 자식이 등록한 머리)다. 없거나 닫혀
    // 있으면 nullptr다. 탭 위치를 찾거나(시험·튜토리얼 강조) 머리 둘레에 표시를 그릴 때 쓴다.
    const Element* TabHeader(StringView id) const noexcept;

    // 탭 줄 숨김이다(Docs/Design/UiToolkit 33.20절 — UE SDockingTabStack::CanHideTabWell,
    // FTabManager::FStack::SetHideTabWell). 숨김은 탭 id가 든 묶음의 상태다. 숨긴 묶음은 탭 줄
    // 높이를 내용에 주고, 왼쪽 위에 작은 삼각 단추(툴팁 "Show Tabs")를 둔다 — 누르면 다시 보인다.
    // 그 묶음에 탭이 더해지면(끌어 놓기·Dock·OpenTab·배치 복원) 숨김이 꺼진다. 숨김은 배치 저장에
    // 남는다("hideTabWell").
    //
    // 사용 예(머티리얼 에디터의 Viewport·Graph 탭):
    //   if (area.CanHideTabWell("Viewport")) {
    //       (void)area.SetHideTabWell("Viewport", true);
    //   }
    //
    // 오류: 모르는 id·닫힌 탭 NotFound, 숨길 수 없는 묶음을 숨기면 InvalidArgument(아무것도 바꾸지
    // 않는다). 보이게 하기(hide 거짓)는 언제나 된다.
    Result<void> SetHideTabWell(StringView id, bool hide) noexcept;
    // 탭 id가 든 묶음을 숨길 수 있는지다: 열린 탭이고, 묶음의 탭이 하나이고, 떠 있는 창의 왼쪽 위
    // 묶음이 아니다(창을 끌 손잡이가 사라진다 — UE 예외). 모르는 id·닫힌 탭은 거짓이다.
    bool CanHideTabWell(StringView id) const noexcept;
    // 탭 id가 든 묶음이 지금 숨겨졌는지다(모르는 id·닫힌 탭은 거짓).
    bool IsTabWellHidden(StringView id) const noexcept;
    // 이 영역이 떠 있는 독 창인지 알린다(독 창 제어가 떼어 낸 창의 영역에 부른다). 참이면 왼쪽 위
    // 묶음의 숨김이 꺼진다.
    void SetFloatingWindow(bool floating) noexcept;
    // 떠 있는 창의 영역인지다(SetFloatingWindow로 둔 값 — 왼쪽 위 묶음 숨김 금지 판정).
    bool IsFloatingWindow() const noexcept;
    // 탭 문맥 메뉴("Options" 묶음의 "Hide Tabs" — UE SDockingTabStack::MakeContextMenu)를
    // local(영역 좌표) 자리에 연다. 탭 머리를 오른쪽으로 누르면 영역이 스스로 부른다. 오류: 모르는
    // id·닫힌 탭 NotFound, 셰이퍼(SetTextShaper)가 없거나 창에 붙지 않았으면 NotReady, 그 밖은 메뉴
    // 열기 오류다.
    Result<void> OpenTabContextMenu(StringView id, Vec2 local, uint32 user = 0) noexcept;
    // 탭 문맥 메뉴("Hide Tabs")가 열려 있는지다.
    bool IsTabContextMenuOpen() const noexcept;
    // 숨긴 묶음의 "Show Tabs" 단추다(시험·튜토리얼 강조용). 숨기지 않았거나 모르는 id면 nullptr다.
    const Element* UnhideTabWellButton(StringView id) const noexcept;

    // 이 창의 도킹 트리를 들여쓰기한 UTF-8 JSON으로 쓴다. 탭은 등록 ID로 식별하며
    // 묶음 안의 순서와 활성 탭, 분할 방향과 첫 영역의 비율을 보존한다. 빈 창은 root가 null이다.
    // version은 에디터가 정한 배치 버전이다. 저장에 성공한 경우에만 output을 교체한다.
    Result<void> SaveLayout(uint32 version, Array<uint8>& output) const noexcept;
    // 탭 또는 생성기를 먼저 등록한 뒤 호출한다. 실패하면 기존 배치를 유지한다: 문서가 손상됐으면
    // CorruptData, 형식·배치 버전이 다르면 Unsupported다. 등록하지 않은 탭 ID는 빼고 나머지를
    // 복원하며 Warning을 하나 남긴다(빈 묶음·분할은 정리한다 — UiToolkit 6.2절). 문서에 탭이 있는데
    // 등록한 탭이 하나도 없으면 NotFound다(빈 창으로 바꾸지 않는다). 문서에 없는 등록 탭은 성공 시
    // 닫힌다.
    Result<void> RestoreLayout(uint32 version, Span<const uint8> bytes) noexcept;

    // 이전 바이너리 .layout 파일을 한 번 가져올 때 쓴다. 다음 SaveLayout은 JSON을 생성한다. 오류는
    // RestoreLayout과 같다.
    Result<void> RestoreLegacyLayout(uint32 version, Span<const uint8> bytes) noexcept;

    Result<void> TryAddChild(const SharedPtr<Element>& child) noexcept override;
    bool RemoveChild(Element& child) noexcept override;
    Span<const SharedPtr<Element>> ActiveChildren() const noexcept override;
    Vec2 ComputeDesiredSize(float scale) const noexcept override;
    Result<void> Arrange(const Geometry& geometry) noexcept override;
    Result<void> OnPaint(PaintList& list, int32 layer) const noexcept override;
    Result<void> OnPaintOverlay(PaintList& list, int32 layer) const noexcept override;
    PointerReply OnPreviewPointerDown(const PointerEvent& event) noexcept override;
    input::MouseCursor QueryMouseCursor(Vec2 position) const noexcept override;
    PointerReply OnPointerEvent(const PointerEvent& event) noexcept override;
    void OnPointerCaptureLost(PointerSource source, uint32 user, uint32 pointer) noexcept override;

private:
    // 활성 앱 스타일의 "Docking.Tab"이다(측정·그리기가 같은 값을 쓰게 Prepass에서 받는다
    // — 20.11절).
    void ApplyStyles(const UiHostServices& host) noexcept override;
    enum class Kind : uint8 {
        Stack,
        Horizontal,
        Vertical
    };
    struct Node {
        explicit Node(Allocator& allocator) noexcept;
        Array<usize> tabs;
        SlotHandle parent{}, first{}, second{};
        Kind kind = Kind::Stack;
        usize selected = 0;
        float fraction = 0.5f;
        Box2<float> bounds{};
        Box2<float> handle{};
        // 묶음의 탭 줄을 숨겼는지다(33.20절 — 탭이 하나인 묶음만 참일 수 있다).
        bool hideTabWell = false;
    };
    // 숨긴 묶음의 "Show Tabs" 단추다.
    struct UnhideButton {
        SlotHandle stack{};
        SharedPtr<Element> button;
    };
    struct Tab {
        explicit Tab(Allocator& allocator) noexcept;
        String id;
        Text displayName;
        String group;
        DockTabSpawner spawn;
        bool listed = true;
        bool lazy = false;
        SharedPtr<Element> header, content;
        SlotHandle stack{};
        DockRole role = DockRole::Panel;
        bool closable = true;
        Box2<float> headerBounds{};
        // 닫힌 자리다(빈 placeAnchor는 자리 없음 — 33.19절).
        String placeAnchor;
        DockSide placeSide = DockSide::Center;
        float placeShare = 0.5f;
    };

    // 배치 복원 중 만든 트리와 탭 위치, 등록하지 않아 뺀 탭 ID다(6.2절). ID는 읽는 문서를
    // 가리키므로 복원 호출 안에서만 쓴다.
    struct RestoreState {
        explicit RestoreState(Allocator& allocator) noexcept;
        SlotArray<Node> nodes;
        Array<SlotHandle> locations;
        Array<StringView> unknown;
    };

    // 저장된 탭 묶음 하나를 만든다. 모르는 ID는 빼고 state.unknown에 모으며, 남은 탭이 없으면
    // null을 돌려준다. selected는 ids 안 활성 탭 위치다(빠졌으면 마지막 남은 탭이 활성이다).
    // 같은 ID가 다시 나오면 CorruptData다.
    Result<SlotHandle> RestoreStack(RestoreState& state, Span<const StringView> ids,
                                    usize selected) noexcept;
    // 두 자식으로 분할을 만든다. 한쪽이 null이면 다른 쪽을, 둘 다 null이면 null을 돌려준다.
    Result<SlotHandle> RestoreSplit(RestoreState& state, Kind kind, float fraction,
                                    SlotHandle first, SlotHandle second) noexcept;
    Result<void> ApplyLayout(RestoreState&& state, SlotHandle root) noexcept;
    usize FindTab(StringView id) const noexcept;
    Result<void> AttachViews(Tab& tab, const DockTabViews& views) noexcept;
    Result<void> EnsureViews(usize index) noexcept;
    void DropViews(usize index) noexcept;
    void RebuildChildren() noexcept;
    void DetachTab(usize index) noexcept;
    Result<void> Place(usize index, SlotHandle target, DockSide side, usize insertion,
                       float share = 0.5f) noexcept;
    Result<void> Transfer(usize index, DockManager& destination, SlotHandle target, DockSide side,
                          usize insertion) noexcept;
    void ReplaceNode(SlotHandle oldNode, SlotHandle replacement) noexcept;
    void CollapseEmpty(SlotHandle stack) noexcept;
    // 닫는 탭의 자리를 기억한다(DetachTab 전 — stack은 그 탭의 묶음).
    void RememberPlace(usize index, SlotHandle stack) noexcept;
    // 같은 닫힌 자리를 가진 열린 탭 중 지금도 그 자리에 있는 탭의 묶음이다(없으면 null — 33.19절
    // 개정 12).
    SlotHandle FindPlaceSibling(usize index) const noexcept;
    // 열린 탭 tab의 묶음이 지금 기준 탭 옆 그 side 자리에 있는지다(부모 분할 방향·가지 순서, 다른
    // 가지 안의 기준 탭 묶음).
    bool IsAtPlace(const Tab& tab) const noexcept;
    Result<void> ArrangeNode(SlotHandle node, Vec2 origin, Vec2 size) noexcept;
    Vec2 MeasureNode(SlotHandle node) const noexcept;
    // 탭 줄 높이다. 모든 탭 머리(DockTabHeader — 탭 여백 포함)의 원하는 높이 중 가장 큰 값을 탭
    // 최대 높이로 자른다(UE SDockingTabWell::ComputeChildSize).
    float TabHeight() const noexcept;
    // 탭 사이 간격이다.
    float TabGap() const noexcept;
    usize SubtreeDepth(SlotHandle node) const noexcept;
    bool LocalPoint(Vec2 window, Vec2& local) const noexcept;
    SlotHandle FindSplitter(Vec2 local) const noexcept;
    void UpdateTarget(Vec2 local) noexcept;
    Vec2 TrackTarget(Vec2 point, Vec2 local) noexcept;
    void ClearTarget() noexcept;
    void ReleasePreview() noexcept;
    void EndDrag() noexcept;
    // 닫기 버튼 누름의 닫기다(다음 프레임 — 버튼 콜백 안에서 그 버튼을 지우지 않는다).
    void RequestCloseTab(StringView id) noexcept;
    void FlushPendingCloses() noexcept;
    // 탭 줄 숨김 도우미다(33.20절). 왼쪽 위 묶음은 루트에서 첫 가지만 따라 내려간 묶음이다.
    bool CanHideStack(SlotHandle stack) const noexcept;
    SlotHandle TopLeftStack() const noexcept;
    // 묶음의 탭 줄 높이다(숨겼으면 0).
    float WellHeight(const Node& node) const noexcept;
    // 숨길 수 없게 된 묶음의 숨김을 끄고 "Show Tabs" 단추를 숨긴 묶음과 맞춘다(RebuildChildren이
    // 부른다).
    void SyncTabWellHiding() noexcept;
    Result<SharedPtr<Element>> MakeUnhideButton(SlotHandle stack) noexcept;
    const UnhideButton* FindUnhideButton(SlotHandle stack) const noexcept;
    // 영역 좌표 local 아래 보이는 탭 머리의 탭 위치다(없으면 MaxSize).
    usize TabAtHeader(Vec2 local) const noexcept;
    Result<SharedPtr<Element>> MakeTabContextMenu() noexcept;
    void OnTabContextMenuOpenChanged(bool open) noexcept;

    Allocator& allocator_;
    const DockTabMode tabMode_;
    DockTabStyle tabStyle_ = DefaultDockTabStyle();
    Array<Tab> tabs_;
    SlotArray<Node> nodes_;
    Array<SharedPtr<Element>> visible_;
    SlotHandle root_{}, dragSplit_{}, target_{};
    usize dragTab_ = MaxSize;
    usize insertion_ = MaxSize;
    DockSide side_ = DockSide::Center;
    Vec2 press_{};
    Vec2 dragPosition_{};
    uint64 gesture_ = 0;
    float handleOffset_ = 0;
    PointerSource source_ = PointerSource::Mouse;
    uint32 user_ = 0, pointer_ = 0;
    bool dragging_ = false;
    bool spawning_ = false;
    Delegate<void(StringView, Vec2)> externalDrop_;
    DockWindowHitTest windowHitTest_;
    SharedPtr<DockManager> previewWindow_;
    DockManager* previewOwner_ = nullptr;
    // 다음 프레임에 닫을 탭과 그 타이머다.
    Array<String> pendingCloses_;
    SharedPtr<UiTimer> closeTimer_;
    bool overDesktop_ = false;
    bool showOuterGuides_ = false;
    SharedPtr<TextShaper> textShaper_;
    Array<UnhideButton> unhideButtons_;
    // 탭 문맥 메뉴의 자리 anchor와 그 메뉴를 연 탭이다(열린 동안만 자식).
    SharedPtr<MenuAnchor> contextAnchor_;
    String contextTab_;
    bool contextMenuOpen_ = false;
    bool floating_ = false;
};

} // namespace rocks::ui
