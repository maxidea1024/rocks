#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>

// 같은 장면을 두 방법으로 그린 그림을 화소마다 대조하는 도구다. 변환이나 정점을 float로 다시 계산한
// 두 그림은 물체 경계의 화소가 조금 다르므로, 허용 차이를 넘은 원소의 수를 센다.
//
// 사용 예:
//   const SceneImageDifference depth = CompareSceneDepth(left.depth, right.depth);
//   check(depth.beyond <= pixels * SceneImageEdgeFraction, "...");
namespace sandbox {

// 허용을 넘은 원소의 비율 한도다(물체 경계의 화소).
inline constexpr double SceneImageEdgeFraction = 0.004;

// 두 값 목록의 대조 결과다.
struct SceneImageDifference {
    void Add(double left, double right, double tolerance) noexcept;

    // 허용을 넘은 원소와, 조금이라도 다른 원소의 수다.
    rocks::usize beyond = 0;
    rocks::usize any = 0;
    double largest = 0.0;
};

// 두 목록의 크기는 같아야 한다(부르는 쪽이 먼저 본다).
// RGBA8 화면이다. 허용은 3단계다.
SceneImageDifference CompareSceneDisplay(const rocks::Array<rocks::uint8>& left,
                                         const rocks::Array<rocks::uint8>& right) noexcept;
// 역 z 깊이다.
SceneImageDifference CompareSceneDepth(const rocks::Array<float>& left,
                                       const rocks::Array<float>& right) noexcept;
// 화소마다 half 둘인 velocity다.
SceneImageDifference CompareSceneVelocity(const rocks::Array<rocks::uint8>& left,
                                          const rocks::Array<rocks::uint8>& right) noexcept;
// D16 그림자 atlas다. 허용은 2단계다.
SceneImageDifference CompareSceneShadowAtlas(const rocks::Array<rocks::uint8>& left,
                                             const rocks::Array<rocks::uint8>& right) noexcept;

// 한 변이 size인 D16 그림자 atlas 둘에서, 래스터 자리의 반올림으로 설명되지 않는 텍셀의 수다. 같은
// 삼각형을 다른 자리의 viewport에 그리면 꼭짓점이 1/256 텍셀의 격자에 다르게 붙고, 깊이는 그 거리에
// 텍셀 사이의 기울기를 곱한 만큼 달라진다. 텍셀마다 한 단계 + 기울기의 1/64까지 허용한다.
rocks::usize CountShadowDepthMismatches(const rocks::Array<rocks::uint8>& left,
                                        const rocks::Array<rocks::uint8>& right,
                                        rocks::uint32 size) noexcept;

// half 목록의 index번째 값이다.
double SceneHalfAt(const rocks::Array<rocks::uint8>& bytes, rocks::usize index) noexcept;

// 물체가 velocity를 쓴 화소 수다.
rocks::usize CountWrittenVelocity(const rocks::Array<rocks::uint8>& velocity) noexcept;

// 물체가 쓴 velocity가 허용(CompareSceneVelocity의 것)보다 큰 화소 수다. 멈춘 물체가 velocity를
// 써도 세지 않는다.
rocks::usize CountMovingVelocity(const rocks::Array<rocks::uint8>& velocity) noexcept;

// 화면 귀퉁이의 벽보다 가까운 화소 수다.
rocks::usize CountPixelsBeforeWall(const rocks::Array<float>& depth) noexcept;

// covered에는 벽보다 가까운 것이 있는데 depth에는 없는 화소 수다. 두 깊이의 크기는 같다.
rocks::usize CountUncoveredPixels(const rocks::Array<float>& covered,
                                  const rocks::Array<float>& depth) noexcept;

} // namespace sandbox
