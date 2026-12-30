// spline에 놓을 메시의 계산(Docs/Design/Terrain 8.13.4절 — UE
// ULandscapeSplineSegment::UpdateSplinePoints, SP:3096–3500).
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Error.h>
#include <Core/Math/InterpCurve.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/Vector2.h>
#include <Core/Math/Vector3.h>
#include <Core/Move.h>
#include <RenderBase/LcgFractionStream.h>
#include <Terrain/Splines/TerrainSplineGeometry.h>
#include <Terrain/Splines/TerrainSplineNetwork.h>
#include <Terrain/TerrainAllocator.h>
#include <TerrainTools/Spline/TerrainSplineMeshBoxes.h>
#include <TerrainTools/Spline/TerrainSplineMeshPlan.h>

namespace rocks {

namespace {

constexpr usize SplineMeshAxisCount = 3;

// 메시의 축들이다. 단면의 첫째와 둘째 축은 SplineMeshParams의 차례다(앞이 X면 Y와 Z).
struct SplineMeshAxes {
    usize forward = 0;
    usize first = 0;
    usize second = 0;
    usize side = 0;
    // 단면의 첫째 축이 위인지다. 그러면 메시를 −90도 돌려 놓는다.
    bool isUpFirst = false;

    static SplineMeshAxes Of(const TerrainSplineSegmentMesh& mesh) noexcept {
        SplineMeshAxes axes;
        axes.forward = static_cast<usize>(mesh.forwardAxis);
        axes.first = (axes.forward + 1) % SplineMeshAxisCount;
        axes.second = (axes.forward + 2) % SplineMeshAxisCount;
        axes.isUpFirst = static_cast<usize>(mesh.upAxis) == axes.first;
        axes.side = axes.isUpFirst ? axes.second : axes.first;
        return axes;
    }
};

// 고를 수 있는 메시 하나다.
struct SplineMeshChoice {
    const TerrainSplineSegmentMesh* mesh = nullptr;
    uint32 entry = 0;
    SplineMeshAxes axes;
    ComponentBounds box;
};

// segment를 따라 변하는 값의 두 끝이다. roll은 radian이다.
struct SplineMeshEnds {
    float startWidth = 0.0f;
    float endWidth = 0.0f;
    float startRoll = 0.0f;
    float endRoll = 0.0f;
    float startOffset = 0.0f;
    float endOffset = 0.0f;
};

// 곡선의 한 자리에 놓는 단면이다.
struct SplineMeshSection {
    Vec2d scale;
    double roll = 0.0;
    Vec2d offset;
};

// 첫 차례에 고른 메시와 그 시작 자리다.
struct SplineMeshStart {
    float key = 0.0f;
    const SplineMeshChoice* choice = nullptr;
};

float SplineMeshBlend(float key) noexcept {
    return 0.5f - 0.5f * math::Cos(key * math::Pi<float>);
}

Vec3d SplineMeshScale(const SplineMeshChoice& choice, float width) noexcept {
    const TerrainSplineSegmentMesh& mesh = *choice.mesh;
    Vec3d scale = mesh.scale;
    if (mesh.scalesToWidth) {
        const double factor =
            static_cast<float>(static_cast<double>(width) / choice.box.boxExtent[choice.axes.side]);
        scale.x *= factor;
        scale.y *= factor;
        // UE bNoZScaling: 위 축이 Z가 아니어도 그대로 두는 것은 Z다.
        scale.z *= mesh.keepsHeight ? 1.0 : factor;
    }

    return scale;
}

// 단면의 좌표를 roll만큼 돌린 축에서 곡선의 단면으로 옮긴다. 휘는 메시의 offset은 roll을 적용하기
// 전의 축으로 잰다(SplineMeshCurve).
Vec2d SplineMeshUnroll(const Vec2d& value, double roll) noexcept {
    double sine = 0.0;
    double cosine = 0.0;
    math::SinCos(roll, sine, cosine);
    return Vec2d(value.x * cosine + value.y * sine, -value.x * sine + value.y * cosine);
}

SplineMeshSection SplineMeshSectionAt(const SplineMeshChoice& choice, const SplineMeshEnds& ends,
                                      float key) noexcept {
    const float blend = SplineMeshBlend(key);
    const double roadRoll = math::Lerp(ends.startRoll, ends.endRoll, blend);
    const double height = math::Lerp(ends.startOffset, ends.endOffset, blend);
    const Vec3d scale = SplineMeshScale(choice, math::Lerp(ends.startWidth, ends.endWidth, blend));

    const SplineMeshAxes& axes = choice.axes;
    const TerrainSplineSegmentMesh& mesh = *choice.mesh;
    const double center = mesh.centersHorizontally ? choice.box.origin[axes.side] : 0.0;
    // 메시의 단면 축으로 본 자리다. 첫째 축이 위면 둘째 축은 왼쪽을 본다.
    const Vec2d adjust = axes.isUpFirst ? Vec2d(mesh.centerAdjust.y, -mesh.centerAdjust.x - center)
                                        : Vec2d(mesh.centerAdjust.x - center, mesh.centerAdjust.y);
    SplineMeshSection section;
    section.scale = Vec2d(scale[axes.first], scale[axes.second]);
    section.roll = roadRoll - (axes.isUpFirst ? math::HalfPi<double> : 0.0);
    // UE는 도를 받는 GetRotated에 radian을 넘겨 거의 돌지 않는다. Rocks는 바르게 돌린다.
    section.offset = SplineMeshUnroll(Vec2d(adjust.x * section.scale.x, adjust.y * section.scale.y),
                                      section.roll) +
                     SplineMeshUnroll(Vec2d(0.0, height), roadRoll);
    return section;
}

// 메시의 앞뒤를 바꾼다: 같은 모양을 끝에서 시작으로 잇는다.
void SplineMeshTurnAround(SplineMeshParams& curve) noexcept {
    const SplineMeshParams from = curve;
    curve.startPos = from.endPos;
    curve.endPos = from.startPos;
    curve.startTangent = -from.endTangent;
    curve.endTangent = -from.startTangent;
    curve.startScale = Vec2d(-from.endScale.x, from.endScale.y);
    curve.endScale = Vec2d(-from.startScale.x, from.startScale.y);
    curve.startRoll = -from.endRoll;
    curve.endRoll = -from.startRoll;
    curve.startOffset = Vec2d(-from.endOffset.x, from.endOffset.y);
    curve.endOffset = Vec2d(-from.startOffset.x, from.startOffset.y);
}

bool SplineMeshIsFinite(const SplineMeshParams& curve) noexcept {
    return curve.startPos.IsFinite() && curve.endPos.IsFinite() && curve.startTangent.IsFinite() &&
           curve.endTangent.IsFinite() && curve.startScale.IsFinite() &&
           curve.endScale.IsFinite() && curve.startOffset.IsFinite() &&
           curve.endOffset.IsFinite() && math::IsFinite(curve.startRoll) &&
           math::IsFinite(curve.endRoll);
}

// 한 network를 계산하는 동안의 상태다.
class SplineMeshPlanner {
public:
    SplineMeshPlanner(const TerrainSplineNetwork& network, TerrainSplineMeshBoxes& boxes,
                      TerrainSplineMeshPlan& out) noexcept
        : network_(network), boxes_(boxes), out_(out) {
    }

    Result<void> Run() noexcept {
        for (usize index = 0; index < network_.points.Size(); ++index) {
            const TerrainSplinePointValues& point = network_.points[index];
            if (!point.IsUsable() || !point.HasMesh()) {
                continue;
            }

            TerrainSplineMeshPlacement placement;
            placement.isPoint = true;
            placement.source = static_cast<uint32>(index);
            placement.transform =
                Transform(point.rotation.ToQuaternion(), point.location, point.meshScale);
            if (auto added = out_.placements.TryPushBack(placement); !added) {
                return added;
            }
        }

        for (usize index = 0; index < network_.segments.Size(); ++index) {
            if (auto planned = PlanSegment(static_cast<uint32>(index)); !planned) {
                return planned;
            }
        }

        return Result<void>::Success();
    }

private:
    Result<void> AddIssue(TerrainSplineMeshIssueKind kind, const AssetId& mesh,
                          ErrorCode error = ErrorCode::None) noexcept {
        const TerrainSplineMeshIssue issue{kind, mesh, error};
        return out_.issues.Contains(issue) ? Result<void>::Success()
                                           : out_.issues.TryPushBack(issue);
    }

    // segment에서 고를 수 있는 메시를 choices_에 모은다. 거짓이면 이번에 계산할 수 없다.
    Result<bool> Gather(const TerrainSplineSegmentValues& segment) noexcept {
        choices_.Clear();
        bool canPlan = true;
        const Array<TerrainSplineSegmentMesh>& meshes = segment.meshes->meshes;
        for (usize index = 0; index < meshes.Size(); ++index) {
            const TerrainSplineSegmentMesh& mesh = meshes[index];
            if (!mesh.IsUsable()) {
                continue;
            }

            auto box = boxes_.Find(mesh.mesh);
            if (!box) {
                canPlan = false;
                if (box.Error() == ErrorCode::NotReady) {
                    out_.isWaiting = true;
                } else if (auto added = AddIssue(TerrainSplineMeshIssueKind::UnreadableMesh,
                                                 mesh.mesh.asset, box.Error());
                           !added) {
                    return Result<bool>::Failure(added.Error());
                }

                continue;
            }

            const SplineMeshAxes axes = SplineMeshAxes::Of(mesh);
            const Vec3d& extent = box.Value().boxExtent;
            if (!(extent[axes.forward] > 0.0) || !(extent[axes.side] > 0.0)) {
                if (auto added = AddIssue(TerrainSplineMeshIssueKind::FlatMesh, mesh.mesh.asset);
                    !added) {
                    return Result<bool>::Failure(added.Error());
                }

                continue;
            }

            if (auto added = choices_.TryPushBack(
                    SplineMeshChoice{&mesh, static_cast<uint32>(index), axes, box.Value()});
                !added) {
                return Result<bool>::Failure(added.Error());
            }
        }

        return Result<bool>::Success(canPlan);
    }

    Result<void> PlanSegment(uint32 index) noexcept {
        const TerrainSplineSegmentValues& segment = network_.segments[index];
        if (segment.startPoint >= network_.points.Size() ||
            segment.endPoint >= network_.points.Size() || !segment.IsFinite()) {
            return Result<void>::Success();
        }

        const TerrainSplinePointValues& start = network_.points[segment.startPoint];
        const TerrainSplinePointValues& end = network_.points[segment.endPoint];
        if (!start.IsUsable() || !end.IsUsable() || !(start.width > 0.0f || end.width > 0.0f)) {
            return Result<void>::Success();
        }

        auto gathered = Gather(segment);
        if (!gathered) {
            return Result<void>::Failure(gathered.Error());
        }

        if (!gathered.Value()) {
            return out_.keptSegments.TryPushBack(index);
        }

        if (choices_.IsEmpty()) {
            return Result<void>::Success();
        }

        const TerrainSplinePlace startPlace =
            TerrainSplineConnectionPlace(start, segment.startSocket);
        const TerrainSplinePlace endPlace = TerrainSplineConnectionPlace(end, segment.endSocket);
        if (auto built = BuildTerrainSplineCurve(startPlace, endPlace, segment.startTangentLength,
                                                 segment.endTangentLength, curve_);
            !built) {
            return built.Error() == ErrorCode::InvalidArgument ? Reject(index) : Move(built);
        }

        const float length = ApproximateTerrainSplineLength(curve_);
        if (!math::IsFinite(length)) {
            return Reject(index);
        }

        if (!(length > 0.0f)) {
            return Result<void>::Success();
        }

        SplineMeshEnds ends;
        ends.startWidth = start.width;
        ends.endWidth = end.width;
        ends.startRoll = math::DegreesToRadians(
            TerrainSplineCurveRollDegrees(startPlace, segment.startTangentLength, false));
        ends.endRoll = math::DegreesToRadians(
            TerrainSplineCurveRollDegrees(endPlace, segment.endTangentLength, true));
        ends.startOffset = start.meshOffset;
        ends.endOffset = end.meshOffset;
        if (!Choose(segment.randomSeed, ends, length)) {
            return Reject(index);
        }

        return Place(index, ends);
    }

    // 결과를 쓸 수 없는 segment다.
    Result<void> Reject(uint32 index) noexcept {
        if (auto kept = out_.keptSegments.TryPushBack(index); !kept) {
            return kept;
        }

        return AddIssue(TerrainSplineMeshIssueKind::BadPlacement, choices_[0].mesh->mesh.asset);
    }

    // 메시를 하나씩 골라 길이를 채운다. starts_[startCount_]의 자리는 마지막 메시의 끝이다. 자리가
    // 유한하지 않으면 거짓이다.
    bool Choose(int32 randomSeed, const SplineMeshEnds& ends, float length) noexcept {
        startCount_ = 0;
        render::LcgFractionStream random(static_cast<uint32>(randomSeed));
        const int32 choiceCount = static_cast<int32>(choices_.Size());
        float key = 0.0f;
        while (key < 1.0f && startCount_ < MaxTerrainSplineSegmentMeshes) {
            const float width = math::Lerp(ends.startWidth, ends.endWidth, SplineMeshBlend(key));
            const int32 picked =
                math::TruncToInt32(random.NextFraction() * static_cast<float>(choiceCount));
            const SplineMeshChoice& choice =
                choices_[static_cast<usize>(math::Min(picked, choiceCount - 1))];
            const usize forward = choice.axes.forward;
            const float meshLength = static_cast<float>(math::Abs(
                choice.box.boxExtent[forward] * 2.0 * SplineMeshScale(choice, width)[forward]));
            float step = meshLength / length;
            // 끝을 넘지 않으면 실제 곡선의 길이로 고친다.
            if (key + step <= 1.0f) {
                constexpr int32 Corrections = 2;
                for (int32 correction = 0; correction < Corrections; ++correction) {
                    const float covered = ApproximateTerrainSplineLength(curve_, key, key + step);
                    step *= covered > 0.0f ? meshLength / covered : 1.0f;
                }
            }

            if (!math::IsFinite(step)) {
                return false;
            }

            // 넘치는 쪽이 남은 틈보다 크면 더 넣지 않는다.
            if (startCount_ != 0 && 1.0f - key < key + step - 1.0f) {
                break;
            }

            starts_[startCount_++] = SplineMeshStart{key, &choice};
            key += step;
        }

        starts_[startCount_] = SplineMeshStart{key, nullptr};
        return key > 0.0f && math::IsFinite(1.0f / key);
    }

    // 고른 메시들을 key 0–1에 맞춰 놓는다.
    Result<void> Place(uint32 index, const SplineMeshEnds& ends) noexcept {
        const usize first = out_.placements.Size();
        const float rescale = 1.0f / starts_[startCount_].key;
        for (uint32 number = 0; number < startCount_; ++number) {
            const SplineMeshChoice& choice = *starts_[number].choice;
            const float key = starts_[number].key * rescale;
            // 마지막 메시는 segment의 끝에서 끝난다.
            const float keyEnd =
                number + 1 == startCount_ ? 1.0f : starts_[number + 1].key * rescale;
            const SplineMeshSection start = SplineMeshSectionAt(choice, ends, key);
            const SplineMeshSection end = SplineMeshSectionAt(choice, ends, keyEnd);
            const double span = static_cast<double>(keyEnd - key);

            TerrainSplineMeshPlacement placement;
            placement.source = index;
            placement.number = number;
            placement.entry = choice.entry;
            placement.forwardAxis = choice.mesh->forwardAxis;
            SplineMeshParams& curve = placement.curve;
            curve.startPos = curve_.Eval(key);
            curve.startTangent = curve_.EvalDerivative(key) * span;
            curve.startScale = start.scale;
            curve.startRoll = start.roll;
            curve.startOffset = start.offset;
            curve.endPos = curve_.Eval(keyEnd);
            curve.endTangent = curve_.EvalDerivative(keyEnd) * span;
            curve.endScale = end.scale;
            curve.endRoll = end.roll;
            curve.endOffset = end.offset;
            if (choice.mesh->scale[choice.axes.forward] < 0.0) {
                SplineMeshTurnAround(curve);
            }

            // 자리가 메시의 가운데여야 bounds가 작고 그리기 거리가 맞다.
            const Vec3d center = (curve.startPos + curve.endPos) * 0.5;
            curve.startPos -= center;
            curve.endPos -= center;
            placement.transform.translation = center;
            if (!center.IsFinite() || !SplineMeshIsFinite(curve)) {
                // 줄이기는 실패하지 않는다.
                (void)out_.placements.TryResize(first);
                return Reject(index);
            }

            if (auto added = out_.placements.TryPushBack(placement); !added) {
                return added;
            }
        }

        return Result<void>::Success();
    }

    const TerrainSplineNetwork& network_;
    TerrainSplineMeshBoxes& boxes_;
    TerrainSplineMeshPlan& out_;
    Array<SplineMeshChoice> choices_{TerrainAllocator()};
    InterpCurve<Vec3d> curve_{TerrainAllocator()};
    SplineMeshStart starts_[MaxTerrainSplineSegmentMeshes + 1];
    uint32 startCount_ = 0;
};

} // namespace

Result<void> PlanTerrainSplineMeshes(const TerrainSplineNetwork& network,
                                     TerrainSplineMeshBoxes& boxes,
                                     TerrainSplineMeshPlan& out) noexcept {
    out = TerrainSplineMeshPlan{};
    SplineMeshPlanner planner(network, boxes, out);
    auto planned = planner.Run();
    if (!planned) {
        out = TerrainSplineMeshPlan{};
    }

    return planned;
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
