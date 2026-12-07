#pragma once

#include <MaterialSchema/MaterialContextValue.h>
#include <ShaderCore/ShaderFormatFacts.h>

// 셰이더 형식의 머티리얼 능력 등급이다(Docs/Design/Renderer 21.4절, MaterialSystem 개정 85 —
// RendererShaders에서 옮겼다). 머티리얼 pass 타입을 정의하는 모듈(RendererShaders·UiRender)의 거르기가
// traits.minimumTier와 비교한다. 형식 정의 capabilityTier(셰이더 시스템 12.1절 개정 73)를 그대로
// 옮긴다 — DXC 셰이더 모델과 따로다(VULKAN_SM5·METAL_SM5는 셰이더 모델 6_0이지만 Sm5다).
//
// 사용 예(머티리얼 pass 거르기):
//   if (static_cast<uint8>(material::MaterialCapabilityTierOf(format)) <
//       static_cast<uint8>(traits.minimumTier)) { return false; }
namespace rocks::material {

// 형식 정의·라이브러리 읽기가 범위를 검사하므로 모르는 값은 계약 위반이다(Error 로그와 Mobile).
ROCKS_MATERIALRUNTIME_API MaterialCapabilityTier
MaterialCapabilityTierOf(const shader::ShaderFormatFacts& format) noexcept;

} // namespace rocks::material
