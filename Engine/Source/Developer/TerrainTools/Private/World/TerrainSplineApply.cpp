// SplineComponent 하나를 지형에 적용하기(Docs/Design/Terrain 8.12.7절).
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../Spline/TerrainSplineRaster.h"
#include "../TerrainToolsLog.h"
#include "TerrainEditLayerOpsShared.h"
#include "TerrainLayerWeights.h"
#include "TerrainSculptAccess.h"
#include "TerrainStrokeValues.h"

#include <Base/InitializerList.h>
#include <Core/Containers/Array.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Core/Guid.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/Matrix4.h>
#include <Core/Math/Shapes.h>
#include <Core/Move.h>
#include <Core/Text/NamePool.h>
#include <Terrain/Actors/Terrain.generated.h>
#include <Terrain/Actors/Terrain.h>
#include <Terrain/EditLayers/TerrainEditLayer.generated.h>
#include <Terrain/EditLayers/TerrainEditLayer.h>
#include <Terrain/Splines/TerrainSplineGeometry.h>
#include <Terrain/TerrainAllocator.h>
#include <Terrain/TerrainEngineAssetIds.h>
#include <Terrain/World/TerrainInfo.h>
#include <Terrain/World/TerrainMergeKind.h>
#include <Terrain/World/TerrainWorldSubsystem.h>
#include <TerrainTools/Sculpt/TerrainLayerHeights.h>
#include <TerrainTools/World/TerrainBrushSpace.h>
#include <TerrainTools/World/TerrainSplineApply.h>
#include <TerrainTools/World/TerrainWorldEdit.h>
#include <World/Spline/SplineComponent.generated.h>
#include <World/Spline/SplineComponent.h>
#include <World/World.h>

namespace rocks {

namespace {

// 나눈 점 수의 상한이다. 점 하나가 200 byte를 넘고, 아주 먼 key가 메모리를 다 쓰는 것을 막는다.
constexpr double SplineApplyMaxPoints = 1048576.0;

Result<IntRect> SplineApplyFailed(const Guid& terrain, StringView what, ErrorCode error) noexcept {
    Log::Error(LogTerrainTools,
               "Terrain {Terrain} spline could not be applied: failed to {What}: {Error}", terrain,
               what, ErrorCodeName(error));
    return Result<IntRect>::Failure(error);
}

// 이름이 name인 edit layer의 GUID다. 같은 이름이 여럿이면 가장 아래 것이다(UE).
Result<Guid> SplineApplyFindLayer(World& world, const Guid& terrainGuid, ObjectHandle owner,
                                  Name name) noexcept {
    return world.With<Terrain>(owner, [&](Terrain& terrain) noexcept -> Result<Guid> {
        for (const ObjectHandle layer : terrain.editLayers.View()) {
            if (layer.IsNull()) {
                continue;
            }

            bool isFound = false;
            auto guid = world.With<TerrainEditLayer>(layer, [&](TerrainEditLayer& value) noexcept {
                isFound = value.name == name;
                return value.guid;
            });
            if (!guid || isFound) {
                return guid;
            }
        }

        NameLease holder;
        Log::Error(LogTerrainTools,
                   "Terrain {Terrain} spline could not be applied: it has no edit layer named "
                   "\"{Layer}\"",
                   terrainGuid, TerrainLayerOpsNameText(world, name, holder));
        return Result<Guid>::Failure(ErrorCode::NotFound);
    });
}

// layerInfo로 칠해도 되는지다: 지형의 목록에 있거나 구멍 layer다.
bool SplineApplyCanPaint(const TerrainInfo& info, const AssetId& layerInfo) noexcept {
    if (layerInfo == EngineTerrainHoleLayerId) {
        return true;
    }

    for (usize index = 0; index < info.LayerCount(); ++index) {
        if (info.LayerAt(index).layerInfo == layerInfo) {
            return true;
        }
    }

    return false;
}

// 곡선을 나눠 지형 좌표의 점으로 만든다.
Result<void> SplineApplyPoints(World& world, ObjectHandle spline, const Transform& terrainToWorld,
                               const TerrainSplineApplyArgs& args,
                               Array<TerrainSplineCurvePoint>& points) noexcept {
    auto toTerrain = terrainToWorld.ToMatrix().TryInverse();
    if (!toTerrain) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    TerrainSplineProfile profile;
    profile.startWidth = profile.startLayerWidth = args.startWidth;
    profile.endWidth = profile.endLayerWidth = args.endWidth;
    profile.startLeftFalloff = profile.startRightFalloff = args.startSideFalloff;
    profile.endLeftFalloff = profile.endRightFalloff = args.endSideFalloff;
    profile.startLeftLayerFalloff = profile.startRightLayerFalloff = args.startSideFalloff;
    profile.endLeftLayerFalloff = profile.endRightLayerFalloff = args.endSideFalloff;
    profile.startRollDegrees = args.startRoll;
    profile.endRollDegrees = args.endRoll;
    return world.With<SplineComponent>(
        spline, [&](SplineComponent& component) noexcept -> Result<void> {
            const InterpCurve<Vec3d>& curve = component.PositionCurve();
            double count = static_cast<double>(curve.PointCount());
            for (usize index = 1; index < curve.PointCount(); ++index) {
                const double interval = static_cast<double>(curve.GetPoint(index).inValue) -
                                        static_cast<double>(curve.GetPoint(index - 1).inValue);
                count += math::Max(interval, 0.0) * static_cast<double>(args.subdivisions);
            }

            if (!(count <= SplineApplyMaxPoints)) {
                return Result<void>::Failure(ErrorCode::InvalidArgument);
            }

            if (auto sampled = SampleTerrainSplineCurve(curve, args.subdivisions, profile, points);
                !sampled) {
                return sampled;
            }

            MoveTerrainSplinePoints(Span<TerrainSplineCurvePoint>(points.Data(), points.Size()),
                                    component.WorldMatrix() * toTerrain.Value());
            for (const TerrainSplineCurvePoint& point : points) {
                if (!point.HasFiniteEdges()) {
                    return Result<void>::Failure(ErrorCode::InvalidArgument);
                }
            }

            return Result<void>::Success();
        });
}

// 점들이 덮는 정점 가운데 extent 안의 것이다(max는 들지 않는다). 칠의 폭은 높이와 같다.
IntRect SplineApplyBounds(const Array<TerrainSplineCurvePoint>& points,
                          const IntRect& extent) noexcept {
    Box<double> bounds = Box<double>::Empty();
    for (const TerrainSplineCurvePoint& point : points) {
        bounds = bounds.ExpandedToInclude(point.falloffLeft).ExpandedToInclude(point.falloffRight);
    }

    if (points.IsEmpty() || bounds.max.x < static_cast<double>(extent.min.x) ||
        bounds.max.y < static_cast<double>(extent.min.y) ||
        bounds.min.x > static_cast<double>(extent.max.x - 1) ||
        bounds.min.y > static_cast<double>(extent.max.y - 1)) {
        return IntRect{};
    }

    const auto inside = [](double value, int32 low, int32 high) noexcept {
        return static_cast<int32>(
            math::Clamp(value, static_cast<double>(low), static_cast<double>(high)));
    };
    return IntRect{IntVec2(inside(math::Floor(bounds.min.x), extent.min.x, extent.max.x - 1),
                           inside(math::Floor(bounds.min.y), extent.min.y, extent.max.y - 1)),
                   IntVec2(inside(math::Ceil(bounds.max.x), extent.min.x, extent.max.x - 1) + 1,
                           inside(math::Ceil(bounds.max.y), extent.min.y, extent.max.y - 1) + 1)};
}

Result<void> SplineApplyMerge(World& world, const Guid& terrain, const IntRect& changed,
                              TerrainMergeKind kind) noexcept {
    return changed.IsEmpty() ? Result<void>::Success()
                             : TerrainSculptAccess::RequestMerges(world, terrain, changed, kind);
}

} // namespace

bool TerrainSplineApplyArgs::IsValid() const noexcept {
    for (const float distance : {startWidth, endWidth, startSideFalloff, endSideFalloff}) {
        if (!math::IsFinite(distance) || distance < 0.0f) {
            return false;
        }
    }

    return math::IsFinite(startRoll) && math::IsFinite(endRoll) && subdivisions >= 1;
}

Result<IntRect> ApplySplineToTerrain(World& world, const Guid& terrainGuid, ObjectHandle spline,
                                     const TerrainSplineApplyArgs& args,
                                     TerrainChangeSink& sink) noexcept {
    using ApplyResult = Result<IntRect>;
    if (!args.IsValid()) {
        return ApplyResult::Failure(ErrorCode::InvalidArgument);
    }

    TerrainWorldSubsystem* const subsystem = world.GetSubsystem<TerrainWorldSubsystem>();
    const TerrainInfo* const info =
        subsystem == nullptr ? nullptr : subsystem->FindInfo(terrainGuid);
    if (info == nullptr || info->Owner().IsNull()) {
        return ApplyResult::Failure(ErrorCode::NotFound);
    }

    const auto layer = SplineApplyFindLayer(world, terrainGuid, info->Owner(), args.editLayer);
    if (!layer) {
        return ApplyResult::Failure(layer.Error());
    }

    if (auto checked = TerrainSculptAccess::Check(world, terrainGuid, layer.Value()); !checked) {
        return ApplyResult::Failure(checked.Error());
    }

    const bool isPainting = !args.paintLayer.IsNull();
    if (isPainting && !SplineApplyCanPaint(*info, args.paintLayer)) {
        return ApplyResult::Failure(ErrorCode::InvalidArgument);
    }

    const Optional<TerrainBrushSpace> space = TerrainBrushSpace::Of(*subsystem, terrainGuid);
    if (!space) {
        return ApplyResult::Failure(ErrorCode::NotFound);
    }

    Array<TerrainSplineCurvePoint> points(TerrainAllocator());
    if (auto made = SplineApplyPoints(world, spline, space->toWorld, args, points); !made) {
        return ApplyResult::Failure(made.Error());
    }

    const IntRect rect = SplineApplyBounds(points, space->extent);
    const bool changesHeights = args.raisesTerrain || args.lowersTerrain;
    if (rect.IsEmpty() || (!changesHeights && !isPainting)) {
        return ApplyResult::Success(IntRect{});
    }

    IntRect changedHeights;
    IntRect changedWeights;
    {
        const TerrainVertexRect vertices = TerrainSculptAccess::Inclusive(rect);
        auto opened = TerrainWorldEdit::Open(world, terrainGuid, vertices, sink);
        if (!opened) {
            return SplineApplyFailed(terrainGuid, "open the terrain", opened.Error());
        }

        // 새 값을 모두 만든 뒤에 쓴다: 읽기 실패는 지형을 바꾸지 않는다.
        Optional<TerrainLayerHeights> heights;
        if (changesHeights) {
            auto read = TerrainLayerHeights::Read(opened.Value(), layer.Value(), rect, false);
            if (!read) {
                return SplineApplyFailed(terrainGuid, "read the heights", read.Error());
            }

            heights = Move(read.Value());
            BlendTerrainSplineHeights(points.View(), args.raisesTerrain, args.lowersTerrain,
                                      vertices, heights->SampleValues());
        }

        Optional<TerrainLayerWeights> weights;
        if (isPainting) {
            auto read =
                TerrainLayerWeights::Read(opened.Value(), layer.Value(), args.paintLayer, rect);
            if (!read) {
                return SplineApplyFailed(terrainGuid, "read the layer weights", read.Error());
            }

            weights = Move(read.Value());
            RasterizeTerrainSplineWeights(points.View(), nullptr, space->extent.min, vertices,
                                          weights->SampleValues());
        }

        if (heights) {
            auto written = heights->Write(opened.Value());
            if (!written) {
                return SplineApplyFailed(terrainGuid, "write the new heights", written.Error());
            }

            changedHeights = written.Value();
        }

        if (weights) {
            auto written = weights->Write(opened.Value());
            if (!written) {
                return SplineApplyFailed(terrainGuid, "write the new layer weights",
                                         written.Error());
            }

            changedWeights = written.Value();
        }
    }

    auto requested =
        SplineApplyMerge(world, terrainGuid, changedHeights, TerrainMergeKind::Heightmap);
    if (requested) {
        requested =
            SplineApplyMerge(world, terrainGuid, changedWeights, TerrainMergeKind::Weightmap);
    }

    if (!requested) {
        return SplineApplyFailed(terrainGuid, "request the merge of a changed component",
                                 requested.Error());
    }

    return ApplyResult::Success(TerrainStrokeValues::Unite(changedHeights, changedWeights));
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
