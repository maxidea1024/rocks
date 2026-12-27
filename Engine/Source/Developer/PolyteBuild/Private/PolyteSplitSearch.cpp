#include "PolyteSplitSearch.h"

#include <Core/Math/MathUtility.h>

#include "PolyteAffine.h"

namespace rocks::polyte_build {

namespace {

namespace polyte_split_search {

// 이보다 깊이 쪼개지 않는다(UE).
constexpr uint32 MaxLevel = 12;
// 조각 하나에서 뽑는 표본의 상한이다(UE).
constexpr uint32 MaxSamples = 64;
// 표본이 이보다 적게 필요한 조각은 더 쪼개지 않고 바로 뽑는다(UE).
constexpr uint32 LeafSamples = 16;
// 정삼각형의 넓이는 변의 제곱의 이 배다.
constexpr float EquilateralArea = 0.4330127f;
// 표본을 고르게 흩는 수열의 걸음이다(R2 수열 — 평면의 황금비).
constexpr double StepX = 0.7548776662466927;
constexpr double StepY = 0.5698402909980532;

// 격자 조각의 세 꼭짓점이다. 꼭짓점 차례는 UE와 같다:
//   1    0__1
//   |\   \  |
//   | \   \ |  ← 뒤집힌 조각
//   |__\   \|
//   0   2   2
void CandidatePlaces(const SplitCandidate& candidate, Vec3 (&out)[3]) noexcept {
    const uint32 flipped = candidate.flipped ? 1 : 0;
    const uint32 columns[3] = {candidate.x, candidate.x + flipped, candidate.x + 1u};
    const uint32 rows[3] = {candidate.y + flipped, candidate.y + 1u, candidate.y};
    const float scale = 1.0f / static_cast<float>(1u << candidate.level);
    for (uint32 corner = 0; corner < 3; ++corner) {
        const uint32 rest = (1u << candidate.level) - columns[corner] - rows[corner];
        out[corner] = Vec3(static_cast<float>(columns[corner]), static_cast<float>(rows[corner]),
                           static_cast<float>(rest)) *
                      scale;
    }
}

void Exchange(SplitCandidate& left, SplitCandidate& right) noexcept {
    const SplitCandidate kept = left;
    left = right;
    right = kept;
}

SplitCandidate Child(const SplitCandidate& parent, uint32 index) noexcept {
    uint32 x = parent.x * 2u + (index & 1u);
    uint32 y = parent.y * 2u + (index >> 1u);
    bool flipped = parent.flipped;
    if (flipped) {
        x ^= 1u;
        y ^= 1u;
    }

    if (index == 3) {
        x ^= 1u;
        y ^= 1u;
        flipped = !flipped;
    }

    SplitCandidate child;
    child.x = static_cast<uint16>(x);
    child.y = static_cast<uint16>(y);
    child.level = static_cast<uint8>(parent.level + 1u);
    child.flipped = flipped;
    return child;
}

template <class T>
T Blend(const T (&values)[3], const Vec3& weights) noexcept {
    return values[0] * weights.x + values[1] * weights.y + values[2] * weights.z;
}

template <class T>
Affine<Vec3> BlendRange(const T (&values)[3], const Affine<float> (&weights)[3]) noexcept {
    return Affine<Vec3>::Constant(values[0]) * weights[0] +
           Affine<Vec3>::Constant(values[1]) * weights[1] +
           Affine<Vec3>::Constant(values[2]) * weights[2];
}

} // namespace polyte_split_search

} // namespace

void SplitSearch::BoundError(const Vec3 (&places)[3], SplitCandidate& out) const noexcept {
    using namespace polyte_split_search;
    const Vec3 low = ComponentMin(places[0], ComponentMin(places[1], places[2]));
    const Vec3 high = ComponentMax(places[0], ComponentMax(places[1], places[2]));
    Affine<float> weights[3];
    weights[0] = Affine<float>::Variable(low.x, high.x, 0);
    weights[1] = Affine<float>::Variable(low.y, high.y, 1);
    weights[2] = Affine<float>::Constant(1.0f) - weights[0] - weights[1];
    Vec2 uvLow = Blend(corners_.uvs, places[0]);
    Vec2 uvHigh = uvLow;
    for (uint32 corner = 1; corner < 3; ++corner) {
        const Vec2 uv = Blend(corners_.uvs, places[corner]);
        uvLow = Vec2(math::Min(uvLow.x, uv.x), math::Min(uvLow.y, uv.y));
        uvHigh = Vec2(math::Max(uvHigh.x, uv.x), math::Max(uvHigh.y, uv.y));
    }

    const PolyteHeightRange heights = map_->DisplacementRange(uvLow, uvHigh);
    const Affine<Vec3> blended = BlendRange(corners_.normals, weights);
    const Affine<float> scale = AffineInverseSqrt(
        AffineClamp(LengthSquared(blended), MinimumNormalSquare, 1.0f), MinimumNormalSquare, 1.0f);
    const Affine<Vec3> real =
        blended * scale * Affine<float>::Range(heights.minimum, heights.maximum);
    const Affine<float> error = LengthSquared(real - BlendRange(corners_.displacements, weights));
    out.minimumError = math::Max(error.Minimum(), 0.0f);
    out.maximumError = error.Maximum();
}

// 조각이 덮는 texel에 맞는 표본 수다.
uint32 SplitSearch::TexelSamples(const Vec3 (&places)[3]) const noexcept {
    using namespace polyte_split_search;
    const Vec2 size(static_cast<float>(map_->Width()), static_cast<float>(map_->Height()));
    Vec2 texels[3];
    for (uint32 corner = 0; corner < 3; ++corner) {
        const Vec2 uv = Blend(corners_.uvs, places[corner]);
        texels[corner] = Vec2(uv.x * size.x, uv.y * size.y);
    }

    const Vec2 first = texels[1] - texels[0];
    const Vec2 second = texels[2] - texels[1];
    const Vec2 third = texels[0] - texels[2];
    const float longest = math::Sqrt(
        math::Max(first.LengthSquared(), math::Max(second.LengthSquared(), third.LengthSquared())));
    const float area = math::Abs(first.x * second.y - first.y * second.x) * 0.5f;
    const float samples = math::Ceil(math::Max(longest, area));
    return static_cast<uint32>(math::Clamp(samples, 1.0f, static_cast<float>(MaxSamples)));
}

bool SplitSearch::Settle(Vec3& place) const noexcept {
    // 변 k까지의 거리는 맞은편 꼭짓점의 몫 × 높이다.
    const float distances[3] = {place.z * corners_.area * 2.0f / corners_.edges[0],
                                place.x * corners_.area * 2.0f / corners_.edges[1],
                                place.y * corners_.area * 2.0f / corners_.edges[2]};
    uint32 nearest = distances[1] < distances[0] ? 1 : 0;
    nearest = distances[2] < distances[nearest] ? 2 : nearest;
    const float clearance = spacing_ * 0.5f;
    if (distances[nearest] >= clearance) {
        return true;
    }

    // 뒤집을 수 있는 변이면 맞은편 삼각형이나 뒤집은 삼각형이 이 자리를 맡는다. 잠긴 변은 나누지
    // 못한다.
    if (corners_.canFlip[nearest] || mesh_.adjacent[triangle_ * 3 + nearest] == LockedEdge) {
        return false;
    }

    // 변 위로 옮긴다. 양 끝에 너무 가까우면 아주 짧은 변이 생긴다.
    float weights[3] = {place.x, place.y, place.z};
    const uint32 next = (nearest + 1) % 3;
    const float along = weights[nearest] / (weights[nearest] + weights[next]);
    if (along * corners_.edges[nearest] < clearance ||
        (1.0f - along) * corners_.edges[nearest] < clearance) {
        return false;
    }

    weights[nearest] = along;
    weights[next] = 1.0f - along;
    weights[(nearest + 2) % 3] = 0.0f;
    place = Vec3(weights[0], weights[1], weights[2]);
    return true;
}

void SplitSearch::Sample(const Vec3 (&places)[3], uint32 count) noexcept {
    using namespace polyte_split_search;
    for (uint32 index = 0; index < count; ++index) {
        const double stepX = 0.5 + StepX * index;
        const double stepY = 0.5 + StepY * index;
        float x = static_cast<float>(stepX - math::Floor(stepX));
        float y = static_cast<float>(stepY - math::Floor(stepY));
        // 정사각형을 삼각형으로 접는다(넓이를 지킨다).
        if (x < y) {
            x *= 0.5f;
            y -= x;
        } else {
            y *= 0.5f;
            x -= y;
        }

        Vec3 place = places[0] * x + places[1] * y + places[2] * math::Max(1.0f - x - y, 0.0f);
        if (!Settle(place)) {
            continue;
        }

        const Vec3 real = BlendedNormal(Blend(corners_.normals, place)) *
                          map_->Displacement(Blend(corners_.uvs, place));
        const float error = (real - Blend(corners_.displacements, place)).LengthSquared();
        if (error > bestError_) {
            bestError_ = error;
            best_ = place;
        }
    }
}

Result<void> SplitSearch::Push(const SplitCandidate& candidate) noexcept {
    using namespace polyte_split_search;
    if (auto added = heap_.TryPushBack(candidate); !added) {
        return added;
    }

    for (usize at = heap_.Size() - 1; at > 0;) {
        const usize parent = (at - 1) / 2;
        if (heap_[parent].maximumError >= heap_[at].maximumError) {
            break;
        }

        Exchange(heap_[parent], heap_[at]);
        at = parent;
    }

    return Result<void>::Success();
}

SplitCandidate SplitSearch::Pop() noexcept {
    using namespace polyte_split_search;
    const SplitCandidate top = heap_[0];
    heap_[0] = heap_.Last();
    (void)heap_.TryPopBack();
    for (usize at = 0;;) {
        usize largest = at;
        for (usize child = at * 2 + 1; child < math::Min(at * 2 + 3, heap_.Size()); ++child) {
            largest = heap_[child].maximumError > heap_[largest].maximumError ? child : largest;
        }

        if (largest == at) {
            return top;
        }

        Exchange(heap_[largest], heap_[at]);
        at = largest;
    }
}

Result<bool> SplitSearch::Find(uint32 triangle, Vec3& split) noexcept {
    using namespace polyte_split_search;
    map_ = mesh_.MapOf(triangle);
    triangle_ = triangle;
    const uint32 first = triangle * 3;
    bool small = true;
    for (uint32 corner = 0; corner < 3; ++corner) {
        const uint32 half = first + corner;
        const uint32 vertex = mesh_.work.indices[half];
        corners_.normals[corner] = mesh_.Normal(vertex);
        corners_.uvs[corner] = mesh_.HeightUv(vertex);
        corners_.displacements[corner] = mesh_.displacements[vertex];
        corners_.edges[corner] = Distance(mesh_.Position(half), mesh_.Position(NextHalf(half)));
        small = small && corners_.edges[corner] < spacing_;
    }

    corners_.area =
        TriangleArea(mesh_.Position(first), mesh_.Position(first + 1), mesh_.Position(first + 2));
    if (map_ == nullptr || small || !(corners_.area > 0.0f)) {
        return Result<bool>::Success(false);
    }

    for (uint32 corner = 0; corner < 3; ++corner) {
        corners_.canFlip[corner] = mesh_.CanFlip(first + corner);
    }

    const float sampleArea = EquilateralArea * spacing_ * spacing_;
    bestError_ = 0.0f;
    heap_.Clear();
    SplitCandidate root;
    Vec3 places[3];
    CandidatePlaces(root, places);
    BoundError(places, root);
    if (auto pushed = Push(root); !pushed) {
        return Result<bool>::Failure(pushed.Error());
    }

    // 지금까지 본 조각의 하한 가운데 가장 큰 것이다. 상한이 이보다 작은 조각에는 가장 어긋난 자리가
    // 없다.
    float certain = target_;
    while (!heap_.IsEmpty()) {
        const SplitCandidate parent = Pop();
        // 앞에 있는 것이 가장 크므로 나머지도 볼 것이 없다.
        if (parent.maximumError < certain || parent.maximumError <= Threshold()) {
            break;
        }

        for (uint32 index = 0; index < 4; ++index) {
            SplitCandidate child = Child(parent, index);
            CandidatePlaces(child, places);
            BoundError(places, child);
            // 반올림으로 부모의 범위를 벗어나지 않게 한다.
            child.minimumError = math::Max(child.minimumError, parent.minimumError);
            child.maximumError = math::Min(child.maximumError, parent.maximumError);
            if (child.maximumError < certain || child.maximumError <= Threshold()) {
                continue;
            }

            certain = math::Max(certain, child.minimumError);
            const float area =
                corners_.area * math::Square(1.0f / static_cast<float>(1u << child.level));
            uint32 samples = static_cast<uint32>(
                math::Clamp(math::Ceil(area / sampleArea), 1.0f, static_cast<float>(MaxSamples)));
            if (samples > LeafSamples) {
                samples = math::Min(samples, TexelSamples(places));
            }

            if (samples <= LeafSamples || child.level == MaxLevel ||
                child.maximumError - child.minimumError < target_) {
                Sample(places, samples);
            } else if (auto pushed = Push(child); !pushed) {
                return Result<bool>::Failure(pushed.Error());
            }
        }
    }

    split = best_;
    return Result<bool>::Success(bestError_ > target_);
}

} // namespace rocks::polyte_build
