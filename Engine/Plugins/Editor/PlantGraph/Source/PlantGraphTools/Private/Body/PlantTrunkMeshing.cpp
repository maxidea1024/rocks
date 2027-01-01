// 줄기와 가지의 메시(Docs/Design/Foliage 17.7절 — UE ComputeMeshDivisions, GenerateBranchMeshData,
// TriangulateRings).
#include "PlantTrunkMeshing.h"

#include "PlantTrunkRings.h"

#include <Core/Math/MathUtility.h>
#include <Core/Math/VectorUtility.h>
#include <DeterministicMath/DeterministicMath.h>

namespace rocks::plant {

namespace {

// 끝을 막는 고리의 한 걸음은 마지막 굵기의 반에서 시작해 4분의 1씩 줄고, 굵기는 반씩 준다.
constexpr float FirstCapStep = 0.5f;
constexpr float CapStepShrink = 0.25f;
constexpr float CapRadiusShrink = 0.5f;
// 그림을 늘리는 굵기는 이보다(cm) 가늘게 보지 않는다.
constexpr float ThinnestTextured = 0.01f;
// 이보다 좁은 칸은 V를 줄이지 않는다.
constexpr float NarrowestRange = 0.0001f;
// 이만큼의 가지마다 취소를 본다.
constexpr usize BranchesPerBatch = 8;

// 가지 하나의 정점과 삼각형을 쓴다.
class BranchMesher {
public:
    // vertices, indices, normals는 이 가지의 구간이고 normals는 0이다. rings는 막는 고리를 뺀
    // 것이다.
    BranchMesher(const PlantTrunkMeshInputs& inputs, usize branch, Span<const PlantTrunkRing> rings,
                 const PlantTrunkPart& part, Span<PlantTrunkVertex> vertices, Span<uint32> indices,
                 Span<Vec3> normals) noexcept
        : inputs_(inputs), branch_(inputs.skeleton.branches[branch]),
          material_(inputs.materials[branch]), rings_(rings), firstVertex_(part.firstVertex),
          vertices_(vertices), indices_(indices), normals_(normals),
          generation_(TipGeneration(inputs.skeleton, branch_)),
          reach_(inputs.surface, branch_, generation_,
                 Interval<float>(rings[0].lengthFromRoot, rings[rings.Size() - 1].lengthFromRoot)) {
    }

    void Build(bool isCapped) noexcept {
        seam_ = -static_cast<double>(material_.uOffset) * 2.0;
        up_ = FirstUp();
        MeasureTexture();
        float along = 0.0f;
        Vec3 tangent;
        for (usize at = 0; at < rings_.Size(); ++at) {
            along += at > 0 ? TextureStep(rings_[at - 1], rings_[at]) : 0.0f;
            tangent = RingDirection(at);
            AddRing(rings_[at], tangent, along);
        }

        PlantTrunkRing cap = rings_[rings_.Size() - 1];
        float step = cap.radius * FirstCapStep;
        for (uint32 at = 1; isCapped && at <= PlantCapRings; ++at) {
            const PlantTrunkRing below = cap;
            cap.position += tangent * step;
            cap.lengthFromRoot += step;
            cap.radius = at < PlantCapRings ? cap.radius * CapRadiusShrink : 0.0f;
            step *= CapStepShrink;
            along += TextureStep(below, cap);
            AddRing(cap, tangent, along);
        }

        FinishNormals(isCapped);
    }

private:
    // 가지를 따라 V가 느는 만큼이다. 그림이 둘레와 같은 비율로 늘어난다.
    static float TextureStep(const PlantTrunkRing& below, const PlantTrunkRing& above) noexcept {
        if (below.radius <= 0.0f && above.radius <= 0.0f) {
            return 0.0f;
        }

        const float radius = math::Max((below.radius + above.radius) * 0.5f, ThinnestTextured);
        return Distance(below.position, above.position) / (math::TwoPi<float> * radius);
    }

    void MeasureTexture() noexcept {
        if (material_.tiling == PlantMaterialTiling::Fit) {
            float length = 0.0f;
            for (usize at = 1; at < rings_.Size(); ++at) {
                length += TextureStep(rings_[at - 1], rings_[at]);
            }

            vScale_ = length > 0.0f ? 1.0f / length : 0.0f;
            vOffset_ = 0.0f;
            return;
        }

        const float width = material_.uRange.Size();
        vScale_ = material_.vScale * (width < NarrowestRange ? 1.0f : width);
        vOffset_ = material_.vOffset;
    }

    const PlantBudGrowth* GrowthAt(usize at) const noexcept {
        const Span<const uint32> points = inputs_.skeleton.PointsOf(branch_);
        return inputs_.skeleton.HasGrowth()
                   ? &inputs_.skeleton.growth[points[math::Min(at, points.Size() - 1)]]
                   : nullptr;
    }

    Vec3 FirstUp() const noexcept {
        const PlantBudGrowth* bud = GrowthAt(FirstOwnPoint(branch_));
        return bud != nullptr ? bud->directions.up : Vec3();
    }

    // at번째 고리와 그다음 고리 사이의 방향이다. 겹친 고리면 다음에 오는 것, 그다음 앞의 것이다.
    Vec3 SectionDirection(usize at) const noexcept {
        for (usize next = at; next + 1 < rings_.Size(); ++next) {
            if (rings_[next].position != rings_[next + 1].position) {
                return Direction(next);
            }
        }

        for (usize before = at; before > 0; --before) {
            if (rings_[before - 1].position != rings_[before].position) {
                return Direction(before - 1);
            }
        }

        const PlantBudGrowth* tip = GrowthAt(NumericLimits<usize>::Max());
        return tip != nullptr ? tip->directions.apical.NormalizedOr(Vec3::Up()) : Vec3::Up();
    }

    Vec3 Direction(usize at) const noexcept {
        return (rings_[at + 1].position - rings_[at].position).NormalizedOr(Vec3::Up());
    }

    Vec3 RingDirection(usize at) const noexcept {
        if (at == 0) {
            return SectionDirection(0);
        }

        const Vec3 before = SectionDirection(at - 1);
        return at + 1 < rings_.Size() ? (before + SectionDirection(at)).NormalizedOr(before)
                                      : before;
    }

    void AddRing(const PlantTrunkRing& ring, const Vec3& tangent, float along) noexcept {
        Vec3 side;
        Vec3 other;
        math::FindBestAxisVectors(tangent, side, other);
        up_ = (up_ - tangent * Dot(up_, tangent)).NormalizedOr(side);
        // +로 도는 각은 up에서 이쪽으로 간다.
        const Vec3 across = Cross(tangent, up_);
        const usize first = vertexCount_;
        const float thickest = inputs_.values.ThickestRadius();
        reach_.OpenRing(ring.radius, ring.lengthFromRoot, ring.divisions, material_.uRange.Size());
        const Vec2 baseUv(static_cast<float>(generation_) - 1.0f, (vOffset_ - along) * vScale_);
        for (uint32 division = 0; division <= ring.divisions; ++division) {
            const float around = static_cast<float>(division) / static_cast<float>(ring.divisions);
            // 이음매의 두 정점은 꼭 같은 자리다. 높이도 첫 정점의 것을 쓴다.
            const double placed = static_cast<double>(division % ring.divisions) / ring.divisions;
            const double turn = seam_ + 2.0 * placed;
            const Vec3 outward = up_ * static_cast<float>(deterministic::CosPi(turn)) +
                                 across * static_cast<float>(deterministic::SinPi(turn));
            PlantTrunkVertex& vertex = vertices_[vertexCount_++];
            const Vec2 placedUv(baseUv.x +
                                    material_.uRange.Interpolate(1.0f - static_cast<float>(placed)),
                                baseUv.y);
            vertex.position = ring.position + outward * reach_.At(turn * 0.5, placedUv);
            // 삼각형에서 법선을 얻지 못할 때 쓴다.
            vertex.normal = ring.radius > 0.0f ? outward : tangent;
            vertex.uvs[0] = Vec2(baseUv.x + material_.uRange.Interpolate(1.0f - around), baseUv.y);
            vertex.uvs[1] = Vec2(1.0f - around, 1.0f - along);
            vertex.uvs[2] = Vec2(ring.lengthFromRoot * MetersPerCentimeter,
                                 thickest > 0.0f ? ring.radius / thickest : 0.0f);
            vertex.point = ring.point;
        }

        if (first > 0) {
            ConnectRings(below_, belowFirst_, ring, first);
        }

        below_ = ring;
        belowFirst_ = first;
    }

    void ConnectRings(const PlantTrunkRing& below, usize belowFirst, const PlantTrunkRing& above,
                      usize aboveFirst) noexcept {
        const uint32 most = math::Max(below.divisions, above.divisions);
        for (uint32 step = 0; step < most; ++step) {
            const uint32 a = Matching(step, below.divisions, most);
            const uint32 b = Matching(step + 1, below.divisions, most);
            const uint32 c = Matching(step, above.divisions, most);
            const uint32 d = Matching(step + 1, above.divisions, most);
            if (a != b && below.radius > 0.0f) {
                AddTriangle(belowFirst + a, aboveFirst + c, belowFirst + b);
            }

            if (c != d && above.radius > 0.0f) {
                AddTriangle(aboveFirst + c, aboveFirst + d, belowFirst + b);
            }
        }
    }

    // 정점이 most개인 고리의 step번째에 가까운, divisions개인 고리의 정점이다.
    static uint32 Matching(uint32 step, uint32 divisions, uint32 most) noexcept {
        return (step * divisions * 2 + most) / (most * 2);
    }

    void AddTriangle(usize a, usize b, usize c) noexcept {
        indices_[indexCount_++] = firstVertex_ + static_cast<uint32>(a);
        indices_[indexCount_++] = firstVertex_ + static_cast<uint32>(b);
        indices_[indexCount_++] = firstVertex_ + static_cast<uint32>(c);
    }

    // 삼각형의 넓이를 무게로 정점의 법선을 고른다.
    void FinishNormals(bool isCapped) noexcept {
        for (usize at = 0; at + 2 < indices_.Size(); at += 3) {
            const uint32 a = indices_[at] - firstVertex_;
            const uint32 b = indices_[at + 1] - firstVertex_;
            const uint32 c = indices_[at + 2] - firstVertex_;
            // 엔진의 감김에서는 이 차례의 외적이 바깥을 본다.
            const Vec3 normal = Cross(vertices_[c].position - vertices_[a].position,
                                      vertices_[b].position - vertices_[a].position);
            normals_[a] += normal;
            normals_[b] += normal;
            normals_[c] += normal;
        }

        usize first = 0;
        for (const PlantTrunkRing& ring : rings_) {
            FinishRing(first, ring.divisions, ring.radius <= 0.0f);
            first += ring.divisions + 1;
        }

        const uint32 divisions = rings_[rings_.Size() - 1].divisions;
        for (uint32 cap = 1; isCapped && cap <= PlantCapRings; ++cap) {
            FinishRing(first, divisions, cap == PlantCapRings);
            first += divisions + 1;
        }
    }

    // 이음매의 두 정점은 법선이 같고, 한 점에 모인 고리는 모두 같다.
    void FinishRing(usize first, uint32 divisions, bool isPoint) noexcept {
        Vec3 sum = normals_[first] + normals_[first + divisions];
        normals_[first] = sum;
        normals_[first + divisions] = sum;
        for (uint32 at = 1; isPoint && at < divisions; ++at) {
            sum += normals_[first + at];
        }

        for (uint32 at = 0; at <= divisions; ++at) {
            Vec3& normal = vertices_[first + at].normal;
            normal = (isPoint ? sum : normals_[first + at]).NormalizedOr(normal);
        }
    }

    const PlantTrunkMeshInputs& inputs_;
    const PlantBranch& branch_;
    const PlantBranchMaterial& material_;
    Span<const PlantTrunkRing> rings_;
    uint32 firstVertex_;
    Span<PlantTrunkVertex> vertices_;
    Span<uint32> indices_;
    // 정점마다 닿은 삼각형의 외적을 더한 것이다.
    Span<Vec3> normals_;
    uint32 generation_;
    PlantRingReach reach_;
    // 반 바퀴가 1이다.
    double seam_ = 0.0;
    float vScale_ = 1.0f;
    float vOffset_ = 0.0f;
    Vec3 up_;
    PlantTrunkRing below_;
    usize belowFirst_ = 0;
    usize vertexCount_ = 0;
    usize indexCount_ = 0;
};

} // namespace

Result<void> BuildTrunkMesh(const PlantTrunkMeshInputs& inputs, const PlantBodyWork& work,
                            PlantTrunkMesh& mesh) noexcept {
    Array<PlantTrunkRing> rings(work.allocator);
    Array<PlantTrunkRings> branches(work.allocator);
    Array<Vec3> normals(work.allocator);
    auto planned = PlanTrunkRings(inputs, rings, branches, mesh);
    if (planned) {
        planned = normals.TryResize(mesh.vertices.Size());
    }

    if (!planned) {
        return planned;
    }

    return work.ForEach(
        branches.Size(), BranchesPerBatch, [&](usize begin, usize end) noexcept -> ErrorCode {
            for (usize index = begin; index < end; ++index) {
                const PlantTrunkRings& range = branches[index];
                if (range.count == 0) {
                    continue;
                }

                const PlantTrunkPart& part = mesh.parts[index];
                BranchMesher(inputs, index, rings.View().Slice(range.first, range.count), part,
                             mesh.vertices.View().Slice(part.firstVertex, part.vertexCount),
                             mesh.indices.View().Slice(part.firstIndex, part.indexCount),
                             normals.View().Slice(part.firstVertex, part.vertexCount))
                    .Build(range.isCapped);
            }

            return ErrorCode::None;
        });
}

} // namespace rocks::plant
