#pragma once

#include <Core/Containers/Array.h>
#include <Core/Delegate.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Memory/UniquePtr.h>
#include <PlatformWindow/Window.h>
#include <ToolElements/Docking/DockManager.h>
#include <ToolElements/Docking/DockTabGroup.h>
#include <UiWindowHost/Window/UiWindowSet.h>
#include <UiWindowHost/Window/UiWindowSetListener.h>

namespace rocks::ui {

// 독 영역의 여러 창 동작이다(Docs/Design/UiToolkit 33.6·33.24절 — UE FTabManager의 떠 있는 탭
// 창). UiWindowSet 확장 지점(UiWindowSetListener) 위에서 탭을 창 밖으로 끌어 새 OS 창으로 띄우고
// (FloatTab), 끄는 동안 다른 창의 독 영역을 찾고(FindArea), 떠 있는 창이 닫히거나 비면 탭을 집으로
// 되돌리고(ReturnTabs), 창 밖 끌기 미리보기 그림(DragImage)을 띄운다. 독(ToolElements)이
// Developer라 Runtime 모듈인 창 호스트에 두지 않는다.
//
// Attach로 붙인 창은 저마다 집(home)이다. 거기서 떠난 창은 같은 집을 갖는다: OS owner가 집 창이고,
// 탭은 같은 집의 영역에만 놓이고, 닫히면 집 영역의 등록으로 돌아간다. 탭 id는 집 안에서만 하나다
// (에셋 편집기 창이 둘이면 "Details" 탭도 둘이다). home을 받는 함수에는 집 창이나 그 집의 떠 있는
// 창을 준다.
//
// 떠 있는 창의 자리·크기·배치는 집이 기억한다(33.25절 — UE의 접힌 영역). 닫은 창의 탭을 다시 부르면
// 그 자리에 창을 되살리고, 집 영역의 SaveLayout·RestoreLayout이 떠 있는 창까지 저장하고 되살린다.
//
// 수명: 집합보다 늦게 만들고 먼저 부순다(소멸자가 listener와 독 영역 콜백을 떼고, 주 창이 아닌 집의
// 떠 있는 창을 뺀다). 집 창이 집합에서 빠지면 그 집의 떠 있는 창이 먼저 빠진다. UI 스레드 전용이다.
//
// 사용 예:
//   auto primary = windows.Add(Move(window), area, title);
//   DockWindowController docks(allocator, windows);
//   if (auto attached = docks.Attach(*primary.Value(), area); !attached) { ... }
//   auto ran = windows.Run();   // 떠 있는 창은 Run 끝에 탭을 닫아 집 등록으로 되돌린다
class ROCKS_TOOLELEMENTS_API DockWindowController final : public UiWindowSetListener {
public:
    // OS 창 공장이다(시험은 가짜 창을 넣는다 — 비우면 platform::Window::Create).
    using WindowMaker =
        Delegate<Result<UniquePtr<platform::Window>>(Allocator&, const platform::WindowDesc&)>;
    // 집에서 떠난 새 창을 알린다(집합에 더한 뒤, 탭을 옮기기 전 — 그 창 Application에 명령을 단다).
    // 실패하면 창을 만들지 않은 것으로 되돌린다.
    using WindowOpened = Delegate<Result<void>(UiWindow&)>;

    DockWindowController(Allocator& allocator, UiWindowSet& windows) noexcept;
    ~DockWindowController() noexcept override;

    DockWindowController(const DockWindowController&) = delete;
    DockWindowController& operator=(const DockWindowController&) = delete;

    void SetWindowMaker(WindowMaker&& maker) noexcept {
        makeWindow_ = Move(maker);
    }

    // window의 독 영역 area를 집으로 맡는다(탭 띄우기·창 사이 끌기 대상, 영역의 탭 묶음). opened는
    // 이 집에서 창이 떠날 때마다 불린다. 오류: 이미 붙은 창 AlreadyExists, listener 등록·할당 실패.
    //
    // 사용 예(에셋 편집기 창 — 떠 있는 창에서도 편집기 단축키가 듣는다):
    //   (void)docks.Attach(*window, content.docks, WindowOpened::CreateLambda(
    //       [this, id](UiWindow& floating) noexcept { return AddCommands(id, floating); }));
    Result<void> Attach(UiWindow& window, const SharedPtr<DockManager>& area,
                        WindowOpened&& opened = {}) noexcept;
    // home 집을 놓는다: 떠 있는 창의 탭을 돌려놓고 그 창들을 집합에서 바로 뺀 뒤 영역을 잊는다.
    // 붙지 않은 창이면 아무 일도 없다. 그린 창을 바로 빼므로 창 갱신 밖에서만 부른다(집 창이
    // 집합에서 빠질 때는 스스로 한다).
    void Detach(UiWindow& home) noexcept;
    // home 집의 떠 있는 창을 모두 닫는다: 탭은 바로 닫힌 채 집 등록으로 돌아가고 빈 창은 다음
    // Step에 빠진다. 기억한 창(닫은 창, 아직 열지 않은 창)도 잊는다. 집 창의 내용을 놓을 때
    // 부르며, 배치는 그 앞에 저장한다.
    void CloseFloatingWindows(UiWindow& home) noexcept;
    // home 집의 떠 있는 창들이다(index는 띄운 순서 — 범위 밖이면 null).
    usize FloatingWindowCount(const UiWindow& home) const noexcept;
    UiWindow* FloatingWindow(const UiWindow& home, usize index) const noexcept;
    // home 집에서 탭 id가 등록된 영역이다(열렸든 닫혔든 — 없으면 null).
    DockManager* FindTabArea(const UiWindow& home, StringView id) const noexcept;

    // home 영역에 등록된 닫힌 탭 id를 새 떠 있는 창에 연다(UE InvokeTab의 새 창 — 배치에 자리가
    // 없는 탭, Docs/Design/UiToolkit 33.19절). size는 독 영역 내용의 논리 크기다(창은 테두리·제목
    // 막대만큼 크다). 창은 집 창 가운데 점이 놓인 모니터 작업 영역 가운데에 뜨고, 넘치면 그 축을
    // 줄인다. 집 창이 OS owner다.
    //
    // 사용 예:
    //   (void)docks.OpenTabInNewWindow(*primary, "EditorPreferences", Vec2(1000, 600));
    //
    // 오류: home이 붙지 않음·모르는 탭 NotFound, 이미 열린 탭 AlreadyExists, 0 이하·유한하지 않은
    // 크기 InvalidArgument, 창 만들기·옮기기 오류(창은 남지 않는다).
    Result<void> OpenTabInNewWindow(UiWindow& home, StringView id, Vec2 size) noexcept;
    // home 집에서 탭 id가 열린 곳의 그 탭을 앞으로 하고 그 창을 앞으로 낸다. 열린 곳이 없으면
    // 거짓이다. 오류: 탭 앞으로 하기 오류.
    Result<bool> RevealTab(UiWindow& home, StringView id) noexcept;
    // 닫혔지만 아직 떠 있는 창에 등록이 남은 탭 id를 그 창에 되살리고 창을 앞으로 낸다(탭 둘을 띄운
    // 창에서 하나만 닫은 뒤). 창까지 닫혔으면 그 창을 있던 자리·크기·배치로 다시 만들고 그 탭을
    // 연다(33.25절). 그런 탭이 아니면 거짓이다. 오류: 탭 열기·창 만들기 오류.
    Result<bool> RestoreFloatingTab(UiWindow& home, StringView id) noexcept;
    // RevealTab 뒤 그 탭을 깜빡인다(UE FTabManager::DrawAttention — 다른 창의 명령이 탭으로 데려갈
    // 때). 결과는 RevealTab과 같다.
    Result<bool> DrawAttention(UiWindow& home, StringView id) noexcept;
    // home 집 어디든 탭 id가 열려 있는지다.
    bool IsTabOpen(const UiWindow& home, StringView id) const noexcept;
    // home 집 어디든 열린 탭 id를 닫는다(창이 비면 다음 Step에 닫힌다). 닫을 것이 없으면 거짓이다.
    // 오류: 독 영역 CloseTab 오류.
    Result<bool> CloseTab(UiWindow& home, StringView id) noexcept;

    void OnStepBegin() noexcept override;
    void OnWindowFrame(UiWindow& window, bool visible) noexcept override;
    bool ShouldCloseWindow(UiWindow& window) noexcept override;
    Result<void> OnWindowClosing(UiWindow& window, bool closeRequested) noexcept override;
    void OnWindowRemoved(UiWindow& window) noexcept override;

private:
    // 떠 있는 창 자리다. centered면 owner 작업 영역 가운데(desktop은 쓰지 않는다), 아니면 독 영역
    // 내용 왼쪽 위가 desktop(물리 픽셀)이다. size는 독 영역 내용 논리 크기다. wholeWindow면
    // desktop과 size가 창 client 전체 기준이다(기록한 창).
    struct TabWindowPlacement {
        Vec2 size{};
        IntVec2 desktop{};
        bool centered = false;
        bool wholeWindow = false;
        bool maximized = false;
    };

    // 기록한 창의 탭 하나다.
    struct RecordedTab {
        String id;
        // 창을 되살릴 때 열려 있을 탭이다(사이드바에 접은 탭 포함).
        bool open = false;
    };

    // 닫았거나 아직 열지 않은 떠 있는 창이다(33.25절). layout은 그 창 영역의 배치 문서다.
    struct WindowRecord {
        explicit WindowRecord(Allocator& allocator) noexcept : tabs(allocator), layout(allocator) {
        }

        TabWindowPlacement placement;
        // 이 기록에 속한 탭이다. 열린 탭이 앞이다.
        Array<RecordedTab> tabs;
        Array<uint8> layout;
    };

    // 창 하나다. 집의 항목이 그 집의 탭 묶음이다(떠 있는 창의 영역도 집 항목을 단다).
    struct Entry final : DockTabGroup {
        explicit Entry(DockWindowController& controller) noexcept
            : owner(controller), records(controller.allocator_), staged(controller.allocator_) {
        }

        bool IsHome() const noexcept {
            return home == this;
        }

        Result<void> InvokeTab(StringView id) noexcept override;
        Result<bool> ShowTab(StringView id) noexcept override;
        bool IsTabOpen(StringView id) const noexcept override;
        bool IsTabActive(StringView id) const noexcept override;
        Result<bool> CloseTab(StringView id) noexcept override;
        bool FlashTab(StringView id) noexcept override;
        DockManager* FindTabArea(StringView id) noexcept override;
        Result<void> WriteFloatingWindows(const DockManager& saved,
                                          JsonWriter& writer) noexcept override;
        Result<void> BeginRestore(DockManager& restoring, JsonValue floating) noexcept override;
        void EndRestore(DockManager& restoring, bool restored) noexcept override;

        DockWindowController& owner;
        UiWindow* window = nullptr;
        // 떠나온 집이다(집이면 자신). 집 항목은 떠난 창의 항목보다 오래 산다.
        Entry* home = nullptr;
        WindowOpened opened;
        SharedPtr<DockManager> area;
        // 창 밖 끌기 미리보기다(처음 창 밖으로 나온 제스처마다 한 번 그린다).
        UniquePtr<platform::DragImage> dragImage;
        uint64 previewGesture = 0;
        IntVec2 previewPosition{};
        // 집만 쓴다: 기록한 창들(새 기록이 앞)과, 배치를 되살리는 동안 문서에서 읽어 둔 창들이다.
        Array<UniquePtr<WindowRecord>> records;
        Array<UniquePtr<WindowRecord>> staged;
    };

    Entry* Find(const UiWindow& window) const noexcept;
    Entry* FindHome(const UiWindow& window) const noexcept;
    // home 집에서 탭 id가 열린(open) 또는 등록된 항목이다(없으면 null).
    Entry* FindTab(const Entry* home, StringView id, bool open) const noexcept;
    Result<void> AttachEntry(UiWindow& window, const SharedPtr<DockManager>& area, Entry* home,
                             WindowOpened&& opened) noexcept;
    void RemoveEntry(usize index) noexcept;
    void DetachHome(Entry& home) noexcept;
    // 창을 앞으로 낸다(창을 숨기는 집합이면 하지 않는다).
    void ShowWindow(Entry& entry) noexcept;
    Result<UniquePtr<platform::Window>> MakeWindow(const platform::WindowDesc& desc) noexcept;
    SharedPtr<DockManager> FindArea(Entry& source, Vec2 point, Vec2& clientPoint) noexcept;
    Result<void> FloatTab(Entry& source, StringView id) noexcept;
    // 빈 독 영역을 단 떠 있는 창을 source의 집에 연다. id는 창 제목이 될 탭이다(source 영역에
    // 등록됨). 실패하면 창은 남지 않는다.
    Result<Entry*> OpenAreaWindow(Entry& source, StringView id,
                                  const TabWindowPlacement& placement) noexcept;
    // source 영역의 탭 id를 같은 집의 새 떠 있는 창으로 옮긴다(FloatTab·OpenTabInNewWindow 공통 —
    // 열린 탭은 열린 채, 닫힌 탭은 새 창에서 연다).
    Result<void> OpenTabWindow(Entry& source, StringView id,
                               const TabWindowPlacement& placement) noexcept;
    Result<void> UpdateDragImage(Entry& entry) noexcept;
    // 떠 있는 창의 등록을 집 영역으로 옮긴다(집이면 아무 일도 없다).
    Result<void> ReturnTabs(Entry& entry) noexcept;
    // 떠 있는 창의 탭을 모두 닫고 집으로 돌려놓는다(실패는 Error 로그).
    void CloseTabsOf(Entry& entry) noexcept;
    void ResetDragImage(Entry& entry) noexcept;

    // 떠 있는 창의 기록이다(33.25절, DockWindowRecords.cpp).
    // 떠 있는 창의 지금 모습이다.
    Result<UniquePtr<WindowRecord>> MakeRecord(const Entry& entry) const noexcept;
    // 떠 있는 창을 집의 기록에 더한다. 등록한 탭이 없는 창이면 아무 일도 없다.
    Result<void> RecordWindow(Entry& entry) noexcept;
    // 닫힌 탭 id가 든 기록이다(없으면 MaxSize). 집 영역에 자리가 있는 탭은 기록의 탭이 아니다.
    usize FindRecord(const Entry& home, StringView id) const noexcept;
    static bool IsAwayFromHome(const Entry& home, StringView id) noexcept;
    // 기록한 창을 다시 만든다. id가 있으면 그 탭을 열고 창을 앞으로 낸다. 실패하면 기록이 닫은
    // 창으로 남는다.
    Result<void> OpenRecord(Entry& home, usize index, StringView id) noexcept;
    // 열린 탭이 있는 기록을 모두 연다.
    void OpenRestoredWindows(Entry& home) noexcept;
    Result<void> WriteRecord(JsonWriter& writer, const WindowRecord& record) const noexcept;
    Result<UniquePtr<WindowRecord>> ReadRecord(JsonValue value) const noexcept;

    Allocator& allocator_;
    UiWindowSet& windows_;
    WindowMaker makeWindow_;
    // 주소가 바뀌지 않게 UniquePtr로 둔다(독 영역 콜백이 Entry를 잡는다).
    Array<UniquePtr<Entry>> entries_;
    bool listening_ = false;
};

} // namespace rocks::ui
