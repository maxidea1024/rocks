#include <World/Component.generated.h>
#include <World/Primitives/PrimitiveComponent.generated.h>
#include <World/SceneComponent.generated.h>
#include <Terrain/Actors/TerrainProxy.generated.h>
#include <Terrain/Actors/TerrainProxy.h>
#include <Terrain/Splines/TerrainSplinePoint.generated.h>
#include <Terrain/Splines/TerrainSplineSegment.generated.h>
#include <Terrain/Splines/TerrainSplinesComponent.generated.h>
#include <Terrain/Splines/TerrainSplinesComponent.h>
#include <Terrain/World/TerrainWorldSubsystem.h>

#include "../TerrainLog.h"

#include <Base/Compiler.h>
#include <Base/InitializerList.h>
#include <Core/Algorithms.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Core/Math/Color.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/Matrix4.h>
#include <Core/Move.h>
#include <Terrain/TerrainAllocator.h>
#include <World/Editor/EditorSpriteIds.h>
#include <World/Primitives/RenderVisualizerLines.h>
#include <World/World.h>

// 한 지형의 spline component다(Docs/Design/Terrain 8.12.2절 — UE ULandscapeSplinesComponent와
// FLandscapeSplinesSceneProxy).
namespace rocks {

namespace {

// 도구 없이 그리는 선의 색이다(UE FLandscapeSplinesSceneProxy의 고르지 않은 spline 색).
constexpr Color TerrainSplineLineColor(0, 192, 48);

// 점의 크기(픽셀)와 선을 카메라 쪽으로 당기는 깊이다(UE).
constexpr float TerrainSplinePointPixels = 6.0f;
constexpr float TerrainSplineLineDepthBias = 0.0001f;

// 감쇠 선의 점선 한 토막의 길이(월드 cm — UE)와 한 줄의 토막 수 상한이다. 아주 긴 줄은 토막을
// 늘린다.
constexpr double TerrainSplineDashLength = 100.0;
constexpr double TerrainSplineMaxDashes = 64.0;

// 좌우 선 사이를 채우는 면의 알파다.
constexpr uint8 TerrainSplineFaceAlpha = 48;

// 점의 그림에서 고르지 않은 것의 색이다.
constexpr Color TerrainSplineIconColor(255, 255, 255);

// 옮길 행렬과 받을 곳이다.
struct SplineLineOutput {
    const Mat4d& toWorld;
    RenderVisualizerLines& lines;

    Result<void> Add(const Vec3d& start, const Vec3d& end, Color color) const noexcept {
        return lines.AddLine(toWorld.TransformPoint(start), toWorld.TransformPoint(end), color,
                             0.0f, TerrainSplineLineDepthBias);
    }

    // 점선이다: 한 토막을 그리고 한 토막을 비운다(UE DrawDashedLine).
    Result<void> AddDashed(const Vec3d& start, const Vec3d& end, Color color) const noexcept {
        const Vec3d from = toWorld.TransformPoint(start);
        const Vec3d line = toWorld.TransformPoint(end) - from;
        const double length = line.Length();
        if (!(length > 0.0) || !math::IsFinite(length)) {
            return Result<void>::Success();
        }

        const double dash =
            math::Max(TerrainSplineDashLength, length / (2.0 * TerrainSplineMaxDashes));
        for (double at = 0.0; at < length; at += 2.0 * dash) {
            const double stop = math::Min(at + dash, length);
            if (auto added =
                    lines.AddLine(from + line * (at / length), from + line * (stop / length), color,
                                  0.0f, TerrainSplineLineDepthBias);
                !added) {
                return added;
            }
        }

        return Result<void>::Success();
    }

    // 네 점의 면이다(a-b와 c-d가 마주 보는 변).
    Result<void> AddFace(const Vec3d& a, const Vec3d& b, const Vec3d& c, const Vec3d& d,
                         Color color) const noexcept {
        const Vec3d corners[] = {toWorld.TransformPoint(a), toWorld.TransformPoint(b),
                                 toWorld.TransformPoint(c), toWorld.TransformPoint(d)};
        color.a = TerrainSplineFaceAlpha;
        auto added = lines.AddTriangle(corners[0], corners[1], corners[2], color);
        return added ? lines.AddTriangle(corners[2], corners[1], corners[3], color) : Move(added);
    }
};

// 폭의 끝과 감쇠의 끝이다.
struct SplineEdge {
    Vec3d side;
    Vec3d falloff;
};

// marks를 count개의 거짓으로 채우고 chosen의 자리만 참으로 한다. 범위 밖은 건너뛴다.
Result<void> MarkSplineIndices(Array<bool>& marks, usize count,
                               Span<const uint32> chosen) noexcept {
    marks.Clear();
    if (auto sized = marks.TryResize(count); !sized) {
        return sized;
    }

    for (bool& mark : marks) {
        mark = false;
    }

    for (const uint32 index : chosen) {
        if (index < count) {
            marks[index] = true;
        }
    }

    return Result<void>::Success();
}

TerrainSplineSocket SplineSocketOf(const TerrainSplineConnection& connection) noexcept {
    return {connection.socketName, connection.socketLocation, connection.socketRotation};
}

// 목록에 남은 객체가 없어진 오류다. 빈 자리와 같게 다룬다.
bool IsGoneSplineObject(ErrorCode error) noexcept {
    return error == ErrorCode::Destroyed || error == ErrorCode::StaleHandle;
}

} // namespace

TerrainSplinesComponent::TerrainSplinesComponent(Allocator& allocator) noexcept
    : PrimitiveComponent(allocator), points(allocator), segments(allocator), selected_(allocator),
      previewPoints_(allocator), previewSegments_(allocator) {
    SetMobility(ComponentMobility::Static);
    InitializeHiddenInGame(true);
    generateOverlapEvents_ = false;
}

TerrainSplinesComponent::~TerrainSplinesComponent() noexcept = default;

ObjectHandle TerrainSplinesComponent::Find(World& world, ObjectHandle terrain) noexcept {
    return world.FindComponent<TerrainSplinesComponent>(terrain);
}

Result<void> TerrainSplinesComponent::CopyNetwork(TerrainSplineNetwork& out) const noexcept {
    out.points.Clear();
    out.segments.Clear();
    World& world = GetWorld();
    for (const ObjectHandle handle : points.View()) {
        TerrainSplinePointValues values;
        values.isMissing = true;
        if (!handle.IsNull()) {
            auto read = world.With<TerrainSplinePoint>(
                handle, [](TerrainSplinePoint& point) noexcept { return point.Values(); });
            if (read) {
                values = Move(read.Value());
            } else if (!IsGoneSplineObject(read.Error())) {
                return Result<void>::Failure(read.Error());
            }
        }

        if (auto added = out.points.TryPushBack(values); !added) {
            return added;
        }
    }

    const auto indexOf = [this](ObjectHandle point) noexcept {
        const usize index = point.IsNull() ? points.Size() : points.IndexOf(point);
        return index == points.Size() ? TerrainSplineSegmentValues::NoPoint
                                      : static_cast<uint32>(index);
    };
    for (const ObjectHandle handle : segments.View()) {
        TerrainSplineSegmentValues values;
        if (!handle.IsNull()) {
            auto read = world.With<TerrainSplineSegment>(
                handle, [&](TerrainSplineSegment& segment) noexcept -> Result<void> {
                    auto meshes = segment.ShareMeshes();
                    if (!meshes) {
                        return Result<void>::Failure(meshes.Error());
                    }

                    values.startPoint = indexOf(segment.start.point.Handle());
                    values.endPoint = indexOf(segment.end.point.Handle());
                    values.startTangentLength = segment.start.tangentLength;
                    values.endTangentLength = segment.end.tangentLength;
                    values.startSocket = SplineSocketOf(segment.start);
                    values.endSocket = SplineSocketOf(segment.end);
                    values.layerName = segment.layerName;
                    values.raisesTerrain = segment.raisesTerrain;
                    values.lowersTerrain = segment.lowersTerrain;
                    values.randomSeed = segment.randomSeed;
                    values.meshes = Move(meshes.Value());
                    return Result<void>::Success();
                });
            if (!read && !IsGoneSplineObject(read.Error())) {
                return Result<void>::Failure(read.Error());
            }
        }

        if (auto added = out.segments.TryPushBack(values); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

Result<const TerrainSplineShape*> TerrainSplinesComponent::Shape() const noexcept {
    using Out = Result<const TerrainSplineShape*>;
    TerrainSplineNetwork network;
    if (auto copied = CopyNetwork(network); !copied) {
        return Out::Failure(copied.Error());
    }

    if (hasShape_ && network.IsSame(shapeNetwork_)) {
        return Out::Success(&shape_);
    }

    hasShape_ = false;
    ++shapeRevision_;
    InvalidateBounds();
    if (auto built = shape_.Build(network); !built) {
        return Out::Failure(built.Error());
    }

    // 유한하지 않은 값이 있으면 자기 자신과 다르다. 그래도 같은 값을 프레임마다 다시 경고하지 않게
    // 빠진 수가 달라졌을 때만 알린다.
    const usize skipped = shape_.SkippedCount();
    if (skipped != 0 && skipped != skippedReported_) {
        Log::Warning(
            terrain::LogTerrain,
            "Terrain splines: {Count} points or segments have missing points or values that "
            "are not finite; they are ignored",
            static_cast<uint64>(skipped));
    }

    skippedReported_ = skipped;
    shapeNetwork_ = Move(network);
    hasShape_ = true;
    return Out::Success(&shape_);
}

Result<void> TerrainSplinesComponent::ShowForTool(Span<const ObjectHandle> selected,
                                                  const TerrainSplineIconStyle& icon) noexcept {
    Array<ObjectHandle> next(TerrainAllocator());
    if (auto copied = next.TryAppend(selected); !copied) {
        return copied;
    }

    algo::Sort(Span<ObjectHandle>(next.Data(), next.Size()), &ObjectHandleLess);
    selected_ = Move(next);
    icon_ = icon;
    isShownForTool_ = true;
    return Result<void>::Success();
}

void TerrainSplinesComponent::HideForTool() noexcept {
    isShownForTool_ = false;
    selected_.Reset();
    EndToolPreview();
}

Result<void> TerrainSplinesComponent::PreviewForTool(const TerrainSplineNetwork& network,
                                                     Span<const uint32> selectedPoints,
                                                     Span<const uint32> selectedSegments) noexcept {
    auto made = previewShape_.Build(network);
    if (made) {
        made = MarkSplineIndices(previewPoints_, network.points.Size(), selectedPoints);
    }

    if (made) {
        made = MarkSplineIndices(previewSegments_, network.segments.Size(), selectedSegments);
    }

    if (!made) {
        EndToolPreview();
        return made;
    }

    hasPreview_ = true;
    InvalidateBounds();
    return made;
}

void TerrainSplinesComponent::EndToolPreview() noexcept {
    previewShape_.Clear();
    previewPoints_.Clear();
    previewSegments_.Clear();
    if (hasPreview_) {
        hasPreview_ = false;
        InvalidateBounds();
    }
}

bool TerrainSplinesComponent::IsPointHighlighted(usize point) const noexcept {
    return hasPreview_ ? isShownForTool_ && previewPoints_[point]
                       : IsSelectedForTool(points[point]);
}

bool TerrainSplinesComponent::IsSegmentHighlighted(usize segment) const noexcept {
    return hasPreview_ ? isShownForTool_ && previewSegments_[segment]
                       : IsSelectedForTool(segments[segment]);
}

bool TerrainSplinesComponent::IsSelectedForTool(ObjectHandle object) const noexcept {
    return isShownForTool_ &&
           algo::BinarySearch(selected_.View(), object, &ObjectHandleLess) != algo::NotFound;
}

AssetId TerrainSplinesComponent::VisualizerSprite() const noexcept {
    return isShownForTool_ ? editor_sprites::TerrainSplinePoint : AssetId{};
}

Result<void>
TerrainSplinesComponent::CollectVisualizerLines(RenderVisualizerLines& out) const noexcept {
    auto built = hasPreview_ ? Result<const TerrainSplineShape*>::Success(&previewShape_) : Shape();
    if (!built) {
        return Result<void>::Failure(built.Error());
    }

    const TerrainSplineShape& shape = *built.Value();
    const Mat4d toWorld = WorldMatrix();
    const SplineLineOutput output{toWorld, out};
    for (usize index = 0; index < shape.PointCount(); ++index) {
        const TerrainSplineCurvePoint* const point = shape.Point(index);
        if (point == nullptr) {
            continue;
        }

        const bool isSelected = IsPointHighlighted(index);
        const Color color = isSelected ? out.SelectionColor() : TerrainSplineLineColor;
        const Vec3d center = toWorld.TransformPoint(point->center);
        const Span<const TerrainSplineCurvePoint> sides = shape.PointSides(index);
        if (auto added = out.AddPoint(center, color, TerrainSplinePointPixels); !added) {
            return added;
        }

        // 메시가 있으면 이어진 자리마다 폭의 선이 하나다.
        for (const TerrainSplineCurvePoint& section : sides) {
            if (auto added = output.Add(section.left, section.right, color); !added) {
                return added;
            }

            if (!isShownForTool_) {
                continue;
            }

            for (const auto& [side, falloff] : {SplineEdge{section.left, section.falloffLeft},
                                                SplineEdge{section.right, section.falloffRight}}) {
                if (auto added = output.AddDashed(falloff, side, color); !added) {
                    return added;
                }
            }
        }

        if (!isShownForTool_) {
            continue;
        }

        if (!(icon_.halfSize > 0.0)) {
            continue;
        }

        if (auto added = out.AddSprite(center + Vec3d(0.0, 0.0, icon_.height), icon_.halfSize,
                                       isSelected ? color : TerrainSplineIconColor);
            !added) {
            return added;
        }
    }

    for (usize segment = 0; segment < shape.SegmentCount(); ++segment) {
        const Span<const TerrainSplineCurvePoint> line = shape.SegmentPoints(segment);
        const Color color =
            IsSegmentHighlighted(segment) ? out.SelectionColor() : TerrainSplineLineColor;
        for (usize index = 1; index < line.Size(); ++index) {
            const TerrainSplineCurvePoint& from = line[index - 1];
            const TerrainSplineCurvePoint& to = line[index];
            for (Vec3d TerrainSplineCurvePoint::* const side :
                 {&TerrainSplineCurvePoint::center, &TerrainSplineCurvePoint::left,
                  &TerrainSplineCurvePoint::right}) {
                if (auto added = output.Add(from.*side, to.*side, color); !added) {
                    return added;
                }
            }

            if (!isShownForTool_) {
                continue;
            }

            for (Vec3d TerrainSplineCurvePoint::* const side :
                 {&TerrainSplineCurvePoint::falloffLeft, &TerrainSplineCurvePoint::falloffRight}) {
                if (auto added = output.AddDashed(from.*side, to.*side, color); !added) {
                    return added;
                }
            }

            if (auto added = output.AddFace(from.left, from.right, to.left, to.right, color);
                !added) {
                return added;
            }
        }
    }

    return Result<void>::Success();
}

Result<void> TerrainSplinesComponent::OnRegister() noexcept {
    auto registered = PrimitiveComponent::OnRegister();
    if (registered) {
        RequestLayerUpdate();
    }

    return registered;
}

void TerrainSplinesComponent::OnUnregister() noexcept {
    if (HasWorld()) {
        RequestLayerUpdate();
    }

    PrimitiveComponent::OnUnregister();
}

void TerrainSplinesComponent::RequestLayerUpdate() noexcept {
#if ROCKS_WITH_EDITOR_DATA
    World& world = GetWorld();
    auto* subsystem = world.GetSubsystem<TerrainWorldSubsystem>();
    if (subsystem == nullptr) {
        return;
    }

    // 지형이 아니거나 부서지는 Actor는 갱신할 지형이 없다.
    auto terrain = world.With<TerrainProxy>(
        GetOwner(), [](const TerrainProxy& proxy) noexcept { return proxy.terrainGuid; });
    if (terrain) {
        (void)subsystem->RequestSplineUpdate(terrain.Value());
    }
#endif
}

bool TerrainSplinesComponent::TryLocalBounds(ComponentBounds& local) const noexcept {
    local = ComponentBounds{};
    // 모양을 만들 수 없으면(할당 실패) 원점이다. 그리기가 같은 오류를 알린다.
    auto built = hasPreview_ ? Result<const TerrainSplineShape*>::Success(&previewShape_) : Shape();
    if (built && !built.Value()->Bounds().IsEmpty()) {
        const Box<double>& box = built.Value()->Bounds();
        local.origin = (box.min + box.max) * 0.5;
        local.boxExtent = (box.max - box.min) * 0.5;
        local.sphereRadius = local.boxExtent.Length();
    }

    return true;
}

bool TerrainSplinesComponent::WantsSystemState(SystemStateKind kind) const noexcept {
    return kind == SystemStateKind::Render || PrimitiveComponent::WantsSystemState(kind);
}

Result<void> TerrainSplinesComponent::CreateSystemState(SystemStateKind kind) noexcept {
    return kind == SystemStateKind::Render
               ? visualizer_.Create(GetWorld(), Handle(), RenderVisualizerKind::Lines)
               : PrimitiveComponent::CreateSystemState(kind);
}

void TerrainSplinesComponent::DestroySystemState(SystemStateKind kind) noexcept {
    if (kind != SystemStateKind::Render) {
        PrimitiveComponent::DestroySystemState(kind);
        return;
    }

    visualizer_.Destroy(HasWorld() ? &GetWorld() : nullptr);
}

} // namespace rocks
