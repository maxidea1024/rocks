#pragma once

#include <Core/Optional.h>
#include <UiCore/Declarative.h>
#include <UiCore/GlassPaint.h>
#include <UiCore/Styles/GlassStyle.h>
#include <UiFramework/Layout/SizeBox.h>

namespace rocks::ui {

// 합쳐지는 유리 그룹이다(Docs/Design/UiToolkit 43.7절 5 — Apple GlassEffectContainer). 안에 든
// GlassSurface들(가장 가까운 조상 그룹 기준)은 이 그룹의 스타일 하나로 그리고, 가까워지면
// 물방울처럼 이어진다(합칠 거리 GlassStyle::mergeDistance). 그룹 자신은 그리지 않는다.
//
// 겉모습은 명시 스타일(Args::style·SetStyle)이 없으면 활성 앱 스타일 "Glass"를 따른다. 멤버의 명시
// 스타일은 그룹 안에서 쓰지 않는다(한 재질). 그룹에 대해 회전·기울어진 멤버는 이어 붙일 수 없어
// 혼자 그리고 요소마다 Warning을 한 번 남긴다. 한 clip에서 멤버가 MaxGlassGroupShapes를 넘으면
// 나머지는 따로 그린다(DrawBatch::GlassGroupOverflows).
//
// 사용 예:
//   auto bar = Make<GlassGroup>({.content = Make<HorizontalBox>({...두 GlassSurface 알약...})});
//   GlassStyle style;
//   style.mergeDistance = 24;
//   (void)bar.Value()->SetStyle(style);
class ROCKS_UIFRAMEWORK_API GlassGroup final : public SizeBox {
    ROCKS_UI_ELEMENT(GlassGroup, SizeBox)
public:
    struct Args {
        ElementChild content{};
        Optional<GlassStyle> style{};
        ElementArgs common{};
    };

    // Build·Make로 중첩할 때 자식과 스타일을 한 번에 연결한다. 스타일이 잘못되면 InvalidArgument다.
    Result<void> Construct(Args&& args) noexcept;
    explicit GlassGroup(Allocator& allocator) noexcept;

    // 명시 스타일이다(테마를 따르지 않는다). IsValidGlassStyle이 아니면 InvalidArgument이고
    // 그대로다.
    Result<void> SetStyle(const GlassStyle& style) noexcept;
    // 명시 스타일을 버리고 활성 "Glass"를 다시 따른다.
    void UseThemeStyle() noexcept;
    bool IsThemeStyle() const noexcept;
    // 멤버가 그리는 스타일이다(명시 또는 마지막으로 받은 테마 값 — 호스트가 없으면 GlassStyle{}).
    const GlassStyle& GetStyle() const noexcept;
    // 이 그룹 멤버 기록의 키다(요소마다 0 아닌 번호 하나, 수명 동안 같다).
    GlassGroupKey GroupKey() const noexcept;

    // 배치가 바뀌면 멤버를 다시 기록한다(멤버 기록이 그룹 공간을 담는다).
    Result<void> Arrange(const Geometry& geometry) noexcept override;

protected:
    void ApplyStyles(const UiHostServices& host) noexcept override;

private:
    // 이 그룹을 가장 가까운 조상으로 둔 GlassSurface들을 다시 그리게 한다.
    void InvalidateMembers() noexcept;

    GlassStyle style_{};
    bool styleExplicit_ = false;
    GlassGroupKey key_ = NoGlassGroup;
};

} // namespace rocks::ui
