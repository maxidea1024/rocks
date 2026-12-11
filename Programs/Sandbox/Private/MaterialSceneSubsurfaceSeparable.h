#pragma once

#include "MaterialSceneShadingModels.h"

// 장면 I 산란 setup·분리형 대조다(Docs/Design/Renderer 32.8.4절 RS9b3b). 단계마다 GPU 입력에서 CPU
// 기준(Renderer/SubsurfaceSeparable.h)을 계산해 GPU 결과와 맞춘다: setup은 조명 뒤 장면 색·GBuffer·
// 깊이 readback에서, 가로는 GPU Setup에서, 세로는 GPU SubpassOne에서다(단계 사이 오차가 쌓이지
// 않는다). 타일 밖은 0이어야 하고, 커널이 결과를 바꾼 픽셀과 균일 입력 불변 픽셀을 센다.
namespace sandbox {

// 산란 setup·분리형을 대조한다(장면 I만 — 다른 장면은 아무것도 하지 않는다).
void CheckSubsurfaceSeparable(const char* label, const ShadingModelSceneReadback& run,
                              rocks::Allocator& allocator, ShadingModelSceneCheck check) noexcept;

} // namespace sandbox
