#pragma once

#include <Core/Containers/SlotArray.h>
#include <Core/Delegate.h>
#include <Core/Optional.h>
#include <Core/Text/String.h>
#include <Localization/Text.h>
#include <ToolElements/Drawers/DrawerFocus.h>
#include <ToolElements/Drawers/OutsidePressWatcher.h>
#include <UiCore/Element.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiCore/VectorImageKey.h>

namespace rocks::ui {

class DrawerOverlay;
class MenuAnchor;
class MenuBuilder;
class MenuContext;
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

// 도킹 영역의 탭 모양이다. Panel은 패널 탭(UE "Docking.Tab"), Major는 창 맨 위의 문서 탭(UE
// "Docking.MajorTab" — Docs/Design/RocksStrata 43.4.4절)이다. 탭 머리·탭 줄 높이·간격·바탕이
// 따른다.
enum class DockTabLook : uint8 {
    Panel,
    Major
};

// 탭을 접어 둔 사이드바다(Docs/Design/RocksStrata 44.4.4절 — UE ESidebarLocation). None은 탭 줄에
// 있는 탭이다.
enum class DockSidebarSide : uint8 {
    None,
    Left,
    Right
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
class DockTabGroup;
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
    // 배치에 저장하는 탭인지다(SetTabPersistent).
    bool persistent;
    // 탭 아이콘이다(SetTabIcon). 정하지 않았으면 빈 키다.
    VectorImageKey icon;
};

struct FloatingTabPreview {
    Vec2 origin; // 원래 창 기준으로 잡은 지점을 보정한 미리보기 좌상단이다.
    Vec2 size;
    uint64 gesture;
};

// 에디터 창 하나의 도킹 영역이다. 묶음의 모든 탭 머리와 선택한 탭의 내용, 사이드바에 접은 탭의
// 단추와 열린 서랍만 트리에 노출한다.
// 등록 ID는 레이아웃을 저장하고 다시 여는 데 쓰므로 지역화된 표시 문자열과 분리한다.
class ROCKS_TOOLELEMENTS_API DockManager final : public Element {
    ROCKS_UI_ELEMENT(DockManager, Element)

public:
    // tabMode와 look은 만든 뒤 바뀌지 않는다. Fixed 영역으로 다른 영역의 탭을 옮기거나(Dock·탭
    // 끌기) Fixed 영역에서 탭을 끌어내면 Unsupported다.
    //
    // 사용 예:
    //   auto settings = SharedPtr<DockManager>::TryMake(allocator, allocator, DockTabMode::Fixed);
    //   // 창 맨 위의 고정된 문서 탭 줄
    //   auto majors = SharedPtr<DockManager>::TryMake(allocator, allocator, DockTabMode::Fixed,
    //                                                 DockTabLook::Major);
    explicit DockManager(Allocator& allocator, DockTabMode tabMode = DockTabMode::Dockable,
                         DockTabLook look = DockTabLook::Panel) noexcept;
    ~DockManager() noexcept override;

    // 이 영역을 만든 할당자다. 탭을 주고받을 영역은 같은 할당자로 만든다(TransferTabTo).
    Allocator& GetAllocator() const noexcept {
        return allocator_;
    }

    DockTabLook GetTabLook() const noexcept {
        return look_;
    }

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
    // 첫 탭 앞을 비우는 폭이다(기본 0 — UE ReserveSpaceForWindowChrome). 창의 큰 앱 아이콘이 탭
    // 줄에 걸치는 메이저 탭 영역이 쓴다. 왼쪽 위 묶음에만 든다. 음수나 유한하지 않은 값은 0으로
    // 본다.
    //
    // 사용 예:
    //   majors.SetTabWellInset(WindowLargeIconTabInset);
    void SetTabWellInset(float inset) noexcept;
    float TabWellInset() const noexcept {
        return tabWellInset_;
    }

    // 탭 이름 앞과 사이드바 단추에 그리는 16×16 아이콘을 정한다(UE FTabSpawnerEntry::SetIcon). 빈
    // 키면 없앤다. 등록한 뒤 언제든 부르고, 다시 열거나 옮겨도 남는다.
    //
    // 사용 예:
    //   (void)area.SetTabIcon("Log", icons::OutputLog);
    //
    // 오류: 모르는 id NotFound, 그 밖은 요소 만들기의 오류다.
    Result<void> SetTabIcon(StringView id, VectorImageKey icon) noexcept;
    // 탭 아이콘의 색이다(UE SDockTab::IconColor — 에셋 종류의 색). 비면 전경색이다. 뒤에 있는
    // 탭은 70%로 흐려진다. 사이드바 단추의 아이콘은 늘 전경색이다.
    //
    // 사용 예:
    //   (void)majors.SetTabIconColor("Level", LinearColor::FromSRGB({255, 156, 0, 255}));
    //
    // 오류: 모르는 id NotFound, 그 밖은 brush의 오류다.
    Result<void> SetTabIconColor(StringView id, Optional<LinearColor> color) noexcept;
    // 탭 줄에서 이름을 숨기고 아이콘만 보인다(UE FTabSpawnerEntry::IsTabNameHidden). 탭 폭은 닫을
    // 수 없으면 32, 닫을 수 있으면 53이다. 이름은 접근 이름으로 남고, 셰이퍼(SetTextShaper)가
    // 있으면 툴팁으로 보인다. 아이콘을 정한 탭에 쓴다. 등록한 뒤 언제든 부르고, 다시 열거나 옮겨도
    // 남는다.
    //
    // 사용 예:
    //   (void)majors.SetTabIcon("Home", icons::Home);
    //   (void)majors.SetTabNameHidden("Home", true);
    //
    // 오류: 모르는 id NotFound, 이름 없이 등록한 탭 InvalidArgument, 할당 실패 OutOfMemory.
    Result<void> SetTabNameHidden(StringView id, bool hidden) noexcept;
    // 탭을 배치에 저장할지 정한다(처음에는 저장한다). 저장하지 않는 탭은 SaveLayout의 문서와 떠
    // 있는 창의 기록에 나오지 않고, 그 탭만 있던 자리는 옆 가지가 차지한다. 실행 중에 문서마다
    // 여닫는 탭(그래프 편집기의 하위 그래프)에 쓴다. 그런 탭이 더해져도 묶음의 숨김
    // (SetHideTabWell)은 잊지 않고, 다시 하나가 되면 숨는다. 창을 옮겨도 남는다. 오류: 모르는 id
    // NotFound.
    //
    // 사용 예:
    //   (void)area.RegisterSpawner("Graph.1", name, {}, DockRole::Document, false, true, spawn);
    //   (void)area.SetTabPersistent("Graph.1", false);
    //   (void)area.Dock("Graph.1", "Graph", DockSide::Center);
    //   ...
    //   (void)area.UnregisterInGroup("Graph.1");
    Result<void> SetTabPersistent(StringView id, bool persistent) noexcept;
    // 표시 이름을 바꾼다(복제해 쥔다 — 무효 Text면 이름 없음). 탭 머리의 글은 그 머리를 만든 쪽이
    // 바꾼다. 오류: 모르는 id NotFound.
    Result<void> SetTabDisplayName(StringView id, const Text& displayName) noexcept;
    // 등록을 없앤다. 열렸거나, 옆 사이드바에 접혔거나, 닫힌 탭 모두 되고, 탭의 자리와 머리와 내용과
    // 생성기를 놓는다. 비게 된 묶음은 트리에서 빠진다. 끌고 있던 탭은 끌기를 그만둔다. 그 탭의
    // 내용이 받은 입력을 처리하는 동안에는 부르지 않는다(내용이 사라진다). 오류: 모르는 id
    // NotFound, 탭 생성 중 Busy.
    Result<void> UnregisterTab(StringView id) noexcept;
    usize RegisteredCount() const noexcept;
    Result<DockTabInfo> TabInfo(usize index) const noexcept;
    // 등록한 탭 id의 정보다(모르는 id면 빈 값). 수명은 TabInfo와 같다.
    Optional<DockTabInfo> FindTabInfo(StringView id) const noexcept;
    // 등록한 탭의 표시 이름이다. 모르는 id이거나 이름 없이 등록했으면 null이다(수명은
    // DockTabInfo::displayName과 같다).
    const Text* DisplayName(StringView id) const noexcept;
    // 탭을 연다(이미 열렸으면 앞으로). 닫힌 탭은 닫힌 자리(UE ETabState::ClosedTab)를 되살린다:
    // CloseTab으로 닫힌 묶음이 먼저이고, 아니면 SetClosedPlace·SetClosedEdge로 선언한 자리다(같은
    // 자리를 선언한 탭이 그 자리에 있으면 그 묶음에, 아니면 기준 탭 옆이나 가장자리에 연다). 되살릴
    // 수 없으면(CanRestoreTab 거짓) 첫 묶음이다(Docs/Design/UiToolkit 33.19절). 오류: 모르는 id
    // NotFound, 탭 생성 중 Busy, 그 밖은 배치 오류.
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
    // 탭을 닫는다. 비어도 그 묶음은 트리에 남아 자리를 지키고(화면 자리는 옆 가지가 쓴다), 다시
    // 열면 그 묶음에 원래 몫으로 돌아온다.
    Result<void> CloseTab(StringView id) noexcept;
    // 탭의 닫힌 자리를 정한다(기본 배치 선언 — UE 배치의 ClosedTab). relativeTo는 아직 등록되지
    // 않아도 된다. 같은 자리(relativeTo·side)를 정한 탭끼리는 한 묶음으로 되살아난다.
    //
    // 사용 예:
    //   (void)area.SetClosedPlace("OutputLog", "LevelViewport", DockSide::Bottom, 0.35f);
    //   (void)area.OpenTab("OutputLog");   // 뷰포트가 열려 있으면 그 아래
    //
    // 오류: 모르는 id NotFound, 빈 relativeTo·id 자신·범위 밖 side·0.05–0.95 밖 share
    // InvalidArgument, 탭 생성 중 Busy, 할당 실패 OutOfMemory.
    Result<void> SetClosedPlace(StringView id, StringView relativeTo, DockSide side,
                                float share = 0.5f) noexcept;
    // 닫힌 자리를 영역 가장자리로 정한다(기준 탭 없이 — 열면 DockAtEdge처럼 배치 전체 옆 side에
    // 붙는다). 같은 쪽 가장자리를 정한 탭이 지금 그 가장자리에 있으면 한 묶음이 된다. 한 탭의
    // 선언은 하나라 SetClosedPlace와 나중에 부른 것이 남는다.
    //
    // 사용 예:
    //   (void)area.SetClosedEdge("AgentChat", DockSide::Right, 0.3f);
    //   (void)area.OpenTab("AgentChat");   // 지금 배치 전체의 오른쪽
    //
    // 오류: 모르는 id NotFound, Center·범위 밖 side·0.05–0.95 밖 share InvalidArgument, 탭 생성 중
    // Busy.
    Result<void> SetClosedEdge(StringView id, DockSide side, float share = 0.5f) noexcept;
    // 닫힌 탭을 닫힌 자리에 되살릴 수 있는지다(닫힌 묶음이 있거나, 선언한 자리의 탭·기준 탭이 이
    // 영역에 열린 적이 있어 그 묶음이 남아 있거나, 가장자리를 선언함).
    // 열린 탭·모르는 id·자리 없음은 거짓이다.
    bool CanRestoreTab(StringView id) const noexcept;
    // 창 자체를 닫을 때는 개별 탭의 닫기 버튼 유무와 관계없이 모두 닫는다.
    void CloseWindowTabs() noexcept;
    // 닫기 버튼 유무와 관계없이 열린 탭을 모두 닫되, CloseTab처럼 묶음과 순번을 남긴다. 닫는 창의
    // 배치를 적기 전에 부른다(33.25절 2).
    void CloseTabsInPlace() noexcept;
    // 탭 id가 이 영역의 묶음에 자리가 있는지다: 열려 있거나, 사이드바에 접었거나, 닫힌 채 자리를
    // 지킨다. 선언만 한 자리(SetClosedPlace·SetClosedEdge)와 모르는 id는 거짓이다.
    bool KeepsPlace(StringView id) const noexcept;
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
    // 앱 전체에서 지금 쓰는 탭인지다(UE FGlobalTabmanager::GetActiveTab). IsActive는 묶음마다
    // 하나인 앞 탭이고, 이것은 모든 창을 통틀어 하나뿐이며 탭 위에 밝은 줄이 그려진다. 묶음 안을
    // 누르거나 초점이 들어오거나 탭을 앞으로 가져오면 바뀐다. 메이저 탭은 되지 않는다.
    //
    // 사용 예(출력 기록 탭에서만 단축키를 받는다):
    //   if (docks->IsCurrentTab("OutputLog")) { ... }
    bool IsCurrentTab(StringView id) const noexcept;
    // 열린 탭의 머리 요소(탭 여백·brush를 맡는 감싼 요소 — 그 첫 자식이 등록한 머리)다. 사이드바에
    // 접은 탭이면 그 사이드바 단추다. 없거나 닫혀 있으면 nullptr다. 탭 위치를 찾거나(시험·튜토리얼
    // 강조) 머리 둘레에 표시를 그릴 때 쓴다.
    const Element* TabHeader(StringView id) const noexcept;
    // 열린 탭 머리를 잠깐 깜빡여 눈에 띄게 한다(UE SDockTab::FlashTab — 이미 열려 있던 탭으로
    // 데려갈 때). 탭 줄이 숨은 묶음이면 보이지 않는다. 사이드바에 접은 탭이면 깜빡이는 대신 서랍을
    // 연다. 열린 탭이 아니면 거짓이다.
    bool FlashTab(StringView id) noexcept;

    // 이 영역에서 떠난 창까지 묶은 탭이다(Docs/Design/UiToolkit 33.24절 — UE FTabManager). 창
    // 밖으로 띄운 탭은 등록도 그 창으로 옮겨 가 OpenTab·IsOpen이 모른다. 탭을 보이거나 보이는지
    // 묻는 편집기 코드는 아래 함수를 쓴다. 묶음이 없으면(창 제어에 붙이지 않은 영역) 이 영역만
    // 본다.
    //
    // 사용 예(명령이 Clothing 탭을 보인다):
    //   if (auto shown = docks->InvokeTab("ClothPainting"); !shown) { ... }
    //   const bool draws = docks->IsActiveInGroup("ClothPainting");
    //
    // group은 뗄 때(null)까지 산다. 창 제어가 부른다.
    void SetTabGroup(DockTabGroup* group) noexcept;
    // 탭을 보인다(열린 탭은 앞으로). 순서는 DockTabGroup::InvokeTab이고, 묶음이 없으면 OpenTab과
    // 같다. 오류: 모르는 id NotFound, 그 밖은 탭 열기·창 만들기의 오류다.
    Result<void> InvokeTab(StringView id) noexcept;
    // 사용자가 다른 일을 하는 동안 코드가 탭을 보인다(새 오류의 통계 탭, 고른 노드의 세부 탭). 탭이
    // 있는 창 안에서만 앞으로 내거나 닫힌 자리에 연다. 창 순서와 창 초점을 바꾸지 않고, 새 창을
    // 만들지 않고, 사이드바의 서랍을 열지 않는다. 그래서 보이지 못하면 거짓이다. 사용자가 시킨
    // 일에는 InvokeTab을 쓴다. 오류: 모르는 id NotFound, 탭 열기의 오류.
    Result<bool> ShowInGroup(StringView id) noexcept;
    // ShowInGroup을 이 영역에서만 한다.
    Result<bool> ShowInPlace(StringView id) noexcept;
    bool IsOpenInGroup(StringView id) const noexcept;
    bool IsActiveInGroup(StringView id) const noexcept;
    // 열린 탭을 닫는다. 오류: 열린 곳이 없으면 NotFound, 그 밖은 CloseTab의 오류다.
    Result<void> CloseInGroup(StringView id) noexcept;
    // 탭이 어느 창에 있든 등록을 없앤다(UnregisterTab). 탭이 모두 빠진 떠 있는 창은 다음 차례에
    // 닫힌다. 오류: 모르는 id NotFound, 그 밖은 UnregisterTab의 오류다.
    Result<void> UnregisterInGroup(StringView id) noexcept;
    // 탭이 등록된 영역이다. 떠 있는 창에 있으면 그 창의 영역이고, 모르는 id면 null이다. 창이
    // 닫히거나 탭이 옮겨지면 무효가 되므로 쥐고 있지 않는다.
    DockManager* FindAreaInGroup(StringView id) noexcept;
    bool FlashInGroup(StringView id) noexcept;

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
    // 탭 문맥 메뉴("Options" 묶음의 "Hide Tabs"·"Dock to Sidebar" — UE
    // SDockingTabStack::MakeContextMenu, 접은 탭은 "Undock from Sidebar"·"Close Tab")를 local(영역
    // 좌표) 자리에 연다. 탭 머리나 사이드바 단추를 오른쪽으로 누르면 영역이 스스로 부른다. 오류:
    // 모르는 id·닫힌 탭 NotFound, 셰이퍼(SetTextShaper)가 없거나 창에 붙지 않았으면 NotReady, 그
    // 밖은 메뉴 열기 오류다.
    Result<void> OpenTabContextMenu(StringView id, Vec2 local, uint32 user = 0) noexcept;
    // 탭 문맥 메뉴가 열려 있는지다.
    bool IsTabContextMenuOpen() const noexcept;
    // 숨긴 묶음의 "Show Tabs" 단추다(시험·튜토리얼 강조용). 숨기지 않았거나 모르는 id면 nullptr다.
    const Element* UnhideTabWellButton(StringView id) const noexcept;

    // 사이드바에 접은 탭이다(Docs/Design/RocksStrata 44.4.4절 — UE STabSidebar). 접은 탭은 열린
    // 탭으로 남고(IsOpen 참), 영역 가장자리의 세로 단추를 누르면 서랍으로 나온다. 서랍 밖을 누르면
    // 접힌다. 고정한 탭은 남는다(쪽마다 하나). OpenTab·ActivateTab도 서랍을 열고, IsActive는
    // 서랍이 열렸을 때만 참이다. 접은 자리·폭·고정은 배치 저장에 남는다.
    //
    // 사용 예(Outliner를 접었다가 되돌린다):
    //   if (area.CanDockToSidebar("Outliner")) {
    //       (void)area.DockToSidebar("Outliner");     // 가까운 쪽 사이드바로 접는다
    //   }
    //   (void)area.SetSidebarPinned("Outliner", true); // 서랍을 펴 둔다
    //   (void)area.UndockFromSidebar("Outliner");      // 원래 묶음의 원래 순번으로 돌아간다
    //
    // 접을 수 있는지다: 열려 있고 아직 접지 않았고, Major가 아니고, Fixed 영역이 아니고, 영역에
    // 열린 탭이 둘 이상이고, 셰이퍼(SetTextShaper)가 있다.
    bool CanDockToSidebar(StringView id) const noexcept;
    // 탭을 가까운 쪽 사이드바로 접는다. 처음 서랍 폭은 지금 묶음의 폭이다. 이미 접었으면 그대로
    // 둔다. 오류: 모르는 id·닫힌 탭 NotFound, 셰이퍼 없음 NotReady, 접을 수 없는 탭 Unsupported,
    // 탭 생성 중 Busy, 그 밖은 요소 만들기의 오류다(아무것도 바뀌지 않는다).
    Result<void> DockToSidebar(StringView id) noexcept;
    // 접은 탭을 원래 묶음의 원래 순번에 되돌리고 앞에 세운다. 폭과 고정은 잊는다. 오류: 접은 탭이
    // 아니면 NotFound, 탭 생성 중 Busy, 할당 실패 OutOfMemory.
    Result<void> UndockFromSidebar(StringView id) noexcept;
    // 접은 쪽이다(접지 않았거나 모르는 id면 None).
    DockSidebarSide SidebarSide(StringView id) const noexcept;
    // 접은 탭의 서랍을 고정하거나 푼다. 고정하면 서랍을 열고 같은 쪽의 앞 고정을 푼다. 접은 탭이
    // 아니면 NotFound다.
    Result<void> SetSidebarPinned(StringView id, bool pinned) noexcept;
    bool IsSidebarPinned(StringView id) const noexcept;
    // 열린 서랍을 접는다. 열려 있지 않거나 고정했으면 거짓이다.
    bool DismissSidebarTab(StringView id) noexcept;
    // 움직이는 서랍을 끝 모습으로 보낸다(self-test가 시간을 기다리지 않고 캡처한다).
    void FinishSidebarAnimations() noexcept;
    // 접은 탭의 고정 단추와 서랍이다(시험·튜토리얼 강조용). 접은 탭이 아니면 nullptr다.
    const Element* SidebarPinButton(StringView id) const noexcept;
    const DrawerOverlay* SidebarDrawer(StringView id) const noexcept;

    // 이 창의 도킹 트리를 들여쓰기한 UTF-8 JSON으로 쓴다. 탭은 등록 ID로 식별하며
    // 묶음 안의 순서와 활성 탭, 분할 방향과 첫 영역의 비율, 닫힌 탭의 자리(33.19절)를 보존한다. 연
    // 적이 없는 창은 root가 null이다.
    // version은 에디터가 정한 배치 버전이다. 저장에 성공한 경우에만 output을 교체한다. 창 제어에
    // 붙인 집 영역이면 거기서 떠난 창들의 자리·크기·배치도 쓴다(33.25절).
    Result<void> SaveLayout(uint32 version, Array<uint8>& output) const noexcept;
    // 탭 또는 생성기를 먼저 등록한 뒤 호출한다. 실패하면 기존 배치를 유지한다: 문서가 손상됐으면
    // CorruptData, 형식·배치 버전이 다르면 Unsupported다. 등록하지 않은 탭 ID는 빼고 나머지를
    // 복원하며 Warning을 하나 남긴다(빈 묶음·분할은 정리한다 — UiToolkit 6.2절). 문서에 탭이 있는데
    // 등록한 탭이 하나도 없으면 NotFound다(빈 창으로 바꾸지 않는다). 문서에 없는 등록 탭은 성공 시
    // 닫히고 닫힌 자리를 잊는다. 문서에 닫힌 채 적힌 탭은 닫힌 채로 자리를 되찾는다. 집 영역이면
    // 떠 있는 창도 문서대로 바꾼다: 지금 떠 있는 창은 거두고, 문서에서 열려 있던 창은 집 창이 보인
    // 뒤 첫 프레임에 연다(33.25절 4).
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
    void OnFocusMovedWithin(uint32 user, const Element& focused) noexcept override;
    input::MouseCursor QueryMouseCursor(Vec2 position) const noexcept override;
    PointerReply OnPointerEvent(const PointerEvent& event) noexcept override;
    void OnPointerCaptureLost(PointerSource source, uint32 user, uint32 pointer) noexcept override;

private:
    // 활성 앱 스타일에서 look의 값을 받는다(측정·그리기가 같은 값을 쓰게 Prepass에서 받는다 —
    // 20.11절).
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
        // 저장하지 않는 탭이 더해져 숨김을 멈췄다(33.28절). 다시 하나가 되면 숨긴다.
        bool hidesWhenAlone = false;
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
        VectorImageKey icon{};
        Optional<LinearColor> iconColor{};
        bool nameHidden = false;
        bool listed = true;
        bool lazy = false;
        bool persistent = true;
        SharedPtr<Element> header, content;
        SlotHandle stack{};
        DockRole role = DockRole::Panel;
        bool closable = true;
        Box2<float> headerBounds{};
        // 닫힌 동안 자리를 지키는 묶음이다(닫힌 적이 없거나 열려 있으면 null — 33.19절 개정 18).
        SlotHandle closedStack{};
        // 선언한 닫힌 자리다: 기준 탭 옆이거나(placeAnchor) 영역 가장자리다(placeEdge). 둘 다
        // 아니면 자리 없음이다(33.19절).
        String placeAnchor;
        bool placeEdge = false;
        DockSide placeSide = DockSide::Center;
        float placeShare = 0.5f;
        // 사이드바에 접은 탭의 상태다(44.4.4절). 접은 동안 stack은 원래 묶음이고, Node::tabs에는
        // 없고, 내용은 drawer가 쥔다. order는 줄 안 순서다.
        DockSidebarSide sidebar = DockSidebarSide::None;
        uint32 sidebarOrder = 0;
        // 접거나 닫힌 동안 묶음 안 순번이다(접은 탭과 닫힌 탭까지 센다).
        usize hiddenPlace = 0;
        bool sidebarPinned = false;
        bool sidebarOpen = false;
        SharedPtr<Element> sidebarButton;
        SharedPtr<DrawerOverlay> drawer;
    };

    // 서랍을 여는 방식이다: 초점을 받으며, 초점 없이(고정 서랍이 다시 나올 때), 움직임도 초점도
    // 없이(배치 복원).
    enum class SidebarOpening : uint8 {
        Focused,
        Unfocused,
        Instant
    };

    // 저장된 사이드바 탭 한 칸이다. id는 읽는 문서를 가리킨다.
    struct SavedSidebarTab {
        StringView id;
        usize tab = MaxSize;
        DockSidebarSide side = DockSidebarSide::None;
        uint32 order = 0;
        usize place = 0;
        float fraction = 0.0f;
        bool pinned = false;
    };

    // 저장된 닫힌 탭 한 칸이다. id는 읽는 문서를 가리킨다.
    struct SavedClosedTab {
        StringView id;
        usize place = 0;
    };

    // 되살릴 닫힌 탭이다: tab은 stack에서 자리를 지키고, place는 묶음 안 순번이다.
    struct RestoredClosedTab {
        usize tab = MaxSize;
        SlotHandle stack{};
        usize place = 0;
    };

    // 배치 복원 중 만든 트리와 탭 위치, 등록하지 않아 뺀 탭 ID다(6.2절). ID는 읽는 문서를
    // 가리키므로 복원 호출 안에서만 쓴다.
    struct RestoreState {
        explicit RestoreState(Allocator& allocator) noexcept;
        SlotArray<Node> nodes;
        Array<SlotHandle> locations;
        Array<StringView> unknown;
        // 등록한 탭만 든다.
        Array<SavedSidebarTab> sidebar;
        Array<RestoredClosedTab> closed;
        // 열렸거나 접힌 탭 가운데 되살린 것과, 등록되지 않아 뺀 것이 있는가다.
        bool hasShown = false;
        bool lostShown = false;
    };

    // 문서의 탭 ID를 묶음 handle의 탭으로 정하고 탭 위치를 돌려준다. 모르는 ID는 state.unknown에
    // 모으고 MaxSize다. 같은 ID가 다시 나오면 CorruptData다.
    Result<usize> ClaimTab(RestoreState& state, StringView id, SlotHandle handle) noexcept;
    // 저장된 탭 묶음 하나를 만든다. 모르는 ID는 빼고, 남은 탭(접거나 닫힌 탭 포함)이 없으면 null을
    // 돌려준다. selected는 ids 안 활성 탭 위치다(빠졌으면 마지막 남은 탭이 활성이다).
    // 같은 ID가 다시 나오면 CorruptData다.
    Result<SlotHandle> RestoreStack(RestoreState& state, Span<const StringView> ids, usize selected,
                                    Span<const SavedSidebarTab> sidebar,
                                    Span<const SavedClosedTab> closed) noexcept;
    // 두 자식으로 분할을 만든다. 한쪽이 null이면 다른 쪽을, 둘 다 null이면 null을 돌려준다.
    Result<SlotHandle> RestoreSplit(RestoreState& state, Kind kind, float fraction,
                                    SlotHandle first, SlotHandle second) noexcept;
    // 보이는 탭이 모두 등록되지 않은 것이라 빈 창이 될 배치인가다(6.2절).
    static bool WouldBeEmpty(const RestoreState& state, SlotHandle root) noexcept;
    Result<void> ApplyLayout(RestoreState&& state, SlotHandle root) noexcept;
    // 복원한 묶음의 접은 탭을 사이드바에 되살린다. 되살릴 수 없는 탭은 묶음에 두고 알린다.
    void RestoreSidebar(Span<const SavedSidebarTab> saved) noexcept;
    usize FindTab(StringView id) const noexcept;
    Result<void> AttachViews(Tab& tab, const DockTabViews& views) noexcept;
    Result<void> EnsureViews(usize index) noexcept;
    void DropViews(usize index) noexcept;
    void RebuildChildren() noexcept;
    // tabs_에서 index번째를 빼고 묶음이 가리키는 번호를 당긴다. 어느 묶음에도 들지 않은 탭이어야
    // 한다.
    void RemoveTabAt(usize index) noexcept;
    // 열린 탭을 닫고 묶음과 순번을 남긴다.
    void CloseAt(usize index) noexcept;
    // 묶음에서 뺀다. 접거나 닫힌 탭까지 센 순번을 돌려준다(닫힌 탭이면 0).
    usize DetachTab(usize index) noexcept;
    // 탭 줄 목록에서 탭을 빼고 앞 탭 순번을 맞춘다(Tab::stack은 그대로다).
    static void RemoveFromStack(Node& node, usize index) noexcept;
    Result<void> Place(usize index, SlotHandle target, DockSide side, usize insertion,
                       float share = 0.5f) noexcept;
    Result<void> Transfer(usize index, DockManager& destination, SlotHandle target, DockSide side,
                          usize insertion) noexcept;
    void ReplaceNode(SlotHandle oldNode, SlotHandle replacement) noexcept;
    void CollapseEmpty(SlotHandle stack) noexcept;
    // 탭이 든 묶음이다(닫혔으면 자리를 지키는 묶음, 둘 다 없으면 null).
    static SlotHandle LocationOf(const Tab& tab) noexcept;
    // 닫힌 탭이 자리를 지키는 묶음인지다.
    bool HoldsClosedTab(SlotHandle stack) const noexcept;
    // 닫힌 탭을 자리를 지키던 묶음의 원래 순번에 되돌린다.
    Result<void> ReopenTab(usize index, SlotHandle stack) noexcept;
    // 닫힌 탭의 묶음을 잊고, 비었으면 트리에서 뺀다.
    void ForgetClosedStack(usize index) noexcept;
    // 선언한 자리의 기준 탭이 든 묶음이다(없으면 null).
    SlotHandle FindPlaceAnchor(usize index) const noexcept;
    // 같은 자리를 선언한 탭 중 지금도 그 자리에 있는 탭의 묶음이다(없으면 null — 33.19절 개정 12).
    SlotHandle FindPlaceSibling(usize index) const noexcept;
    // 탭 tab의 묶음(LocationOf)이 지금 기준 탭 옆 그 side 자리에 있는지다(부모 분할 방향·가지 순서,
    // 다른 가지 안의 기준 탭 묶음).
    bool IsAtPlace(const Tab& tab) const noexcept;
    // 가장자리를 선언한 탭의 묶음이 지금 그 가장자리에 있는지다(33.19절 개정 29).
    bool IsAtEdge(const Tab& tab) const noexcept;
    Result<void> ArrangeNode(SlotHandle node, Vec2 origin, Vec2 size) noexcept;
    Vec2 MeasureNode(SlotHandle node) const noexcept;
    // 탭 줄 높이다. 모든 탭 머리(DockTabHeader — 탭 여백 포함)의 원하는 높이 중 가장 큰 값을 탭
    // 최대 높이로 자른다(UE SDockingTabWell::ComputeChildSize).
    float TabHeight() const noexcept;
    // 탭 사이 간격이다.
    float TabGap() const noexcept;
    float tabWellInset_ = 0;
    usize SubtreeDepth(SlotHandle node) const noexcept;
    bool LocalPoint(Vec2 window, Vec2& local) const noexcept;
    SlotHandle FindSplitter(Vec2 local) const noexcept;
    // 탭 줄에 보이는 다른 탭이 없는지다.
    bool IsOnlyDockedTab(usize index) const noexcept;
    // 탭을 앱 전체에서 지금 쓰는 탭으로 삼는다(머리가 없으면 아무것도 하지 않는다).
    void MakeTabCurrent(usize index) noexcept;
    // 영역 좌표 local이 든 묶음의 앞 탭이다(없으면 MaxSize).
    usize ForegroundTabAt(Vec2 local) const noexcept;
    // 오른쪽 누름이 메뉴를 열 탭이다. 머리 위면 그 탭, 탭 줄의 빈 곳이면 앞 탭이다.
    usize ContextTabAt(Vec2 local) const noexcept;
    // 창 좌표를 덮는 열린 서랍의 탭이다(없으면 MaxSize).
    usize OpenDrawerAt(Vec2 windowPoint) const noexcept;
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
    // 탭 줄에 저장하는 탭이 몇 개인지다.
    usize PersistentCount(const Node& node) const noexcept;
    // 배치에 적을 것이 있는 가지인지다: 저장하는 탭이 열렸거나, 접혔거나, 닫힌 채 자리를 지킨다.
    bool HasPersistent(SlotHandle handle) const noexcept;
    // 묶음에 저장하는 탭이 접힌 채(folded) 또는 닫힌 채 있는지다.
    bool HasPersistentHidden(SlotHandle stack, bool folded) const noexcept;
    // 배치에 활성으로 적을 탭이다. 앞에 있는 탭이 저장하지 않는 것이면 그 앞의 가장 가까운 저장하는
    // 탭이고, 앞에 없으면 뒤에서 찾는다. 없으면 MaxSize다.
    usize ActivePersistent(const Node& node) const noexcept;
    // 접거나 닫힌 탭까지 센 순번 place를 저장하는 탭만 센 순번으로 바꾼다.
    usize PersistentPlace(SlotHandle stack, usize place) const noexcept;
    // 숨길 수 없게 된 묶음의 숨김을 끄고 "Show Tabs" 단추를 숨긴 묶음과 맞춘다(RebuildChildren이
    // 부른다).
    void SyncTabWellHiding() noexcept;
    Result<SharedPtr<Element>> MakeUnhideButton(SlotHandle stack) noexcept;
    const UnhideButton* FindUnhideButton(SlotHandle stack) const noexcept;

    // 사이드바 도우미다(44.4.4절, DockSidebarTabs.cpp).
    // 가지 안에 탭 줄에 보이는 탭이 있는지다(없는 가지는 자리를 차지하지 않는다).
    bool HasDocked(SlotHandle handle) const noexcept;
    // 가지의 첫 묶음이다. 탭이 보이는 묶음이 먼저고, 없으면 첫 묶음이다.
    SlotHandle FirstStackIn(SlotHandle handle) const noexcept;
    // 묶음이 독 내용 폭에서 차지하는 구간이다(0..1, 시작·끝). 배치 전에도 안다.
    Vec2 HorizontalSpan(SlotHandle handle) const noexcept;
    // 묶음의 접은 탭 하나다(except는 빼고 찾는다, 없으면 MaxSize).
    usize FindSidebarTabOf(SlotHandle stack, usize except) const noexcept;
    // 탭이 stack의 탭 줄에서 빠져 있는지다(접었거나 닫혔다).
    static bool IsHiddenIn(const Tab& tab, SlotHandle stack) noexcept;
    // 접거나 닫힌 탭이 stack의 탭 줄에 돌아갈 순번이다.
    usize WellPlace(usize index, SlotHandle stack) const noexcept;
    // 탭 줄 순번 at을 접은 탭과 닫힌 탭까지 센 순번으로 바꾼다.
    usize StackPlace(SlotHandle stack, usize at) const noexcept;
    // 순번 from에 탭이 들거나(insert) 빠질 때 접은 탭과 닫힌 탭의 순번을 맞춘다.
    void ShiftHiddenPlaces(SlotHandle stack, usize from, bool insert) noexcept;
    // 단추와 서랍을 만들고 내용을 서랍으로 옮긴다. 실패하면 그대로다.
    Result<void> EnterSidebar(usize index, DockSidebarSide side, float fraction) noexcept;
    // 단추와 서랍을 없애고 내용을 되찾는다. 탭 줄에는 넣지 않는다.
    void LeaveSidebar(usize index) noexcept;
    // 접은 탭을 묶음의 옛 순번에 넣는다. 묶음에 한 자리를 확보하고 부른다.
    void ReturnToStack(usize index) noexcept;
    // 단추나 서랍으로 접은 탭을 찾는다(없으면 MaxSize).
    usize FindSidebarTab(const Element* part) const noexcept;
    // 창 좌표 아래 사이드바 단추의 탭이다(없으면 MaxSize).
    usize SidebarTabAt(Vec2 windowPoint) const noexcept;
    void OnSidebarButtonPressed(usize index) noexcept;
    void OpenSidebarDrawer(usize index, SidebarOpening opening) noexcept;
    void CloseSidebarDrawer(usize index) noexcept;
    // 닫히는 서랍의 초점을 열기 전 요소로 돌린다.
    void ReturnSidebarFocus(usize index) noexcept;
    void PinSidebarTab(usize index, bool pinned) noexcept;
    // 열린 서랍이 없는 쪽의 고정 서랍을 다시 연다(RebuildChildren이 부른다).
    void SummonPinnedSidebarTabs() noexcept;
    void DismissSidebarDrawersOutside(Span<const SharedPtr<Element>> path) noexcept;
    // 단추와 열린 서랍을 활성 자식 끝에 더한다(RebuildChildren이 부른다).
    void PushSidebarChildren() noexcept;
    // 사이드바 폭이다(접은 탭이 없으면 0).
    float SidebarSpan(DockSidebarSide side) const noexcept;
    Result<void> ArrangeSidebars() noexcept;
    // 줄에서 previous 다음 탭이다(MaxSize면 처음부터, 끝이면 MaxSize).
    usize NextSidebarTab(DockSidebarSide side, usize previous) const noexcept;
    // 자리를 차지하지 않는 가지의 사각형을 비운다.
    void HideSubtree(SlotHandle handle) noexcept;
    // 자리가 사이드바나 보이는 서랍 위인지다(독 배치 조작도, 끌어 놓기도 하지 않는다).
    bool IsOverSidebar(Vec2 windowPoint, Vec2 local) const noexcept;
    static usize SidebarIndex(DockSidebarSide side) noexcept;
    // 영역 좌표 local 아래 보이는 탭 머리의 탭 위치다(없으면 MaxSize).
    usize TabAtHeader(Vec2 local) const noexcept;
    Result<SharedPtr<Element>> MakeTabContextMenu() noexcept;
    // 탭 메뉴의 닫기 묶음이다(닫기, 왼쪽·오른쪽·다른 탭 닫기 — UE DockingTabStackCloseTabs).
    void AddCloseEntries(MenuBuilder& menu, usize index) noexcept;
    // 묶음에서 index의 왼쪽(before)·오른쪽(after) 탭 중 문서·메이저 탭의 닫기를 요청한다. request가
    // 거짓이면 닫을 탭이 있는지만 본다.
    bool CloseNeighbors(usize index, bool before, bool after, bool request) noexcept;
    // 탭 메뉴의 "Dock to Sidebar" 항목이다(접을 수 없는 종류의 탭이면 더하지 않는다).
    void AddDockToSidebarEntry(MenuBuilder& menu) noexcept;
    // 사이드바 단추의 메뉴("Undock from Sidebar"·"Close Tab")다.
    Result<SharedPtr<Element>>
    MakeSidebarContextMenu(const SharedPtr<MenuContext>& context) noexcept;
    void OnTabContextMenuOpenChanged(bool open) noexcept;

    Allocator& allocator_;
    const DockTabMode tabMode_;
    const DockTabLook look_;
    DockTabStyle tabStyle_;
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
    DockTabGroup* group_ = nullptr;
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
    // 사이드바를 뺀 독 내용 자리다(영역 좌표).
    Box2<float> contentBounds_{};
    // 쪽마다(SidebarIndex) 서랍이 받은 초점과 그 전 요소다.
    DrawerFocus sidebarFocus_[2];
    OutsidePressWatcher sidebarPresses_;
    // 배치 복원 중이다 — 고정 서랍을 움직임 없이 편다.
    bool summonInstantly_ = false;
};

} // namespace rocks::ui
