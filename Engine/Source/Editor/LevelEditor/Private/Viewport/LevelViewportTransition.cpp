#include "LevelViewportTransition.h"

#include "../LevelEditorLog.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Math/Easing.h>
#include <UiCore/Brush.h>
#include <UiCore/PaintList.h>

// 게임 화면과 편집 화면이 바뀐 것을 알리는 테두리다(Docs/Design/RocksStrata 53.5b절).
namespace rocks::editor {

namespace {

// UE SLevelViewport.cpp 5007행의 시간과 곡선(CubicOut)이다.
constexpr double TransitionSeconds = 1.5;
constexpr float TransitionEasing = 3.0f;
// UE의 테두리 그림은 5.8 콘텐츠에 없다. 그러데이션 없는 외곽선으로 그린다(STD359).
constexpr float TransitionWidth = 4.0f;
// UE StarshipStyle.cpp 5493행, 5494행, 5496행의 색이다.
constexpr LinearColor TransitionStartColor{0.1f, 1.0f, 0.1f, 1.0f};
constexpr LinearColor TransitionEjectColor{1.0f, 1.0f, 0.1f, 1.0f};
constexpr LinearColor TransitionReturnColor{0.1f, 0.1f, 1.0f, 1.0f};

LinearColor TransitionColorOf(LevelViewportTransitionKind kind) noexcept {
    switch (kind) {
    case LevelViewportTransitionKind::StartingTryout:
        return TransitionStartColor;
    case LevelViewportTransitionKind::EjectingPlayer:
        return TransitionEjectColor;
    case LevelViewportTransitionKind::ReturningToEditor:
        break;
    }

    return TransitionReturnColor;
}

} // namespace

LevelViewportTransition::LevelViewportTransition(Allocator& allocator) noexcept
    : Element(allocator),
      fade_(Delegate<void(float)>::CreateLambda([this](float ratio) noexcept { Step(ratio); })) {
    SetVisibility(ui::Visibility::Collapsed);
}

void LevelViewportTransition::Play(LevelViewportTransitionKind kind) noexcept {
    kind_ = kind;
    if (auto played = fade_.Play(*this, TransitionSeconds); !played) {
        fade_.Stop();
        Step(1.0f);
        if (played.Error() != ErrorCode::NotReady) {
            Log::Warning(LogLevelEditor,
                         "The level viewport transition border could not be animated ({Error})",
                         ErrorCodeName(played.Error()));
        }

        return;
    }

    Step(0.0f);
}

void LevelViewportTransition::Step(float ratio) noexcept {
    alpha_ = 1.0f - math::EaseOutAlpha(ratio, TransitionEasing);
    SetVisibility(ratio < 1.0f ? ui::Visibility::HitTestInvisible : ui::Visibility::Collapsed);
    InvalidatePaint();
}

LinearColor LevelViewportTransition::Color() const noexcept {
    LinearColor color = TransitionColorOf(kind_);
    color.a = alpha_;
    return color;
}

Vec2 LevelViewportTransition::ComputeDesiredSize(float) const noexcept {
    return {};
}

Result<void> LevelViewportTransition::OnPaint(ui::PaintList& list, int32 layer) const noexcept {
    return list.TryAddBrush(
        GetGeometry(),
        ui::Brush::RoundedBox(LinearColor{0.0f, 0.0f, 0.0f, 0.0f}, 0.0f, Color(), TransitionWidth),
        LinearColor{1.0f, 1.0f, 1.0f, 1.0f}, layer);
}

} // namespace rocks::editor
