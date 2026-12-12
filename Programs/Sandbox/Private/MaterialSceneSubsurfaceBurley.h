#pragma once

#include "MaterialSceneShadingModels.h"

// 장면 I Burley AFIS 첫 프레임 대조다(Docs/Design/Renderer 32.9.5절 RS9b4b2). 그 프레임 GPU
// 입력(GBuffer·조명 뒤 장면 색·깊이·atlas)에서 CPU 기준(Renderer/SubsurfaceBurley.h)을 계산해 타일
// 종류 OR·profile id cache·AFIS·SEPARABLE 목록과 PassOne(SubpassOne — history 없음, 8표본)을
// 맞춘다. history 수명은 실행 중에 프레임마다 대조한다(MaterialSceneSelfTest).
namespace sandbox {

// Burley 첫 프레임을 대조한다(장면 I만 — 다른 장면은 아무것도 하지 않는다).
void CheckSubsurfaceBurley(const char* label, const ShadingModelSceneReadback& run,
                           rocks::Allocator& allocator, ShadingModelSceneCheck check) noexcept;

} // namespace sandbox
