#pragma once

#include "PolyteSplitMesh.h"

// 삼각형 안에서 변위가 보간한 값과 가장 많이 어긋나는 자리를 찾는다(Docs/Design/Polyte 9.8.3절 2,
// UE TAdaptiveTessellator::FindSplitBVH).
namespace rocks::polyte_build {

// 삼각형을 넷씩 쪼갠 조각 하나다. 오차는 모두 거리의 제곱(cm²)이다.
struct SplitCandidate {
    float minimumError = 0.0f;
    float maximumError = 0.0f;
    // 변을 2^level로 나눈 격자의 자리다.
    uint16 x = 0;
    uint16 y = 0;
    uint8 level = 0;
    bool flipped = false;
};

// 스레드마다 하나를 두고 삼각형마다 다시 쓴다.
class SplitSearch {
public:
    // targetError는 허용하는 어긋남이자 새 정점 사이의 간격(cm)이다.
    SplitSearch(const SplitMesh& mesh, float targetError, Allocator& scratch) noexcept
        : mesh_(mesh), spacing_(targetError), target_(targetError * targetError), heap_(scratch) {
    }

    // 나눌 자리를 찾으면 split에 무게중심 좌표를 쓰고 참이다. 오류: 할당 실패.
    Result<bool> Find(uint32 triangle, Vec3& split) noexcept;

private:
    struct Corners {
        Vec3 normals[3];
        Vec2 uvs[3];
        Vec3 displacements[3];
        // k번째는 꼭짓점 k에서 다음 꼭짓점까지의 길이다.
        float edges[3] = {};
        bool canFlip[3] = {};
        float area = 0.0f;
    };

    void BoundError(const Vec3 (&places)[3], SplitCandidate& out) const noexcept;
    uint32 TexelSamples(const Vec3 (&places)[3]) const noexcept;
    // 변에 붙은 자리를 옮긴다. 쓸 수 없는 자리면 거짓이다.
    bool Settle(Vec3& place) const noexcept;
    void Sample(const Vec3 (&places)[3], uint32 count) noexcept;
    Result<void> Push(const SplitCandidate& candidate) noexcept;
    SplitCandidate Pop() noexcept;

    // 이만큼은 어긋나야 더 볼 값어치가 있다.
    float Threshold() const noexcept {
        return bestError_ * 1.25f + target_;
    }

    const SplitMesh& mesh_;
    float spacing_ = 0.0f;
    float target_ = 0.0f;
    // 오차의 상한이 큰 것이 앞에 있는 힙이다.
    Array<SplitCandidate> heap_;
    const PolyteHeightMap* map_ = nullptr;
    uint32 triangle_ = 0;
    Corners corners_;
    float bestError_ = 0.0f;
    Vec3 best_{};
};

} // namespace rocks::polyte_build
