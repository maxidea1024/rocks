#pragma once

#include <UiWidget/Core/Widget.h>
#include <UiCore/Brush.h>
#include <UiFramework/Materials/MaterialBrush.h>

namespace rocks::ui {

// 브러시 이미지의 크기와 색조를 설정한다. GPU 자원 핸들은 런타임에 SetBrush로 연결한다.
ROCKS_CLASS()
class ROCKS_UIWIDGET_API ImageWidget final : public Widget {
    ROCKS_GENERATED_BODY()
public:
    Result<void> SetImageSize(Vec2 value) noexcept;
    Vec2 ImageSize() const noexcept;
    // 색조와 논리 크기는 애셋에 보존한다. 브러시의 텍스처 핸들은 렌더 자원이 준비될 때 연결한다.
    Result<void> SetTint(LinearColor tint) noexcept;
    // 현재 표시 중인 크기·틴트를 포함한 브러시를 복사한다. 텍스처 소유권은 렌더 호스트에 있다.
    Brush GetBrush() const noexcept;
    LinearColor Tint() const noexcept;
    // brush를 바꾼다. 쥔 MaterialBrush가 있고 새 brush의 material이 그 id가 아니면 그것을 놓는다
    // (Docs/Design/UiToolkit 41.13절 1항 — Image와 같다). 오류: 유효하지 않은 brush
    // InvalidArgument.
    Result<void> SetBrush(const Brush& brush) noexcept;
    // 동적 머티리얼을 넣는다(UiFramework Image::SetMaterialBrush와 같다): brush의 material을 그
    // id로 바꾸고 소유를 쥔다. null이면 쥐고 있던 MaterialBrush의 머티리얼만 뗀다. 화면에 있는
    // 요소에는 바로 넣는다. 애니메이션 머티리얼 트랙이 이 brush에 값을 넣는다. 한 brush를 여러
    // 위젯이 쥐면 값도 함께 바뀐다(UE는 위젯마다 MID). 직렬화하지 않는다(실행 중 연결).
    //
    // 사용 예:
    //   auto glow = ui::MaterialBrush::TryCreate(renderer, desc, allocator);
    //   image->SetMaterialBrush(glow.Value());
    void SetMaterialBrush(SharedPtr<MaterialBrush> brush) noexcept;
    const SharedPtr<MaterialBrush>& GetMaterialBrush() const noexcept;
    SharedPtr<MaterialBrush> AnimatedMaterial() const noexcept override;

protected:
    Result<SharedPtr<Element>> BuildElement(ObjectRegistry& objects) noexcept override;
    void ApplyProperties(Element& element) noexcept override;

private:
    ROCKS_PROPERTY(Name = "imageSize") Vec2 imageSize_ {};
    ROCKS_PROPERTY(Name = "tint") LinearColor tint_ { 1, 1, 1, 1 };
    ROCKS_NATIVE() Brush brush_ {.mode = BrushMode::None };
    ROCKS_NATIVE() SharedPtr<MaterialBrush> materialBrush_;
};

} // namespace rocks::ui
