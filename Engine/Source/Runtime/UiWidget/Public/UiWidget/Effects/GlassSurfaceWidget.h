#pragma once

#include <Object/AssetId.h>
#include <Object/SoftObjectRef.h>
#include <UiCore/Styles/GlassStyle.h>
#include <UiWidget/Core/ContentWidget.h>

namespace rocks::ui {

// Liquid glass 판 위젯이다(Docs/Design/UiToolkit 43.6절 — UiFramework GlassSurface). 뒤 화면을
// 흐리고 가장자리에서 굴절한 다음 자식을 선명하게 그린다. 겉모습은 명시 스타일(SetStyle)이 없으면
// 활성 앱 스타일 "Glass"를 따른다. 스타일은 UButton::WidgetStyle처럼 실행 중 값이다(애셋에 싣지
// 않는다).
ROCKS_CLASS()
class ROCKS_UIWIDGET_API GlassSurfaceWidget final : public ContentWidget {
    ROCKS_GENERATED_BODY()
public:
    explicit GlassSurfaceWidget(Allocator& allocator) noexcept;

    // 음수·유한하지 않은 반경은 InvalidArgument이고 그대로다.
    Result<void> SetCornerRadius(Vec4 corners) noexcept;
    // 벡터 이미지 덮임을 유리 모양으로 쓴다(Docs/Design/UiToolkit 43.8절 8 — GlassSurface::
    // SetShapeImage). path는 벡터 이미지 키 경로(아이콘 루트 기준, 확장자 없음, '/' 구분 — 예
    // "UiDemo/GlassStar")이고 애셋에 경로로 보존한다. 빈 경로는 InvalidArgument(지우기는
    // ClearShapeImage), 메모리 부족은 OutOfMemory이고 그대로다. 모양 출처는 하나라 모양 에셋을
    // 비운다.
    Result<void> SetShapeImage(StringView path) noexcept;
    void ClearShapeImage() noexcept;
    StringView GetShapeImage() const noexcept;
    // 텍스처 에셋의 쿠킹 거리장을 유리 모양으로 쓴다(Docs/Design/UiToolkit 43.8절 16 —
    // GlassSurface::SetShapeAsset). distanceField를 켠 Texture2D 에셋 id이고 soft 참조라 위젯
    // 애셋과 함께 읽히지 않는다(ImageWidget::SetResource와 같다). null id는 모양 에셋을 지운다.
    // 모양 출처는 하나라 null이 아니면 모양 이미지를 비운다. 오류: 메모리 OutOfMemory(값 불변).
    //
    // 사용 예:
    //   (void)glass->SetShapeAsset(dropTexture);
    Result<void> SetShapeAsset(AssetId asset) noexcept;
    AssetId GetShapeAsset() const noexcept {
        return shapeAsset_.asset;
    }
    // IsValidGlassStyle이 아니면 InvalidArgument이고 그대로다.
    Result<void> SetStyle(const GlassStyle& style) noexcept;
    void UseThemeStyle() noexcept;
    void SetLowQuality(bool enabled) noexcept;
    Result<void> SetLowQualityFallbackBrush(const Brush& brush) noexcept;

protected:
    TypeId SlotType() const noexcept override;
    Result<SharedPtr<Element>> CreatePanel(Allocator& allocator) noexcept override;
    void ApplyProperties(Element& element) noexcept override;

private:
    ROCKS_PROPERTY(Name = "cornerRadius", Edit, Category = "Appearance", Min = 0,
                   Help = "Ignored when a shape image or shape asset is set.")
    Vec4 cornerRadius_{};
    // 벡터 이미지 키 경로다(비면 해석 모양).
    ROCKS_PROPERTY(Name = "shapeImage", Edit, Category = "Appearance",
                   Help =
                       "Vector image key path used as the glass shape when no shape asset is set; "
                       "with neither, the corner radius shapes the glass.")
    String shapeImage_;
    // 거리장 텍스처 에셋이다(null이면 없음). shapeImage와 둘 다 차 있으면(손으로 고친 애셋)
    // ApplyProperties가 Warning 한 번을 남기고 에셋을 쓴다.
    ROCKS_PROPERTY(Name = "shapeAsset", Edit, Category = "Appearance",
                   Help = "Texture asset with a cooked distance field used as the glass shape.")
    SoftObjectRef<Object> shapeAsset_;
    ROCKS_PROPERTY(Name = "lowQuality", Edit, Category = "Appearance", Advanced,
                   Help = "Draws the fallback color instead of the glass, as on low-end devices.")
    bool lowQuality_ = false;
    ROCKS_PROPERTY(
        Name = "fallbackTint", Edit, Category = "Appearance",
        DisplayName = "Low Quality Fallback Color",
        Help = "Color drawn instead of the glass when it is unavailable or Low Quality is on.")
    LinearColor fallbackTint_{0, 0, 0, 0};
    ROCKS_NATIVE() Brush fallback_ {};
    ROCKS_NATIVE() GlassStyle style_ {};
    ROCKS_NATIVE() bool styleExplicit_ = false;
    // 모양 출처가 둘인 애셋을 알렸는지다(위젯마다 한 번).
    ROCKS_NATIVE() bool shapeConflictWarned_ = false;
};

} // namespace rocks::ui
