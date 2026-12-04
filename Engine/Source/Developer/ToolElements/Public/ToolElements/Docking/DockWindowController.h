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
//   auto ran = windows.Run();   // 떠 있는 창은 Run 끝에 탭을 주 창으로 되돌린다
class ROCKS_TOOLELEMENTS_API DockWindowController final : public UiWindowSetListener {
public:
    DockWindowController(Allocator& allocator, UiWindowSet& windows) noexcept;
    ~DockWindowController() noexcept override;

    DockWindowController(const DockWindowController&) = delete;
    DockWindowController& operator=(const DockWindowController&) = delete;

    // window의 독 영역 area를 맡는다(탭 띄우기·창 사이 끌기 대상). 떠 있는 창의 탭은 집합의 주 창
    // 영역으로 되돌린다(주 창도 Attach해야 한다). 오류: listener 등록·할당 실패 OutOfMemory.
    Result<void> Attach(UiWindow& window, const SharedPtr<DockManager>& area) noexcept;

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
