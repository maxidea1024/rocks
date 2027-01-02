#pragma once

#include <Core/Containers/Array.h>
#include <Core/Math/IntVector.h>
#include <Core/Math/Matrix4.h>
#include <Core/Math/Rotator.h>
#include <Core/Math/Vector3.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Optional.h>
#include <Core/Result.h>

namespace rocks::render {

struct ViewDesc;

} // namespace rocks::render

namespace rocks::ui {

class Element;

} // namespace rocks::ui

namespace rocks::editor {

// 조종을 놓을 때 플레이어가 보던 자리다.
struct TryoutViewPoint {
    Vec3d location{};
    Rotator<double> rotation{};
};

// 조종을 놓은 편집 화면이 게임 World를 보는 시점이다.
struct TryoutEjectedView {
    // 장면을 보이는 요소다. 이 요소가 든 창의 배치 뒤에 월드 위젯을 그린다.
    const ui::Element* element = nullptr;
    // 월드 점(행 벡터)을 clip 자리로 옮긴다. 깊이는 담지 않아도 된다.
    Mat4d viewProjection = Mat4d::Identity();
    Vec3d location{};
    // 물리 픽셀 크기다.
    IntVec2 size{};
};

// Tryout 게임 화면을 보일 수 있는 자리다(Docs/Design/RocksStrata 53.2절 STD380 — UE
// IAssetViewport::StartPlayInEditorSession·EndPlayInEditorSession). 레벨 viewport 패널이 구현하고
// TryoutViewports에 등록한다. 편집 화면은 숨기기만 하고 버리지 않는다. 셸 UI 스레드에서 부른다.
class TryoutViewportSlot {
public:
    // 편집 화면 자리에 view를 보인다. 조종을 놓은 화면이었으면 편집 카메라를 되돌리고 게임 화면으로
    // 바꾼다(다시 잡기 — 54.5절). toolBarHint는 자리의 툴바에 둘 마우스 안내다(null이면 없음 —
    // 툴바가 없는 자리는 무시한다, 보이기는 안내가 스스로 정한다). 실패하면 편집 화면이 그대로다.
    // 오류: 요소를 붙이지 못함.
    virtual Result<void> ShowTryoutView(const SharedPtr<ui::Element>& view,
                                        const SharedPtr<ui::Element>& toolBarHint) noexcept = 0;

    // 보이던 view를 떼고 편집 화면으로 돌아간다(조종을 놓은 화면이면 편집 World와 편집 카메라로).
    // ShowTryoutView가 성공한 뒤에만 한 번 부른다.
    virtual void HideTryoutView() noexcept = 0;

    // 조종을 놓을 수 있는 자리인지다(54.5절 — 새 게임 창에는 편집 화면이 없다).
    virtual bool CanEjectTryoutView() const noexcept {
        return false;
    }

    // 조종을 놓는다: 보이던 view를 떼고 편집 화면에 게임 World를 point에서 보인다(없으면 편집
    // 카메라 자리 그대로다). 게임 화면을 보이는 동안에만, CanEjectTryoutView가 참일 때 부른다.
    virtual void EjectTryoutView(const Optional<TryoutViewPoint>&) noexcept {
    }

    // 편집 화면의 카메라가 지금 보는 자리다(직교 보기면 회전은 0이다). 조종을 놓은 동안, 그리고
    // Simulate가 화면을 놓기 전에 부른다.
    virtual TryoutViewPoint EjectedViewPoint() const noexcept {
        return {};
    }

    // 조종을 놓은 편집 화면의 시점이다. 놓은 동안 그 창을 그릴 때마다 부른다. 아직 크기가 없는 등
    // 시점을 만들 수 없으면 비운다. 비어 있는 동안 게임의 월드 위젯 그림은 바뀌지 않는다.
    virtual Optional<TryoutEjectedView> EjectedView() const noexcept {
        return {};
    }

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
//   (void)viewports.Eject(point);         // 조종 놓기(F8)
//   viewports.Possess();                  // 다시 잡기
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

    // 조종을 놓을 수 있는지다(화면을 보이는 자리가 받고, 아직 놓지 않았음).
    bool CanEject() const noexcept {
        return shownIn_ != nullptr && !ejected_ && shownIn_->CanEjectTryoutView();
    }

    // 조종을 놓는다(54.5절). 화면은 맡아 두고 자리는 편집 화면으로 게임 World를 보인다. 자리가
    // 바뀌면 새 자리도 놓은 화면이다. 오류: CanEject가 거짓이면 NotReady.
    Result<void> Eject(const Optional<TryoutViewPoint>& point) noexcept;

    // 다시 잡는다: 맡아 둔 화면을 그 자리에 다시 보인다. 붙이지 못하면(원인 Warning) 편집 화면으로
    // 남고 다음 SetCurrent가 다시 해 본다. 놓지 않았으면 무동작이다.
    void Possess() noexcept;

    // 조종을 놓은 상태인지다.
    bool IsEjected() const noexcept {
        return ejected_;
    }

    // 조종을 놓은 화면이 지금 보는 자리다. 화면을 보이던 자리가 닫혔고 이을 자리가 없으면 그 자리가
    // 마지막에 보던 곳이다(54.5절 8). 놓지 않았으면 비어 있다.
    Optional<TryoutViewPoint> EjectedViewPoint() const noexcept;

    // 조종을 놓은 화면의 시점이다(TryoutViewportSlot::EjectedView). 놓지 않았거나 보이는 자리가
    // 없으면 비어 있다.
    Optional<TryoutEjectedView> EjectedView() const noexcept;

    // 처음부터 놓은 화면으로 시작하면 보게 될 자리다(54.6절 Simulate — 지금 자리의 편집 카메라).
    // 자리가 없으면 비어 있다.
    Optional<TryoutViewPoint> StartingViewPoint() const noexcept;

    // 화면을 보이는 자리의 표시 값을 view에 넣는다(AdjustTryoutView). 보이지 않으면 무동작이다.
    void AdjustView(render::ViewDesc& view) const noexcept;

    // 화면이 지금 어느 자리에 보이는지다(조종을 놓은 화면 포함).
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
    Optional<TryoutViewPoint> ejectPoint_;
    // 놓은 화면의 자리가 닫힐 때 보던 곳이다.
    Optional<TryoutViewPoint> lastEjectedView_;
    bool ejected_ = false;
};

} // namespace rocks::editor
