#include "PolyteShadowTestScenes.h"

#include "PolyteShadowExpectation.h"
#include "VirtualShadowTestStage.h"

#include <Shared/PolyteShadingLayout.h>
#include <Shared/PolyteVisibilityLayout.h>

#if SANDBOX_POLYTE_BUILD
namespace sandbox {

using namespace rocks;

namespace polyte_shadow_test_scenes {

using namespace polyte_layout;

constexpr uint32 Unshaded = PolyteSectionMaterialRaster | 1u << PolyteSectionBinShift;
constexpr uint32 Displaced =
    PolyteSectionMaterialRaster | PolyteSectionDisplaced | 2u << PolyteSectionBinShift;
static_assert(PolyteShadowTestBins == 3);

constexpr uint32 SectionStates[] = {0u,
                                    0u,
                                    PolyteSectionHidden,
                                    0u,
                                    PolyteSectionHidden,
                                    PolyteSectionTwoSided,
                                    PolyteSectionNoShadow,
                                    0u,
                                    Unshaded,
                                    Displaced,
                                    Displaced,
                                    Displaced,
                                    0u,
                                    Displaced};
static_assert(sizeof(SectionStates) / sizeof(SectionStates[0]) ==
              static_cast<uint32>(PolyteShadowSections::Count) * PolyteTestShape::SectionCount);

const PolyteShadowInstance ShadowInstances[] = {
    {Vec3d(300.0, 100.0, -200.0), 1.0, 0, true},
    // 점광원에서 앞의 구를 조금 가린다.
    {Vec3d(150.0, 40.0, -60.0), 0.5, 0, false},
    {Vec3d(-350.0, 200.0, 50.0), 0.5, 0, false},
    {Vec3d(100.0, -450.0, 100.0), -1.0, 0, true},
    {Vec3d(500.0, 400.0, -100.0), 1.0, 1, true},
    {Vec3d(-200.0, -500.0, -300.0), 1.0, 1, false},
    // 거친 mip에서는 texel 몇 개뿐이다.
    {Vec3d(150.0, 250.0, 100.0), 0.15, 0, true},
    {Vec3d(-400.0, 0.0, 0.0) - VirtualShadowTestSunDirection * VirtualShadowTestHighDistance, 2.0,
     0, true, 0.2},
    // 단계 8에서는 흔들리고 9와 10에서는 서 있다.
    {Vec3d(-100.0, 550.0, -150.0), 0.9, 0, true, 0.0, 50.0}};

// 막는 물체를 보는 장면이다. 첫 구가 점광원과 방향광의 것을, 둘째 구가 spot의 것을 막는다.
const PolyteShadowInstance OcclusionInstances[] = {{Vec3d(20.0, 0.0, 100.0), 0.7, 0, true},
                                                   {Vec3d(-612.0, 0.0, 216.0), 1.0, 0, true},
                                                   // 첫 구 바로 아래라 점광원에서 보이지 않는다.
                                                   {Vec3d(20.0, 0.0, -300.0), 1.0, 0, true},
                                                   {Vec3d(120.0, 90.0, -300.0), 0.4, 0, true},
                                                   {Vec3d(-80.0, -60.0, -320.0), 0.5, 1, true},
                                                   {Vec3d(20.0, 110.0, -260.0), 0.3, 0, false},
                                                   // 방향광에서 첫 구의 뒤다.
                                                   {Vec3d(20.0, 180.0, -140.0), 0.3, 0, true},
                                                   {Vec3d(20.0, 420.0, -460.0), 0.4, 1, false},
                                                   // spot에서 둘째 구의 뒤다.
                                                   {Vec3d(156.0, 0.0, -8.0), 0.8, 0, true},
                                                   {Vec3d(-250.0, 30.0, 110.0), 0.5, 0, false},
                                                   // 아무것도 막지 않는다.
                                                   {Vec3d(-300.0, -450.0, 0.0), 1.0, 0, true}};

// 방향광에서 가장 또렷한 맵(단계 8)의 먼 면에 걸치는 거리(cm)다. 깊이의 범위는 카메라에서 512000
// cm지만, 방향광이 움직이는 동안 깊이의 중심을 그대로 두므로(VirtualShadowMapList::AddClipmap) 멈춘
// 뒤에는 면이 130 cm쯤 가깝다. 그때 반지름 200 cm인 구의 가장자리는 면 뒤, 가운데는 앞이다.
constexpr double FarPlaneDistance = 512020.0;

// 삼각형으로만 그리는 구들이다. 하드웨어와 compute가 같은 texel을 덮어야 한다.
const PolyteShadowInstance RasterInstances[] = {
    {Vec3d(300.0, 100.0, -200.0), 1.0, 0, true},
    {Vec3d(150.0, 40.0, -60.0), 0.5, 0, false},
    {Vec3d(100.0, -450.0, 100.0), -1.0, 0, true},
    // 가까운 면에 눌린다.
    {Vec3d(-400.0, 0.0, 0.0) - VirtualShadowTestSunDirection * VirtualShadowTestHighDistance, 2.0,
     0, true, 0.2},
    // 단계 8에서는 뒤쪽이 먼 면에 잘린다.
    {Vec3d(400.0, 0.0, 0.0) + VirtualShadowTestSunDirection * FarPlaneDistance, 2.0, 0, true, 0.2},
    {Vec3d(-300.0, 250.0, -250.0), 1.0, 0, true, 0.0, 0.0, PolyteShadowSections::Open},
    {Vec3d(-350.0, -100.0, -250.0), 1.0, 0, true, 0.0, 0.0, PolyteShadowSections::OpenTwoSided},
    {Vec3d(350.0, -250.0, -250.0), -1.0, 0, false, 0.0, 0.0, PolyteShadowSections::OpenNoShadow},
    {Vec3d(500.0, 400.0, -100.0), 1.0, 0, true, 0.0, 0.0, PolyteShadowSections::Unshaded},
    {Vec3d(-200.0, -500.0, -300.0), 1.0, 0, false, 0.0, 0.0, PolyteShadowSections::Displaced},
    {Vec3d(-100.0, 550.0, -150.0), 0.9, 0, true, 0.0, 0.0, PolyteShadowSections::HalfDisplaced}};

const PolyteShadowInstance VoxelInstances[] = {
    {Vec3d(500.0, 400.0, -100.0), 1.0, 1, true},
    {Vec3d(-200.0, -500.0, -300.0), 1.0, 1, false},
    {Vec3d(100.0, -450.0, 100.0), -1.0, 1, true},
    {Vec3d(-400.0, 0.0, 0.0) - VirtualShadowTestSunDirection * VirtualShadowTestHighDistance, 2.0,
     1, true, 0.2},
    {Vec3d(400.0, 0.0, 0.0) + VirtualShadowTestSunDirection * FarPlaneDistance, 2.0, 1, true, 0.2},
    {Vec3d(-300.0, 250.0, -250.0), 1.0, 1, true, 0.0, 0.0, PolyteShadowSections::Open}};

// 카메라에서 이만큼(cm) 떨어지면 위치가 float로 0.016 cm씩 어긋난다. 두 방식의 정점의 식이 다르면
// 이웃한 cluster 사이에 틈이 생긴다.
constexpr double FarCamera = 150000.0;
constexpr double FarSlack = 0.05;
const PolyteShadowInstance FarInstances[] = {{Vec3d(300.0, 100.0, -200.0), 1.0, 0, true, FarSlack},
                                             {Vec3d(150.0, 40.0, -60.0), 0.5, 0, false, FarSlack},
                                             {Vec3d(-350.0, 200.0, 50.0), 0.5, 0, false, FarSlack},
                                             {Vec3d(100.0, -450.0, 100.0), -1.0, 0, true, FarSlack},
                                             {Vec3d(-350.0, -100.0, -250.0), 1.0, 0, true, FarSlack,
                                              0.0, PolyteShadowSections::OpenTwoSided}};

// 삼각형 장면이 cluster를 고르는 오차다. 1이면 줄인 cluster의 모서리가 64 texel을 넘어 대부분
// 하드웨어로 간다.
constexpr float FineEdge = 0.25f;

constexpr usize MaxInstances = PolyteShadowExpectation::MaxSpheres;
static_assert(sizeof(ShadowInstances) / sizeof(ShadowInstances[0]) <= MaxInstances);
static_assert(sizeof(OcclusionInstances) / sizeof(OcclusionInstances[0]) <= MaxInstances);
static_assert(sizeof(RasterInstances) / sizeof(RasterInstances[0]) <= MaxInstances);

const PolyteShadowMode Modes[] = {
    {"Polyte virtual shadows", ShadowInstances},
    {"Polyte virtual shadows while pages load", ShadowInstances, true},
    {"Polyte virtual shadows behind occluders", OcclusionInstances, false, true},
    {"Polyte virtual shadows behind occluders while pages load", OcclusionInstances, true, true},
    {"Polyte virtual shadow rasters", RasterInstances, false, false, true, Vec3d(), FineEdge},
    {"Polyte virtual shadow rasters of voxels", VoxelInstances, false, false, true},
    {"Polyte virtual shadow rasters far from the camera", FarInstances, false, false, true,
     Vec3d(FarCamera, 0.6 * FarCamera, 0.0), FineEdge}};

} // namespace polyte_shadow_test_scenes

Span<const uint32> PolyteShadowSectionStates() noexcept {
    return Span<const uint32>(polyte_shadow_test_scenes::SectionStates);
}

Span<const PolyteShadowMode> PolyteShadowModes() noexcept {
    return Span<const PolyteShadowMode>(polyte_shadow_test_scenes::Modes);
}

} // namespace sandbox
#endif
