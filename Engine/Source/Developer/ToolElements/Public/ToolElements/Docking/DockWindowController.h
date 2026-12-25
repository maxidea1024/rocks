#pragma once

#include <Core/Containers/Array.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Memory/UniquePtr.h>
#include <PlatformWindow/Window.h>
#include <ToolElements/Docking/DockManager.h>
#include <UiWindowHost/Window/UiWindowSet.h>
#include <UiWindowHost/Window/UiWindowSetListener.h>

namespace rocks::ui {

// 독 영역의 여러 창 동작이다(Docs/Design/UiToolkit 33.6절 — UE FTabManager의 떠 있는 탭 창).
// UiWindowSet 확장 지점(UiWindowSetListener) 위에서 탭을 창 밖으로 끌어 새 OS 창으로 띄우고
// (FloatTab), 끄는 동안 다른 창의 독 영역을 찾고(FindArea), 떠 있는 창이 닫히거나 비면 탭을 주
// 창으로 되돌리고(ReturnTabs), 창 밖 끌기 미리보기 그림(DragImage)을 띄운다. 독(ToolElements)이
// Developer라 Runtime 모듈인 창 호스트에 두지 않는다.
//
// 수명: 집합보다 늦게 만들고 먼저 부순다(소멸자가 listener와 독 영역 콜백을 뗀다).
//
// 사용 예:
//   auto primary = windows.Add(Move(window), area, title);
//   DockWindowController docks(allocator, windows);
//   if (auto attached = docks.Attach(*primary.Value(), area); !attached) { ... }
//   auto ran = windows.Run();   // 떠 있는 창은 Run 끝에 탭을 닫아 주 창 등록으로 되돌린다
class ROCKS_TOOLELEMENTS_API DockWindowController final : public UiWindowSetListener {
public:
    DockWindowController(Allocator& allocator, UiWindowSet& windows) noexcept;
    ~DockWindowController() noexcept override;

    DockWindowController(const DockWindowController&) = delete;
    DockWindowController& operator=(const DockWindowController&) = delete;

    // window의 독 영역 area를 맡는다(탭 띄우기·창 사이 끌기 대상). 떠 있는 창의 탭은 집합의 주 창
    // 영역으로 되돌린다(주 창도 Attach해야 한다). 오류: listener 등록·할당 실패 OutOfMemory.
    Result<void> Attach(UiWindow& window, const SharedPtr<DockManager>& area) noexcept;

    // owner 창 영역에 등록된 닫힌 탭 id를 새 떠 있는 창에 연다(UE InvokeTab의 새 창 — 배치에 자리가
    // 없는 탭, Docs/Design/UiToolkit 33.19절). size는 독 영역 내용의 논리 크기다(창은 테두리·제목
    // 막대만큼 크다). 창은 owner 가운데 점이 놓인 모니터 작업 영역 가운데에 뜨고, 넘치면 그 축을
    // 줄인다. 집합 주 창이 OS owner다.
    //
    // 사용 예:
    //   (void)docks.OpenTabInNewWindow(*primary, "EditorPreferences", Vec2(1000, 600));
    //
    // 오류: owner가 붙지 않음·모르는 탭 NotFound, 이미 열린 탭 AlreadyExists, 0 이하·유한하지 않은
    // 크기 InvalidArgument, 창 만들기·옮기기 오류(창은 남지 않는다).
    Result<void> OpenTabInNewWindow(UiWindow& owner, StringView id, Vec2 size) noexcept;
    // 붙은 영역 중 탭 id가 열린 곳에서 그 탭을 앞으로 하고 그 창을 앞으로 낸다. 열린 곳이 없으면
    // 거짓이다. 오류: 탭 앞으로 하기 오류.
    Result<bool> RevealTab(StringView id) noexcept;
    // RevealTab 뒤 그 탭을 깜빡인다(UE FTabManager::DrawAttention — 다른 창의 명령이 탭으로 데려갈
    // 때). 결과는 RevealTab과 같다.
    Result<bool> DrawAttention(StringView id) noexcept;
    // 붙은 영역 어디든 탭 id가 열려 있는지다.
    bool IsTabOpen(StringView id) const noexcept;
    // 붙은 영역 어디든 열린 탭 id를 닫는다(창이 비면 다음 Step에 닫힌다). 닫을 것이 없으면
    // 거짓이다. 오류: 독 영역 CloseTab 오류.
    Result<bool> CloseTab(StringView id) noexcept;

    void OnWindowFrame(UiWindow& window, bool visible) noexcept override;
    bool ShouldCloseWindow(UiWindow& window) noexcept override;
    Result<void> OnWindowClosing(UiWindow& window, bool closeRequested) noexcept override;
    void OnWindowRemoved(UiWindow& window) noexcept override;

private:
    struct Entry {
        UiWindow* window = nullptr;
        SharedPtr<DockManager> area;
        // 창 밖 끌기 미리보기다(처음 창 밖으로 나온 제스처마다 한 번 그린다).
        UniquePtr<platform::DragImage> dragImage;
        uint64 previewGesture = 0;
        IntVec2 previewPosition{};
    };

    Entry* Find(UiWindow& window) noexcept;
    SharedPtr<DockManager> FindArea(Entry& source, Vec2 point, Vec2& clientPoint) noexcept;
    Result<void> FloatTab(Entry& source, StringView id) noexcept;
    // 떠 있는 창 자리다. centered면 owner 작업 영역 가운데(desktop은 쓰지 않는다), 아니면 독 영역
    // 내용 왼쪽 위가 desktop(물리 픽셀)이다. size는 독 영역 내용 논리 크기다.
    struct TabWindowPlacement {
        Vec2 size{};
        IntVec2 desktop{};
        bool centered = false;
    };
    // source 영역의 탭 id를 새 떠 있는 창으로 옮긴다(FloatTab·OpenTabInNewWindow 공통 — 열린 탭은
    // 열린 채, 닫힌 탭은 새 창에서 연다).
    Result<void> OpenTabWindow(Entry& source, StringView id,
                               const TabWindowPlacement& placement) noexcept;
    Result<void> UpdateDragImage(Entry& entry) noexcept;
    Result<void> ReturnTabs(Entry& entry) noexcept;
    void ResetDragImage(Entry& entry) noexcept;

    Allocator& allocator_;
    UiWindowSet& windows_;
    // 주소가 바뀌지 않게 UniquePtr로 둔다(독 영역 콜백이 Entry를 잡는다).
    Array<UniquePtr<Entry>> entries_;
    bool listening_ = false;
};

} // namespace rocks::ui
