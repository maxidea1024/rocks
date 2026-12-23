#include "SkyCloudMap.h"

#include <Core/Math/MathUtility.h>

namespace rocks::bake_extract {

uint64 SkyCloudMap::WorkingBytes(uint32 resolution) noexcept {
    // 거른 맵은 추적한 맵보다 크지 않고, 거르는 동안 둘이 함께 산다.
    constexpr uint64 Maps = 2;
    return static_cast<uint64>(resolution) * resolution * sizeof(Texel) * Maps;
}

Result<void> SkyCloudMap::Trace(SkyCloudMaterial& material,
                                const render::VolumetricCloudLayer& layer,
                                const render::VolumetricCloudShadowMap& space) noexcept {
    space_ = space;
    const uint32 side = space.tracingResolution;
    size_ = IntVec2(static_cast<int32>(side), static_cast<int32>(side));
    if (auto sized = texels_.TryResize(static_cast<usize>(side) * side); !sized) {
        return sized;
    }

    return material.RunRows(side, [&](uint32 row, render::VolumetricCloudMedium& medium) noexcept {
        const Span<Texel> out(texels_.Data() + static_cast<usize>(row) * side, side);
        return render::TraceVolumetricCloudShadowRow(layer, space_, static_cast<int32>(row), medium,
                                                     out);
    });
}

template <typename TexelOf>
Result<void> SkyCloudMap::Replace(ExtractState& state, const IntVec2& size,
                                  TexelOf&& texelOf) noexcept {
    Array<Texel> filtered(state.allocator);
    const usize width = static_cast<usize>(size.x);
    if (auto sized = filtered.TryResize(width * static_cast<usize>(size.y)); !sized) {
        return sized;
    }

    auto done = RunExtractTasks(state, static_cast<usize>(size.y), [&](usize row) noexcept {
        if (state.cancel.IsCancellationRequested()) {
            return ErrorCode::Cancelled;
        }

        ignis::RunDeterministicBody([&]() noexcept {
            for (int32 x = 0; x < size.x; ++x) {
                filtered[row * width + static_cast<usize>(x)] =
                    texelOf(IntVec2(x, static_cast<int32>(row)));
            }
        });
        return ErrorCode::None;
    });
    if (!done) {
        return done;
    }

    texels_ = Move(filtered);
    size_ = size;
    return Result<void>::Success();
}

Result<void> SkyCloudMap::BuildShadow(ExtractState& state, SkyCloudMaterial& material,
                                      const render::VolumetricCloudLayer& layer,
                                      const render::VolumetricCloudSettings& settings,
                                      const render::VolumetricCloudShadowMap& space) noexcept {
    if (auto traced = Trace(material, layer, space); !traced || HasError(state)) {
        return traced;
    }

    const uint32 iterations = math::Min(settings.shadowMapSpatialFiltering,
                                        render::VolumetricCloudShadowMapMaxSpatialFiltering);
    for (uint32 iteration = 0; iteration < iterations; ++iteration) {
        const IntVec2 size = render::VolumetricCloudShadowFilteredSize(size_);
        if (size.x <= 0 || size.y <= 0) {
            break;
        }

        const auto texelAt = [this](int32 x, int32 y) noexcept -> const Texel& {
            return texels_[static_cast<usize>(y) * static_cast<usize>(size_.x) +
                           static_cast<usize>(x)];
        };
        auto filtered = Replace(state, size, [&](const IntVec2& texel) noexcept {
            const int32 x = texel.x * 2;
            const int32 y = texel.y * 2;
            const Texel quad[4] = {texelAt(x, y), texelAt(x + 1, y), texelAt(x + 1, y + 1),
                                   texelAt(x, y + 1)};
            return render::FilterVolumetricCloudShadowQuad(quad);
        });
        if (!filtered) {
            return filtered;
        }
    }

    return Result<void>::Success();
}

Result<void> SkyCloudMap::BuildSkyAo(ExtractState& state, SkyCloudMaterial& material,
                                     const render::VolumetricCloudLayer& layer,
                                     const render::RenderSkyLightDesc& sky,
                                     const render::VolumetricCloudSettings& settings,
                                     const render::VolumetricCloudShadowMap& space) noexcept {
    auto traced = Trace(material, layer, space);
    if (!traced || HasError(state) || !settings.skyAoFiltering) {
        return traced;
    }

    return Replace(state, size_, [&](const IntVec2& texel) noexcept {
        return render::FilterVolumetricCloudSkyAoTexel(texels_.View(), size_, texel, layer, sky);
    });
}

double SkyCloudMap::Sample(const Vec3d& worldCm, double* opticalDepth) const noexcept {
    return render::SampleVolumetricCloudShadow(texels_.View(), size_, space_.worldToLightClip,
                                               space_.farDepthKm, worldCm, opticalDepth);
}

} // namespace rocks::bake_extract
