// 법선과 접선 계산이다(Docs/Design/DynamicMesh 3.3절).
#include "MeshInputChecks.h"
#include "PointGrid.h"

#include <Core/Math/MathUtility.h>
#include <Core/Math/VectorUtility.h>
#include <Core/Move.h>
#include <Platform/Memory.h>
#include <ProceduralMesh/MeshTangents.h>

namespace rocks {
namespace {

// 축마다 이보다 멀지 않은 정점은 같은 자리로 본다(UE FindVertOverlaps — FVector::Equals의 기본
// 허용 오차).
constexpr double SamePositionTolerance = 1.0e-4;
// 두 변의 외적이나 변이 이보다 짧은 삼각형은 방향이 없다(UE GetSafeNormal — 제곱 길이 1e-8). 아주
// 가는 삼각형의 반올림이 온전한 단위 법선으로 끼어들지 않는다.
constexpr double MinimumTriangleVector = 1.0e-4;
// 단위 벡터를 더한 값이 이보다 짧으면 방향이 없다(서로 지운 뒤의 반올림을 방향으로 쓰지 않는다).
constexpr double MinimumDirectionSum = 1.0e-4;
// 삼각형의 높이가 가장 긴 변의 이 비율보다 낮으면 접선을 정하지 않는다(Docs/Design/DynamicMesh
// 5.6.1절과 같은 기준이다).
constexpr double MinimumHeightRatio = 1.0e-6;

bool IsSamePosition(const Vec3d& a, const Vec3d& b) noexcept {
    return a.Equals(b, SamePositionTolerance);
}

// 같은 자리의 정점을 묶어 법선을 더한다. 값이 똑같은 정점은 한 점으로 모으고, 아주 가까운 점은
// 격자로 찾는다.
class NormalSmoother {
public:
    NormalSmoother(Allocator& allocator, Span<const Vec3> positions,
                   Span<const uint32> indices) noexcept
        : positions_(positions), indices_(indices), pointOf_(allocator), points_(allocator),
          cornerEnds_(allocator), corners_(allocator), grid_(allocator, SamePositionTolerance) {
    }

    Result<void> Prepare() noexcept {
        if (auto welded = WeldPositions(); !welded) {
            return welded;
        }
        return CollectCorners();
    }

    // faceNormals는 삼각형마다 하나인 단위 벡터(넓이가 없으면 0)다. sums는 정점마다 하나다.
    Result<void> Sum(Span<const Vec3d> faceNormals, Array<Vec3d>& sums) const noexcept {
        Array<Vec3d> pointSums(sums.GetAllocator());
        if (auto resized = pointSums.TryResize(points_.Size()); !resized) {
            return resized;
        }

        for (usize point = 0; point < points_.Size(); ++point) {
            pointSums[point] = SumAt(points_[point], faceNormals);
        }

        if (auto resized = sums.TryResize(positions_.Size()); !resized) {
            return resized;
        }
        for (usize vertex = 0; vertex < positions_.Size(); ++vertex) {
            sums[vertex] = pointSums[pointOf_[vertex]];
        }

        return Result<void>::Success();
    }

private:
    struct PositionHash {
        uint64 operator()(const Vec3d& position) const noexcept {
            // 0을 더해 -0을 +0과 같은 값으로 만든다(== 비교와 맞춘다).
            return HashCombine(HashCombine(MixHash(platform::BitCast<uint64>(position.x + 0.0)),
                                           platform::BitCast<uint64>(position.y + 0.0)),
                               platform::BitCast<uint64>(position.z + 0.0));
        }
    };

    Result<void> WeldPositions() noexcept {
        HashMap<Vec3d, uint32, PositionHash> known(pointOf_.GetAllocator());
        if (auto reserved = known.Reserve(positions_.Size()); !reserved) {
            return reserved;
        }
        if (auto resized = pointOf_.TryResize(positions_.Size()); !resized) {
            return resized;
        }

        for (usize vertex = 0; vertex < positions_.Size(); ++vertex) {
            const Vec3d position(positions_[vertex]);
            auto found = known.FindOrAdd(position, static_cast<uint32>(points_.Size()));
            if (!found) {
                return Result<void>::Failure(found.Error());
            }

            pointOf_[vertex] = *found.Value().value;
            if (found.Value().outcome == InsertOutcome::AlreadyPresent) {
                continue;
            }
            if (auto pushed = points_.TryPushBack(position); !pushed) {
                return pushed;
            }
            if (auto added = grid_.TryAdd(position); !added) {
                return added;
            }
        }

        return Result<void>::Success();
    }

    // 점마다 자기를 쓰는 삼각형 꼭짓점 번호(indices_의 자리)를 이어 놓는다.
    Result<void> CollectCorners() noexcept {
        Array<usize> next(pointOf_.GetAllocator());
        if (auto resized = cornerEnds_.TryResize(points_.Size()); !resized) {
            return resized;
        }
        if (auto resized = next.TryResize(points_.Size()); !resized) {
            return resized;
        }
        if (auto resized = corners_.TryResize(indices_.Size()); !resized) {
            return resized;
        }

        for (const uint32 vertex : indices_) {
            ++cornerEnds_[pointOf_[vertex]];
        }

        usize total = 0;
        for (usize point = 0; point < points_.Size(); ++point) {
            next[point] = total;
            total += cornerEnds_[point];
            cornerEnds_[point] = total;
        }

        for (usize corner = 0; corner < indices_.Size(); ++corner) {
            corners_[next[pointOf_[indices_[corner]]]++] = corner;
        }

        return Result<void>::Success();
    }

    Vec3d SumAt(const Vec3d& position, Span<const Vec3d> faceNormals) const noexcept {
        Vec3d sum;
        grid_.VisitNear(position, [&](uint32 point) noexcept {
            if (!IsSamePosition(points_[point], position)) {
                return;
            }

            for (usize at = point == 0 ? 0 : cornerEnds_[point - 1]; at < cornerEnds_[point];
                 ++at) {
                const usize corner = corners_[at];
                if (!HasEarlierCornerAt(corner, position)) {
                    sum += faceNormals[corner / 3];
                }
            }
        });

        return sum;
    }

    // 같은 삼각형의 앞 꼭짓점도 position에 있으면 true다. 삼각형을 한 번만 더하는 데 쓴다.
    bool HasEarlierCornerAt(usize corner, const Vec3d& position) const noexcept {
        for (usize other = corner - corner % 3; other < corner; ++other) {
            if (IsSamePosition(Vec3d(positions_[indices_[other]]), position)) {
                return true;
            }
        }

        return false;
    }

    Span<const Vec3> positions_;
    Span<const uint32> indices_;
    Array<uint32> pointOf_;
    Array<Vec3d> points_;
    Array<usize> cornerEnds_;
    Array<usize> corners_;
    detail::PointGrid grid_;
};

double LongestOf(double a, double b, double c) noexcept {
    return math::Max(math::Max(a, b), c);
}

// 세 점이 거의 한 직선 위인지다.
bool IsSliver(const Vec3d& p0, const Vec3d& p1, const Vec3d& p2) noexcept {
    const double longest = LongestOf((p1 - p0).Length(), (p2 - p0).Length(), (p2 - p1).Length());
    return Cross(p1 - p0, p2 - p0).Length() <= longest * longest * MinimumHeightRatio;
}

// UV 삼각형의 두 배 넓이다. 점이나 선으로 눌렸으면 0이다. UV는 float라 비스듬한 선으로 눌러도
// 정확히 0이 되지 않으므로 좌표의 반올림보다 큰지 본다.
double UvArea(const Vec2d* uvs) noexcept {
    // 두 변의 성분마다 좌표 하나의 반올림이 두 번 든다.
    constexpr double RoundingSteps = 4.0;
    const Vec2d uv1 = uvs[1] - uvs[0];
    const Vec2d uv2 = uvs[2] - uvs[0];
    const double longest = math::Max(uv1.Length(), uv2.Length());
    const double largest = LongestOf(uvs[0].Length(), uvs[1].Length(), uvs[2].Length());
    const double rounding = RoundingSteps * double{math::MachineEpsilon<float>} * largest;
    const double area = Cross(uv1, uv2);
    return math::Abs(area) > longest * math::Max(rounding, longest * MinimumHeightRatio) ? area
                                                                                         : 0.0;
}

// 삼각형 하나의 단위 방향들이다. 정할 수 없으면 0이다.
struct TriangleBasis {
    Vec3d normal;
    Vec3d tangent;
    Vec3d bitangent;
};

TriangleBasis MakeTriangleBasis(const Vec3d& p0, const Vec3d& p1, const Vec3d& p2,
                                const Vec2d* uvs) noexcept {
    TriangleBasis basis;
    basis.normal = Cross(p1 - p2, p0 - p2).NormalizedOr(Vec3d(), MinimumTriangleVector);
    if (uvs == nullptr) {
        basis.tangent = (p0 - p2).NormalizedOr(Vec3d(), MinimumTriangleVector);
        basis.bitangent = Cross(basis.tangent, basis.normal).NormalizedOr(Vec3d());
        return basis;
    }

    // UV 평면에서 삼각형 평면으로 가는 변환의 U축과 V축이다.
    const Vec2d uv1 = uvs[1] - uvs[0];
    const Vec2d uv2 = uvs[2] - uvs[0];
    const double determinant = UvArea(uvs);
    if (determinant == 0.0 || IsSliver(p0, p1, p2)) {
        return basis;
    }

    const double side = determinant > 0.0 ? 1.0 : -1.0;
    const Vec3d edge1 = p1 - p0;
    const Vec3d edge2 = p2 - p0;
    basis.tangent = ((edge1 * uv2.y - edge2 * uv1.y) * side).NormalizedOr(Vec3d());
    basis.bitangent = ((edge2 * uv1.x - edge1 * uv2.x) * side).NormalizedOr(Vec3d());
    return basis;
}

ProceduralMeshTangent MakeVertexTangent(const Vec3d& normal, const Vec3d& tangentSum,
                                        const Vec3d& bitangentSum) noexcept {
    Vec3d fallback;
    Vec3d unused;
    math::FindBestAxisVectors(normal, fallback, unused);
    const Vec3d direction =
        (tangentSum - normal * Dot(normal, tangentSum)).NormalizedOr(fallback, MinimumDirectionSum);
    const bool flip = Dot(Cross(normal, direction), bitangentSum) < 0.0;
    return ProceduralMeshTangent(Vec3(direction), flip);
}

} // namespace

Result<void> CalculateMeshTangents(Span<const Vec3> positions, Span<const uint32> indices,
                                   Span<const Vec2> uvs, Array<Vec3>& normals,
                                   Array<ProceduralMeshTangent>& tangents) noexcept {
    if (!detail::AreFinite(positions) || !detail::AreFinite(uvs) ||
        (!uvs.IsEmpty() && uvs.Size() != positions.Size()) ||
        !detail::AreTriangleIndices(indices, positions.Size())) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    Allocator& allocator = normals.GetAllocator();
    Array<Vec3d> faceNormals(allocator);
    Array<Vec3d> tangentSums(allocator);
    Array<Vec3d> bitangentSums(allocator);
    if (auto resized = faceNormals.TryResize(indices.Size() / 3); !resized) {
        return resized;
    }
    if (auto resized = tangentSums.TryResize(positions.Size()); !resized) {
        return resized;
    }
    if (auto resized = bitangentSums.TryResize(positions.Size()); !resized) {
        return resized;
    }

    for (usize triangle = 0; triangle < faceNormals.Size(); ++triangle) {
        const Span<const uint32> corners = indices.Slice(triangle * 3, 3);
        Vec2d cornerUvs[3];
        if (!uvs.IsEmpty()) {
            for (usize corner = 0; corner < 3; ++corner) {
                cornerUvs[corner] = Vec2d(uvs[corners[corner]]);
            }
        }

        const TriangleBasis basis =
            MakeTriangleBasis(Vec3d(positions[corners[0]]), Vec3d(positions[corners[1]]),
                              Vec3d(positions[corners[2]]), uvs.IsEmpty() ? nullptr : cornerUvs);
        faceNormals[triangle] = basis.normal;
        for (const uint32 vertex : corners) {
            tangentSums[vertex] += basis.tangent;
            bitangentSums[vertex] += basis.bitangent;
        }
    }

    Array<Vec3d> normalSums(allocator);
    NormalSmoother smoother(allocator, positions, indices);
    if (auto prepared = smoother.Prepare(); !prepared) {
        return prepared;
    }
    if (auto summed = smoother.Sum(faceNormals.View(), normalSums); !summed) {
        return summed;
    }

    Array<Vec3> newNormals(allocator);
    Array<ProceduralMeshTangent> newTangents(tangents.GetAllocator());
    if (auto resized = newNormals.TryResize(positions.Size()); !resized) {
        return resized;
    }
    if (auto resized = newTangents.TryResize(positions.Size()); !resized) {
        return resized;
    }

    for (usize vertex = 0; vertex < positions.Size(); ++vertex) {
        const Vec3d normal = normalSums[vertex].NormalizedOr(Vec3d::Up(), MinimumDirectionSum);
        newNormals[vertex] = Vec3(normal);
        newTangents[vertex] = MakeVertexTangent(normal, tangentSums[vertex], bitangentSums[vertex]);
    }

    normals = Move(newNormals);
    tangents = Move(newTangents);
    return Result<void>::Success();
}

} // namespace rocks
