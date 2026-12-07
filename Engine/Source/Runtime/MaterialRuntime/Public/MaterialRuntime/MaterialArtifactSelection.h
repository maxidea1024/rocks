#pragma once

#include <Core/Containers/Span.h>
#include <Core/Text/StringView.h>
#include <MaterialSchema/MaterialFormatArtifact.h>
#include <MaterialSchema/MaterialQualityLevel.h>

// 머티리얼 artifact 고르기다(Docs/Design/Renderer 23.4절, UiToolkit 41.4절 b3 — 월드 렌더러와 UI
// 렌더러가 같은 규칙을 쓴다). (장치 셰이더 형식, 품질)이 같은 항목을 고르고, 없으면 그 형식의 품질
// None 항목을 고른다(UE FMaterialResource 품질 대체 — 품질별 artifact가 없는 머티리얼은 None
// 하나다).
//
// 사용 예:
//   const material::MaterialFormatArtifact* chosen = material::SelectMaterialArtifact(
//       material.formatArtifacts.View(), format.FormatId(), quality);
//   if (chosen == nullptr) { /* 그 형식 artifact 없음 — 대체 */ }
//   const material::MaterialArtifact& artifact = material.artifacts[chosen->artifact];
namespace rocks::material {

// 고른 항목이다(없으면 nullptr). 항목의 artifact 번호 범위는 검사하지 않는다 — 쿠킹 데이터는
// ValidateCookedMaterial로 먼저 검증한다.
ROCKS_MATERIALRUNTIME_API const MaterialFormatArtifact*
SelectMaterialArtifact(Span<const MaterialFormatArtifact> formatArtifacts, StringView formatId,
                       MaterialQualityLevel quality) noexcept;

} // namespace rocks::material
