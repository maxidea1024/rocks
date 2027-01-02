#include <Core/Math/Color.h>
#include <MeshModelingTools/Tools/EditSkinWeightsToolSettings.generated.h>
#include <MeshModelingTools/Tools/EditSkinWeightsToolSettings.h>

namespace rocks::editor {

namespace edit_skin_weights_settings_file {

constexpr float MultiplyStrength = 0.9f;

// 같은 간격으로 놓는 선형 색이다(UE FWeightColorSettings).
constexpr LinearColor RampColors[] = {{0.8f, 0.4f, 0.8f}, {0.0f, 0.0f, 0.5f}, {0.2f, 0.2f, 1.0f},
                                      {0.0f, 1.0f, 0.0f}, {1.0f, 1.0f, 0.0f}, {1.0f, 0.65f, 0.0f},
                                      {1.0f, 0.0f, 0.0f}};
constexpr usize RampColorCount = sizeof(RampColors) / sizeof(RampColors[0]);

} // namespace edit_skin_weights_settings_file

using namespace edit_skin_weights_settings_file;

EditSkinWeightsToolSettings::EditSkinWeightsToolSettings(Allocator& allocator) noexcept
    : add(allocator), replace(allocator), multiply(allocator, MultiplyStrength), relax(allocator),
      colorRamp(allocator) {
    for (usize index = 0; index < RampColorCount; ++index) {
        const float time = static_cast<float>(index) / static_cast<float>(RampColorCount - 1);
        const LinearColor& color = RampColors[index];
        // 할당하지 못한 색은 빠진다. 색 띠가 덜 나올 뿐이다.
        (void)colorRamp.r.TryAddKey(time, color.r);
        (void)colorRamp.g.TryAddKey(time, color.g);
        (void)colorRamp.b.TryAddKey(time, color.b);
    }
}

const EditSkinWeightsBrush&
EditSkinWeightsToolSettings::BrushOf(EditSkinWeightsMode brush) const noexcept {
    switch (brush) {
    case EditSkinWeightsMode::Replace:
        return replace;
    case EditSkinWeightsMode::Multiply:
        return multiply;
    case EditSkinWeightsMode::Relax:
        return relax;
    case EditSkinWeightsMode::Add:
        break;
    }

    return add;
}

StringView EditSkinWeightsToolSettings::BrushField(EditSkinWeightsMode brush) noexcept {
    switch (brush) {
    case EditSkinWeightsMode::Replace:
        return "replace";
    case EditSkinWeightsMode::Multiply:
        return "multiply";
    case EditSkinWeightsMode::Relax:
        return "relax";
    case EditSkinWeightsMode::Add:
        break;
    }

    return "add";
}

float EditSkinWeightsToolSettings::RadiusOf(EditSkinWeightsMode brush) const noexcept {
    return linksRadius ? radius : BrushOf(brush).radius;
}

void EditSkinWeightsToolSettings::SetRadiusLinked(bool linked) noexcept {
    if (linked == linksRadius) {
        return;
    }

    if (linked) {
        radius = BrushOf(shownMode).radius;
    } else {
        EditSkinWeightsBrush* const brushes[] = {&add, &replace, &multiply, &relax};
        for (EditSkinWeightsBrush* const brush : brushes) {
            brush->radius = radius;
        }
    }

    linksRadius = linked;
}

} // namespace rocks::editor
