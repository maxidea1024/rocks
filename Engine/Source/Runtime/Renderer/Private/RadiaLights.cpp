#include <Renderer/RadiaLights.h>

#include <Renderer/LightGrid.h>
#include <Renderer/RenderLightTable.h>

namespace rocks::render {

static_assert(PathTracingLightScaleCell < ForwardLightFloat4Count);

namespace {

bool TracesPaths(RadiaLightUse use) noexcept {
    return use == RadiaLightUse::PathTracing || use == RadiaLightUse::PathTracingInAtmosphere;
}

bool LightsRadiaSurfaces(const RenderLightDesc& desc, RadiaLightUse use) noexcept {
    const bool shines = desc.diffuseScale > 0.0f ||
                        (use != RadiaLightUse::SurfaceCache && desc.specularScale > 0.0f);
    const bool reaches = TracesPaths(use) || desc.indirectLightingScale > 0.0f;
    return shines && reaches && desc.color.MaxComponent() > 0.0;
}

void PackRadiaLight(RenderLightDesc desc, const Vec3d& color, const Vec3d& cameraLocation,
                    RadiaLightUse use, shader::ShaderFloat4* out) noexcept {
    const float indirect = desc.indirectLightingScale;
    const bool separate = TracesPaths(use);
    desc.color = separate ? color : color * static_cast<double>(indirect);
    PackForwardLightData(desc, cameraLocation, out, false);
    if (separate) {
        out[PathTracingLightScaleCell].z = indirect;
    }
}

Result<void> CollectRadiaLights(const RenderLightTable& lights, const ForwardLightAtlasSlots& slots,
                                Span<const uint32> directional, const Vec3d& cameraLocation,
                                uint32 maxEntries, RadiaLightUse use, RadiaLights& out) noexcept {
    const usize limit = maxEntries / ForwardLightFloat4Count;
    const usize directionalCount = directional.Size() < limit ? directional.Size() : limit;
    for (uint32 row = 0; row < lights.RowCount(); ++row) {
        if (!lights.IsRowAlive(row) || lights.Desc(row).kind == RenderLightKind::Directional ||
            !LightsRadiaSurfaces(lights.Desc(row), use)) {
            continue;
        }

        if (directionalCount + out.local.Size() >= limit) {
            ++out.dropped;
            continue;
        }

        if (auto pushed = out.local.TryPushBack(row); !pushed) {
            return pushed;
        }
    }

    const usize count = directionalCount + out.local.Size();
    if (auto resized = out.data.TryResize(count * ForwardLightFloat4Count); !resized) {
        return resized;
    }

    // 대기를 지나는 그림자 광선이 투과율을 곱한다. 땅에서의 투과율을 미리 곱하지 않는다.
    const bool outside = use == RadiaLightUse::PathTracingInAtmosphere;
    for (usize index = 0; index < directionalCount; ++index) {
        const uint32 row = directional[index];
        const Vec3d color = outside ? lights.Desc(row).color : lights.LightingColor(row);
        PackRadiaLight(lights.Desc(row), color, cameraLocation, use,
                       &out.data[index * ForwardLightFloat4Count]);
    }

    for (usize index = 0; index < out.local.Size(); ++index) {
        const RenderLightDesc& desc = lights.Desc(out.local[index]);
        PackRadiaLight(desc, desc.color, cameraLocation, use,
                       &out.data[(directionalCount + index) * ForwardLightFloat4Count]);
    }

    out.count = static_cast<uint32>(count);
    ForwardLightRows rows;
    rows.directional = directional.Left(directionalCount);
    rows.local = out.local.View();
    rows.cameraLocation = cameraLocation;
    rows.indirectLighting = !TracesPaths(use);
    rows.atmosphereTransmittance = !outside;
    return AppendForwardLightRecords(lights, slots, rows, maxEntries, out.data, out.records);
}

} // namespace

Result<void> BuildRadiaLights(const RenderLightTable& lights, const ForwardLightAtlasSlots& slots,
                              Span<const uint32> directional, const Vec3d& cameraLocation,
                              uint32 maxEntries, RadiaLights& out, RadiaLightUse use) noexcept {
    out.Clear();
    auto collected =
        CollectRadiaLights(lights, slots, directional, cameraLocation, maxEntries, use, out);
    if (!collected) {
        out.Clear();
    }

    return collected;
}

} // namespace rocks::render
