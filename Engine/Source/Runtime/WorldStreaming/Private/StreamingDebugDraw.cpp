#include "StreamingDebugDraw.h"

#include <Core/Math/MathUtility.h>
#include <World/Debug/DebugDraw.h>

namespace rocks::detail {

namespace {

constexpr Color WantedCellColor{128, 128, 128, 255};
constexpr Color SourceColor = Color::White();
constexpr int32 VolumeSegments = 64;
// 내용 상자가 칸과 같은 셀에서도 층 색의 선이 상태 색의 선을 가리지 않게 안으로 들이는 거리(cm)다.
constexpr double LayerBoxInset = 5.0;
constexpr double FullAngle = 360.0;

void DrawBox(World& world, const Box<double>& box, Color color) noexcept {
    DrawDebugBox(world, (box.min + box.max) * 0.5, (box.max - box.min) * 0.5, color);
}

// 한 축의 반 길이가 LayerBoxInset보다 짧으면 그 축은 줄이지 않는다.
Box<double> InsetBox(const Box<double>& box) noexcept {
    const Vec3d half = (box.max - box.min) * 0.5;
    const Vec3d inset(half.x > LayerBoxInset ? LayerBoxInset : 0.0,
                      half.y > LayerBoxInset ? LayerBoxInset : 0.0,
                      half.z > LayerBoxInset ? LayerBoxInset : 0.0);
    return Box<double>(box.min + inset, box.max - inset);
}

// XY 평면에서 axis를 radians만큼 돌린 방향이다.
Vec3d TurnedAxis(const Vec3d& axis, double radians) noexcept {
    const double cosine = math::Cos(radians);
    const double sine = math::Sin(radians);
    return Vec3d(axis.x * cosine - axis.y * sine, axis.x * sine + axis.y * cosine, axis.z);
}

} // namespace

Color StreamingCellStateColor(StreamingCellState state) noexcept {
    switch (state) {
    case StreamingCellState::Loading:
        return Color::Yellow();
    case StreamingCellState::Loaded:
        return Color::Blue();
    case StreamingCellState::Activated:
        return Color::Green();
    case StreamingCellState::Failed:
        return Color::Red();
    case StreamingCellState::Unloaded:
        break;
    }

    return WantedCellColor;
}

void DrawStreamingCell(World& world, const StreamingCellInfo& cell, bool is2D,
                       StreamingCellState state, StreamingDebugDrawMode mode,
                       const Optional<Color>& layerColor) noexcept {
    Box<double> bounds = cell.cellBounds;
    if (is2D) {
        bounds.min.z = cell.contentBounds.min.z;
        bounds.max.z = cell.contentBounds.max.z;
    }

    const Color color = StreamingCellStateColor(state);
    DrawBox(world, bounds, color);
    if (mode != StreamingDebugDrawMode::CellsAndSources) {
        return;
    }

    if (layerColor) {
        DrawBox(world, InsetBox(cell.contentBounds), layerColor.Value());
    } else {
        DrawBox(world, cell.contentBounds, color);
    }
}

void DrawStreamingVolume(World& world, const StreamingVolume& volume) noexcept {
    if (volume.angle < FullAngle) {
        const double half = math::DegreesToRadians(volume.angle * 0.5);
        // 셀 판정처럼 XY 평면에서 돌린 방향으로 호를 잇는다. 축이 기울어도 두 변과 만난다.
        const auto pointAt = [&volume, half](int32 segment) noexcept {
            const double part = static_cast<double>(segment) / VolumeSegments;
            return volume.center +
                   TurnedAxis(volume.axis, half * (part * 2.0 - 1.0)) * volume.radius;
        };
        DrawDebugLine(world, volume.center, pointAt(0), SourceColor);
        DrawDebugLine(world, volume.center, pointAt(VolumeSegments), SourceColor);
        for (int32 segment = 0; segment < VolumeSegments; ++segment) {
            DrawDebugLine(world, pointAt(segment), pointAt(segment + 1), SourceColor);
        }

        return;
    }

    if (volume.ignoresHeight) {
        DrawDebugCircle(world, volume.center, volume.radius, VolumeSegments, SourceColor, false,
                        -1.0f, DebugDepthGroup::World, 0.0f, Vec3d(1.0, 0.0, 0.0),
                        Vec3d(0.0, 1.0, 0.0), false);
        return;
    }

    DrawDebugSphere(world, volume.center, static_cast<float>(volume.radius), VolumeSegments / 4,
                    SourceColor);
}

} // namespace rocks::detail
