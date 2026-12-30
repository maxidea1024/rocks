#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Vector2.h>
#include <Core/Math/Vector3.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>

// 라이트맵 UV가 잘못된 texel을 찾는다(Docs/Design/Ignis 14.19.7절). 메시 편집기의 UV 보기가 쓴다.
namespace rocks {

// 받는 해상도의 상한이다(굽기와 같다 — 넘으면 IGN004).
inline constexpr uint32 LightmapUvTexelsMaxResolution = 4096;

enum class LightmapUvTexel : uint8 {
    Clean,
    // 중심이 두 삼각형 이상의 안쪽이다. 두 면이 한 texel에 섞여 구워진다.
    Overlapping,
    // 두 chart 이상이 쌍선형 표집으로 읽는다. 이웃 chart의 빛이 경계에 번진다.
    Crowded
};

// 검사할 LOD 하나의 정점과 라이트맵 채널이다. positions와 uvs는 길이가 같고 indices는 삼각형마다
// 정점 번호 셋이다. 호출 동안만 읽는다.
struct LightmapUvSurface {
    Span<const Vec3> positions{};
    Span<const Vec2> uvs{};
    Span<const uint32> indices{};
};

struct LightmapUvTexels {
    explicit LightmapUvTexels(Allocator& allocator) noexcept : texels(allocator) {
    }

    // 격자의 한 변이다. 굽기처럼 3 이상이면 가장자리 한 texel은 여백이고, UV 0–1은 안쪽
    // (resolution − 2)²에 놓인다.
    uint32 resolution = 0;
    uint32 overlappingCount = 0;
    uint32 crowdedCount = 0;
    // 줄(v)마다 resolution개다.
    Array<LightmapUvTexel> texels;
};

// surface를 한 변 resolution인 라이트맵에 놓고 잘못된 texel을 표시한다.
// - 겹침: 굽기 전 검사(CheckLightmapUvs)가 겹침을 찾는 메시만 표시한다. 모든 UV가 0–1 안이면
//   overlappingCount != 0과 검사의 overlapCount != 0이 같다. 이 해상도에 드러나지 않는 겹침은
//   겹친 삼각형의 무게중심이 놓인 texel로 표시한다. 0–1을 벗어난 삼각형이 있으면 검사 없이, 보이는
//   겹침을 모두 표시한다.
// - 여백 모자람: chart는 위치와 UV가 같은 꼭짓점으로 이어진 삼각형들이다. 둘이 읽는 texel을
//   표시한다. 라이트맵 UV 생성은 chart마다 읽는 texel을 떼어 두므로, 생성한 UV는 배치한
//   해상도에서 깨끗하다(폭이 1/32 texel보다 좁은 chart와 접힌 다각형은 예외다).
// - 모든 면이 0–1 전체를 쓰는 것처럼 몹시 겹친 메시는, 살펴본 줄과 칸이 2²⁷을 넘으면 그때까지 찾은
// 것만
//   표시한다.
//
// 예:
//   LightmapUvTexels found(allocator);
//   if (auto done = FindLightmapUvTexels({positions, uvs, indices}, 64, found); !done) {
//       return done;
//   }
//   if (found.crowdedCount != 0) { /* 빨강으로 칠한다 */ }
//
// 오류: 길이나 번호가 맞지 않거나 resolution이 1–4096 밖이면 InvalidArgument, 할당 실패. 실패하면
// out은 비어 있다. 임시 배열도 out의 할당기를 쓴다.
ROCKS_MESHTOOLS_API Result<void> FindLightmapUvTexels(const LightmapUvSurface& surface,
                                                      uint32 resolution,
                                                      LightmapUvTexels& out) noexcept;

} // namespace rocks
