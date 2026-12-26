#include "PreviewPostProcess.h"

#include <RenderData/ViewDesc.h>

namespace rocks::editor {

void TurnOffPreviewPostProcessing(render::ViewDesc& view) noexcept {
    view.lensFlares = false;
    view.colorGrading = false;
    view.depthOfField = false;
    view.motionBlur = false;
    view.vignette = false;
    view.filmGrain = false;
    view.sceneColorFringe = false;
}

} // namespace rocks::editor
