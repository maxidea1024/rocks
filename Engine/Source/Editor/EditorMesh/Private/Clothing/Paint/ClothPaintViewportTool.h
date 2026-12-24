#pragma once

#include "ClothPainter.h"

#include <Core/Containers/Array.h>
#include <Core/Delegate.h>
#include <Core/Memory/Allocator.h>
#include <Core/Optional.h>
#include <Core/Result.h>
#include <EditorViewport/EditorPreviewViewportTool.h>

namespace rocks::config {

class ConfigContext;

} // namespace rocks::config

namespace rocks::editor {

class ClothingTab;
class EditorPreviewViewport;

// 미리보기 viewport의 천 칠하기 도구다(Docs/Design/MeshEditor 14.7절 — UE FClothPaintingModeTool).
// 칠하기가 켜진 동안 값 색 메시와 브러시를 그리고, 그동안 viewport를 계속 다시 그린다(UE도 칠하는
// 동안 실시간이다). 스킨 메시 창이 하나 갖는다. 소유 스레드 전용이다.
//
// 사용 예(스킨 메시 창):
//   paintTool_->Start({.clothing = clothing_.Get(), .viewport = preview_->Viewport(),
//                      .settings = editor.preview.settings, .isActive = ...});
//   ...Clothing 탭과 viewport를 놓기 전에...
//   paintTool_->Release();
class ClothPaintViewportTool final : public EditorPreviewViewportTool {
public:
    // clothing과 viewport, settings는 Release까지 산다. settings가 null이면 기본값으로 그린다.
    struct StartArgs {
        ClothingTab* clothing = nullptr;
        EditorPreviewViewport* viewport = nullptr;
        const config::ConfigContext* settings = nullptr;
        // 칠하기가 켜져 있는가다(MeshEditorWindow::IsClothPaintActive).
        Delegate<bool()> isActive{};
    };

    explicit ClothPaintViewportTool(Allocator& allocator) noexcept;
    ~ClothPaintViewportTool() noexcept override;

    // viewport의 도구가 된다. 오류: 재료가 모자람 InvalidArgument, 두 번 AlreadyExists.
    Result<void> Start(StartArgs&& args) noexcept;
    // viewport에서 빠지고 천 상태를 놓는다(여러 번 불러도 된다). 천 상태가 부서지기 전에 부른다.
    void Release() noexcept;

    // 미리보기가 메시 LOD에서 숨길 섹션을 out 뒤에 더한다(14.7절 7): 값 색 메시를 그리는 동안 고른
    // 천에 묶인 섹션이다. 오류는 메시 읽기·할당의 오류다.
    Result<void> AppendHiddenSections(uint32 meshLod, Array<uint32>& out) noexcept;

    // 칠하는 천이다(시험·self-test).
    const ClothPainter& Painter() const noexcept {
        return painter_;
    }

    // --- EditorPreviewViewportTool ---
    Result<void> DrawElements(const render::ViewDesc& view,
                              SceneViewElements& out) noexcept override;
    bool OnKey(const ui::KeyEvent& key) noexcept override;

    // --- EditorViewportInteraction ---
    bool OnLeftDown(const EditorViewportPointer& pointer) noexcept override;
    void OnLeftDrag(const EditorViewportPointer& pointer) noexcept override;
    void OnLeftUp(const EditorViewportPointer& pointer) noexcept override;
    void OnLeftLost() noexcept override;
    void OnHover(const Optional<EditorViewportPointer>& pointer) noexcept override;
    void OnViewFocusLost() noexcept override;

private:
    // 칠하기가 켜져 있으면 천 상태를 잡고 고른 마스크에 맞춘다. 칠할 것이 없으면 거짓이다.
    bool Prepare() noexcept;
    ClothPaintSettings Settings() const noexcept;
    // 지금 카메라로 본 포인터의 자리다. 포인터가 viewport 밖이면 빈 값이다.
    Optional<ClothPaintPointer> PointerRay() const noexcept;
    void OnActiveChanged() noexcept;

    StartArgs args_{};
    ClothPainter painter_;
    // 맡은 천 상태다(탭 내용을 다시 지으면 달라진다).
    const ClothingState* state_ = nullptr;
    Optional<EditorViewportPointer> pointer_{};
    Array<uint32> found_;
};

} // namespace rocks::editor
