#include "PolyteDisplacementUpload.h"

#include <Core/Containers/Span.h>
#include <Core/Math/MathUtility.h>
#include <RenderGraph/RenderGraph.h>
#include <Renderer/InstanceCullingGpu.h>
#include <Renderer/PolyteCullGpu.h>
#include <Renderer/PolyteDisplacement.h>
#include <Renderer/PolyteSettings.h>
#include <Renderer/PolyteTessellateGpu.h>
#include <ShaderCore/ShaderParameterTypes.h>
#include <Shared/PolyteTessellationLayout.h>

namespace rocks::render {

namespace {

// 0으로 나누지 않게 하는 두 픽셀 한계의 아래 한계다.
constexpr float SmallestDicedPixels = 0.01f;

} // namespace

Result<GraphBufferView> UploadPolyteDisplacement(RenderGraph& graph, uint32 rows,
                                                 const PolyteSettings& settings,
                                                 const PolyteTessellateInputs& inputs) noexcept {
    namespace layout = polyte_layout;
    auto table = graph.Arena().TryNewArray<shader::ShaderFloat4>(
        usize{rows} * layout::PolyteDisplacementFloat4Count);
    if (!table) {
        return Result<GraphBufferView>::Failure(table.Error());
    }

    const bool shared = inputs.clusters.sharedRows;
    const float diced =
        math::Max(settings.maxPixelsPerEdge * settings.dicingRate, SmallestDicedPixels);
    for (usize index = 0; index < (shared ? usize{1} : inputs.views.Size()); ++index) {
        const PolyteCullCamera& camera = inputs.views[index].current;
        const bool ortho = camera.viewToClip[3][3] >= 1.0f;
        // 거리 1 cm에 있는 1 cm의 픽셀 수다.
        const float pixels =
            shared ? 1.0f : 0.5f * camera.viewToClip[1][1] * static_cast<float>(camera.viewSize.y);
        for (const PolyteDisplacedColumn& column : inputs.columns) {
            RenderMaterialDisplacement displacement = column.displacement;
            if (!settings.tessellation) {
                displacement.magnitude = 0.0f;
            }

            const PolyteDisplacementRow row = MakePolyteDisplacementRow(displacement, pixels);
            shader::ShaderFloat4* const out =
                table.Value().Data() + (index * inputs.clusters.columns + column.column) *
                                           layout::PolyteDisplacementFloat4Count;
            out[0] = shader::ShaderFloat4{row.magnitude, row.center, row.fadeStart, row.fadeEnd};
            out[1] = shader::ShaderFloat4{
                settings.tessellation ? pixels / diced * inputs.dicingQuality : 0.0f,
                ortho ? 1.0f : inputs.views[index].nearPlane, inputs.isShadow ? 1.0f : 0.0f, 0.0f};
        }
    }

    return UploadFloat4Buffer(
        graph, Span<const shader::ShaderFloat4>(table.Value().Data(), table.Value().Size()),
        "PolyteDisplacement");
}

} // namespace rocks::render
