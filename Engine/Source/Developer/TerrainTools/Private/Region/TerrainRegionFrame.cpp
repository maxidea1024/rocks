// 영역 상자의 좌표와 Region 붓(Docs/Design/Terrain 8.9.7절).
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Error.h>
#include <Core/Math/MathUtility.h>
#include <TerrainTools/Brush/TerrainBrushValues.h>
#include <TerrainTools/Region/TerrainRegionBox.h>
#include <TerrainTools/Region/TerrainRegionFrame.h>
#include <TerrainTools/World/TerrainBrushSpace.h>

namespace rocks {

namespace {

// World 좌표를 거치며 생긴 오차로 정점이나 샘플이 하나 더 들지 않게 하는 여유(정점)다.
constexpr double RegionFrameTolerance = 1.0e-5;
// int32로 바꾸어도 되는 샘플 수다.
constexpr double RegionFrameMaxSamples = 2147483647.0;

int32 RegionFrameSamples(double size) noexcept {
    const double count = math::Ceil(size - RegionFrameTolerance);
    return static_cast<int32>(math::Clamp(count, 1.0, RegionFrameMaxSamples));
}

// 한 축에서 상자가 덮는 정점의 [첫, 끝)이다. extent 밖은 자른다.
void RegionFrameSpan(double center, double reach, int32 low, int32 end, int32& outLow,
                     int32& outEnd) noexcept {
    const double first =
        math::Clamp(math::Ceil(center - reach), static_cast<double>(low), static_cast<double>(end));
    const double last = math::Clamp(math::Floor(center + reach) + 1.0, static_cast<double>(low),
                                    static_cast<double>(end));
    outLow = static_cast<int32>(first);
    outEnd = static_cast<int32>(last);
}

} // namespace

Result<TerrainRegionFrame> TerrainRegionFrame::Of(const TerrainRegionBox& box,
                                                  const TerrainBrushSpace& space) noexcept {
    using FrameResult = Result<TerrainRegionFrame>;
    const double spacing = space.VertexSpacing();
    const double heightScale = math::Abs(space.toWorld.scale.z);
    const bool isValid = math::IsFinite(box.yaw) && math::IsFinite(box.size.x) &&
                         math::IsFinite(box.size.y) && math::IsFinite(box.size.z) &&
                         box.size.z > 0.0 && spacing > 0.0 && heightScale > 0.0;
    if (!isValid) {
        return FrameResult::Failure(ErrorCode::InvalidArgument);
    }

    auto local = space.toWorld.TryInverseTransformPoint(box.location);
    if (!local) {
        return FrameResult::Failure(local.Error());
    }

    const Vec3d& base = local.Value();
    if (!math::IsFinite(base.x) || !math::IsFinite(base.y) || !math::IsFinite(base.z)) {
        return FrameResult::Failure(ErrorCode::InvalidArgument);
    }

    const double angle = math::DegreesToRadians(math::UnwindDegrees(box.yaw));
    TerrainRegionFrame frame;
    frame.center = Vec2d(base.x, base.y);
    frame.axisX = Vec2d(math::Cos(angle), math::Sin(angle));
    frame.size = Vec2d(math::Max(math::Abs(box.size.x) / spacing, 1.0),
                       math::Max(math::Abs(box.size.y) / spacing, 1.0));
    frame.flipsX = box.size.x < 0.0;
    frame.flipsY = box.size.y < 0.0;
    frame.baseHeight = base.z;
    frame.heightRange = box.size.z / heightScale;
    return FrameResult::Success(frame);
}

Vec2d TerrainRegionFrame::ToBox(const Vec2d& vertex) const noexcept {
    const double x = vertex.x - center.x;
    const double y = vertex.y - center.y;
    return Vec2d(x * axisX.x + y * axisX.y, y * axisX.x - x * axisX.y);
}

Vec2d TerrainRegionFrame::ToVertex(const Vec2d& inBox) const noexcept {
    return Vec2d(center.x + inBox.x * axisX.x - inBox.y * axisX.y,
                 center.y + inBox.x * axisX.y + inBox.y * axisX.x);
}

IntVec2 TerrainRegionFrame::SampleCount() const noexcept {
    return IntVec2(RegionFrameSamples(size.x), RegionFrameSamples(size.y));
}

Vec2d TerrainRegionFrame::SampleVertex(IntVec2 sample, IntVec2 samples) const noexcept {
    return ToVertex(Vec2d(((sample.x + 0.5) / samples.x - 0.5) * size.x,
                          ((sample.y + 0.5) / samples.y - 0.5) * size.y));
}

Vec2d TerrainRegionFrame::SampleAt(const Vec2d& vertex, IntVec2 samples) const noexcept {
    const Vec2d inBox = ToBox(vertex);
    const double x = flipsX ? -inBox.x : inBox.x;
    const double y = flipsY ? -inBox.y : inBox.y;
    return Vec2d((x / size.x + 0.5) * samples.x - 0.5, (y / size.y + 0.5) * samples.y - 0.5);
}

IntRect TerrainRegionFrame::Vertices(const IntRect& extent) const noexcept {
    const double halfX = size.x * 0.5;
    const double halfY = size.y * 0.5;
    const double reachX = math::Abs(axisX.x) * halfX + math::Abs(axisX.y) * halfY;
    const double reachY = math::Abs(axisX.y) * halfX + math::Abs(axisX.x) * halfY;
    IntRect rect;
    RegionFrameSpan(center.x, reachX, extent.min.x, extent.max.x, rect.min.x, rect.max.x);
    RegionFrameSpan(center.y, reachY, extent.min.y, extent.max.y, rect.min.y, rect.max.y);
    return rect.IsEmpty() ? IntRect{} : rect;
}

Result<void> TerrainRegionFrame::Evaluate(bool isSmooth, float falloff, const IntRect& extent,
                                          TerrainBrushValues& out) const noexcept {
    if (!(falloff >= 0.0f && falloff <= 1.0f)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const IntRect rect = Vertices(extent);
    if (auto reset = out.Reset(rect); !reset || rect.IsEmpty()) {
        return reset;
    }

    const double halfX = size.x * 0.5;
    const double halfY = size.y * 0.5;
    // 상자의 Y를 X의 크기로 늘여 정사각형에서 잰다(UE).
    const double stretch = size.x / size.y;
    const double fade = isSmooth ? halfX * static_cast<double>(falloff) : 0.0;
    const double solid = halfX - fade;
    float* value = out.values.Data();
    for (int32 y = rect.min.y; y < rect.max.y; ++y) {
        for (int32 x = rect.min.x; x < rect.max.x; ++x, ++value) {
            const Vec2d inBox = ToBox(Vec2d(static_cast<double>(x), static_cast<double>(y)));
            const double acrossX = math::Abs(inBox.x);
            const double acrossY = math::Abs(inBox.y);
            if (acrossX >= halfX - RegionFrameTolerance ||
                acrossY >= halfY - RegionFrameTolerance) {
                continue;
            }

            *value = 1.0f;
            const double stretchedY = acrossY * stretch;
            const double length = math::Sqrt(acrossX * acrossX + stretchedY * stretchedY);
            // fade가 0보다 크고 length가 solid(0 이상)보다 크면 length로 나누어도 된다.
            if (fade <= 0.0 || length <= solid) {
                continue;
            }

            const double ratioX =
                1.0 - math::Clamp((acrossX - solid * acrossX / length) / fade, 0.0, 1.0);
            const double ratioY =
                1.0 - math::Clamp((stretchedY - solid * stretchedY / length) / fade, 0.0, 1.0);
            const double ratio = ratioX * ratioY;
            *value = static_cast<float>(ratio * ratio * (3.0 - 2.0 * ratio));
        }
    }

    return Result<void>::Success();
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
