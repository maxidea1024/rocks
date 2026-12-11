#pragma once

#include <Core/Optional.h>
#include <UiCore/Declarative.h>
#include <UiCore/Styles/GlassStyle.h>
#include <UiCore/GlassPaint.h>
#include <UiCore/UiAssetKey.h>
#include <UiCore/VectorImageKey.h>
#include <UiFramework/Assets/UiAssetResolver.h>
#include <UiFramework/Layout/SizeBox.h>

namespace rocks::ui {

// Liquid glass 판이다(Docs/Design/UiToolkit 43장). 자기 사각형(모서리 반경으로 둥근 모양) 뒤에
// 그려진 화면을 흐리고 가장자리 턱에서 굴절해 합성한 다음, 내용을 그 위에 선명하게 그린다.
// 원·캡슐은 반경을 짧은 변의 반으로 준다(그보다 크면 잘린다).
//
// 겉모습은 명시 스타일(Args::style·SetStyle)이 없으면 활성 앱 스타일 "Glass"(GlassStyleName)를
// 따른다 — 앱이 다시 등록하면 모든 테마 유리가 바뀐다. 상속 불투명도가 효과 세기다(0이면 그리지
// 않는다). lowQuality면 유리 대신 대체 brush를 그린다(BackgroundBlur와 같다).
//
// 조상에 GlassGroup이 있으면 가장 가까운 그룹의 멤버다(43.7절 5): 그룹 스타일로 그리고 같은 그룹
// 멤버와 이어진다(자기 명시 스타일은 그룹 밖에서만 쓴다). 그룹에 대해 회전·기울어져 있으면 혼자
// 그리고 Warning을 한 번 남긴다.
//
// 사용 예:
//   auto pill = Make<GlassSurface>({.content = Label("Play"), .cornerRadius = {20, 20, 20, 20}});
//   GlassStyle tinted;
//   tinted.tint = {0.3f, 0.5f, 1.0f, 0.2f};
//   (void)pill.Value()->SetStyle(tinted);
class ROCKS_UIFRAMEWORK_API GlassSurface final : public SizeBox {
    ROCKS_UI_ELEMENT(GlassSurface, SizeBox)
public:
    struct Args {
        ElementChild content{};
        Vec4 cornerRadius{};
        // 비지 않으면 이 벡터 이미지 덮임이 유리 모양이다(SetShapeImage).
        VectorImageKey shapeImage{};
        // 비지 않으면 이 텍스처 에셋의 쿠킹 거리장이 유리 모양이다(SetShapeAsset). shapeImage와
        // 함께 주면 Construct가 InvalidArgument다.
        UiAssetKey shapeAsset{};
        Optional<GlassStyle> style{};
        bool lowQuality = false;
        Brush fallback{.mode = BrushMode::None};
        ElementArgs common{};
    };

    // Build·Make로 중첩할 때 자식과 그리기 속성을 한 번에 연결한다. 반경·스타일·대체 brush가
    // 잘못되면 InvalidArgument다.
    Result<void> Construct(Args&& args) noexcept;
    explicit GlassSurface(Allocator& allocator) noexcept;

    // 모서리는 왼쪽 위부터 시계 방향이며 단위는 위젯 로컬 좌표다. 음수·유한하지 않으면
    // InvalidArgument이고 그대로다.
    Result<void> SetCornerRadius(Vec4 corners) noexcept;
    Vec4 GetCornerRadius() const noexcept;
    // 벡터 이미지(SVG·생성 이미지) 덮임을 유리 모양으로 쓴다(Docs/Design/UiToolkit 43.8절 8 —
    // 별·하트 같은 임의 모양). 그림은 자기 사각형에 늘려 그리고, 굴절·반사광·그룹 합치기는 해석
    // 모양과 같다. 거리장 모양이면 반경은 쓰지 않는다(값은 남아 ClearShapeImage 뒤 다시 쓴다). 빈
    // 키는 InvalidArgument다(지우기는 ClearShapeImage). 모르는 키·거리장을 만들지 않는 resolver는
    // 그릴 때 그리기 목록 오류다(PaintList::TryAddGlass). 모양 출처는 하나라 모양 에셋을 지운다.
    //
    // 사용 예:
    //   (void)glass->SetShapeImage(VectorImageKey::FromPath("UiDemo/GlassStar"));
    Result<void> SetShapeImage(VectorImageKey key) noexcept;
    // 해석 모양(둥근 사각형)으로 돌린다.
    void ClearShapeImage() noexcept;
    VectorImageKey GetShapeImage() const noexcept;
    // 텍스처 에셋의 쿠킹 거리장(Texture2D distanceField — AssetSystem 12.18 TP8)을 유리 모양으로
    // 쓴다(Docs/Design/UiToolkit 43.8절 16). 원래 그림(여백을 뺀 안쪽)을 자기 사각형에 늘려 잇고,
    // 굴절·반사광·그룹 합치기는 해석 모양과 같다. 반경은 쓰지 않는다(값은 남는다). 모양 출처는
    // 하나라 모양 이미지를 지운다. null 키는 InvalidArgument다(지우기는 ClearShapeAsset).
    //
    // 호스트의 UiAssetResolver가 읽는다(Image 에셋 brush와 같다). 읽는 중·읽기 실패면 그리지 않고
    // (해석 모양으로 대신 그리지 않는다), 해석기가 없거나 lease를 얻지 못했거나 거리장 텍스처가
    // 아니면 키마다 Warning 한 번을 남기고 그리지 않는다.
    //
    // 정밀도: 안쪽 거리는 그림 전체에서 정확하다. 바깥은 에셋 distanceFieldSpread texel ×
    // (사각형 크기 / 그림 크기)까지만 정확하고, 그 밖은 사각형 상자 거리로 근사한다. 그룹 합칠
    // 거리가 이보다 크면 덜 부드럽게 이어지므로 에셋 spread를 올린다.
    //
    // 사용 예:
    //   (void)glass->SetShapeAsset(ui::UiAssetKey{dropTexture.value});
    Result<void> SetShapeAsset(UiAssetKey key) noexcept;
    // 모양 에셋을 놓고 해석 모양으로 돌린다.
    void ClearShapeAsset() noexcept;
    UiAssetKey GetShapeAsset() const noexcept;
    // 모양 에셋의 지금 상태다. 모양 에셋이 없거나 lease를 얻지 못했으면 Failed(NotFound)다.
    UiAssetState GetShapeAssetState() const noexcept;
    // 명시 스타일이다(테마를 따르지 않는다). IsValidGlassStyle이 아니면 InvalidArgument이고
    // 그대로다.
    Result<void> SetStyle(const GlassStyle& style) noexcept;
    // 명시 스타일을 버리고 활성 "Glass"를 다시 따른다.
    void UseThemeStyle() noexcept;
    bool IsThemeStyle() const noexcept;
    // 지금 그리는 스타일이다(명시 또는 마지막으로 받은 테마 값 — 호스트가 없으면 GlassStyle{}).
    const GlassStyle& GetStyle() const noexcept;
    void SetLowQuality(bool enabled) noexcept;
    Result<void> SetLowQualityFallbackBrush(const Brush& brush) noexcept;
    Result<void> OnPaint(PaintList& list, int32 layer) const noexcept override;

protected:
    void ApplyStyles(const UiHostServices& host) noexcept override;
    void OnUiHostServicesChanged() noexcept override;

private:
    // 모양 에셋 lease를 호스트 해석기에 맞춘다(멱등). report면 해석기 없음·Acquire 실패를 키마다 한
    // 번 알린다. 상태가 바뀌었으면 다시 그린다.
    void SyncShapeLease(const UiHostServices* host, bool report) noexcept;
    // 그릴 모양 에셋 텍스처를 고른다. 그리지 않아야 하면 거짓이다(읽는 중·실패·거리장 아님).
    bool ResolveShapeTexture(GlassFieldTexture& out) const noexcept;
    // 모양 에셋 경고 표지를 모두 다시 세운다(키가 바뀔 때).
    void ResetShapeAssetWarnings() noexcept;
    // 유리 기록을 더한다. 모양 이미지 유리의 OutOfMemory 아닌 실패는 Warning 한 번 뒤 이 요소만
    // 그리지 않는다(43.10절 11 — 창 전체 그리기를 실패시키지 않는다).
    Result<void> AddGlass(PaintList& list, const GlassPaint& paint, int32 layer) const noexcept;

    Vec4 cornerRadius_{};
    VectorImageKey shapeImage_{};
    UiAssetKey shapeAsset_{};
    UiAssetLease shapeLease_;
    // 마지막으로 본 모양 에셋 상태다(그리기에 쓰는 칸이 바뀌면 다시 그린다).
    UiAssetState shapeState_{};
    // 모양 에셋 키의 문제를 원인마다 알렸는지다(키마다 원인마다 한 번 — 43.10절 10).
    mutable bool noResolverWarned_ = false;
    mutable bool leaseWarned_ = false;
    mutable bool notFieldWarned_ = false;
    // 모양 이미지 기록 실패를 알렸는지다(키마다 한 번 — 43.10절 11).
    mutable bool shapeImageWarned_ = false;
    GlassStyle style_{};
    bool styleExplicit_ = false;
    bool lowQuality_ = false;
    Brush fallback_{.mode = BrushMode::None};
    // 그룹에 대해 회전한 멤버라 혼자 그린다는 Warning을 남겼는지다(요소마다 한 번).
    mutable bool rotatedMemberWarned_ = false;
};

} // namespace rocks::ui
