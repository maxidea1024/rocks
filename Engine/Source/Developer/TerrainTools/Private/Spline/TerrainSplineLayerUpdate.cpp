// spline edit layer를 spline에서 다시 만든다(Docs/Design/Terrain 8.12.3절).
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../TerrainToolsLog.h"
#include "TerrainSplineRaster.h"

#include <Base/NumericLimits.h>
#include <Core/Containers/Array.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Core/Guid.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/Matrix4.h>
#include <Core/Math/Shapes.h>
#include <Core/Move.h>
#include <Terrain/Actors/Terrain.generated.h>
#include <Terrain/Edit/TerrainComponentEditData.h>
#include <Terrain/Edit/TerrainEditLayerData.h>
#include <Terrain/Edit/TerrainEditLayerWeights.h>
#include <Terrain/EditLayers/TerrainEditLayer.generated.h>
#include <Terrain/EditLayers/TerrainSplineLayer.generated.h>
#include <Terrain/EditLayers/TerrainSplineLayer.h>
#include <Terrain/Splines/TerrainSplineNetwork.h>
#include <Terrain/Splines/TerrainSplineShape.h>
#include <Terrain/Splines/TerrainSplinesComponent.generated.h>
#include <Terrain/Splines/TerrainSplinesComponent.h>
#include <Terrain/TerrainAllocator.h>
#include <Terrain/TerrainHeightCodec.h>
#include <Terrain/World/TerrainInfo.h>
#include <Terrain/World/TerrainMergeKind.h>
#include <Terrain/World/TerrainWorldSubsystem.h>
#include <TerrainTools/Edit/TerrainDiscardChangeSink.h>
#include <TerrainTools/Merge/TerrainAlphaCodec.h>
#include <TerrainTools/Spline/TerrainSplineLayerUpdate.h>
#include <TerrainTools/Spline/TerrainSplineModulation.h>
#include <TerrainTools/Spline/TerrainSplineModulationSource.h>
#include <TerrainTools/World/TerrainWorldEdit.h>
#include <World/World.h>

namespace rocks {

namespace {

// 칠 layer를 쓰지 않는 segment의 번호다.
constexpr usize SplineNoLayer = NumericLimits<usize>::Max();

// spline이 칠하는 칠 layer 하나다.
struct SplinePaintLayer {
    AssetId layerInfo;
    // null이면 코사인 감쇠다.
    const TerrainSplineModulation* modulation = nullptr;
    // 변조를 읽지 못했다: 평면을 그대로 둔다.
    bool keepsWeights = false;
};

// 지형 정점 좌표로 옮긴 segment 하나다. 점은 SplineRasterInput::points의 [begin, end)다.
struct SplineRasterSegment {
    usize begin = 0;
    usize end = 0;
    // 높이와 칠의 감쇠 끝을 모두 담는 정점 범위다(양 끝 포함, 정수로 넓힌 double).
    Vec2d minimum;
    Vec2d maximum;
    bool raises = false;
    bool lowers = false;
    Name layerName;
    // SplineRasterInput::layers의 번호다.
    usize layer = SplineNoLayer;
};

struct SplineRasterInput {
    Array<TerrainSplineCurvePoint> points{TerrainAllocator()};
    Array<SplineRasterSegment> segments{TerrainAllocator()};
    Array<SplinePaintLayer> layers{TerrainAllocator()};
    IntVec2 terrainMinimum;

    Span<const TerrainSplineCurvePoint>
    SegmentPoints(const SplineRasterSegment& segment) const noexcept {
        return Span<const TerrainSplineCurvePoint>(points.Data() + segment.begin,
                                                   segment.end - segment.begin);
    }
};

// component 하나의 새 데이터다.
struct SplineComponentChange {
    usize component = 0;
    bool changesHeights = false;
    bool changesWeights = false;
    Array<uint16> heights{TerrainAllocator()};
    Array<uint16> heightAlpha{TerrainAllocator()};
    Array<TerrainEditLayerWeights> weights{TerrainAllocator()};
};

Result<void> SplineAddIssue(TerrainSplineUpdateOutcome& outcome, TerrainSplineLayerIssueKind kind,
                            Name layerName, ErrorCode error = ErrorCode::None) noexcept {
    const TerrainSplineLayerIssue issue{kind, layerName, error};
    return outcome.issues.Contains(issue) ? Result<void>::Success()
                                          : outcome.issues.TryPushBack(issue);
}

// layerName의 칠 layer를 input.layers에서 찾거나 더한다. 칠하지 않으면 SplineNoLayer다.
Result<usize> SplineFindLayer(const TerrainInfo& info, Name layerName,
                              TerrainSplineModulationSource& source, SplineRasterInput& input,
                              TerrainSplineUpdateOutcome& outcome) noexcept {
    using Out = Result<usize>;
    if (layerName.IsNone()) {
        return Out::Success(SplineNoLayer);
    }

    const TerrainInfoLayer* const found = info.FindLayer(layerName);
    if (found == nullptr || found->layerInfo.IsNull()) {
        const auto kind = found == nullptr ? TerrainSplineLayerIssueKind::UnknownLayer
                                           : TerrainSplineLayerIssueKind::NoLayerInfo;
        if (auto added = SplineAddIssue(outcome, kind, layerName); !added) {
            return Out::Failure(added.Error());
        }

        return Out::Success(SplineNoLayer);
    }

    for (usize index = 0; index < input.layers.Size(); ++index) {
        if (input.layers[index].layerInfo == found->layerInfo) {
            return Out::Success(index);
        }
    }

    SplinePaintLayer layer;
    layer.layerInfo = found->layerInfo;
    auto modulation = source.Find(layer.layerInfo);
    Result<void> noted = Result<void>::Success();
    if (!modulation) {
        layer.keepsWeights = true;
        noted = SplineAddIssue(outcome, TerrainSplineLayerIssueKind::UnreadableModulation,
                               layerName, modulation.Error());
    } else if (modulation.Value() != nullptr && !modulation.Value()->IsValid()) {
        layer.keepsWeights = true;
        noted = SplineAddIssue(outcome, TerrainSplineLayerIssueKind::UnreadableModulation,
                               layerName, ErrorCode::CorruptData);
    } else if (modulation.Value() != nullptr && modulation.Value()->HasBadTiling()) {
        noted = SplineAddIssue(outcome, TerrainSplineLayerIssueKind::BadTiling, layerName);
    } else {
        layer.modulation = modulation.Value();
    }

    if (!noted) {
        return Out::Failure(noted.Error());
    }

    if (auto added = input.layers.TryPushBack(layer); !added) {
        return Out::Failure(added.Error());
    }

    return Out::Success(input.layers.Size() - 1);
}

// segment 하나의 점들을 지형 좌표로 옮겨 input에 더한다.
Result<void> SplineAddSegment(Span<const TerrainSplineCurvePoint> points, const Mat4d& toTerrain,
                              SplineRasterSegment segment, SplineRasterInput& input) noexcept {
    segment.begin = input.points.Size();
    if (auto added = input.points.TryAppend(points); !added) {
        return added;
    }

    segment.end = input.points.Size();
    MoveTerrainSplinePoints(Span<TerrainSplineCurvePoint>(input.points.Data() + segment.begin,
                                                          segment.end - segment.begin),
                            toTerrain);
    Box<double> bounds = Box<double>::Empty();
    for (const TerrainSplineCurvePoint& point : input.SegmentPoints(segment)) {
        bounds = bounds.ExpandedToInclude(point.left)
                     .ExpandedToInclude(point.right)
                     .ExpandedToInclude(point.falloffLeft)
                     .ExpandedToInclude(point.falloffRight)
                     .ExpandedToInclude(point.layerLeft)
                     .ExpandedToInclude(point.layerRight)
                     .ExpandedToInclude(point.layerFalloffLeft)
                     .ExpandedToInclude(point.layerFalloffRight);
    }

    segment.minimum = Vec2d(math::Floor(bounds.min.x), math::Floor(bounds.min.y));
    segment.maximum = Vec2d(math::Ceil(bounds.max.x), math::Ceil(bounds.max.y));
    return input.segments.TryPushBack(segment);
}

// 지형의 spline을 지형 좌표의 segment로 만든다. spline이 없으면 segment가 없다.
Result<void> SplineReadSegments(World& world, TerrainWorldSubsystem& subsystem,
                                const TerrainInfo& info, SplineRasterInput& input) noexcept {
    const ObjectHandle component = TerrainSplinesComponent::Find(world, info.Owner());
    IntVec2 minimum;
    IntVec2 maximum;
    if (component.IsNull() || !info.ComponentBounds(minimum, maximum)) {
        return Result<void>::Success();
    }

    input.terrainMinimum =
        IntVec2(minimum.x * info.ComponentSizeQuads(), minimum.y * info.ComponentSizeQuads());
    const Optional<Transform> frame = subsystem.TerrainToWorld(info.TerrainGuid());
    if (!frame) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    auto toLocal = frame->ToMatrix().TryInverse();
    if (!toLocal) {
        Log::Error(LogTerrainTools,
                   "Terrain {Terrain} splines cannot be applied: the terrain transform has no "
                   "inverse",
                   info.TerrainGuid());
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    return world.With<TerrainSplinesComponent>(
        component, [&](TerrainSplinesComponent& splines) noexcept -> Result<void> {
            TerrainSplineNetwork network;
            if (auto copied = splines.CopyNetwork(network); !copied) {
                return copied;
            }

            auto shape = splines.Shape();
            if (!shape) {
                return Result<void>::Failure(shape.Error());
            }

            const Mat4d toTerrain = splines.WorldMatrix() * toLocal.Value();
            for (usize index = 0; index < network.segments.Size(); ++index) {
                const Span<const TerrainSplineCurvePoint> points =
                    shape.Value()->SegmentPoints(index);
                if (points.IsEmpty()) {
                    continue;
                }

                const TerrainSplineSegmentValues& values = network.segments[index];
                SplineRasterSegment segment;
                segment.raises = values.raisesTerrain;
                segment.lowers = values.lowersTerrain;
                segment.layerName = values.layerName;
                if (auto added = SplineAddSegment(points, toTerrain, segment, input); !added) {
                    return added;
                }
            }

            return Result<void>::Success();
        });
}

// segment마다 칠할 layer를 찾는다. 변조를 묻는 동안 에셋이 열릴 수 있어 World 객체를 빌리지 않은
// 채 부른다.
Result<void> SplineReadLayers(const TerrainInfo& info, TerrainSplineModulationSource& source,
                              SplineRasterInput& input,
                              TerrainSplineUpdateOutcome& outcome) noexcept {
    for (SplineRasterSegment& segment : input.segments) {
        auto layer = SplineFindLayer(info, segment.layerName, source, input, outcome);
        if (!layer) {
            return Result<void>::Failure(layer.Error());
        }

        segment.layer = layer.Value();
    }

    return Result<void>::Success();
}

bool SplineTouches(const SplineRasterSegment& segment, const TerrainVertexRect& rect) noexcept {
    return segment.minimum.x <= static_cast<double>(rect.max.x) &&
           segment.maximum.x >= static_cast<double>(rect.min.x) &&
           segment.minimum.y <= static_cast<double>(rect.max.y) &&
           segment.maximum.y >= static_cast<double>(rect.min.y);
}

template <class T>
Result<void> SplineFill(Array<T>& values, usize count, T value) noexcept {
    if (auto sized = values.TryResize(count); !sized) {
        return sized;
    }

    for (T& entry : values) {
        entry = value;
    }

    return Result<void>::Success();
}

template <class T>
Span<T> SplineSpan(Array<T>& values) noexcept {
    return Span<T>(values.Data(), values.Size());
}

template <class T>
bool SplineSame(const Array<T>& left, const Array<T>& right) noexcept {
    if (left.Size() != right.Size()) {
        return false;
    }

    for (usize index = 0; index < left.Size(); ++index) {
        if (left[index] != right[index]) {
            return false;
        }
    }

    return true;
}

// rect의 새 높이와 height alpha를 change에 만든다. 마커가 있는 정점이 없으면 alpha 평면은 비운다.
Result<void> SplineMakeHeights(const SplineRasterInput& input, const TerrainVertexRect& rect,
                               usize vertices, SplineComponentChange& change) noexcept {
    Array<uint8> flags(TerrainAllocator());
    if (auto filled = SplineFill(change.heights, vertices, TerrainHeightCodec::DefaultHeight);
        !filled) {
        return filled;
    }

    if (auto filled =
            SplineFill(change.heightAlpha, vertices, TerrainAlphaCodec::PackedOpaqueAdditive);
        !filled) {
        return filled;
    }

    if (auto filled = SplineFill(flags, vertices, uint8{0}); !filled) {
        return filled;
    }

    const TerrainSplineHeightPlanes planes{SplineSpan(change.heights),
                                           SplineSpan(change.heightAlpha), SplineSpan(flags)};
    for (const SplineRasterSegment& segment : input.segments) {
        if (SplineTouches(segment, rect)) {
            RasterizeTerrainSplineHeights(input.SegmentPoints(segment), segment.raises,
                                          segment.lowers, rect, planes);
        }
    }

    // 마커가 없는 정점은 평면이 없을 때와 같은 값이다: 이웃 component와 겹친 정점이 같아야 한다.
    bool hasAlpha = false;
    for (usize vertex = 0; vertex < vertices; ++vertex) {
        uint16& alpha = change.heightAlpha[vertex];
        alpha = flags[vertex] == 0 ? uint16{0} : static_cast<uint16>(alpha | flags[vertex]);
        hasAlpha = hasAlpha || alpha != 0;
    }

    if (!hasAlpha) {
        change.heightAlpha.Clear();
    }

    return Result<void>::Success();
}

// rect의 새 weight 평면들을 change에 만든다. 있던 평면의 순서를 지키고 새 것은 뒤에 붙인다. 모두
// 0인 평면은 없다.
Result<void> SplineMakeWeights(const SplineRasterInput& input, const TerrainEditLayerData& current,
                               const TerrainVertexRect& rect, usize vertices,
                               SplineComponentChange& change) noexcept {
    const auto add = [&](usize layer) noexcept -> Result<void> {
        const SplinePaintLayer& paint = input.layers[layer];
        if (paint.keepsWeights) {
            const TerrainEditLayerWeights* const kept = current.FindWeights(paint.layerInfo);
            if (kept == nullptr) {
                return Result<void>::Success();
            }

            TerrainEditLayerWeights copy;
            copy.layerInfo = kept->layerInfo;
            if (auto copied = copy.weights.TryAppend(kept->weights.View()); !copied) {
                return copied;
            }

            if (auto copied = copy.alpha.TryAppend(kept->alpha.View()); !copied) {
                return copied;
            }

            return change.weights.TryPushBack(Move(copy));
        }

        bool isTouched = false;
        for (const SplineRasterSegment& segment : input.segments) {
            isTouched = isTouched || (segment.layer == layer && SplineTouches(segment, rect));
        }

        if (!isTouched) {
            return Result<void>::Success();
        }

        TerrainEditLayerWeights plane;
        plane.layerInfo = paint.layerInfo;
        if (auto filled = SplineFill(plane.weights, vertices, uint8{0}); !filled) {
            return filled;
        }

        for (const SplineRasterSegment& segment : input.segments) {
            if (segment.layer == layer && SplineTouches(segment, rect)) {
                RasterizeTerrainSplineWeights(input.SegmentPoints(segment), paint.modulation,
                                              input.terrainMinimum, rect,
                                              SplineSpan(plane.weights));
            }
        }

        for (const uint8 weight : plane.weights) {
            if (weight != 0) {
                return change.weights.TryPushBack(Move(plane));
            }
        }

        return Result<void>::Success();
    };
    const auto find = [&](const AssetId& layerInfo) noexcept {
        for (usize layer = 0; layer < input.layers.Size(); ++layer) {
            if (input.layers[layer].layerInfo == layerInfo) {
                return layer;
            }
        }

        return SplineNoLayer;
    };
    for (const TerrainEditLayerWeights& plane : current.weights) {
        if (const usize layer = find(plane.layerInfo); layer != SplineNoLayer) {
            if (auto added = add(layer); !added) {
                return added;
            }
        }
    }

    for (usize layer = 0; layer < input.layers.Size(); ++layer) {
        if (current.FindWeights(input.layers[layer].layerInfo) == nullptr) {
            if (auto added = add(layer); !added) {
                return added;
            }
        }
    }

    return Result<void>::Success();
}

bool SplineSameWeights(const Array<TerrainEditLayerWeights>& left,
                       const Array<TerrainEditLayerWeights>& right) noexcept {
    if (left.Size() != right.Size()) {
        return false;
    }

    for (usize index = 0; index < left.Size(); ++index) {
        if (left[index].layerInfo != right[index].layerInfo ||
            !SplineSame(left[index].weights, right[index].weights) ||
            !SplineSame(left[index].alpha, right[index].alpha)) {
            return false;
        }
    }

    return true;
}

// 달라진 component의 새 데이터를 모은다. 묶음은 바꾸지 않는다.
Result<void> SplineCollectChanges(TerrainWorldEdit& edit, const Guid& layerGuid,
                                  const SplineRasterInput& input,
                                  Array<SplineComponentChange>& changes) noexcept {
    const int32 quads = edit.ComponentSizeQuads();
    for (usize index = 0; index < edit.ComponentCount(); ++index) {
        const TerrainEditLayerData* const current = edit.EditData(index).FindLayer(layerGuid);
        if (current == nullptr) {
            // 묶음 열기가 모든 layer의 데이터를 확인했다.
            return Result<void>::Failure(ErrorCode::NotFound);
        }

        const IntVec2 key = edit.ComponentKey(index);
        const IntVec2 base(key.x * quads, key.y * quads);
        const TerrainVertexRect rect{base, IntVec2(base.x + quads, base.y + quads)};
        // alpha 평면이 없는 layer의 높이는 병합이 보지 않는다(마커 0).
        bool isTouched = !current->heightAlpha.IsEmpty() || !current->weights.IsEmpty();
        for (const SplineRasterSegment& segment : input.segments) {
            isTouched = isTouched || SplineTouches(segment, rect);
        }

        if (!isTouched) {
            continue;
        }

        const usize vertices = edit.EditData(index).VertexCount();
        SplineComponentChange change;
        change.component = index;
        if (auto made = SplineMakeHeights(input, rect, vertices, change); !made) {
            return made;
        }

        if (auto made = SplineMakeWeights(input, *current, rect, vertices, change); !made) {
            return made;
        }

        change.changesHeights = !SplineSame(change.heights, current->heights) ||
                                !SplineSame(change.heightAlpha, current->heightAlpha);
        change.changesWeights = !SplineSameWeights(change.weights, current->weights);
        if (!change.changesHeights && !change.changesWeights) {
            continue;
        }

        if (auto added = changes.TryPushBack(Move(change)); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

// 병합과 재저장을 예약한다. 실패해도 데이터는 그대로다.
Result<void> SplineRequest(TerrainWorldSubsystem& subsystem, const TerrainInfo& info,
                           const TerrainWorldEdit& edit,
                           const Array<SplineComponentChange>& changes) noexcept {
    for (const SplineComponentChange& change : changes) {
        const TerrainMergeKind kind =
            (change.changesHeights ? TerrainMergeKind::Heightmap : TerrainMergeKind::None) |
            (change.changesWeights ? TerrainMergeKind::Weightmap : TerrainMergeKind::None);
        if (auto requested = subsystem.RequestMerge(info.TerrainGuid(),
                                                    edit.ComponentAt(change.component), kind);
            !requested) {
            return requested;
        }

        const ObjectHandle proxy = info.ComponentProxy(edit.ComponentKey(change.component));
        if (auto noted = subsystem.NoteProxyModified(info.TerrainGuid(), proxy); !noted) {
            return noted;
        }
    }

    return Result<void>::Success();
}

} // namespace

Result<Optional<Guid>> TerrainSplineLayerUpdate::FindLayer(World& world,
                                                           ObjectHandle terrain) noexcept {
    using Out = Result<Optional<Guid>>;
    return world.With<Terrain>(terrain, [&](Terrain& owner) noexcept -> Out {
        for (const ObjectHandle layer : owner.editLayers.View()) {
            if (layer.IsNull()) {
                continue;
            }

            auto type = world.Objects().AcquireType(world.Access(), layer);
            if (!type) {
                return Out::Failure(type.Error());
            }

            if (!type.Value().IsA(GeneratedType<TerrainSplineLayer>::Id())) {
                continue;
            }

            auto guid = world.With<TerrainEditLayer>(
                layer, [](TerrainEditLayer& value) noexcept { return value.guid; });
            return guid ? Out::Success(Optional<Guid>(guid.Value())) : Out::Failure(guid.Error());
        }

        return Out::Success(Optional<Guid>());
    });
}

Result<void> TerrainSplineLayerUpdate::Process(World& world, const Guid& terrainGuid,
                                               TerrainSplineModulationSource& modulation,
                                               TerrainSplineUpdateOutcome& outcome) noexcept {
    outcome.heightComponents = 0;
    outcome.weightComponents = 0;
    outcome.issues.Clear();
    TerrainWorldSubsystem* const subsystem = world.GetSubsystem<TerrainWorldSubsystem>();
    if (subsystem == nullptr) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    (void)subsystem->PruneGone(terrainGuid);
    const TerrainInfo* const info = subsystem->FindInfo(terrainGuid);
    if (info == nullptr || info->Owner().IsNull()) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    auto layer = FindLayer(world, info->Owner());
    if (!layer) {
        return Result<void>::Failure(layer.Error());
    }

    if (!layer.Value()) {
        return Result<void>::Success();
    }

    SplineRasterInput input;
    if (auto read = SplineReadSegments(world, *subsystem, *info, input); !read) {
        return read;
    }

    if (auto read = SplineReadLayers(*info, modulation, input, outcome); !read) {
        return read;
    }

    TerrainDiscardChangeSink sink;
    auto edit = TerrainWorldEdit::Open(world, terrainGuid, sink);
    if (!edit) {
        return Result<void>::Failure(edit.Error());
    }

    Array<SplineComponentChange> changes(TerrainAllocator());
    if (auto collected = SplineCollectChanges(edit.Value(), *layer.Value(), input, changes);
        !collected) {
        return collected;
    }

    if (auto requested = SplineRequest(*subsystem, *info, edit.Value(), changes); !requested) {
        return requested;
    }

    for (SplineComponentChange& change : changes) {
        TerrainEditLayerData& target =
            *edit.Value().EditData(change.component).FindLayer(*layer.Value());
        if (change.changesHeights) {
            target.heights = Move(change.heights);
            target.heightAlpha = Move(change.heightAlpha);
            ++outcome.heightComponents;
        }

        if (change.changesWeights) {
            target.weights = Move(change.weights);
            ++outcome.weightComponents;
        }
    }

    return Result<void>::Success();
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
