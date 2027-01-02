#pragma once

#include "BakeMaterialUse.h"

#include <MaterialCompiler/MaterialTranslationTarget.h>

namespace rocks {

struct ShaderSettings;

namespace shader {

struct ShaderFormatFacts;

} // namespace shader

} // namespace rocks

namespace rocks::bake_material {

// 용도의 번역 대상이다(Docs/Design/Ignis 14.9.1절). facts와 settings는 대상 프로필의 것이다.
//
// 사용 예:
//   const auto target = MakeBakeMaterialTarget(BakeMaterialUse::Surface, facts,
//   profile.shaderSettings); material::TranslateMaterial(allocator, prepared.Input(catalog, names,
//   nullptr, target), out);
//
// 품질은 None이고 런타임 가상 텍스처는 늘 끈다: 구운 결과가 그때 카메라가 본 페이지에 따라 달라지면
// 안 된다. 읽는 노드는 비어 있을 때의 상수를 내고 TranslateBakeMaterial이 문제로 알린다. 표면 값만
// 읽으므로 다층 표면을 화소에 담는 방식(렌더 경로 DeferredLayered)은 쓰지 않는다.
// lightBake는 표면만 참이다. 구름과 sky 재질은 보이는 그대로 찍으므로 보통 셰이더의 갈래를
// 쓴다(14.13.3·14.14.4절).
material::MaterialTranslationTarget MakeBakeMaterialTarget(BakeMaterialUse use,
                                                           const shader::ShaderFormatFacts& facts,
                                                           const ShaderSettings& settings) noexcept;

} // namespace rocks::bake_material
