#include "MaterialSceneSplineMesh.h"

#include "SceneImageDifference.h"

#include <Core/Math/MathUtility.h>
#include <Core/Math/Matrix4.h>
#include <Core/Math/Rotator.h>
#include <Core/Math/Transform.h>
#include <Core/Math/Vector2.h>
#include <Core/Math/Vector3.h>
#include <Core/Math/VectorUtility.h>
#include <WorldIntegration/Components/SplineMeshCurve.h>
#include <WorldIntegration/Components/SplineMeshPolyteValues.h>
#include <WorldIntegration/Components/SplineMeshRenderDesc.h>
#include <stdio.h>

// 장면 SM(스플라인 메시 — Docs/Design/Renderer 56.11절)이다.
namespace sandbox {

namespace {

using namespace rocks;

constexpr uint32 ShiftStep = 2;
constexpr uint32 BendStep = 3;
constexpr uint32 MoveStep = 4;
constexpr uint32 SourceMeshCount = SplineMeshSceneSourceMeshes;

// 메시는 진행 축을 따라 나눈 상자 관이다. 단면이 치우쳐 있어 뒤집히거나 돌면 그림이 달라진다.
constexpr uint32 MeshSegments = 16;
constexpr double MeshStart = -40.0;
constexpr double MeshEnd = 60.0;
constexpr double CrossMin[2] = {-8.0, -18.0};
constexpr double CrossMax[2] = {12.0, 14.0};

constexpr double PieceDistance = 560.0;
constexpr double ColumnSpacing = 200.0;
constexpr double RowOffset = 130.0;
constexpr uint32 PieceColumns = 4;
const Vec3d CurveShift(0.0, 0.0, 6.0);
const Vec3d ComponentMove(0.0, 8.0, 0.0);
constexpr uint32 MovedPiece = 6;

constexpr double WallDistance = 900.0;
constexpr double WallScale = 24.0;
constexpr uint32 WallIndex = SplineMeshScenePieces;

constexpr usize PixelCount =
    static_cast<usize>(InstanceGroupSceneSize.x) * static_cast<usize>(InstanceGroupSceneSize.y);

enum class PieceMaterial : uint8 {
    Lit,
    Masked,
    Offset
};

// 프레임 3과 4에서 곡선이 어떻게 바뀌는지다.
enum class PieceChange : uint8 {
    None,
    Shift,
    Bend
};

struct Piece {
    SplineMeshAxis axis = SplineMeshAxis::X;
    PieceMaterial material = PieceMaterial::Lit;
    PieceChange change = PieceChange::None;
    bool isSmooth = false;
    bool isComponentMirrored = false;
    double yaw = 0.0;
    double boundaryMin = 0.0;
    double boundaryMax = 0.0;
    Vec3d upDirection = Vec3d(0.0, 0.0, 1.0);
    // 처음 곡선과, Bend가 바꾸는 곡선이다.
    SplineMeshParams first;
    SplineMeshParams second;
};

SplineMeshParams CurveOf(const Vec3d& start, const Vec3d& startTangent, const Vec3d& end,
                         const Vec3d& endTangent) noexcept {
    SplineMeshParams params;
    params.startPos = start;
    params.startTangent = startTangent;
    params.endPos = end;
    params.endTangent = endTangent;
    params.startScale = Vec2d(1.6, 1.6);
    params.endScale = Vec2d(1.6, 1.6);
    return params;
}

Piece PieceAt(uint32 index) noexcept {
    // 화면을 가로지르며 솟는 S자 곡선이다.
    Piece piece;
    piece.first = CurveOf(Vec3d(-20.0, -75.0, -45.0), Vec3d(30.0, 210.0, 0.0),
                          Vec3d(25.0, 70.0, 45.0), Vec3d(0.0, 90.0, 170.0));
    SplineMeshParams& first = piece.first;
    switch (index) {
    case 0:
        piece.change = PieceChange::Shift;
        break;
    case 1:
        piece.axis = SplineMeshAxis::Y;
        piece.material = PieceMaterial::Masked;
        piece.change = PieceChange::Bend;
        piece.isSmooth = true;
        first.endRoll = 1.2;
        first.startScale = Vec2d(2.2, 1.2);
        first.endScale = Vec2d(1.1, 2.0);
        break;
    case 2:
        piece.axis = SplineMeshAxis::Z;
        piece.change = PieceChange::Bend;
        piece.yaw = 15.0;
        first.startOffset = Vec2d(12.0, -6.0);
        first.endOffset = Vec2d(-10.0, 16.0);
        break;
    case 3:
        // 단면 배율 하나만 음수라 메시가 거울상이다.
        piece.change = PieceChange::Bend;
        first.startScale = Vec2d(-1.8, 1.7);
        first.endScale = Vec2d(-1.3, 2.1);
        first.startRoll = 0.4;
        break;
    case 4:
        // 메시가 곡선을 거꾸로 따라간다.
        piece.change = PieceChange::Shift;
        piece.boundaryMin = MeshEnd;
        piece.boundaryMax = MeshStart;
        break;
    case 5:
        piece.axis = SplineMeshAxis::Y;
        piece.material = PieceMaterial::Offset;
        piece.change = PieceChange::Shift;
        piece.isComponentMirrored = true;
        piece.yaw = -20.0;
        first.endRoll = -0.7;
        break;
    default:
        // 메시의 가운데만 곡선에 놓이고 양 끝은 접선으로 곧게 잇는다.
        piece.boundaryMin = -15.0;
        piece.boundaryMax = 35.0;
        piece.upDirection = Vec3d(0.0, 0.6, 0.8);
        first.startTangent = Vec3d(0.0, 120.0, 30.0);
        break;
    }

    piece.second = first;
    piece.second.endPos = first.endPos + Vec3d(-15.0, -12.0, 25.0);
    piece.second.startTangent = Vec3d(-60.0, 160.0, 60.0);
    piece.second.endRoll = first.endRoll + 0.5;
    piece.second.endOffset = first.endOffset + Vec2d(4.0, -5.0);
    return piece;
}

const SplineMeshParams& ParamsOf(const Piece& piece, bool isBent) noexcept {
    return isBent && piece.change == PieceChange::Bend ? piece.second : piece.first;
}

ComponentBounds SourceBounds(SplineMeshAxis axis) noexcept {
    const uint32 forward = static_cast<uint32>(axis);
    double low[3];
    double high[3];
    low[forward] = MeshStart;
    high[forward] = MeshEnd;
    for (uint32 cross = 0; cross < 2; ++cross) {
        low[(forward + 1 + cross) % 3] = CrossMin[cross];
        high[(forward + 1 + cross) % 3] = CrossMax[cross];
    }

    const Vec3d minimum(low[0], low[1], low[2]);
    const Vec3d maximum(high[0], high[1], high[2]);
    ComponentBounds bounds;
    bounds.origin = (minimum + maximum) * 0.5;
    bounds.boxExtent = (maximum - minimum) * 0.5;
    bounds.sphereRadius = bounds.boxExtent.Length();
    return bounds;
}

SplineMeshCurve CurveOf(const Piece& piece, const SplineMeshParams& params) noexcept {
    const ComponentBounds bounds = SourceBounds(piece.axis);
    return SplineMeshCurve(params, piece.upDirection, piece.axis, piece.isSmooth, piece.boundaryMin,
                           piece.boundaryMax, bounds, bounds);
}

render::RenderSplineMeshDesc SplineDescOf(const Piece& piece,
                                          const SplineMeshCurve& curve) noexcept {
    render::RenderSplineMeshDesc spline = SplineMeshRenderDesc(curve);
    SetSplineMeshPolyteValues(curve, SourceBounds(piece.axis), spline);
    return spline;
}

Vec3d ComponentLocation(uint32 index, uint32 step) noexcept {
    const uint32 column = index % PieceColumns;
    const uint32 row = index / PieceColumns;
    const Vec3d location(PieceDistance + 25.0 * column,
                         (column - (PieceColumns - 1) / 2.0) * ColumnSpacing,
                         row == 0 ? RowOffset : -RowOffset);
    return index == MovedPiece && step >= MoveStep ? location + ComponentMove : location;
}

Mat4d ComponentAt(uint32 index, const Piece& piece, uint32 step) noexcept {
    return Transform(Rotator<double>(0.0, piece.yaw, 0.0).ToQuaternion(),
                     ComponentLocation(index, step),
                     Vec3d(piece.isComponentMirrored ? -1.0 : 1.0, 1.0, 1.0))
        .ToMatrix();
}

// 프레임 step의 곡선이다. 휜 run만 쓴다.
SplineMeshParams BentParamsAt(const Piece& piece, uint32 step) noexcept {
    SplineMeshParams params = ParamsOf(piece, step >= BendStep);
    if (piece.change == PieceChange::Shift && step >= ShiftStep) {
        params.startPos = params.startPos + CurveShift;
        params.endPos = params.endPos + CurveShift;
    }

    return params;
}

// 구운 메시의 변환이다. 곡선의 평행 이동을 메시 앞에 곱한다.
Mat4d BakedMatrixAt(uint32 index, const Piece& piece, uint32 step) noexcept {
    const Mat4d component = ComponentAt(index, piece, step);
    return piece.change == PieceChange::Shift && step >= ShiftStep
               ? Mat4d::Translation(CurveShift) * component
               : component;
}

uint32 BakedMeshOf(uint32 index, bool isBent) noexcept {
    return SourceMeshCount + index * 2 + (isBent ? 1u : 0u);
}

render::RenderInstanceId PieceId(uint32 index, uint32 generation) noexcept {
    return render::RenderInstanceId{SlotHandle{index, generation}};
}

double Along(const Vec3d& vector, uint32 axis) noexcept {
    const double values[3] = {vector.x, vector.y, vector.z};
    return values[axis];
}

int16 SplineSnorm16(double value) noexcept {
    constexpr double Snorm16Max = 32767.0;
    return static_cast<int16>(math::Round(math::Clamp(value, -1.0, 1.0) * Snorm16Max));
}

// 휘지 않은 관을 만들고, 곡선이 있으면 정점을 휘어 굽는다.
class TubeBuilder {
public:
    TubeBuilder(SplineMeshAxis axis, const SplineMeshCurve* curve, double frontSign,
                SplineMeshSceneGeometry& out) noexcept
        : forward_(static_cast<uint32>(axis)), curve_(curve), frontSign_(frontSign), out_(out) {
    }

    bool Build() noexcept {
        // 옆면 넷과 양 끝이다.
        for (uint32 side = 0; side < 4; ++side) {
            if (!AddSide(side / 2, side % 2 != 0)) {
                return false;
            }
        }

        return AddCap(false) && AddCap(true);
    }

private:
    Vec3d Point(double along, double first, double second) const noexcept {
        double values[3];
        values[forward_] = along;
        values[(forward_ + 1) % 3] = first;
        values[(forward_ + 2) % 3] = second;
        return Vec3d(values[0], values[1], values[2]);
    }

    // 단면 축 cross의 끝에 있는 옆면이다.
    bool AddSide(uint32 cross, bool isHigh) noexcept {
        const double sign = isHigh ? 1.0 : -1.0;
        const double fixed = isHigh ? CrossMax[cross] : CrossMin[cross];
        const uint32 other = 1 - cross;
        const Vec3d normal = cross == 0 ? Point(0.0, sign, 0.0) : Point(0.0, 0.0, sign);
        const Vec3d tangent = Point(1.0, 0.0, 0.0);
        const Vec3d across = cross == 0 ? Point(0.0, 0.0, 1.0) : Point(0.0, 1.0, 0.0);
        const usize base = out_.vertices.Size();
        for (uint32 ring = 0; ring <= MeshSegments; ++ring) {
            const double part = static_cast<double>(ring) / MeshSegments;
            const double along = MeshStart + (MeshEnd - MeshStart) * part;
            for (uint32 edge = 0; edge < 2; ++edge) {
                const double free = edge == 0 ? CrossMin[other] : CrossMax[other];
                const Vec3d point =
                    cross == 0 ? Point(along, fixed, free) : Point(along, free, fixed);
                if (!AddVertex(point, normal, tangent, part * 2.0, static_cast<double>(edge))) {
                    return false;
                }
            }
        }

        for (uint32 ring = 0; ring < MeshSegments; ++ring) {
            if (!AddQuad(base + ring * 2, normal, across, tangent)) {
                return false;
            }
        }

        return true;
    }

    bool AddCap(bool isEnd) noexcept {
        const double along = isEnd ? MeshEnd : MeshStart;
        const Vec3d normal = Point(isEnd ? 1.0 : -1.0, 0.0, 0.0);
        const Vec3d tangent = Point(0.0, 1.0, 0.0);
        const usize base = out_.vertices.Size();
        for (uint32 corner = 0; corner < 4; ++corner) {
            const bool isFirstHigh = corner / 2 != 0;
            const bool isSecondHigh = corner % 2 != 0;
            const Vec3d point = Point(along, isFirstHigh ? CrossMax[0] : CrossMin[0],
                                      isSecondHigh ? CrossMax[1] : CrossMin[1]);
            if (!AddVertex(point, normal, tangent, isFirstHigh ? 1.0 : 0.0,
                           isSecondHigh ? 1.0 : 0.0)) {
                return false;
            }
        }

        return AddQuad(base, normal, Point(0.0, 0.0, 1.0), tangent);
    }

    bool AddVertex(const Vec3d& point, const Vec3d& normal, const Vec3d& tangent, double u,
                   double v) noexcept {
        Vec3d position = point;
        Vec3d facing = normal;
        Vec3d along = tangent;
        bool isMirrored = false;
        if (curve_ != nullptr) {
            const double distance = Along(point, forward_);
            position = curve_->DeformPoint(point);
            facing = curve_->DeformDirection(distance, normal);
            along = curve_->DeformDirection(distance, tangent);
            isMirrored = curve_->IsMirroredAt(distance);
        }

        SplineMeshSceneVertex vertex = {};
        const double positions[3] = {position.x, position.y, position.z};
        const double normals[3] = {facing.x, facing.y, facing.z};
        const double tangents[3] = {along.x, along.y, along.z};
        for (uint32 axis = 0; axis < 3; ++axis) {
            vertex.position[axis] = static_cast<float>(positions[axis]);
            vertex.normal[axis] = SplineSnorm16(normals[axis]);
            vertex.tangent[axis] = SplineSnorm16(tangents[axis]);
        }

        vertex.tangent[3] = SplineSnorm16(1.0);
        vertex.normal[3] = SplineSnorm16(isMirrored ? -1.0 : 1.0);
        vertex.uv[0] = static_cast<float>(u);
        vertex.uv[1] = static_cast<float>(v);
        return out_.vertices.TryPushBack(vertex).IsOk();
    }

    // 정점 base부터 넷의 사각형이다. 휘기 전에 toSecond는 정점 0에서 1로, toThird는 0에서 2로 가는
    // 방향이다. normal 쪽이 앞면이 되게 순서를 정하고, 거울상으로 굽는 메시는 뒤집는다.
    bool AddQuad(usize base, const Vec3d& normal, const Vec3d& toSecond,
                 const Vec3d& toThird) noexcept {
        const bool isOutward = Dot(Cross(toSecond, toThird), normal) * frontSign_ > 0.0;
        const bool isMirrored = curve_ != nullptr && curve_->IsMirroredAt(MeshStart);
        const uint32 second = isOutward != isMirrored ? 1u : 2u;
        const uint32 third = 3u - second;
        const uint32 corners[6] = {0, second, third, 3, third, second};
        for (const uint32 corner : corners) {
            if (!out_.indices.TryPushBack(static_cast<uint16>(base + corner))) {
                return false;
            }
        }

        return true;
    }

    uint32 forward_;
    const SplineMeshCurve* curve_;
    double frontSign_;
    SplineMeshSceneGeometry& out_;
};

const render::RenderMaterialId& MaterialOf(const SplineMeshSceneMaterials& materials,
                                           PieceMaterial material) noexcept {
    return material == PieceMaterial::Lit      ? materials.lit
           : material == PieceMaterial::Masked ? materials.masked
                                               : materials.offset;
}

} // namespace

bool MakeSplineMeshSceneMesh(uint32 mesh, double frontSign, SplineMeshSceneGeometry& out) noexcept {
    if (mesh < SourceMeshCount) {
        const SplineMeshAxis axis = static_cast<SplineMeshAxis>(mesh);
        const ComponentBounds bounds = SourceBounds(axis);
        out.bounds =
            render::RenderLocalBounds{bounds.origin, bounds.boxExtent, bounds.sphereRadius};
        return TubeBuilder(axis, nullptr, frontSign, out).Build();
    }

    const uint32 baked = mesh - SourceMeshCount;
    const Piece piece = PieceAt(baked / 2);
    const SplineMeshCurve curve = CurveOf(piece, ParamsOf(piece, baked % 2 != 0));
    out.bounds = SplineMeshRenderBounds(curve);
    return TubeBuilder(piece.axis, &curve, frontSign, out).Build();
}

render::RenderInstanceDesc SplineMeshSceneTube(const Vec3d& location) noexcept {
    constexpr double TubeScale = 2.4;
    const Piece piece = PieceAt(0);
    SplineMeshParams params = piece.first;
    params.startScale = Vec2d(TubeScale, TubeScale);
    params.endScale = Vec2d(TubeScale, TubeScale);
    const SplineMeshCurve curve = CurveOf(piece, params);
    render::RenderInstanceDesc desc;
    desc.kind = render::RenderInstanceKind::SplineMesh;
    desc.localToWorld = Mat4d::Translation(location);
    desc.actorWorldPosition = location;
    desc.localBounds = SplineMeshRenderBounds(curve);
    desc.splineMesh = SplineDescOf(piece, curve);
    return desc;
}

SplineMeshSceneChanges::SplineMeshSceneChanges(Allocator& allocator) noexcept
    : removes_(allocator), adds_(allocator), transforms_(allocator), updates_(allocator) {
}

bool SplineMeshSceneChanges::Build(SplineMeshSceneMode mode, uint32 step,
                                   const SplineMeshSceneMaterials& materials,
                                   Span<const render::RenderMeshId> meshes,
                                   render::RenderMeshId plane) noexcept {
    if (step == 0) {
        static constexpr render::RenderMaterialId NoMaterial{};
        // 앞면이 카메라를 보는 벽이다.
        render::RenderInstanceDesc wall;
        wall.mesh = plane;
        wall.actorWorldPosition = Vec3d(WallDistance, 0.0, 0.0);
        wall.localToWorld =
            Transform(Rotator<double>(90.0, 0.0, 0.0).ToQuaternion(), wall.actorWorldPosition,
                      Vec3d(WallScale, WallScale, WallScale))
                .ToMatrix();
        wall.flags = render::RenderInstanceVisible | render::RenderInstanceCastShadow;
        wall.sectionMaterials = Span<const render::RenderMaterialId>(&NoMaterial, 1);
        if (!adds_.TryPushBack(render::RenderInstanceAdd{PieceId(WallIndex, 1), wall})) {
            return false;
        }
    }

    for (uint32 index = 0; index < SplineMeshScenePieces; ++index) {
        const bool isBuilt = step == 0 ? AddPiece(mode, index, step, materials, meshes)
                                       : ChangePiece(mode, index, step, materials, meshes);
        if (!isBuilt) {
            return false;
        }
    }

    return true;
}

bool SplineMeshSceneChanges::AddPiece(SplineMeshSceneMode mode, uint32 index, uint32 step,
                                      const SplineMeshSceneMaterials& materials,
                                      Span<const render::RenderMeshId> meshes) noexcept {
    const Piece piece = PieceAt(index);
    const bool isBent = step >= BendStep;
    render::RenderInstanceDesc desc;
    desc.actorWorldPosition = ComponentLocation(index, step);
    desc.flags = render::RenderInstanceVisible | render::RenderInstanceCastShadow;
    desc.sectionMaterials =
        Span<const render::RenderMaterialId>(&MaterialOf(materials, piece.material), 1);
    if (mode == SplineMeshSceneMode::Baked) {
        desc.mesh = meshes[BakedMeshOf(index, isBent)];
        desc.localToWorld = BakedMatrixAt(index, piece, step);
    } else {
        const SplineMeshCurve curve = CurveOf(piece, BentParamsAt(piece, step));
        desc.kind = render::RenderInstanceKind::SplineMesh;
        desc.mesh = meshes[static_cast<uint32>(piece.axis)];
        desc.localToWorld = ComponentAt(index, piece, step);
        desc.localBounds = SplineMeshRenderBounds(curve);
        desc.splineMesh = SplineDescOf(piece, curve);
    }

    return adds_.TryPushBack(render::RenderInstanceAdd{PieceId(index, isBent ? 2 : 1), desc})
        .IsOk();
}

bool SplineMeshSceneChanges::ChangePiece(SplineMeshSceneMode mode, uint32 index, uint32 step,
                                         const SplineMeshSceneMaterials& materials,
                                         Span<const render::RenderMeshId> meshes) noexcept {
    const Piece piece = PieceAt(index);
    const bool isShifted = step == ShiftStep && piece.change == PieceChange::Shift;
    const bool isBent = step == BendStep && piece.change == PieceChange::Bend;
    const bool isMoved = step == MoveStep && index == MovedPiece;
    const Vec3d location = ComponentLocation(index, step);
    if (mode == SplineMeshSceneMode::Baked) {
        // 다른 모양은 다른 메시다.
        if (isBent) {
            return removes_.TryPushBack(PieceId(index, 1)) &&
                   AddPiece(mode, index, step, materials, meshes);
        }

        return (!isShifted && !isMoved) ||
               transforms_
                   .TryPushBack(render::RenderInstanceTransform{
                       PieceId(index, 1), BakedMatrixAt(index, piece, step), location, false})
                   .IsOk();
    }

    if (isShifted || isBent) {
        const SplineMeshCurve curve = CurveOf(piece, BentParamsAt(piece, step));
        return updates_
            .TryPushBack(render::RenderSplineMeshUpdate{
                PieceId(index, 1), SplineDescOf(piece, curve), SplineMeshRenderBounds(curve)})
            .IsOk();
    }

    return !isMoved || transforms_
                           .TryPushBack(render::RenderInstanceTransform{
                               PieceId(index, 1), ComponentAt(index, piece, step), location, false})
                           .IsOk();
}

void SplineMeshSceneChanges::AppendTo(render::SceneChangeList& changes) const noexcept {
    changes.removes = removes_.View();
    changes.adds = adds_.View();
    changes.transforms = transforms_.View();
    changes.splineMeshUpdates = updates_.View();
}

void CheckSplineMeshScene(const InstanceGroupSceneReadback& baked,
                          const InstanceGroupSceneReadback& bent, SplineMeshSceneMode mode,
                          InstanceGroupSceneCheck check) noexcept {
    const bool isPresent = baked.present && bent.present &&
                           baked.frames.Size() == SplineMeshSceneFrames &&
                           bent.frames.Size() == SplineMeshSceneFrames;
    check(isPresent, "scene SM runs read back every frame");
    if (!isPresent) {
        return;
    }

    const bool isPolyte = mode == SplineMeshSceneMode::BentPolyte;
    printf("    scene SM %s against baked meshes\n", isPolyte ? "Polyte" : "vertex shader");

    for (uint32 step = 0; step < SplineMeshSceneFrames; ++step) {
        const InstanceGroupSceneReadback::Frame& left = baked.frames[step];
        const InstanceGroupSceneReadback::Frame& right = bent.frames[step];
        const bool isSized =
            left.display.Size() == PixelCount * 4 && right.display.Size() == PixelCount * 4 &&
            left.side.Size() == PixelCount * 4 && right.side.Size() == PixelCount * 4 &&
            left.depth.Size() == PixelCount && right.depth.Size() == PixelCount &&
            left.velocity.IsEmpty() == (step == 0) &&
            left.velocity.Size() == right.velocity.Size() && !left.atlas.IsEmpty() &&
            left.atlas.Size() == right.atlas.Size();
        check(isSized, "scene SM outputs have the same size in both runs");
        if (!isSized) {
            return;
        }

        // 캐시한 그림자를 그대로 쓰는 프레임에는 시전 물체가 없을 수 있다.
        const bool castsAsAsked =
            isPolyte ? step != 0 || right.polyteCasters != 0 : right.polyteCasters == 0;
        check(right.polyteInstances == (isPolyte ? SplineMeshScenePieces : 0u) && castsAsAsked,
              "scene SM draws the spline meshes the requested way");
        const SceneImageDifference display = CompareSceneDisplay(left.display, right.display);
        const SceneImageDifference side = CompareSceneDisplay(left.side, right.side);
        const SceneImageDifference depth = CompareSceneDepth(left.depth, right.depth);
        const SceneImageDifference velocity = CompareSceneVelocity(left.velocity, right.velocity);
        const SceneImageDifference atlas = CompareSceneShadowAtlas(left.atlas, right.atlas);
        printf("    scene SM frame %u: display %llu (largest %.0f), side view %llu (largest %.0f), "
               "depth %llu (largest %.7f), velocity %llu (largest %.5f), shadow atlas %llu "
               "(largest %.0f) beyond tolerance, %u shadow views refreshed and %u reused\n",
               step + 1, static_cast<unsigned long long>(display.beyond), display.largest,
               static_cast<unsigned long long>(side.beyond), side.largest,
               static_cast<unsigned long long>(depth.beyond), depth.largest,
               static_cast<unsigned long long>(velocity.beyond), velocity.largest,
               static_cast<unsigned long long>(atlas.beyond), atlas.largest, right.shadowRefreshes,
               right.shadowReuses);
        const double pixels = static_cast<double>(PixelCount);
        check(display.beyond <= pixels * 4.0 * SceneImageEdgeFraction &&
                  side.beyond <= pixels * 4.0 * SceneImageEdgeFraction,
              "scene SM spline meshes draw the same picture as baked meshes");
        check(depth.beyond <= pixels * SceneImageEdgeFraction,
              "scene SM spline meshes write the same depth as baked meshes");
        check(step == BendStep || velocity.beyond <= pixels * 2.0 * SceneImageEdgeFraction,
              "scene SM spline meshes write the same velocity as baked meshes");
        check(atlas.beyond <= static_cast<double>(left.atlas.Size() / 2) * SceneImageEdgeFraction,
              "scene SM spline meshes cast the same shadows as baked meshes");
    }

    // 조각이 보이고, 곡선이 바뀐 프레임마다 그림과 velocity가 달라져야 위의 대조가 뜻이 있다.
    const usize visible = CountPixelsBeforeWall(bent.frames[0].depth);
    const usize still = CountWrittenVelocity(bent.frames[1].velocity);
    const usize shifted = CountWrittenVelocity(bent.frames[ShiftStep].velocity);
    const usize reshaped = CountWrittenVelocity(bent.frames[BendStep].velocity);
    const usize replaced = CountWrittenVelocity(baked.frames[BendStep].velocity);
    const SceneImageDifference shift =
        CompareSceneDepth(bent.frames[1].depth, bent.frames[ShiftStep].depth);
    const SceneImageDifference bend =
        CompareSceneDepth(bent.frames[ShiftStep].depth, bent.frames[BendStep].depth);
    printf("    scene SM: near pixels %llu, velocity pixels still %llu, shifted %llu, bent %llu "
           "(baked %llu), depth changed by the shift %llu and by the bend %llu\n",
           static_cast<unsigned long long>(visible), static_cast<unsigned long long>(still),
           static_cast<unsigned long long>(shifted), static_cast<unsigned long long>(reshaped),
           static_cast<unsigned long long>(replaced), static_cast<unsigned long long>(shift.beyond),
           static_cast<unsigned long long>(bend.beyond));
    check(visible > PixelCount / 40, "scene SM pieces are visible");
    check(shifted > still && reshaped > replaced,
          "scene SM curves changed in place write velocity");
    check(shift.beyond != 0 && bend.beyond != 0, "scene SM curve changes move the picture");
    check(bent.frames[1].shadowReuses != 0 && bent.frames[ShiftStep].shadowRefreshes != 0 &&
              bent.frames[BendStep].shadowRefreshes != 0,
          "scene SM keeps cached shadows until a curve changes");
}

void CheckSplineMeshSceneLods(const InstanceGroupSceneReadback& finest,
                              const InstanceGroupSceneReadback& coarse,
                              InstanceGroupSceneCheck check) noexcept {
    const bool isPresent = finest.present && coarse.present &&
                           finest.frames.Size() == SplineMeshSceneFrames &&
                           coarse.frames.Size() == SplineMeshSceneFrames;
    check(isPresent, "scene SM coarse run reads back every frame");
    if (!isPresent) {
        return;
    }

    bool isCoarser = false;
    for (uint32 step = 0; step < SplineMeshSceneFrames; ++step) {
        const Array<float>& left = finest.frames[step].depth;
        const Array<float>& right = coarse.frames[step].depth;
        if (left.Size() != PixelCount || right.Size() != PixelCount) {
            check(false, "scene SM coarse depth has the size of the view");
            return;
        }

        const usize uncovered = CountUncoveredPixels(left, right);
        const usize added = CountUncoveredPixels(right, left);
        const SceneImageDifference depth = CompareSceneDepth(left, right);
        isCoarser = isCoarser || depth.beyond != 0;
        printf("    scene SM coarse frame %u: %llu pixels uncovered, %llu added, depth %llu beyond "
               "tolerance\n",
               step + 1, static_cast<unsigned long long>(uncovered),
               static_cast<unsigned long long>(added),
               static_cast<unsigned long long>(depth.beyond));
        const double limit = static_cast<double>(PixelCount) * SceneImageEdgeFraction;
        check(static_cast<double>(uncovered) <= limit && static_cast<double>(added) <= limit,
              "scene SM coarse clusters cover the same pixels as the finest clusters");
    }

    // 같은 cluster를 그렸으면 위의 대조에 뜻이 없다.
    check(isCoarser, "scene SM coarse run draws other clusters");
}

} // namespace sandbox
