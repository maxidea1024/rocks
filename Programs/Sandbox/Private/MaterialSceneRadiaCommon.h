#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Math/IntVector.h>
#include <Core/Math/Matrix4.h>
#include <Core/Math/Quaternion.h>
#include <Core/Math/Vector3.h>
#include <RenderData/RenderLightDesc.h>
#include <RenderData/ViewDesc.h>

// 장면 RL(surface cache 조명 — Docs/Design/Renderer 37.5j절)과 RG(화면 probe — 37.5m절)가 함께 쓰는
// 방과 그 CPU 답이다. 바닥, 벽, 상자는 모두 cube 메시(한 변 100 cm)이고 머티리얼은 M_LitConstant다.
//
// 사용 예:
//   const radia_test::RadiaCameraRays rays(view, size);
//   const radia_test::RadiaSurfaceHit hit =
//       radia_test::TraceObjects(view.cameraLocation, rays.DirectionOf(column, row));
//   if (hit.found) { ... radia_test::IndirectIrradiance(hit, seed, light) ... }
namespace sandbox::radia_test {

inline constexpr rocks::uint32 RadiaSceneObjects = 3;
inline constexpr rocks::uint32 RadiaSceneFloor = 0;
// 방에 세우는 반투명 상자다. 거리장과 카드에 없어 TraceObjects는 지나간다.
inline constexpr rocks::uint32 RadiaSceneTranslucentBox = RadiaSceneObjects;
// M_LitConstant의 자체발광이다.
inline constexpr double RadiaSceneEmissive = 0.01;
// M_LitConstant의 거칠기다.
inline constexpr double RadiaSceneRoughness = 0.45;
// 거울 바닥에 거는 M_SsrMirror의 거칠기다.
inline constexpr double RadiaSceneMirrorRoughness = 0.05;
// 렌더러가 넘기는 간접광 그림(37.5o절 4)의 칸이다: 앞면, 뒷면, 거친 반사(Deferred만), 짧은 거리 AO.
inline constexpr rocks::uint32 RadiaGatherImageRoughRow = 2;
rocks::uint32 RadiaGatherImageOcclusionRow(rocks::render::RenderPath path) noexcept;

// 방의 바닥을 무엇으로 두는가다. 윗면은 같다.
enum class RadiaRoomFloor : rocks::uint8 {
    Mesh,
    // 평평한 지형이다(장면 GT — MaterialSceneRadiaTerrain.h).
    Terrain
};

rocks::Mat4d RadiaSceneTransform(rocks::uint32 object) noexcept;
rocks::Vec3d RadiaSceneHalfSize(rocks::uint32 object) noexcept;
rocks::render::RenderLightDesc RadiaSceneSun() noexcept;
// 이 방향의 광원에 줄 수 있는 접선이다. direction은 단위 벡터다. 방향만 바꾸고 접선을 그대로 두면
// 렌더러가 그 광원을 받지 않는다.
rocks::Vec3d RadiaLightTangent(const rocks::Vec3d& direction) noexcept;
// 세 물체와 상자의 그림자가 보이는 카메라다. 시간 AA와 화면 효과를 끄고 노출은 1이다.
rocks::render::ViewDesc MakeRadiaSceneView(rocks::IntVec2 size) noexcept;

rocks::Vec3d RadiaSceneToSun() noexcept;
rocks::Vec3d RadiaSceneSunColor() noexcept;
// 머티리얼의 확산색과, 거친 반사를 확산에 더한 색(surface cache가 담는 것)이다.
rocks::Vec3d LitConstantDiffuse() noexcept;
rocks::Vec3d LitConstantColor() noexcept;
// 머티리얼의 F0이다.
rocks::Vec3d LitConstantSpecular() noexcept;

// 거리장 추적과 무관한 광선이 만난 면이다.
struct RadiaSurfaceHit {
    bool found = false;
    rocks::uint32 object = 0;
    double distance = 0.0;
    rocks::Vec3d position;
    rocks::Vec3d normal;
};

RadiaSurfaceHit TraceObjects(const rocks::Vec3d& start, const rocks::Vec3d& direction) noexcept;

// 물체 하나만 본다. RadiaSceneTranslucentBox도 된다.
RadiaSurfaceHit TraceObject(rocks::uint32 object, const rocks::Vec3d& start,
                            const rocks::Vec3d& direction) noexcept;

// 모든 물체에서 margin(cm)보다 먼 자리인가다.
bool IsOpenPlace(const rocks::Vec3d& position, double margin) noexcept;

// 면의 안쪽이고 다른 물체에서 멀어서, 거리장의 둥근 모서리가 결과를 바꾸지 않는 자리인가다.
bool IsClearHit(const RadiaSurfaceHit& hit, const rocks::Vec3d& start,
                const rocks::Vec3d& direction) noexcept;

// 만난 자리가 면의 가장자리에서 먼가다.
bool IsClearSurface(const RadiaSurfaceHit& hit) noexcept;

enum class RadiaShade : rocks::uint8 {
    Lit,
    Shadow,
    Unknown
};

// 해의 그림자다. 그림자의 경계에서 margin(cm) 안이면 Unknown이다.
RadiaShade ShadeOf(const RadiaSurfaceHit& hit, double margin) noexcept;

// 경로 추적이 만나는 빛이다. sky는 어느 방향에서나 같은 하늘의 밝기다.
struct RadiaSceneLight {
    double sun = 1.0;
    rocks::Vec3d sky = rocks::Vec3d::Zero();
    // 바닥이 M_SsrMirror(금속, 자체발광 없음)다. 튕긴 빛에서는 확산으로 어림한다(surface cache와
    // 같다).
    bool mirrorFloor = false;
    // 처음 맞은 자리부터 이 수까지는 해의 정반사(GGX)를 거친 어림(0.45 × F0) 대신 그대로 센다.
    // 히트의 머티리얼을 비추는 방식의 답이다(RayScene 8.4절).
    rocks::uint32 glossyHits = 0;
};

// 자리에 닿는 조도다. 간접광은 여러 번 튕긴 빛과 하늘빛의 합이고, seed가 같으면 값이 같다.
rocks::Vec3d DirectIrradiance(const RadiaSurfaceHit& hit, const RadiaSceneLight& light) noexcept;
rocks::Vec3d IndirectIrradiance(const RadiaSurfaceHit& hit, rocks::uint32 seed,
                                const RadiaSceneLight& light) noexcept;
// 위와 같은 빛을 SH 두 단계로 줄여 구한 조도다. radiosity의 probe가 이렇게 저장한다(37.5k절 4).
// 스치는 빛은 실제보다 밝고 정면의 빛은 어둡다.
rocks::Vec3d TwoBandIndirectIrradiance(const RadiaSurfaceHit& hit, rocks::uint32 seed,
                                       const RadiaSceneLight& light) noexcept;

// 표면이 없는 자리에 사방에서 오는 빛이다. 해의 직접광은 없다.
struct RadiaSphereLight {
    // 모든 방향의 밝기의 평균이다.
    rocks::Vec3d average = rocks::Vec3d::Zero();
    // 밝기(휘도) × 방향의 평균이다.
    rocks::Vec3d moment = rocks::Vec3d::Zero();
};

RadiaSphereLight SphereLight(const rocks::Vec3d& position, rocks::uint32 seed,
                             const RadiaSceneLight& light) noexcept;

// toCamera에서 볼 때 보이는 GGX 미세면이 비추는 밝기의 평균이다(Fresnel과 가림은 곱하지 않는다).
// 셰이더처럼 분포의 꼬리 10%는 뺀다. 표면 뒤로 가는 방향은 0으로 센다.
rocks::Vec3d ReflectedRadiance(const RadiaSurfaceHit& hit, const rocks::Vec3d& toCamera,
                               double roughness, rocks::uint32 seed,
                               const RadiaSceneLight& light) noexcept;

// 화면 probe의 거친 반사가 내는 값이다(37.5o절 4.2). 표본 네 개를 밝기로 눌러 섞은 뒤 되돌리므로,
// 밝고 어두운 곳이 함께 보이는 lobe는 ReflectedRadiance보다 어둡다. 방향은 probe의 칸만큼 퍼진다.
rocks::Vec3d CompressedReflectedRadiance(const RadiaSurfaceHit& hit, const rocks::Vec3d& toCamera,
                                         double roughness, rocks::uint32 seed,
                                         const RadiaSceneLight& light) noexcept;

// 화소의 가운데를 지나는 카메라 광선이다. 화소 사이의 자리도 된다.
class RadiaCameraRays {
public:
    RadiaCameraRays(const rocks::render::ViewDesc& view, rocks::IntVec2 size) noexcept;

    rocks::Vec3d DirectionOf(double column, double row) const noexcept;

private:
    rocks::Quatd rotation_;
    double tangent_;
    rocks::IntVec2 size_;
};

// RGBA16Float 그림(줄 사이 빈 곳 없음)의 화소다.
rocks::Vec3d PixelColor(const rocks::Array<rocks::uint8>& image, rocks::usize index) noexcept;
double PixelAlpha(const rocks::Array<rocks::uint8>& image, rocks::usize index) noexcept;

double LuminanceOf(const rocks::Vec3d& color) noexcept;
double LargestError(const rocks::Vec3d& left, const rocks::Vec3d& right) noexcept;
// 성분마다의 상대 오차의 가장 큰 값이다. 0에 가까우면 floor에 견준다.
double LargestRelativeError(const rocks::Vec3d& value, const rocks::Vec3d& expected,
                            double floor) noexcept;

// 물체 하나에서 견준 화소의 합이다.
struct RadiaFaceSum {
    rocks::Vec3d value = rocks::Vec3d::Zero();
    rocks::Vec3d expected = rocks::Vec3d::Zero();
    rocks::uint32 count = 0;

    void Add(const rocks::Vec3d& pixel, const rocks::Vec3d& answer) noexcept;
    rocks::Vec3d AverageValue() const noexcept;
    rocks::Vec3d AverageExpected() const noexcept;
};

const char* RadiaObjectName(rocks::uint32 object) noexcept;

} // namespace sandbox::radia_test
