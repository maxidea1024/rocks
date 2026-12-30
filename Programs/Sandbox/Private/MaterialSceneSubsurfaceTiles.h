#pragma once

#include "MaterialSceneShadingModels.h"

#include "../../../Engine/Shaders/Shared/SubsurfaceTileLayout.h"

// 장면 I 산란 타일 분류 대조다(Docs/Design/Renderer 32.8.3절 RS9b3a). GBuffer B·D readback과 CPU
// 기하 깊이로 CPU가 타일 표지를 다시 만들고(Renderer/SubsurfaceTiles.h 식 — UE
// PostProcessSubsurfaceTile.usf 표본 UV), GPU 표지·목록(순서까지)·개수·간접 인자와 맞춘다.
namespace sandbox {

// 산란 타일 분류를 대조한다(장면 I만 — 다른 장면은 아무것도 하지 않는다).
void CheckSubsurfaceTiles(const char* label, const ShadingModelSceneReadback& run,
                          rocks::Allocator& allocator, ShadingModelSceneCheck check) noexcept;

} // namespace sandbox
