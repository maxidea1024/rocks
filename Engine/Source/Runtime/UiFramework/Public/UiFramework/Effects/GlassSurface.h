#pragma once

#include <Core/Optional.h>
#include <UiCore/Declarative.h>
#include <UiCore/Styles/GlassStyle.h>
#include <UiCore/VectorImageKey.h>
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
    // 그릴 때 그리기 목록 오류다(PaintList::TryAddGlass).
    //
    // 사용 예:
    //   (void)glass->SetShapeImage(VectorImageKey::FromPath("UiDemo/GlassStar"));
    Result<void> SetShapeImage(VectorImageKey key) noexcept;
    // 해석 모양(둥근 사각형)으로 돌린다.
    void ClearShapeImage() noexcept;
    VectorImageKey GetShapeImage() const noexcept;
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

private:
    Vec4 cornerRadius_{};
    VectorImageKey shapeImage_{};
    GlassStyle style_{};
    bool styleExplicit_ = false;
    bool lowQuality_ = false;
    Brush fallback_{.mode = BrushMode::None};
    // 그룹에 대해 회전한 멤버라 혼자 그린다는 Warning을 남겼는지다(요소마다 한 번).
    mutable bool rotatedMemberWarned_ = false;
};

} // namespace rocks::ui
