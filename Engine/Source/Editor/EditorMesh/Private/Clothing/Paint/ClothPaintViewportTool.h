#pragma once

#include "ClothBrushStep.h"
#include "ClothPaintDraw.h"
#include "ClothPainter.h"
#include "ClothValueTool.h"

#include <Core/Containers/Array.h>
#include <Core/Delegate.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Optional.h>
#include <Core/Result.h>

namespace rocks::config {

class ConfigContext;

} // namespace rocks::config

namespace rocks::ui {

class BindingManager;
class CommandList;
class CommandSet;

} // namespace rocks::ui

namespace rocks::editor {

class ClothingTab;
class ClothPaintPanel;
class EditorPreviewViewport;

// 미리보기 viewport의 천 칠하기 도구다(Docs/Design/MeshEditor 14.7·14.8절 — UE
// FClothPaintingModeTool). 칠하기가 켜진 동안 값 색 메시와 브러시를 그리고, 그동안 viewport를 계속
// 다시 그린다(UE도 칠하는 동안 실시간이다). 원근 view에서 천을 맞힌 왼쪽 누름이 획이고, 천을
// 빗나간 누름과 Alt 누름은 카메라의 것이다. 스킨 메시 창이 하나 갖고, viewport의 도구인
// SkeletalMeshViewTool이 품는다(17.5절 1). 소유 스레드 전용이다.
//
// 사용 예(스킨 메시 창):
//   paintTool_->Start({.clothing = clothing_.Get(), .viewport = preview_->Viewport(),
//                      .settings = editor.preview.settings, .isActive = ...,
//                      .commandSet = args.commandSet, .bindings = editor.bindings});
//   viewTool->Start({..., .paint = paintTool_.Get()});
//   ...Clothing 탭과 viewport를 놓기 전에...
//   paintTool_->Release();   // 품은 도구보다 먼저. 객체는 그 도구를 놓은 뒤에 부순다
class ClothPaintViewportTool final : public ClothValueTool {
public:
    // clothing과 viewport, settings는 Release까지 산다. settings가 null이면 기본값으로 그린다.
    struct StartArgs {
        ClothingTab* clothing = nullptr;
        EditorPreviewViewport* viewport = nullptr;
        const config::ConfigContext* settings = nullptr;
        // 칠하기가 켜져 있는가다(MeshEditorWindow::IsClothPaintActive).
        Delegate<bool()> isActive{};
        // 단축키의 정의와 지금 키다(DefineClothPaintCommands). 둘 가운데 하나라도 없으면 단축키가
        // 없다. bindings는 Release까지 산다.
        SharedPtr<ui::CommandSet> commandSet{};
        const ui::BindingManager* bindings = nullptr;
    };

    explicit ClothPaintViewportTool(Allocator& allocator) noexcept;
    ~ClothPaintViewportTool() noexcept override;

    // 천 상태를 듣기 시작한다. 오류: 재료가 모자람 InvalidArgument, 두 번 AlreadyExists, 단축키
    // 잇기의 할당 실패.
    Result<void> Start(StartArgs&& args) noexcept;
    // 천 상태를 놓는다(여러 번 불러도 된다). 진행 중인 획은 쓰지 않고 버린다.
    // 천 상태가 부서지기 전에 부른다.
    void Release() noexcept;

    // 미리보기가 메시 LOD에서 숨길 섹션을 out 뒤에 더한다(14.7절 7): 값 색 메시를 그리는 동안 고른
    // 천에 묶인 섹션이다(H를 누르는 동안은 없다). 오류는 메시 읽기·할당의 오류다.
    Result<void> AppendHiddenSections(uint32 meshLod, Array<uint32>& out) noexcept;

    // 미리보기가 천을 멈출지다(15.5절 3): 칠하기를 켠 동안 참이다(고른 마스크가 없어도). H를
    // 누르는 동안은 거짓이다.
    bool StopsCloth() const noexcept;

    // 칠하는 천이다(시험·self-test).
    const ClothPainter& Painter() const noexcept {
        return painter_;
    }

    // --- ClothValueTool ---
    Optional<float> HoverValue() const noexcept override {
        return hoverValue_;
    }

    // --- EditorPreviewViewportTool ---
    Result<void> DrawElements(const render::ViewDesc& view,
                              SceneViewElements& out) noexcept override;
    // 칠하는 동안에는 클릭이 섹션을 고르지 않는다.
    bool BlocksPicking() const noexcept override;
    bool OnKeyEvent(const ui::KeyEvent& key) noexcept override;

    // --- EditorViewportInteraction ---
    bool OnPress(const EditorViewportPointer& pointer) noexcept override;
    void OnDrag(const EditorViewportPointer& pointer) noexcept override;
    void OnRelease(const EditorViewportPointer& pointer) noexcept override;
    void OnPressLost() noexcept override;
    void OnOtherButtonDown(EditorViewportButton button) noexcept override;
    void OnHover(const Optional<EditorViewportPointer>& pointer) noexcept override;
    void OnViewFocusLost() noexcept override;

private:
    // 칠하기가 켜져 있으면 천 상태를 잡고 고른 마스크에 맞춘다. 칠할 것이 없으면 거짓이다.
    bool Prepare() noexcept;
    ClothPaintSettings Settings() const noexcept;
    // 지금 카메라로 본 포인터의 자리다. 포인터 자리를 모르면 빈 값이다(획 중에는
    // viewport 밖일 수도 있다 — IsPointerInside).
    Optional<ClothPaintPointer> PointerRay() const noexcept;
    ClothPaintStrokeView StrokeView() const noexcept;
    bool IsPointerInside() const noexcept;
    // 프레임 시각이다(초 — 화면에 붙지 않았으면 0).
    double Now() const noexcept;
    // 진행 중인 획을 문서에 쓰고 끝낸다. 획이 없으면 아무 일도 없다.
    void FinishStroke() noexcept;
    // 누름이 viewport 밖에서 끝났으면 포인터를 지운다. 누르는 동안 나간 것은 view가 따로 알리지
    // 않으므로, 지우지 않으면 브러시가 가장자리에 남는다.
    void ForgetOutsidePointer() noexcept;
    void OnActiveChanged() noexcept;

    Result<void> MapCommands() noexcept;
    bool CanApplyGradient() noexcept;
    void ApplyGradient() noexcept;
    // 설정을 고치는 칸이다(칠하기를 켠 적이 없으면 null).
    ClothPaintPanel* Panel() const noexcept;

    Allocator& allocator_;
    StartArgs args_{};
    // 명령 목록은 args_의 정의와 지금 키를 참조로 쥔다.
    SharedPtr<ui::CommandList> commands_;
    ClothPainter painter_;
    // 맡은 천 상태다(탭 내용을 다시 지으면 달라진다).
    const ClothingState* state_ = nullptr;
    Optional<EditorViewportPointer> pointer_{};
    Optional<float> hoverValue_{};
    double strokeStart_ = 0.0;
    // H를 누르고 있다: 값 색 메시와 브러시를 감추고 칠하지 않는다. 그동안 천이 움직인다.
    bool hidden_ = false;
    Array<uint32> found_;
};

} // namespace rocks::editor
