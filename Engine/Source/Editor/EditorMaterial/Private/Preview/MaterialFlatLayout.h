#pragma once

#include <Base/Types.h>
#include <Core/Math/IntVector.h>
#include <Core/Math/Vector2.h>
#include <EditorMaterial/MaterialEditorSettings.h>

namespace rocks::editor {

// 배율은 0.05 단위의 정수 단계로 센다(12.5c절 MED56). 20이 100%이고 범위는 0.2–4배다(UE
// SMaterialEditorUIPreviewZoomer).
inline constexpr int32 MaterialFlatZoomUnit = 20;
inline constexpr int32 MaterialFlatMinZoom = 4;
inline constexpr int32 MaterialFlatMaxZoom = 80;

// 평면 미리보기의 그림을 화면의 어디에 얼마나 크게 놓는가를 센다(Docs/Design/MaterialEditor 12.5c절
// MED56). 요소와 GPU를 모른다. 단위는 물리 픽셀이고 화면 왼쪽 위가 0이다. 그림 크기만 UI 단위다.
//
// 사용 예:
//   MaterialFlatLayout layout;
//   layout.SetViewport({800, 600}, 1.5f);
//   layout.SetImageSize({250, 250});
//   layout.ZoomBy(+1, pointer);        // 휠 한 칸 — 포인터 아래의 자리가 그대로다
//   layout.Pan(delta);
//   Draw(layout.Origin(), layout.Size());
class MaterialFlatLayout final {
public:
    // 화면 크기(음수는 0)와 UI 단위 하나의 픽셀 수다.
    void SetViewport(IntVec2 pixels, float scale) noexcept;
    // 그림 크기(UI 단위)다. 범위(MaterialFlatMinSize–MaxSize)로 자른다.
    void SetImageSize(IntVec2 size) noexcept;
    // 그림 둘레에 그리는 경계선의 폭(픽셀)이다. 화면보다 큰 그림도 경계선이 보일 때까지 민다.
    void SetBorder(int32 pixels) noexcept;

    // 배율을 steps 단계 바꾸고 anchor(픽셀) 아래의 그림 자리를 붙잡는다. 배율이 바뀌었으면 참이다.
    bool ZoomBy(int32 steps, Vec2d anchor) noexcept;
    // 그림을 delta(픽셀)만큼 옮긴다. 화면보다 큰 축만 움직이고 그림의 끝이 화면 안으로 들어오지
    // 않는다. 자리가 바뀌었으면 참이다.
    bool Pan(Vec2d delta) noexcept;
    // 화면보다 큰 축이 있는가다.
    bool CanPan() const noexcept;

    // 100%로 되돌리고 가운데로 보낸다.
    void Reset() noexcept;
    bool IsReset() const noexcept;

    IntVec2 ImageSize() const noexcept {
        return image_;
    }

    IntVec2 Viewport() const noexcept {
        return viewport_;
    }

    float Scale() const noexcept {
        return scale_;
    }

    // 배율이다(1이 100%).
    double Zoom() const noexcept;
    // 지금 보이는 크기다(UI 단위로 반올림 — 배율 글의 툴팁).
    IntVec2 DisplayedSize() const noexcept;

    // 그림의 자리와 크기(픽셀)다. 크기는 축마다 1 이상이다.
    IntVec2 Origin() const noexcept;
    IntVec2 Size() const noexcept;

private:
    void ClampOffset() noexcept;

    IntVec2 viewport_{};
    IntVec2 image_{MaterialFlatDefaultSize, MaterialFlatDefaultSize};
    float scale_ = 1.0f;
    int32 zoom_ = MaterialFlatZoomUnit;
    // 그림 가운데가 화면 가운데에서 벗어난 만큼(픽셀)이다.
    Vec2d offset_{};
    int32 border_ = 0;
};

} // namespace rocks::editor
