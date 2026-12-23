#include "SkyCloudColumns.h"

#include <Core/Math/MathUtility.h>
#include <IgnisCore/Texture/BakeCube.h>
#include <Renderer/VolumetricCloudTrace.h>

namespace rocks::bake_extract {

namespace SkyCloudColumns_cpp {

// 격자 한 변의 상한이다(결정 IGD90).
constexpr uint32 MaxSide = 256;
// 먼 표면이 자르는 거리마다의 공중 원근을 읽는 구간 수다(14.13.5절).
constexpr uint32 AerialIntervals = 16;

Vec4 ToEntry(const SkyLayer& layer) noexcept {
    return Vec4(static_cast<float>(layer.luminance.x), static_cast<float>(layer.luminance.y),
                static_cast<float>(layer.luminance.z), static_cast<float>(layer.transmittance));
}

SkyLayer ToLayer(const Vec4& entry) noexcept {
    return SkyLayer{.luminance = Vec3d(entry.x, entry.y, entry.z), .transmittance = entry.w};
}

// 구름 휘도 위에 층을 덮는다. 층은 구름이 있는 몫만큼만 보인다.
Vec3d CoverCloud(const Vec3d& luminance, const Vec3d& transmittance,
                 const SkyLayer& layer) noexcept {
    return render::CoverVolumetricCloud(
        luminance, transmittance,
        Vec4d(layer.luminance.x, layer.luminance.y, layer.luminance.z, layer.transmittance));
}

} // namespace SkyCloudColumns_cpp

SkyCloudColumns::SkyCloudColumns(ExtractState& state, const SkyAir& air, uint32 resolution) noexcept
    : state_(state), air_(air), side_(math::Min(resolution, SkyCloudColumns_cpp::MaxSide)),
      rows_(state.allocator) {
}

uint32 SkyCloudColumns::AerialStride(bool hasTargets) const noexcept {
    if (!state_.atmosphere.present) {
        return 0;
    }

    return hasTargets ? SkyCloudColumns_cpp::AerialIntervals + 2 : 1;
}

uint64 SkyCloudColumns::WorkingBytes(double sampleCount, bool hasTargets) const noexcept {
    const uint64 column =
        sizeof(render::VolumetricCloudColumn) + AerialStride(hasTargets) * sizeof(Vec4) +
        static_cast<uint64>(sampleCount) * sizeof(render::VolumetricCloudColumnSegment);
    return static_cast<uint64>(side_) * side_ * column;
}

Result<void> SkyCloudColumns::Trace(SkyCloudMaterial& material,
                                    const render::VolumetricCloudTraceInput& input, uint32 face,
                                    bool hasTargets) noexcept {
    face_ = face;
    aerialStride_ = AerialStride(hasTargets);
    stopThreshold_ = input.stopTracingTransmittanceThreshold;
    rows_.Clear();
    if (auto reserved = rows_.TryReserve(side_); !reserved) {
        return reserved;
    }

    for (uint32 y = 0; y < side_; ++y) {
        (void)rows_.TryEmplaceBack(state_.allocator);
    }

    return material.RunRows(side_, [&](uint32 y, render::VolumetricCloudMedium& medium) noexcept {
        return TraceRow(medium, input, y);
    });
}

Vec3d SkyCloudColumns::ColumnDirection(uint32 x, uint32 y) const noexcept {
    const double step = 2.0 / side_;
    return bake_texture::BakeCubeDirection(face_, (x + 0.5) * step - 1.0, (y + 0.5) * step - 1.0)
        .NormalizedOr(Vec3d::UnitX());
}

Result<void> SkyCloudColumns::TraceRow(render::VolumetricCloudMedium& medium,
                                       const render::VolumetricCloudTraceInput& input,
                                       uint32 y) noexcept {
    Row& row = rows_[y];
    // 줄이 끝나면 쓴 만큼만 남긴다. 구간은 광선이 매질을 만난 표본에만 있어 보통 훨씬 적다.
    Array<render::VolumetricCloudColumnSegment> segments(state_.allocator);
    if (!row.columns.TryReserve(side_) ||
        !row.aerial.TryResize(static_cast<usize>(side_) * aerialStride_)) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    render::VolumetricCloudTraceInput ray = input;
    for (uint32 x = 0; x < side_; ++x) {
        if (state_.cancel.IsCancellationRequested()) {
            return Result<void>::Failure(ErrorCode::Cancelled);
        }

        ray.direction = ColumnDirection(x, y);
        auto column = render::TraceVolumetricCloudColumn(ray, medium, segments);
        if (!column) {
            return Result<void>::Failure(column.Error());
        }

        (void)row.columns.TryPushBack(column.Value());
        FillAerial(row, x, ray.direction, segments.View());
    }

    if (auto reserved = row.segments.TryReserve(segments.Size()); !reserved) {
        return reserved;
    }

    return row.segments.TryAppend(segments.View());
}

void SkyCloudColumns::FillAerial(
    Row& row, uint32 x, const Vec3d& direction,
    Span<const render::VolumetricCloudColumnSegment> segments) const noexcept {
    using namespace SkyCloudColumns_cpp;
    const render::VolumetricCloudColumn& column = row.columns[x];
    if (aerialStride_ == 0 || !(column.weights > 0.0)) {
        return;
    }

    Vec4* entries = row.aerial.Data() + static_cast<usize>(x) * aerialStride_;
    const render::VolumetricCloudColumnCut whole =
        render::CutVolumetricCloudColumn(column, segments, column.tMaxCm);
    entries[0] = ToEntry(air_.CloudAerial(direction, whole.aerialDistanceCm));
    const double step = (column.tMaxCm - column.tMinCm) / AerialIntervals;
    for (uint32 index = 1; index < aerialStride_; ++index) {
        entries[index] = ToEntry(air_.CloudAerial(direction, column.tMinCm + step * (index - 1)));
    }
}

SkyLayer SkyCloudColumns::AerialOf(const Row& row, uint32 x, double distance,
                                   bool isWhole) const noexcept {
    using namespace SkyCloudColumns_cpp;
    if (aerialStride_ == 0) {
        return {};
    }

    const Vec4* entries = row.aerial.Data() + static_cast<usize>(x) * aerialStride_;
    if (isWhole || aerialStride_ == 1) {
        return ToLayer(entries[0]);
    }

    const render::VolumetricCloudColumn& column = row.columns[x];
    const double range = column.tMaxCm - column.tMinCm;
    const double at = math::Clamp((distance - column.tMinCm) / range, 0.0, 1.0) * AerialIntervals;
    const uint32 index = math::Min(static_cast<uint32>(at), AerialIntervals - 1);
    const SkyLayer nearer = ToLayer(entries[index + 1]);
    const SkyLayer farther = ToLayer(entries[index + 2]);
    const double weight = at - index;
    return SkyLayer{.luminance = nearer.luminance * (1.0 - weight) + farther.luminance * weight,
                    .transmittance =
                        nearer.transmittance * (1.0 - weight) + farther.transmittance * weight};
}

SkyLayer SkyCloudColumns::ColumnFront(uint32 x, uint32 y, double distance) const noexcept {
    using namespace SkyCloudColumns_cpp;
    const Row& row = rows_[y];
    const render::VolumetricCloudColumn& column = row.columns[x];
    if (!column.isTraced) {
        return {};
    }

    const render::VolumetricCloudColumnCut cut =
        render::CutVolumetricCloudColumn(column, row.segments.View(), distance);
    SkyLayer out;
    out.luminance = cut.luminance;
    if (cut.hasMedium) {
        const bool isWhole = distance >= column.tMaxCm;
        out.luminance = CoverCloud(out.luminance, cut.transmittance,
                                   AerialOf(row, x, cut.aerialDistanceCm, isWhole));
        if (state_.fog.present) {
            out.luminance = CoverCloud(out.luminance, cut.transmittance,
                                       air_.Fog(ColumnDirection(x, y), cut.aerialDistanceCm));
        }
    }

    out.transmittance = render::VolumetricCloudGrayTransmittance(cut.transmittance, stopThreshold_);
    return out;
}

SkyLayer SkyCloudColumns::Front(const Vec3d& direction, double distance) const noexcept {
    // 방향으로 면을 고르지 않는다. 가장자리의 광선이 반올림으로 이웃 면에 떨어질 수 있다.
    const Vec3d axes = bake_texture::BakeCubeFaceAxes(face_, direction);
    const auto gridOf = [this, &axes](double value) noexcept {
        const double face = math::Clamp(value / axes.z, -1.0, 1.0);
        return math::Clamp((face + 1.0) * 0.5 * side_ - 0.5, 0.0, side_ - 1.0);
    };
    const double x = gridOf(axes.x);
    const double y = gridOf(axes.y);
    const uint32 left = static_cast<uint32>(x);
    const uint32 top = static_cast<uint32>(y);
    // 덮은 뒤의 값을 섞는다. 자른 값을 먼저 섞으면 구름이 없는 이웃의 거리가 끼어든다.
    SkyLayer out{.luminance = Vec3d(), .transmittance = 0.0};
    for (uint32 corner = 0; corner < 4; ++corner) {
        const uint32 right = corner & 1;
        const uint32 bottom = corner >> 1;
        const double weight =
            (right != 0 ? x - left : 1.0 - (x - left)) * (bottom != 0 ? y - top : 1.0 - (y - top));
        if (!(weight > 0.0)) {
            continue;
        }

        const SkyLayer layer = ColumnFront(left + right, top + bottom, distance);
        out.luminance = out.luminance + layer.luminance * weight;
        out.transmittance += layer.transmittance * weight;
    }

    return out;
}

} // namespace rocks::bake_extract
