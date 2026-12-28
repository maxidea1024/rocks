#pragma once

#include <Core/Containers/Span.h>

#include "MaterialScenePathTranslucency.h"

// 장면 PA의 holdout(Docs/Design/RayScene 13.12절)이다. holdout인 것은 빛을 내지 않고, 가린 만큼
// 출력 알파에 구멍을 남긴다(1이 빈 자리다). 비추는 빛이 없어 답은 식 하나로 정해진다.
namespace sandbox {

// 출력 알파를 전파하고 primitive holdout을 켜는 내용인가다.
bool PathSceneHoldsOut(PathTracingSceneContent content) noexcept;

// 바닥과 holdout인 물체들이다. 판 하나는 인스턴스가 아니라 머티리얼의 블렌드가 holdout이다.
rocks::Span<const PathTranslucencyBox> PathHoldoutBoxes() noexcept;

void CheckPathHoldout(const PathTracingSceneReadback& run, PathTracingSceneCheckFn check) noexcept;
// 스스로 빛나는 바닥을 holdout인 안개가 가린다.
void CheckPathHeldFog(const PathTracingSceneReadback& run, PathTracingSceneCheckFn check) noexcept;

} // namespace sandbox
