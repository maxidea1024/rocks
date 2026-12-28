#pragma once

#include <Core/Math/Color.h>
#include <UiCore/Element.h>
#include <UiFramework/Application/ElementAnimation.h>

namespace rocks::editor {

// 레벨 viewport가 바뀐 까닭이다.
enum class LevelViewportTransitionKind : uint8 {
    // Tryout이 시작되어 게임 화면이 들어왔다.
    StartingTryout,
    // 조종을 놓아 편집 화면이 게임 World를 보인다(54.5절).
    EjectingPlayer,
    // Tryout이 끝나 편집 화면으로 돌아왔다.
    ReturningToEditor
};

// 게임 화면과 편집 화면이 바뀐 것을 알리는 테두리다(Docs/Design/RocksStrata 53.5b절 — UE
// SLevelViewport OnGetViewportBorderBrush). 1.5초에 걸쳐 사라진다. 포인터는 지나간다.
//
// 사용 예(LevelViewportPanel):
//   transition_->Play(LevelViewportTransitionKind::StartingTryout);
//
// 수명: allocator는 요소보다 오래 산다. UI 스레드 전용이다.
class LevelViewportTransition final : public ui::Element {
    ROCKS_UI_ELEMENT(LevelViewportTransition, Element)

public:
    explicit LevelViewportTransition(Allocator& allocator) noexcept;

    // 테두리를 kind의 색으로 처음부터 보인다. 화면 트리 밖이면(닫히는 패널) 아무 일도 없다.
    void Play(LevelViewportTransitionKind kind) noexcept;

    bool IsPlaying() const noexcept {
        return fade_.IsPlaying();
    }

    // 지금 색이다. 알파가 진하기다(보이지 않으면 0).
    LinearColor Color() const noexcept;

    Vec2 ComputeDesiredSize(float scale) const noexcept override;
    Result<void> OnPaint(ui::PaintList& list, int32 layer) const noexcept override;

private:
    void Step(float ratio) noexcept;

    ui::ElementAnimation fade_;
    LevelViewportTransitionKind kind_ = LevelViewportTransitionKind::StartingTryout;
    float alpha_ = 0.0f;
};

} // namespace rocks::editor
