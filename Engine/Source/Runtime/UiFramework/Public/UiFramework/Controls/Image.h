#pragma once

#include <Core/Memory/SharedPtr.h>
#include <UiCore/ColorRef.h>
#include <UiCore/Element.h>
#include <UiCore/UiAssetKey.h>
#include <UiFramework/Assets/UiAssetResolver.h>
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

    // brush 색에 곱하는 색이다(UE SImage ColorAndOpacity). 기본은 흰색이라 brush 색 그대로다.
    // Foreground를 주면 담은 요소의 전경색을 따른다 — 단추 안 아이콘이 올림·눌림에 밝아지게 할 때
    // 쓴다. 유효하지 않은 색이면 InvalidArgument이고 앞 색이 남는다.
    //
    // 사용 예(단추 아이콘):
    //   (void)image->SetColor(ColorRef{ColorSource::Foreground});
    Result<void> SetColor(ColorRef color) noexcept;
    ColorRef GetColor() const noexcept {
        return color_;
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
    // 쥔 MaterialBrush다(없으면 null). 에셋 머티리얼의 동적 인스턴스는 GetDynamicMaterial이
    // 만든다.
    const SharedPtr<MaterialBrush>& GetMaterialBrush() const noexcept {
        return materialBrush_;
    }

    // 텍스처·머티리얼 에셋을 그린다(Docs/Design/UiToolkit 41.16절 8항 — UE Brush.ResourceObject와
    // SetBrushFromSoftTexture). 호스트의 UiAssetResolver에서 lease를 얻고(붙을 때·스타일 revision이
    // 바뀔 때), Ready가 되면 다시 측정한다.
    // - brush의 나머지(tint·여백·mode)는 SetBrush 값을 쓴다. mode가 None이면 Image로 그린다.
    //   imageSize가 0이면 Ready 텍스처의 논리 크기다(머티리얼은 0 — imageSize를 준다).
    // - lease는 소멸·키 변경 때까지 쥔다(트리에서 떨어져도 놓지 않는다 — UE UImage와 같다).
    // - 키를 바꾸면 새 키가 Ready·Failed가 될 때까지 앞 키의 그림과 lease를 유지한다. 그때 앞
    //   에셋에서 만든 동적 머티리얼(GetDynamicMaterial)도 놓는다. null 키는 바로 놓는다.
    // - Loading·Failed는 그리지 않는다(Failed는 해석기가 Warning을 남겼다). 호스트에 해석기가
    //   없으면 그리지 않고 Warning을 한 번 남긴다.
    //
    // 사용 예:
    //   image->SetAssetBrush(ui::UiAssetKey{textureAsset.value});
    void SetAssetBrush(UiAssetKey key) noexcept;
    UiAssetKey GetAssetBrush() const noexcept {
        return assetKey_;
    }

    // 그리는 에셋의 지금 상태다(키가 없거나 lease가 없으면 Failed(NotFound) — 시험·진단).
    UiAssetState GetAssetState() const noexcept;

    // 머티리얼 에셋의 동적 인스턴스를 만들어 SetMaterialBrush로 끼운다(UE
    // UImage::GetDynamicMaterial). 이미 MaterialBrush를 쥐었으면 그것이다 — 키를 바꾸는 중이면 앞
    // 에셋의 인스턴스이고, 새 키가 옮겨질 때 놓인다(넣은 값도 함께 사라진다). 오류: 에셋 키 없음
    // InvalidArgument, lease 없음 NotFound, 바꾼 키가 아직 읽는 중이거나 Loading이면 NotReady,
    // 해석기가 죽었으면 Destroyed, 그 밖은 UiAssetResolver::CreateDynamicMaterial 오류(머티리얼이
    // 아니면 InvalidArgument).
    //
    // 사용 예:
    //   auto material = image->GetDynamicMaterial();
    //   if (material) { (void)material.Value()->SetScalar(slot, 0.5f); }
    Result<SharedPtr<MaterialBrush>> GetDynamicMaterial() noexcept;
    // 지금 키의 에셋에서 만든 동적 인스턴스를 다시 넣는다. 요소를 다시 만든 위젯(ImageWidget)이
    // 보관한 것을 넣는 자리다. SetMaterialBrush와 같지만, 키를 옮길 때 GetDynamicMaterial로 만든
    // 것처럼 놓인다. 같은 brush면 아무것도 하지 않는다. 다른 키의 인스턴스를 넣지 않는 것은
    // 부르는 쪽 몫이다.
    void AdoptAssetMaterial(SharedPtr<MaterialBrush> brush) noexcept;
    // 쥔 MaterialBrush가 에셋에서 만든 동적 인스턴스인지다(GetDynamicMaterial·AdoptAssetMaterial —
    // SetMaterialBrush로 넣은 사용자 몫이면 거짓).
    bool HoldsAssetMaterial() const noexcept {
        return assetMaterial_;
    }

    // 그리는 에셋의 lease를 하나 더 얻는다. 동적 인스턴스를 요소 밖에서 보관하는 쪽(ImageWidget)이
    // 같은 키 lease를 함께 쥐는 자리다(UiAssetResolver::CreateDynamicMaterial 수명 계약 — 41.16절
    // 9항). 오류: 그리는 lease 없음 NotFound, 해석기가 죽었으면 Destroyed, 그 밖은
    // UiAssetResolver::Acquire 오류.
    Result<UiAssetLease> AcquireShownAssetLease() const noexcept;

    Result<void> TryAddChild(const SharedPtr<Element>& child) noexcept override;
    Vec2 ComputeDesiredSize(float scale) const noexcept override;
    Result<void> OnPaint(PaintList& list, int32 layer) const noexcept override;

protected:
    void ApplyStyles(const UiHostServices& host) noexcept override;
    void OnUiHostServicesChanged() noexcept override;

private:
    // host의 해석기로 지금 키의 lease를 맞춘다(같은 해석기면 그대로 — 멱등). report면 해석기 없음·
    // 얻기 실패를 Warning으로 한 번 알린다 — 측정(ApplyStyles)에서만 켠다. 창은 내용을 붙인 뒤에
    // 해석기를 달므로 붙는 순간에 알리면 거짓 경고다.
    void SyncAssetLease(const UiHostServices* host, bool report) noexcept;
    // 바꾼 키가 Ready·Failed가 됐으면(또는 앞 그림이 없으면) 그리는 lease로 옮긴다.
    void PromoteLoadingLease() noexcept;
    // 에셋에서 만든 동적 머티리얼을 놓는다.
    void DropAssetMaterial() noexcept;
    // 그릴 brush를 푼다(에셋 상태 반영). 그릴 것이 없으면 false다.
    bool ResolveBrush(Brush& out) const noexcept;

    Brush brush_;
    ColorRef color_{};
    UiAssetKey assetKey_;
    // 그리는 에셋 lease다(키를 바꾼 동안에는 앞 키).
    UiAssetLease shownLease_;
    // 바꾼 키(또는 바뀐 해석기)를 읽는 lease다(Ready·Failed가 되면 shownLease_로 옮긴다).
    UiAssetLease loadingLease_;
    // lease들 뒤에 둔다 — 소멸 때 동적 머티리얼이 lease(텍스처 id)보다 먼저 놓인다.
    SharedPtr<MaterialBrush> materialBrush_;
    // materialBrush_가 GetDynamicMaterial로 에셋에서 만든 것인지다.
    bool assetMaterial_ = false;
    // 해석기 없음·lease 얻기 실패를 알렸는지다(키를 바꾸거나 lease를 얻으면 지운다).
    bool assetProblemReported_ = false;
    // 렌더러가 죽은 brush를 알렸는지다(그리기는 const라 mutable — 새 brush가 지운다).
    mutable bool deadBrushReported_ = false;
};

} // namespace rocks::ui
