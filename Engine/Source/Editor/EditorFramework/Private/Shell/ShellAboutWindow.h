#pragma once

#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <UiCore/ModalWindowService.h>

namespace rocks::ui {
class Element;
class TextShaper;
} // namespace rocks::ui

namespace rocks::editor {

// Help › About Rocks Strata가 여는 정보 창이다(Docs/Design/RocksStrata 25.5절 — UE SAboutScreen).
// 로고 그림 아래에 제품 이름, 엔진 버전, 플랫폼과 Close 단추를 둔다. 버전과 플랫폼은 읽기 전용
// 글상자라 골라서 복사할 수 있다. 주 창의 모달 창이고 창 닫기 단추로도 닫는다.
//
// 사용 예:
//   ShellAboutWindow about(allocator, shaper);
//   about.AttachWindow(content.root);
//   (void)about.Open();
//   about.DetachWindow();
//
// UI 스레드 전용이다.
class ShellAboutWindow {
public:
    ShellAboutWindow(Allocator& allocator, SharedPtr<ui::TextShaper> shaper) noexcept;
    ~ShellAboutWindow();

    ShellAboutWindow(const ShellAboutWindow&) = delete;
    ShellAboutWindow& operator=(const ShellAboutWindow&) = delete;

    // 창을 띄울 주 창의 요소다.
    void AttachWindow(const SharedPtr<ui::Element>& anchor) noexcept;
    // 열린 창을 닫고 주 창을 놓는다.
    void DetachWindow() noexcept;

    // 창을 연다. 이미 열려 있으면 그대로 성공이다. 오류: 주 창이 없음(NotReady), 할당과 창 오류.
    Result<void> Open() noexcept;
    void Close() noexcept;

    bool IsOpen() const noexcept {
        return window_ != 0;
    }

    // 열린 모달 창의 번호다(닫혔으면 0 — self-test).
    ui::ModalWindowId ModalId() const noexcept {
        return window_;
    }

private:
    Result<SharedPtr<ui::Element>> Build() noexcept;
    Result<SharedPtr<ui::Element>> BuildDetails() noexcept;

    Allocator& allocator_;
    SharedPtr<ui::TextShaper> shaper_;
    SharedPtr<ui::Element> anchor_;
    ui::ModalWindowId window_ = 0;
};

} // namespace rocks::editor
