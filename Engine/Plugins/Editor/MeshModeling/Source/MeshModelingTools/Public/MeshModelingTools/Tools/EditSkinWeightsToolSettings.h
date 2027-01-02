#pragma once

#include <Base/Types.h>
#include <Core/Memory/Allocator.h>
#include <Core/Text/StringView.h>
#include <CurveAssets/ColorCurveSource.h>
#include <Meta/Annotations.h>
#include <MeshModelingTools/Tools/EditSkinWeightsBrush.h>
#include <MeshModelingTools/Tools/EditSkinWeightsColor.h>
#include <MeshModelingTools/Tools/EditSkinWeightsFalloff.h>
#include <MeshModelingTools/Tools/EditSkinWeightsMode.h>
#include <Object/Object.h>

namespace rocks::editor {

// Edit Skin Weights 도구의 설정이다(Docs/Design/MeshModeling 6.1절 — UE
// USkinWeightsPaintToolProperties). 방식마다 붓의 세기와 줄어듦을 따로 기억한다.
ROCKS_CLASS(Transient)
struct ROCKS_MESHMODELINGTOOLS_API EditSkinWeightsToolSettings final : Object {
    ROCKS_GENERATED_BODY()

    explicit EditSkinWeightsToolSettings(Allocator& allocator) noexcept;

    // mode의 붓과 그 필드의 이름이다("relax").
    const EditSkinWeightsBrush& BrushOf(EditSkinWeightsMode brush) const noexcept;
    static StringView BrushField(EditSkinWeightsMode brush) noexcept;
    // 지금 쓰이는 반지름이다. 나눠 쓰면 radius, 아니면 그 방식의 것이다.
    float RadiusOf(EditSkinWeightsMode brush) const noexcept;
    // 반지름을 나눠 쓸지 바꾼다. 어느 쪽이든 shownMode의 반지름은 그대로다.
    void SetRadiusLinked(bool linked) noexcept;

    // 고른 방식이다.
    ROCKS_PROPERTY(Edit, Category = "Brush", DisplayName = "Brush Mode")
    EditSkinWeightsMode mode = EditSkinWeightsMode::Add;
    ROCKS_PROPERTY(Edit, Category = "Brush", DisplayName = "Falloff Mode")
    EditSkinWeightsFalloff falloffMode = EditSkinWeightsFalloff::Surface;
    ROCKS_PROPERTY(Edit, Category = "Brush")
    bool linksRadius = true;
    ROCKS_PROPERTY(Edit, Category = "Brush", Min = 0.01, SliderMax = 20,
                   Help = "The radius of the brush in scene units.")
    float radius = 20.0f;
    ROCKS_PROPERTY(Edit, Category = "Brush") EditSkinWeightsBrush add;
    ROCKS_PROPERTY(Edit, Category = "Brush") EditSkinWeightsBrush replace;
    ROCKS_PROPERTY(Edit, Category = "Brush") EditSkinWeightsBrush multiply;
    ROCKS_PROPERTY(Edit, Category = "Brush") EditSkinWeightsBrush relax;
    ROCKS_PROPERTY(Edit, Category = "Brush",
                   Help = "When enabled, repeated strokes over the same area continue to smooth. "
                          "When disabled, each stroke produces a single bounded result.")
    bool accumulate = true;

    ROCKS_PROPERTY(Edit, Category = "Mesh Display", DisplayName = "Color Mode")
    EditSkinWeightsColor colorMode = EditSkinWeightsColor::Greyscale;
    // 가중치 0–1의 색이다. 처음에는 같은 간격의 일곱 색이다.
    ROCKS_PROPERTY(Edit, Category = "Mesh Display", DisplayName = "Color Ramp")
    ColorCurveSource colorRamp;

    // 지금 통하는 방식이다(Shift를 누르는 동안 Relax). 도구만 쓴다. 저장도 되돌리기도 하지 않는다.
    ROCKS_NATIVE() EditSkinWeightsMode shownMode = EditSkinWeightsMode::Add;
};

} // namespace rocks::editor
