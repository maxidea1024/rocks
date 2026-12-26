#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Matrix4.h>
#include <Core/Math/Vector3.h>

#include "MaterialScenePathTracing.h"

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
    SkyDome
};

struct PathTranslucencyBox {
    rocks::Vec3d center;
    rocks::Vec3d half;
    PathTranslucencyMaterial material = PathTranslucencyMaterial::LitConstant;
};

inline constexpr rocks::uint32 PathTranslucencyMaxBoxes = 6;

// 반투명 내용이 아니면 비어 있다.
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
