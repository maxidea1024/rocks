#pragma once

#include <Object/AssetId.h>
#include <Object/SoftObjectRef.h>
#include <UiWidget/Core/Widget.h>
#include <UiCore/Brush.h>
#include <UiFramework/Assets/UiAssetResolver.h>
#include <UiFramework/Materials/MaterialBrush.h>

namespace rocks::ui {

// 브러시 이미지의 크기와 색조를 설정한다. 그릴 것은 텍스처·머티리얼 에셋(resource — UE
// Brush.ResourceObject)이거나 런타임에 SetBrush로 잇는 GPU 자원이다. 둘 다 없으면 imageSize 크기의
// tint 단색을 그린다(UE UImage 기본 brush와 같다 — 색 칸으로 쓸 수 있다). 에셋을 읽는 중이거나
// 읽지 못했으면 아무것도 그리지 않는다.
ROCKS_CLASS()
class ROCKS_UIWIDGET_API ImageWidget final : public Widget {
    ROCKS_GENERATED_BODY()
public:
    explicit ImageWidget(Allocator& allocator) noexcept;

    // 그릴 텍스처·머티리얼 에셋을 고른다(Docs/Design/UiToolkit 41.16절 9항 — UE
    // SetBrushFromSoftTexture·SetBrushResourceObject). soft 참조라 위젯 에셋과 함께 읽히지
    // 않는다. 화면에 붙으면 호스트의 UiAssetResolver가 읽고, Ready가 되면 다시 측정한다. null
    // id는 에셋 그림을 지운다. 대표 객체를 그리므로 객체 경로는 쓰지 않는다. 오류: 메모리
    // OutOfMemory(값 불변).
    //
    // 사용 예:
    //   (void)image->SetResource(textureAsset);   // Texture2D·Material·MaterialInstance 에셋 id
    Result<void> SetResource(AssetId asset) noexcept;
    AssetId GetResource() const noexcept {
        return resource_.asset;
    }

    // 머티리얼 에셋의 동적 인스턴스다(UE UImage::GetDynamicMaterial — UiFramework
    // Image::GetDynamicMaterial). 위젯이 보관하므로 SetTint·SetImageSize 뒤에도 남고, 요소를 다시
    // 만들면 다시 넣는다. resource를 바꿔 새 에셋이 옮겨지면 놓인다(넣은 값도 사라진다).
    // 오류: 화면에 없음(요소 없음) NotReady, 그 밖은 Image::GetDynamicMaterial과 같다(에셋 없음
    // InvalidArgument, 읽는 중 NotReady, 머티리얼이 아님 InvalidArgument 등).
    //
    // 사용 예:
    //   if (auto material = image->GetDynamicMaterial()) {
    //       (void)material.Value()->SetScalar(slot, 0.5f);
    //   }
    Result<SharedPtr<MaterialBrush>> GetDynamicMaterial() noexcept;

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
    void ApplyProperties(Element& element, PropertyApplyReport& report) noexcept override;

private:
    // 보관한 동적 머티리얼이 놓인 에셋 인스턴스인지다(resource를 바꿔 요소가 놓았다 — 9항).
    bool IsDynamicMaterialStale(const Element* element) const noexcept;
    // 놓인 에셋 인스턴스를 위젯에서도 놓는다.
    void DropStaleDynamicMaterial(const Element* element) noexcept;

    ROCKS_PROPERTY(Name = "imageSize", Edit, Category = "Appearance", Min = 0) Vec2 imageSize_ {};
    ROCKS_PROPERTY(Name = "tint", Edit, Category = "Appearance", DisplayName = "Color And Opacity")
    LinearColor tint_{1, 1, 1, 1};
    ROCKS_PROPERTY(Name = "resource", Edit, Category = "Appearance", DisplayName = "Image")
    SoftObjectRef<Object> resource_;
    ROCKS_NATIVE() Brush brush_ {};
    // dynamicAsset_ 키의 lease다(인스턴스가 칸 텍스처를 쓰는 동안 쥔다). materialBrush_ 앞에 둔다 —
    // 소멸 때 인스턴스가 lease보다 먼저 놓인다.
    ROCKS_NATIVE() UiAssetLease dynamicLease_;
    ROCKS_NATIVE() SharedPtr<MaterialBrush> materialBrush_;
    // materialBrush_를 GetDynamicMaterial이 이 에셋에서 만들었다(null이면 사용자가 넣은 것).
    ROCKS_NATIVE() AssetId dynamicAsset_ {};
};

} // namespace rocks::ui
