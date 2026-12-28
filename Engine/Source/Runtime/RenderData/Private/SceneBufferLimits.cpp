#include <Base/NumericLimits.h>
#include <Core/Math/MathUtility.h>
#include <RenderData/SceneBufferLimits.h>
#include <Shared/GpuSceneLayout.h>

namespace rocks::render {

uint32 SceneBufferElementLimit(uint64 texelBufferElements, uint64 bufferBytes) noexcept {
    constexpr uint64 Float4Bytes = 16;
    constexpr uint64 Most = NumericLimits<uint32>::Max();
    return static_cast<uint32>(
        math::Min(math::Min(texelBufferElements, bufferBytes / Float4Bytes), Most));
}

uint32 SceneInstanceLimit(uint64 texelBufferElements, uint64 bufferBytes) noexcept {
    return SceneBufferElementLimit(texelBufferElements, bufferBytes) / GpuSceneInstanceFloat4Count;
}

} // namespace rocks::render
