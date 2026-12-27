#pragma once

#include <Core/Containers/Array.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>

namespace rocks::render {

struct ViewDesc;

} // namespace rocks::render

namespace rocks::ui {

class Element;

} // namespace rocks::ui

namespace rocks::editor {

// Tryout 게임 화면을 보일 수 있는 자리다(Docs/Design/RocksStrata 53.2절 STD380 — UE
// IAssetViewport::StartPlayInEditorSession·EndPlayInEditorSession). 레벨 viewport 패널이 구현하고
// TryoutViewports에 등록한다. 편집 화면은 숨기기만 하고 버리지 않는다. 셸 UI 스레드에서 부른다.
class TryoutViewportSlot {
public:
    // 편집 화면 자리에 view를 보인다. toolBarHint는 자리의 툴바에 둘 마우스 안내다(null이면 없음 —
    // 툴바가 없는 자리는 무시한다, 보이기는 안내가 스스로 정한다). 실패하면 편집 화면이 그대로다.
    // 오류: 요소를 붙이지 못함.
    virtual Result<void> ShowTryoutView(const SharedPtr<ui::Element>& view,
                                        const SharedPtr<ui::Element>& toolBarHint) noexcept = 0;

    // 보이던 view를 떼고 편집 화면으로 돌아간다. ShowTryoutView가 성공한 뒤에만 한 번 부른다.
    virtual void HideTryoutView() noexcept = 0;

    // 보이는 동안 프레임마다 다 채운 게임 view를 자리의 표시 값(보기 모드, 표시 항목)으로 고친다.
    // 카메라, 크기, 출력은 바꾸지 않는다. 기본은 그대로 둔다.
    virtual void AdjustTryoutView(render::ViewDesc&) noexcept {
    }

protected:
    ~TryoutViewportSlot() = default;
};

// 게임 화면 자리의 등록부다(53.3절). 셸은 레벨 viewport를 모르므로 여기에 요소를 맡기고, 등록부가
// 지금 자리에 보인다. 자리가 없으면 맡아 두었다가 자리가 생길 때 보인다.
//
// 사용 예:
//   (void)viewports.Add(*panel);          // 레벨 viewport 패널이 열릴 때
//   viewports.SetCurrent(*panel);         // 그 패널이 누름을 받을 때
//   viewports.Show(gameView);             // Tryout 시작
//   viewports.Hide();                     // Tryout 끝
//   viewports.Remove(*panel);             // 패널이 닫힐 때(소멸자 첫머리)
//
// 수명: 자리는 Remove할 때까지 산다. 등록부는 모든 자리와 셸 Tryout보다 오래 산다. 셸 UI 스레드
// 전용이다.
class ROCKS_EDITORFRAMEWORK_API TryoutViewports final {
public:
    explicit TryoutViewports(Allocator& allocator) noexcept;
    // 남은 자리가 있으면 그 수를 Error로 남긴다.
    ~TryoutViewports() noexcept;

    TryoutViewports(const TryoutViewports&) = delete;
    TryoutViewports& operator=(const TryoutViewports&) = delete;

    // slot을 등록한다. 첫 자리는 지금 자리가 된다. 맡아 둔 화면이 어디에도 보이지 않으면 여기에
    // 보인다. 오류: 같은 자리 AlreadyExists, 할당 실패 OutOfMemory.
    Result<void> Add(TryoutViewportSlot& slot) noexcept;

    // slot을 뺀다(모르는 자리는 무동작). 화면을 보이던 자리면 먼저 떼고 남은 지금 자리로 옮긴다.
    void Remove(TryoutViewportSlot& slot) noexcept;

    // 다음 Tryout이 쓸 자리를 정한다(모르는 자리는 무동작). 이미 보이는 화면은 옮기지 않는다.
    // 어디에도 보이지 못한 화면은 여기에 보인다.
    void SetCurrent(TryoutViewportSlot& slot) noexcept;

    // 지금 자리에 view를 보인다. 앞 화면이 있으면 먼저 뗀다. 자리가 없거나 붙이지 못하면(원인
    // Warning) 맡아 두기만 한다. view가 비면 Hide와 같다. toolBarHint는 ShowTryoutView의 것이다.
    void Show(SharedPtr<ui::Element> view, SharedPtr<ui::Element> toolBarHint = {}) noexcept;

    // 화면을 떼고 놓는다(없으면 무동작).
    void Hide() noexcept;

    // 화면을 보이는 자리의 표시 값을 view에 넣는다(AdjustTryoutView). 보이지 않으면 무동작이다.
    void AdjustView(render::ViewDesc& view) const noexcept;

    // 화면이 지금 어느 자리에 보이는지다.
    bool IsShown() const noexcept {
        return shownIn_ != nullptr;
    }

    // slot이 화면을 보이고 있는지다.
    bool IsShownIn(const TryoutViewportSlot& slot) const noexcept {
        return shownIn_ == &slot;
    }

    usize Count() const noexcept {
        return slots_.Size();
    }

private:
    // 맡은 화면을 지금 자리에 보인다(이미 보이거나 자리·화면이 없으면 무동작).
    void Place() noexcept;

    // 등록 순서다.
    Array<TryoutViewportSlot*> slots_;
    // 지금 자리다(자리가 없으면 null).
    TryoutViewportSlot* current_ = nullptr;
    TryoutViewportSlot* shownIn_ = nullptr;
    SharedPtr<ui::Element> view_;
    SharedPtr<ui::Element> toolBarHint_;
};

} // namespace rocks::editor
