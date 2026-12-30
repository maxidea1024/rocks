#include <EditorViewport/EditorViewportShowFlags.h>

// viewport 표시 항목이다(Docs/Design/RocksStrata 37.20절).
namespace rocks::editor {

namespace {

// 이름은 UE ShowFlagsValues.inl의 것이다.
constexpr EditorViewportShowFlagItem PostProcessShowFlags[] = {
    {EditorViewportShowFlag::ColorGrading,
     Loc("EditorViewport.ShowFlag.ColorGrading", "Color Grading")},
    {EditorViewportShowFlag::DepthOfField,
     Loc("EditorViewport.ShowFlag.DepthOfField", "Depth Of Field")},
    {EditorViewportShowFlag::EyeAdaptation,
     Loc("EditorViewport.ShowFlag.EyeAdaptation", "Eye Adaptation")},
    {EditorViewportShowFlag::Grain, Loc("EditorViewport.ShowFlag.Grain", "Grain")},
    {EditorViewportShowFlag::LensDistortion,
     Loc("EditorViewport.ShowFlag.LensDistortion", "Lens Distortion")},
    {EditorViewportShowFlag::LensFlares, Loc("EditorViewport.ShowFlag.LensFlares", "Lens Flares")},
    {EditorViewportShowFlag::MotionBlur, Loc("EditorViewport.ShowFlag.MotionBlur", "Motion Blur")},
    {EditorViewportShowFlag::SceneColorFringe,
     Loc("EditorViewport.ShowFlag.SceneColorFringe", "Scene Color Fringe")},
    {EditorViewportShowFlag::Vignette, Loc("EditorViewport.ShowFlag.Vignette", "Vignette")},
};
static_assert(sizeof(PostProcessShowFlags) / sizeof(PostProcessShowFlags[0]) ==
              EditorViewportShowFlagCount);

} // namespace

Span<const EditorViewportShowFlagItem> EditorViewportPostProcessShowFlags() noexcept {
    return PostProcessShowFlags;
}

void ApplyEditorViewportShowFlags(const EditorViewportShowFlags& flags,
                                  render::ViewDesc& view) noexcept {
    const auto keep = [&flags](EditorViewportShowFlag flag, bool& value) noexcept {
        value = value && flags.IsShown(flag);
    };
    keep(EditorViewportShowFlag::ColorGrading, view.colorGrading);
    keep(EditorViewportShowFlag::DepthOfField, view.depthOfField);
    keep(EditorViewportShowFlag::EyeAdaptation, view.eyeAdaptation);
    keep(EditorViewportShowFlag::Grain, view.filmGrain);
    keep(EditorViewportShowFlag::LensDistortion, view.lensDistortion);
    keep(EditorViewportShowFlag::LensFlares, view.lensFlares);
    keep(EditorViewportShowFlag::MotionBlur, view.motionBlur);
    keep(EditorViewportShowFlag::SceneColorFringe, view.sceneColorFringe);
    keep(EditorViewportShowFlag::Vignette, view.vignette);
}

} // namespace rocks::editor
