#pragma once

#include "MaterialFlatChecker.h"
#include "MaterialFlatLayout.h"

#include <Core/Delegate.h>
#include <Core/Math/Color.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Optional.h>
#include <Core/Result.h>
#include <EditorMaterial/MaterialEditorSettings.h>
#include <UiCore/Element.h>
#include <UiFramework/Popups/MenuAnchor.h>

namespace rocks::ui {

class MaterialBrush;

} // namespace rocks::ui

namespace rocks::editor {

// 그림 뒤와 둘레의 모습이다.
struct MaterialFlatLook {
    MaterialPreviewBackground background = MaterialPreviewBackground::SolidColor;
    Color backgroundColor{0, 0, 0, 255};
    MaterialCheckerColors checkerColors{};
    // 무늬 한 벌(칸 둘)의 폭(UI 단위)이다.
    int32 checkerSize = MaterialCheckerDefaultSize;
    bool showsBorder = false;
    Color borderColor{255, 255, 255, 255};

    bool operator==(const MaterialFlatLook&) const noexcept = default;
};

// UI 머티리얼의 평면 화면이다(Docs/Design/MaterialEditor 12.5c절 — UE
// SMaterialEditorUIPreviewZoomer). 검은 바탕 가운데에 배경, 경계선, 그림을 그리고 휠(배율),
// 오른쪽·가운데 끌기(옮기기), 오른쪽 클릭(메뉴)을 받는다. 무엇을 그릴지는 MaterialFlatPreview가
// 정한다.
//
// 사용 예:
//   auto view = SharedPtr<MaterialFlatView>::TryMake(allocator, allocator, renderer);
//   (void)view.Value()->Initialize(menuFactory, onZoomed);
//   view.Value()->SetLook(look);
//   view.Value()->SetBrush(brush);
//
// 수명: renderer는 Release까지 산다(요소는 창이 더 오래 쥘 수 있다). 스레드: UI 스레드 전용이다.
class MaterialFlatView final : public ui::Element {
    ROCKS_UI_ELEMENT(MaterialFlatView, ui::Element)

public:
    MaterialFlatView(Allocator& allocator, ui::UiRenderer& renderer) noexcept;
    ~MaterialFlatView() noexcept override;

    // 오른쪽 클릭 메뉴와 배율을 바꾸려 할 때 부를 함수를 준다(한 번). 오류: 할당 실패.
    Result<void> Initialize(ui::MenuAnchor::MenuFactory&& menu,
                            Delegate<void()>&& onZoomed) noexcept;
    // 그림과 텍스처를 놓고 부를 함수를 뗀다.
    void Release() noexcept;

    void SetBrush(SharedPtr<ui::MaterialBrush> brush) noexcept;
    void SetLook(const MaterialFlatLook& look) noexcept;
    void SetImageSize(IntVec2 size) noexcept;
    void ResetZoom() noexcept;

    const MaterialFlatLayout& Layout() const noexcept {
        return layout_;
    }

    const MaterialFlatLook& Look() const noexcept {
        return look_;
    }

    ui::MenuAnchor* ContextMenu() const noexcept {
        return menu_.Get();
    }

    // 마지막으로 물은 뒤 그렸는가다(화면에 보이는 동안만 이어 그린다).
    bool TakePainted() noexcept;
    bool IsPainted() const noexcept {
        return isPainted_;
    }

    // --- ui::Element ---
    Vec2 ComputeDesiredSize(float layoutScale) const noexcept override;
    Result<void> Arrange(const ui::Geometry& geometry) noexcept override;
    Result<void> OnPaint(ui::PaintList& list, int32 layer) const noexcept override;
    ui::PointerReply OnPointerEvent(const ui::PointerEvent& event) noexcept override;
    void OnPointerCaptureLost(ui::PointerSource source, uint32 user,
                              uint32 pointer) noexcept override;
    input::MouseCursor QueryMouseCursor(Vec2 position) const noexcept override;

private:
    // 창 자리를 화면 픽셀로 바꾼다.
    Optional<Vec2d> PixelOf(Vec2 position) const noexcept;
    void UpdateChecker() noexcept;
    void OpenMenu(Vec2d pixel, uint32 user) noexcept;

    Allocator& allocator_;
    MaterialFlatLayout layout_;
    MaterialFlatLook look_{};
    MaterialFlatChecker checker_;
    SharedPtr<ui::MaterialBrush> brush_;
    SharedPtr<ui::MenuAnchor> menu_;
    Delegate<void()> onZoomed_{};
    // 한 칸이 되지 않은 휠이다.
    float wheelRemainder_ = 0.0f;
    bool isDragging_ = false;
    input::MouseButton dragButton_ = input::MouseButton::Right;
    Vec2d dragPixel_{};
    // 누른 뒤 움직인 거리(UI 단위)다. 문턱을 넘기 전에는 옮기지 않는다.
    float dragTravel_ = 0.0f;
    mutable bool isPainted_ = false;
};

} // namespace rocks::editor
