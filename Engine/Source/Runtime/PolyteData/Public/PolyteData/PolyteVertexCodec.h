#pragma once

#include <Base/Types.h>
#include <Core/Math/Vector3.h>

// Polyte 정점 값의 인코딩이다(Docs/Design/Polyte 3.2절). 셰이더의 디코더와 같은 식이다.
namespace rocks {

// 법선 축마다의 bit 수가 드는 범위다.
inline constexpr uint32 PolyteMinNormalBits = 2;
inline constexpr uint32 PolyteMaxNormalBits = 15;
// tangent 각의 bit 수가 드는 범위다.
inline constexpr uint32 PolyteMinTangentBits = 1;
inline constexpr uint32 PolyteMaxTangentBits = 12;

// UV 성분 하나를 20 bit로 바꾼다. [0, 1)은 고른 간격(1/16384)이고 그 밖은 가수 14 bit의 실수다.
// 음수를 포함해 큰 값이 큰 정수가 된다. 표현 범위(±2^31)를 넘으면 끝 값이고 유한하지 않으면 0이다.
//
// 사용 예:
//   const uint32 code = EncodePolyteUv(uv.x);
//   const float restored = DecodePolyteUv(code);   // |restored − uv.x| ≤ 1/32768 (0 ≤ uv.x < 1)
ROCKS_POLYTEDATA_API uint32 EncodePolyteUv(float value) noexcept;
ROCKS_POLYTEDATA_API float DecodePolyteUv(uint32 code) noexcept;

// 단위 벡터를 축마다 bits bit인 팔면체 격자로 바꾼다. 둘러싼 네 격자점 가운데 원래 방향에 가장
// 가까운 것이다. 결과는 x | y << bits다. 길이가 0이거나 유한하지 않으면 +Z다.
ROCKS_POLYTEDATA_API uint32 EncodePolyteNormal(const Vec3& normal, uint32 bits) noexcept;
ROCKS_POLYTEDATA_API Vec3 DecodePolyteNormal(uint32 code, uint32 bits) noexcept;

// 법선에 수직인 두 축이다.
struct PolyteTangentFrame {
    Vec3 x;
    Vec3 y;
};

// 단위 벡터 normal에 수직인 두 축이다. 저장한 tangent를 풀 때는 아래의 것을 쓴다.
ROCKS_POLYTEDATA_API PolyteTangentFrame PolyteTangentFrameOf(const Vec3& normal) noexcept;

// EncodePolyteNormal의 결과가 가리키는 법선에 수직인 두 축이다. 저장한 tangent는 이 축에서 잰
// 각이다. 팔면체 격자에는 |x|와 |z|가 꼭 같은 법선이 많아 float로 견주면 CPU와 GPU가 다른 축을 고를
// 수 있다. 그래서 축을 격자의 정수로 고른다(셰이더의 PolyteSwapsTangentAxes와 같은 식).
//
// 사용 예:
//   const uint32 code = EncodePolyteNormal(normal, normalBits);
//   const PolyteTangentFrame frame = PolyteTangentFrameOf(code, normalBits);
ROCKS_POLYTEDATA_API PolyteTangentFrame PolyteTangentFrameOf(uint32 normalCode,
                                                             uint32 normalBits) noexcept;

// 각 번호의 tangent다(단위 길이, 법선에 수직). 한 바퀴를 2^bits로 나눈다.
ROCKS_POLYTEDATA_API Vec3 DecodePolyteTangent(uint32 angle, uint32 normalCode, uint32 normalBits,
                                              uint32 bits) noexcept;

} // namespace rocks
