#include <Renderer/VirtualShadowVisualizeLabels.h>

#include <Core/Text/StringView.h>

#include "VisualizationLabelWriter.h"

namespace rocks::render {

namespace virtual_shadow_visualize_labels {

void AddMeaning(VisualizationLabelWriter& writer, VirtualShadowVisualization mode) noexcept {
    if (mode == VirtualShadowVisualization::Detail) {
        writer.Title("Virtual Shadow Detail");
        writer.Text("A color for each clipmap level or mip that the pixel reads");
        writer.Text("Dark lines: page borders");
    } else {
        writer.Title("Virtual Shadow Cache");
        writer.Text("Green: kept from an earlier frame");
        writer.Text("Blue: moving objects were drawn in this frame");
        writer.Text("Red: everything was drawn in this frame");
        writer.Text("Yellow: a coarser page is read because the wanted page is missing");
    }

    writer.Text("Purple: no page, gray: no virtual shadow");
}

} // namespace virtual_shadow_visualize_labels

uint32
AddVirtualShadowVisualizationLabels(PostCanvasText& canvas,
                                    const VirtualShadowVisualizationLabels& labels) noexcept {
    if (labels.mode == VirtualShadowVisualization::None) {
        return 0;
    }

    VisualizationLabelWriter writer(canvas);
    virtual_shadow_visualize_labels::AddMeaning(writer, labels.mode);
    writer.Format("Pages {} of {}: new {}, cleared or copied {}, without a page {}",
                  labels.pages.usedPages, labels.pages.poolPages, labels.pages.newPages,
                  labels.pages.initializedPages, labels.pages.failedRequests);
    writer.Format("Resolution bias for a full pool {:.2f}", labels.pages.poolBias);
    writer.Format("Lights {}: coarser for the table limit {}, small {} ({} wait for a redraw)",
                  labels.lights.lights, labels.lights.loweredLights, labels.lights.smallLights,
                  labels.lights.deferredLights);
    return writer.Count();
}

} // namespace rocks::render
