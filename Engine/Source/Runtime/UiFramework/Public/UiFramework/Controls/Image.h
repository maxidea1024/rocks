#pragma once

#include <Core/Memory/SharedPtr.h>
#include <UiCore/Element.h>
#include <UiFramework/Materials/MaterialBrush.h>

namespace rocks::ui {

// 원본 이미지의 논리 크기를 배치에 제공하고, 할당된 영역에 브러시를 그린다.
class ROCKS_UIFRAMEWORK_API Image final : public Element {
    ROCKS_UI_ELEMENT(Image, Element)

public:
    AccessibleRole GetAccessibleRole() const noexcept override;
    explicit Image(Allocator& allocator) noexcept;

    // brush를 바꾼다. 쥔 MaterialBrush가 있고 새 brush의 material이 그 id가 아니면 그것을 놓는다
    // (Docs/Design/UiToolkit 41.12절 7항). 오류: 유효하지 않은 brush InvalidArgument.
    Result<void> SetBrush(const Brush& brush) noexcept;
    const Brush& GetBrush() const noexcept {
        return brush_;
    }

    // 동적 머티리얼을 넣는다(41.12절 7항): brush의 material을 그 id로 바꾸고 소유를 함께 쥔다.
    // null이면 쥐고 있던 MaterialBrush의 머티리얼만 뗀다(SetBrush로 넣은 정적 머티리얼과 brush의
    // 나머지는 그대로). 값 변경은 paint를 무효화하지 않는다 — 렌더러가 보류 갱신으로 창을 다시
    // 그린다. 렌더러가 죽은 brush는 material 없이 그리고 Warning을 한 번 남긴다(41.12절 6항).
    //
    // 사용 예:
    //   auto glow = ui::MaterialBrush::TryCreate(renderer, desc, allocator);
    //   image->SetMaterialBrush(glow.Value());
    //   (void)image->GetMaterialBrush()->SetScalar(slot, 0.5f);
    void SetMaterialBrush(SharedPtr<MaterialBrush> brush) noexcept;
    // 쥔 MaterialBrush다(없으면 null). UE GetDynamicMaterial(없으면 만들어 바꿔 끼운다)은 brush가
    // 머티리얼 에셋을 드는 단계에서 DynamicMaterial로 들인다.
    const SharedPtr<MaterialBrush>& GetMaterialBrush() const noexcept {
        return materialBrush_;
    }

    Result<void> TryAddChild(const SharedPtr<Element>& child) noexcept override;
    Vec2 ComputeDesiredSize(float scale) const noexcept override;
    Result<void> OnPaint(PaintList& list, int32 layer) const noexcept override;

private:
    Brush brush_;
    SharedPtr<MaterialBrush> materialBrush_;
    // 렌더러가 죽은 brush를 알렸는지다(그리기는 const라 mutable — 새 brush가 지운다).
    mutable bool deadBrushReported_ = false;
};

} // namespace rocks::ui
