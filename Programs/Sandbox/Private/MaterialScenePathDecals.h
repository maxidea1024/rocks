#pragma once

#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Matrix4.h>
#include <Core/Math/Vector3.h>

#include "MaterialScenePathTracing.h"

// 장면 PA의 데칼 내용(Docs/Design/RayScene 10.15.5절)이다. 방향광 하나가 비추는 바닥에 데칼을
// 위에서 아래로 투영한다. 바닥의 한쪽은 데칼을 받지 않고, 공중의 거울은 카메라 뒤의 데칼을 비춘다.
// 상자는 MaterialScenePathTranslucency.h의 목록에 있다.
namespace sandbox {

// 데칼에 거는 시험 머티리얼이다.
enum class PathDecalMaterial : rocks::uint8 {
    BaseColor,
    NormalRoughness,
    Emissive,
    AlphaComposite
};

// 바닥에 놓인 사각형이다. 겹치면 sortOrder가 큰 것이 위다.
struct PathSceneDecal {
    double centerX = 0.0;
    double centerY = 0.0;
    double halfX = 0.0;
    double halfY = 0.0;
    PathDecalMaterial material = PathDecalMaterial::BaseColor;
    rocks::int32 sortOrder = 0;
};

inline constexpr rocks::uint32 PathSceneMaxDecals = 9;

// 데칼 내용이 아니면 비어 있다.
rocks::Span<const PathSceneDecal> PathSceneDecals(PathTracingSceneContent content) noexcept;
// 투영하는 축은 world의 아래, 탄젠트의 x는 world의 x다.
rocks::Mat4d PathSceneDecalTransform(const PathSceneDecal& decal) noexcept;

void CheckPathDecals(const PathTracingSceneReadback& run, PathTracingSceneCheckFn check) noexcept;

} // namespace sandbox
