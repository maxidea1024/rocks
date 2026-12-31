#include "ValleyRoadSplines.h"

#include "ValleyFiles.h"
#include "ValleyRoadStrips.h"

#include <Base/InitializerList.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/Matrix4.h>
#include <Core/Optional.h>
#include <Object/AssetId.h>
#include <Terrain/EditLayers/TerrainSplineLayer.generated.h>
#include <Terrain/EditLayers/TerrainSplineLayer.h>
#include <Terrain/Splines/TerrainSplinePointValues.h>
#include <Terrain/Splines/TerrainSplineSegmentValues.h>
#include <Terrain/TerrainAllocator.h>
#include <Terrain/TerrainHeightCodec.h>
#include <Terrain/TerrainSettings.h>
#include <TerrainTools/Edit/TerrainDiscardChangeSink.h>
#include <TerrainTools/Spline/TerrainSplineEdit.h>
#include <TerrainTools/Spline/TerrainSplineLayerUpdate.h>
#include <TerrainTools/Spline/TerrainSplineModulationSource.h>
#include <TerrainTools/Spline/TerrainSplineUpdateOutcome.h>
#include <TerrainTools/World/TerrainEditLayerOps.h>
#include <World/World.h>

namespace sandbox {

using namespace rocks;

namespace {

constexpr LogCategory LogValleyRoads{"Sandbox.Valley"};

constexpr double CentimetersPerMeter = 100.0;

// 길의 단면이다(cm, valley_roads.py의 SHELF, TRACK, VERGE와 같다). 평평한 자리는 땅의 칸(4 m)
// 하나를 넘게 넓어 길 위의 삼각형이 모두 평평하고, 칠은 그 가운데의 자갈만 덮는다.
constexpr float ShelfHalfWidth = 900.0f;
constexpr float TrackHalfWidth = 260.0f;
constexpr float TrackFalloff = 450.0f;
constexpr float EndFalloff = 2000.0f;

// 병합한 땅이 길과 이만큼까지 달라도 된다: 높이(m)와 칠(255가 모두 칠한 것)이다.
constexpr double HeightTolerance = 0.25;
constexpr double LeastTrack = 0.95 * 255.0;

// 칠 층에 감쇠 변조가 없다.
class NoModulation final : public TerrainSplineModulationSource {
public:
    Result<const TerrainSplineModulation*> Find(const AssetId& layerInfo) noexcept override {
        (void)layerInfo;
        return Result<const TerrainSplineModulation*>::Success(nullptr);
    }
};

const char* IssueText(TerrainSplineLayerIssueKind kind) noexcept {
    switch (kind) {
    case TerrainSplineLayerIssueKind::UnknownLayer:
        return "the terrain has no such layer";
    case TerrainSplineLayerIssueKind::NoLayerInfo:
        return "the layer has no layer info";
    case TerrainSplineLayerIssueKind::BadTiling:
        return "the falloff modulation has no usable tiling";
    case TerrainSplineLayerIssueKind::UnreadableModulation:
        return "the falloff modulation could not be read";
    }

    return "unknown";
}

Result<void> Fail(const char* what, ErrorCode error) noexcept {
    Log::Error(LogValleyRoads, "The roads could not {What} ({Error})", StringView(what),
               ErrorCodeName(error));
    return Result<void>::Failure(error);
}

// 조절점과 구간을 edit에 더한다.
Result<void> AddRoads(TerrainSplineEdit& edit, const ValleyRoads& roads, const Name& track,
                      Span<const AssetId> meshes) noexcept {
    using Meshes = TerrainSplineShared<TerrainSplineSegmentMeshes>;
    auto strips = ValleyRoadMeshes(meshes);
    if (!strips) {
        return Fail("describe their strips", strips.Error());
    }

    auto fences = ValleyFenceMeshes(meshes);
    if (!fences) {
        return Fail("describe their fence", fences.Error());
    }

    const auto toLocal = edit.ComponentToWorld().TryInverse();
    if (!toLocal) {
        return Fail("use the transform of the terrain", ErrorCode::InvalidArgument);
    }

    TerrainSplinePointValues values;
    values.width = ShelfHalfWidth;
    // 배율이 0–1이라 가장 넓은 폭을 기준으로 두고 점마다 좌우의 배율로 줄인다.
    values.sideFalloff = ValleyRoadPoint::WidestSide;
    values.layerWidthRatio = TrackHalfWidth / ShelfHalfWidth;
    values.leftSideLayerFalloffFactor = TrackFalloff / ValleyRoadPoint::WidestSide;
    values.rightSideLayerFalloffFactor = TrackFalloff / ValleyRoadPoint::WidestSide;
    values.endFalloff = EndFalloff;
    for (const ValleyRoadPoint& point : roads.points) {
        // 지형은 돌지 않으므로 회전은 그대로다.
        values.location = toLocal.Value().TransformPoint(point.location);
        values.rotation = point.rotation;
        values.leftSideFalloffFactor = point.leftSide / ValleyRoadPoint::WidestSide;
        values.rightSideFalloffFactor = point.rightSide / ValleyRoadPoint::WidestSide;
        if (auto added = edit.AddPoint(values); !added) {
            return Fail("add a control point", added.Error());
        }
    }

    for (const ValleyRoadSegment& segment : roads.segments) {
        auto joined = edit.Join(segment.start, segment.end);
        if (!joined) {
            return Fail("join two control points", joined.Error());
        }

        // 이은 구간은 이웃의 옵션을 물려받으므로 늘 다시 정한다.
        const bool shapes = segment.kind != ValleyRoadKind::Fence;
        TerrainSplineSegmentValues options = edit.Network().segments[joined.Value()];
        options.layerName = shapes ? track : Name{};
        options.raisesTerrain = shapes;
        options.lowersTerrain = shapes;
        options.meshes = segment.kind == ValleyRoadKind::Road ? strips.Value()
                         : shapes                             ? Meshes()
                                                              : fences.Value();
        if (auto set = edit.SetSegment(joined.Value(), options); !set) {
            return Fail("set a segment", set.Error());
        }
    }

    return Result<void>::Success();
}

// 땅의 칸 안에서 네 정점을 섞은 값이다. x와 y는 정점 단위다.
template <class TValue>
double Between(const ValleyLand& land, double x, double y, const TValue& valueAt) noexcept {
    const double last = static_cast<double>(land.size - 2);
    const usize column = static_cast<usize>(math::Clamp(x, 0.0, last));
    const usize row = static_cast<usize>(math::Clamp(y, 0.0, last));
    const double alongX = x - static_cast<double>(column);
    const double alongY = y - static_cast<double>(row);
    const usize size = static_cast<usize>(land.size);
    const usize first = row * size + column;
    const double low = valueAt(first) * (1.0 - alongX) + valueAt(first + 1) * alongX;
    const double high = valueAt(first + size) * (1.0 - alongX) + valueAt(first + size + 1) * alongX;
    return low * (1.0 - alongY) + high * alongY;
}

} // namespace

Result<void> SpawnValleyRoads(World& world, ObjectHandle terrain, const Guid& terrainGuid,
                              const ValleyRoads& roads, const Name& track,
                              Span<const AssetId> meshes) noexcept {
    TerrainDiscardChangeSink sink;
    const TerrainSettings settings(TerrainAllocator());
    // 이름은 종류의 기본 이름이다.
    if (auto layer = CreateTerrainEditLayer(world, terrain, ObjectTypeIdOf<TerrainSplineLayer>(),
                                            NullOpt, settings, sink);
        !layer) {
        return Fail("add their edit layer", layer.Error());
    }

    auto opened = TerrainSplineEdit::Open(world, terrain, nullptr);
    if (!opened) {
        return Fail("open the splines of the terrain", opened.Error());
    }

    if (auto added = AddRoads(opened.Value(), roads, track, meshes); !added) {
        return added;
    }

    if (auto applied = opened.Value().Apply(sink); !applied) {
        return Fail("write their splines", applied.Error());
    }

    NoModulation modulation;
    TerrainSplineUpdateOutcome outcome;
    if (auto updated = TerrainSplineLayerUpdate::Process(world, terrainGuid, modulation, outcome);
        !updated) {
        return Fail("shape the ground", updated.Error());
    }

    // 층의 문제는 성공으로 끝나고 여기에만 적힌다.
    for (const TerrainSplineLayerIssue& issue : outcome.issues) {
        Log::Error(LogValleyRoads, "The roads could not paint their gravel: {Reason}",
                   StringView(IssueText(issue.kind)));
    }

    if (!outcome.issues.IsEmpty() || outcome.heightComponents == 0 ||
        outcome.weightComponents == 0) {
        return Fail("shape and paint the ground", ErrorCode::InvalidArgument);
    }

    Log::Info(LogValleyRoads,
              "{Points} control points and {Segments} segments shaped {Heights} and painted "
              "{Weights} terrain components",
              roads.points.Size(), roads.segments.Size(), outcome.heightComponents,
              outcome.weightComponents);
    return Result<void>::Success();
}

Result<void> CheckValleyRoads(const ValleyLand& ground, const ValleyRoads& roads) noexcept {
    const double cell = static_cast<double>(ground.cell);
    const double half = static_cast<double>(ground.size - 1) * 0.5;
    const Array<uint8>& track = ground.weights[ValleyLayerCount - 1];
    double worstHeight = 0.0;
    double leastTrack = 255.0;
    uint32 highPoint = 0;
    uint32 barePoint = 0;
    for (const ValleyRoadSegment& segment : roads.segments) {
        if (segment.kind != ValleyRoadKind::Road) {
            continue;
        }

        for (const uint32 number : {segment.start, segment.end}) {
            const Vec3d at = roads.points[number].location * (1.0 / CentimetersPerMeter);
            const double x = at.x / cell + half;
            const double y = at.y / cell + half;
            const double height = Between(ground, x, y, [&](usize vertex) noexcept {
                return static_cast<double>(
                           TerrainHeightCodec::ToLocalHeight(ground.heights[vertex])) *
                       cell;
            });
            const double painted = Between(ground, x, y, [&](usize vertex) noexcept {
                return static_cast<double>(track[vertex]);
            });
            if (math::Abs(height - at.z) > math::Abs(worstHeight)) {
                worstHeight = height - at.z;
                highPoint = number;
            }

            if (painted < leastTrack) {
                leastTrack = painted;
                barePoint = number;
            }
        }
    }

    const Vec3d& high = roads.points[highPoint].location;
    const Vec3d& bare = roads.points[barePoint].location;
    Log::Info(LogValleyRoads,
              "The ground is at most {Height} m off the roads (point {HighPoint} at {HighX}, "
              "{HighY}) and the least gravel is {Track} of 255 (point {BarePoint} at {BareX}, "
              "{BareY})",
              worstHeight, highPoint, high.x, high.y, leastTrack, barePoint, bare.x, bare.y);
    return math::Abs(worstHeight) <= HeightTolerance && leastTrack >= LeastTrack
               ? Result<void>::Success()
               : Fail("find their own shape and gravel in the ground", ErrorCode::InvalidArgument);
}

} // namespace sandbox
