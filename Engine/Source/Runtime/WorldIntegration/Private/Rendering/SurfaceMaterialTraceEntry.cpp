#include <WorldIntegration/Rendering/SurfaceMaterialTraceEntry.h>

#include <RenderData/RenderSurfaceMaterialTrace.h>

namespace rocks {

Result<void> SurfaceMaterialTraceEntry::Decode(Span<const uint8> pixel) noexcept {
    auto decoded = render::DecodeSurfaceMaterialTrace(pixel);
    if (!decoded) {
        return Result<void>::Failure(decoded.Error());
    }

    const render::SurfaceMaterialTraceAnswer& answer = decoded.Value();
    if (!answer.hit) {
        return Result<void>::Success();
    }

    if (answer.draw >= draws.Size() || answer.output > draws[answer.draw].materialCount) {
        return Result<void>::Failure(ErrorCode::CorruptData);
    }

    const SurfaceMaterialTraceDraw& draw = draws[answer.draw];
    result.hit = true;
    result.component = draw.component;
    result.section = draw.section;
    // 출력 번호는 1부터다. 0은 어느 출력도 0보다 크지 않다는 뜻이다.
    if (answer.output != 0) {
        result.physicalMaterial = physicalMaterials[draw.firstMaterial + answer.output - 1];
    }

    return Result<void>::Success();
}

void SurfaceMaterialTraceEntry::ClearResult() noexcept {
    const uint32 request = result.request;
    result = SceneSurfaceMaterialTraceResult{};
    result.request = request;
}

} // namespace rocks
