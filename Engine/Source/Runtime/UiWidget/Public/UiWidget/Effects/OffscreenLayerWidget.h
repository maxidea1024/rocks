#pragma once

#include <Core/Text/Name.h>
#include <UiFramework/Materials/MaterialBrush.h>
#include <UiWidget/Core/ContentWidget.h>

namespace rocks::ui {

// 일정한 프레임 간격으로 자식의 텍스처를 갱신하는 컨테이너다. 캡처와 텍스처 게시를 호스트와
// 연동한다. effect 머티리얼로 보관 표면을 합성할 수 있다(UE URetainerBox — Docs/Design/UiToolkit
// 41.14절 6항).
ROCKS_CLASS()
class ROCKS_UIWIDGET_API OffscreenLayerWidget final : public ContentWidget {
    ROCKS_GENERATED_BODY()
public:
    explicit OffscreenLayerWidget(Allocator& allocator) noexcept;

    Result<void> SetPhase(uint32 phase, uint32 count) noexcept;
    Result<void> SetEffectTint(LinearColor tint) noexcept;
    void RequestRender() noexcept;

    // effect 머티리얼이다(UiFramework OffscreenLayer::SetEffectMaterial과 같다). 화면에 있는
    // 요소에는 바로 넣는다. 애니메이션 머티리얼 트랙이 이 brush의 파라미터를
    // 움직인다(AnimatedMaterial). 직렬화하지 않는다(실행 중 연결).
    //
    // 사용 예:
    //   auto ripple = ui::MaterialBrush::TryCreate(renderer, desc, allocator);
    //   layer->SetEffectMaterial(ripple.Value());
    void SetEffectMaterial(SharedPtr<MaterialBrush> brush) noexcept;
    const SharedPtr<MaterialBrush>& GetEffectMaterial() const noexcept;
    // 표면을 넣을 텍스처 파라미터 이름이다(None이면 유일한 Texture 파라미터). 위젯 Registry의 이름
    // pool이 머티리얼 파라미터 표 pool이어야 찾는다(41.13절 리뷰 1).
    void SetTextureParameter(Name parameter) noexcept;
    Name GetTextureParameter() const noexcept;
    SharedPtr<MaterialBrush> AnimatedMaterial() const noexcept override;

protected:
    Result<SharedPtr<Element>> CreatePanel(Allocator& allocator) noexcept override;
    void ApplyProperties(Element& element, PropertyApplyReport& report) noexcept override;

private:
    ROCKS_PROPERTY(Name = "effectTint", Edit, Category = "Effect",
                   Help = "Color multiplied over the layer when it is drawn.")
    LinearColor effectTint_{1, 1, 1, 1};
    ROCKS_PROPERTY(Name = "phase", Edit, Category = "Render Rules") uint32 phase_ = 0;
    ROCKS_PROPERTY(Name = "phaseCount", Edit, Category = "Render Rules", Min = 1)
    uint32 phaseCount_ = 1;
    ROCKS_PROPERTY(Name = "textureParameter", Edit, Category = "Effect")
    Name effectTextureParameter_{};
    ROCKS_NATIVE() SharedPtr<MaterialBrush> effectMaterial_;
};

} // namespace rocks::ui
