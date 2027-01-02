#pragma once

#include <Base/Types.h>
#include <Core/Math/IntVector.h>
#include <Core/Math/Vector2.h>
#include <EditorTexture/TextureEditorSettings.h>

namespace rocks::editor {

// 배율 단계다. 단계 n의 배율은 2^(n/16)이다(UE SetCustomZoomLevel이 슬라이더까지 맞추는 눈금 —
// TextureEditor 7.3절). 16의 배수 단계는 2의 거듭제곱에 정확히 떨어진다.
inline constexpr int32 TextureZoomStepsPerOctave = 16;
// 휠 한 칸의 단계 수다(2^(1/8)배).
inline constexpr int32 TextureZoomWheelSteps = 2;
// 1/64배와 16배의 단계다.
inline constexpr int32 TextureZoomMinStep = -6 * TextureZoomStepsPerOctave;
inline constexpr int32 TextureZoomMaxStep = 4 * TextureZoomStepsPerOctave;

// 단계의 배율이다(범위 밖 단계는 자른다).
double TextureZoomOfStep(int32 step) noexcept;
// 배율에 가장 가까운 단계다(양수가 아니거나 유한하지 않으면 0 — 100%).
int32 NearestTextureZoomStep(double zoom) noexcept;
// 툴바 슬라이더의 자리다(가장 작은 배율이 0, 가장 큰 배율이 1인 로그 눈금). 단계 사이의 맞춤
// 배율도 그 자리에 둔다. 배율이 양수가 아니거나 유한하지 않으면 100%의 자리다.
float TextureZoomSliderOf(double zoom) noexcept;
// 슬라이더 자리에 가장 가까운 단계다([0, 1] 밖은 자른다).
int32 TextureZoomStepOfSlider(float value) noexcept;

// 텍스처를 viewport의 어디에 얼마나 크게 놓는가를 셈하는 값이다(TextureEditor 3장 3·7.3절 —
// UE CalculateTextureDimensions·SetCustomZoomLevel). 요소·GPU를 모른다. 단위는 물리 픽셀이고
// 100%면 texel 하나가 픽셀 하나다. 자리는 viewport 왼쪽 위가 0이다.
//
// 사용 예:
//   TextureViewLayout layout;
//   layout.SetContentSize({1024, 1024});
//   layout.SetViewportSize({800, 600});       // Scale To Fit이면 0.586배
//   layout.ZoomBy(+1, pointer);               // 휠 한 칸 — 포인터 아래 texel이 그 자리에 있다
//   layout.Pan(delta);
//   view.uvScale = layout.UvScale();
//   view.uvOffset = layout.UvOffset();
class TextureViewLayout final {
public:
    // viewport 크기다(음수는 0). 중심에서 벗어난 만큼은 지키고 끌기 한계로 다시 자른다.
    void SetViewportSize(IntVec2 size) noexcept;
    // 보이는 그림의 크기다(mip 0의 texel 수 — cube 펼침은 면의 4 × 3배, 음수는 0). 바뀌면 끌기
    // 한계로 다시 자른다.
    void SetContentSize(IntVec2 size) noexcept;

    // 맞춤이 그림 둘레에 남기는 폭(픽셀)이다 — 그림 바깥에 그리는 경계선이 잘리지 않는다(음수는 0).
    void SetFitMargin(int32 margin) noexcept;

    // 맞춤 방식을 바꾼다. Fit·Fill은 가운데로 돌아가고, Custom은 지금 배율에서 가장 가까운 단계로
    // 옮겨 간다.
    void SetFit(TextureViewFit fit) noexcept;
    // 배율 단계를 고른다(Custom이 된다). viewport 가운데의 texel을 붙잡는다.
    void SetZoomStep(int32 step) noexcept;
    // 지금 배율에서 가장 가까운 단계에 steps를 더한다(Custom이 된다). anchor(viewport 픽셀) 아래
    // texel을 붙잡는다 — 그림이 viewport보다 작은 축은 가운데로 간다.
    void ZoomBy(int32 steps, Vec2d anchor) noexcept;
    // 그림을 delta(픽셀)만큼 옮긴다. 그림이 viewport보다 작은 축은 움직이지 않고, 큰 축은 그림의
    // 끝이 viewport 안으로 들어오지 않는다. 자리가 바뀌었으면 참이다.
    bool Pan(Vec2d delta) noexcept;

    TextureViewFit Fit() const noexcept {
        return fit_;
    }

    // Custom의 단계다(다른 방식이면 마지막 Custom 단계).
    int32 ZoomStep() const noexcept {
        return step_;
    }

    IntVec2 ViewportSize() const noexcept {
        return viewport_;
    }

    IntVec2 ContentSize() const noexcept {
        return content_;
    }

    // 보일 것이 있는가다(두 크기가 모두 1 이상).
    bool IsVisible() const noexcept;

    // 배율이다(보일 것이 없으면 1).
    double Zoom() const noexcept;
    // 그림의 왼쪽 위(viewport 픽셀)다. 배율이 1 이상이면 정수로 맞춘다 — texel 경계가 픽셀 경계에
    // 온다.
    Vec2d Origin() const noexcept;
    // 그림의 크기(픽셀)다.
    Vec2d DrawnSize() const noexcept;

    // viewport uv → 그림 uv의 배율과 더하는 값이다(TexturePreviewView::uvScale·uvOffset). 보일 것이
    // 없으면 1·0이다.
    Vec2d UvScale() const noexcept;
    Vec2d UvOffset() const noexcept;

    // 지금 배율에 맞는 논리 mip이다(max(0, −log2(배율)) — 줄여 보일수록 작은 mip).
    float AutomaticLod() const noexcept;

private:
    // 맞춤(Fit·Fill) 배율이다. 배율을 1에서 막는 것이 Fit이다.
    double FittedZoom(bool shrinkOnly) const noexcept;
    // 정수로 맞추기 전의 왼쪽 위다.
    Vec2d RawOrigin() const noexcept;
    void ApplyStep(int32 step, Vec2d anchor) noexcept;
    void ClampOffset() noexcept;

    IntVec2 viewport_{};
    IntVec2 content_{};
    // 그림 가운데가 viewport 가운데에서 벗어난 만큼(픽셀)이다.
    Vec2d offset_{};
    TextureViewFit fit_ = TextureViewFit::ScaleToFit;
    int32 step_ = 0;
    int32 fitMargin_ = 0;
};

} // namespace rocks::editor
