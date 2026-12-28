#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Matrix4.h>
#include <Core/Math/Vector3.h>

#include "MaterialScenePathTracing.h"
#include "MaterialSceneRadiaCommon.h"

// 장면 PA의 반투명 내용(Docs/Design/RayScene 10.13.6절)이다. 물체는 모두 축에 나란한 상자다. 카메라
// 광선은 상자의 앞면만 만나고, 그림자 광선은 두 면을 모두 지난다.
namespace sandbox {

// 상자에 거는 시험 머티리얼이다.
enum class PathTranslucencyMaterial : rocks::uint8 {
    LitConstant,
    UnlitConstant,
    Translucent,
    AlphaComposite,
    Modulate,
    ThinTranslucent,
    SkyDome,
    Glass,
    Water,
    Mirror,
    // 셰이딩 모델의 판(MaterialScenePathModels.h)이다. Layer*는 TestContentLayered에만 있다.
    ClearCoat,
    Cloth,
    TwoSidedFoliage,
    Hair,
    HairRough,
    // 표면 아래로 산란하는 판(MaterialScenePathScatter.h)이다.
    Subsurface,
    ProfileSkinDefault,
    LayerScatter,
    LayerA,
    LayerB,
    LayerMix,
    LayerCoat,
    LayerSpecularProfile,
    // 빛을 흡수하지 않는 거친 판(MaterialScenePathEnergy.h)이다.
    RoughMetal,
    White,
    RoughGlass,
    // 볼륨 조명을 받는 반투명 판(MaterialScenePathVolumeLit.h)이다.
    VolumeLitNonDirectional,
    VolumeLitDirectional,
    // 블렌드가 holdout인 판(MaterialScenePathHoldout.h)이다.
    AlphaHoldout
};

struct PathTranslucencyBox {
    rocks::Vec3d center;
    rocks::Vec3d half;
    PathTranslucencyMaterial material = PathTranslucencyMaterial::LitConstant;
    bool receivesDecals = true;
    // holdout인 인스턴스다.
    bool holdout = false;
};

inline constexpr rocks::uint32 PathTranslucencyMaxBoxes = 7;

// 광선이 상자의 앞면으로 들어가는 거리와 그 면의 축이다. 만나지 않으면 거리가 음수, 상자 안에서
// 시작하면 0이다.
struct PathBoxFace {
    double distance = -1.0;
    rocks::uint32 axis = 0;
};

// margin(cm)만큼 키운 상자를 본다.
PathBoxFace EnterPathBox(const PathTranslucencyBox& box, const rocks::Vec3d& start,
                         const rocks::Vec3d& direction, double margin) noexcept;

// 픽셀 필터의 네 귀가 모두 상자의 axis 쪽 앞면을 보는가다.
bool PathBoxFillsPixel(const PathTranslucencyBox& box, const radia_test::RadiaCameraRays& rays,
                       const rocks::Vec3d& start, rocks::uint32 column, rocks::uint32 row,
                       rocks::uint32 axis) noexcept;

// 상자의 모서리 하나라도 픽셀 필터를 지나는가다. 거짓이면 상자가 필터를 모두 덮거나 전혀 덮지
// 않는다. 가려진 모서리도 센다. 얇은 판의 귀는 필터의 네 귀 사이로 들어올 수 있어 네 귀만 봐서는
// 모른다.
bool PathBoxEdgeCrossesPixel(const PathTranslucencyBox& box,
                             const radia_test::RadiaCameraRays& rays, const rocks::Vec3d& start,
                             rocks::uint32 column, rocks::uint32 row) noexcept;

// 자기 상자를 그리지 않는 내용이면 비어 있다.
rocks::Span<const PathTranslucencyBox>
PathTranslucencyBoxes(PathTracingSceneContent content) noexcept;
// 한 변이 100 cm인 cube를 상자로 만드는 행렬이다.
rocks::Mat4d PathTranslucencyTransform(const PathTranslucencyBox& box) noexcept;

// 겹친 판과 하늘은 비추는 빛이 없어 식 하나로 정해진다. 첫 표본도 잡음이 없다.
void CheckPathLayers(PathTracingSceneContent content, const PathTracingSceneReadback& run,
                     PathTracingSceneCheckFn check) noexcept;
// 바닥에 떨어진 색 있는 그림자다.
void CheckPathColoredShadows(const PathTracingSceneReadback& run,
                             PathTracingSceneCheckFn check) noexcept;

} // namespace sandbox
