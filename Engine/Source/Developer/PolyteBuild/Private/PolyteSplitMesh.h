#pragma once

#include <Base/NumericLimits.h>
#include <PolyteBuild/PolyteHeightMap.h>

#include "PolyteWorkMesh.h"

// 삼각형을 나누고 변을 뒤집으면서 이웃을 유지하는 메시다(Docs/Design/Polyte 9.8.3절, UE
// FMinimalMesh). 반변 번호는 삼각형 × 3 + 꼭짓점이고, 그 꼭짓점에서 다음 꼭짓점으로 가는 변이다.
namespace rocks::polyte_build {

// 이웃이 없는 열린 변이다.
inline constexpr uint32 OpenEdge = NumericLimits<uint32>::Max();
// 셋 이상의 삼각형이 만나거나 방향이 어긋난 변이다. 나누지도 뒤집지도 않는다: 한쪽만 나누면 틈이
// 생긴다.
inline constexpr uint32 LockedEdge = OpenEdge - 1;

inline uint32 NextHalf(uint32 half) noexcept {
    return half % 3 == 2 ? half - 2 : half + 1;
}

inline uint32 PreviousHalf(uint32 half) noexcept {
    return half % 3 == 0 ? half + 2 : half - 1;
}

// 보간한 법선의 길이를 되돌린다. 나누는 길이를 [0.01, 1]로 잡아, 서로 거의 반대인 법선을 섞은
// 자리에서 방향이 튀지 않게 한다(오차의 범위를 구하는 식도 같은 범위로 자른다).
inline constexpr float MinimumNormalSquare = 1.0e-4f;

inline Vec3 BlendedNormal(const Vec3& normal) noexcept {
    return normal / math::Sqrt(math::Clamp(normal.LengthSquared(), MinimumNormalSquare, 1.0f));
}

// 다시 볼 삼각형을 모으는 상태다.
enum class SplitState : uint8 {
    // 나누지 않아도 된다.
    Settled,
    // 다음 판에 다시 본다.
    Queued,
    // 이번 판에 나눈다.
    Pending
};

class SplitMesh {
public:
    explicit SplitMesh(Allocator& allocator) noexcept
        : work(allocator), sections(allocator), adjacent(allocator), displacements(allocator),
          states(allocator), splits(allocator), queue(allocator), flips_(allocator) {
    }

    // work를 채운 뒤 부른다: 섹션, 이웃, 꼭짓점의 변위를 구하고 밀 수 있는 삼각형을 queue에 넣는다.
    // 오류: 할당 실패.
    Result<void> Prepare(Span<const PolyteHeightMap* const> sectionMaps, uint32 uvAt) noexcept;

    const PolyteHeightMap* MapOf(uint32 triangle) const noexcept {
        const uint32 section = sections[triangle];
        return section < maps.Size() ? maps[section] : nullptr;
    }

    Vec3 Normal(uint32 vertex) const noexcept {
        const float* const values = work.attributes.Data() + usize{vertex} * work.format.Stride();
        return Vec3(values[PolyteVertexFormat::NormalAt], values[PolyteVertexFormat::NormalAt + 1],
                    values[PolyteVertexFormat::NormalAt + 2]);
    }

    Vec2 HeightUv(uint32 vertex) const noexcept {
        const float* const values = work.attributes.Data() + usize{vertex} * work.format.Stride();
        return Vec2(values[heightUvAt], values[heightUvAt + 1]);
    }

    const Vec3& Position(uint32 half) const noexcept {
        return work.positions[work.indices[half]];
    }

    // 뒤집을 수 있는 변인가다: 두 삼각형이 두 꼭짓점과 섹션을 함께 쓰고 거의 한 평면에 있다.
    bool CanFlip(uint32 half) const noexcept;

    // Pending인 삼각형을 splits의 자리에서 나누고 둘레를 다듬는다. 바뀐 삼각형은 모두 queue에
    // 들어간다. 오류: 할당 실패(그 뒤에는 쓰지 못한다).
    Result<void> Split(uint32 triangle) noexcept;

    WorkMesh work;
    Array<uint16> sections;
    // 반변마다 맞은편 반변, OpenEdge, LockedEdge 가운데 하나다.
    Array<uint32> adjacent;
    // 정점마다의 변위(cm)다.
    Array<Vec3> displacements;
    Array<SplitState> states;
    // 삼각형마다 나눌 자리(무게중심 좌표)다. 변 위면 한 성분이 0이다.
    Array<Vec3> splits;
    // 다음 판에 볼 삼각형이다.
    Array<uint32> queue;
    Span<const PolyteHeightMap* const> maps;
    uint32 heightUvAt = 0;

private:
    Result<void> BuildAdjacency() noexcept;
    Result<uint32> AddVertex(const uint32* corners, const Vec3& weights, const Vec3* position,
                             const PolyteHeightMap* map) noexcept;
    Result<uint32> AddTriangle(uint32 source) noexcept;
    Result<void> Enqueue(uint32 triangle) noexcept;
    void Link(uint32 half, uint32 other) noexcept;
    Result<void> SplitEdge(uint32 half, float weight) noexcept;
    Result<void> SplitInside(uint32 triangle, const Vec3& weights) noexcept;
    Result<void> RestoreDelaunay() noexcept;
    bool Flip(uint32 half) noexcept;

    // 다듬을 반변이다.
    Array<uint32> flips_;
};

} // namespace rocks::polyte_build
