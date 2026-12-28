#pragma once

#include "BakeMaterialConstantInputs.h"

#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <MaterialCook/MaterialArtifactLinks.h>
#include <MaterialSchema/MaterialArtifact.h>

namespace rocks::material {

class IrModule;

} // namespace rocks::material

// 굽기의 머티리얼 상수 블록이다(Docs/Design/Ignis 14.9.3절 "상수 블록", 결정 IGD56). 파라미터에
// 기대는 Uniform 식은 런타임이 상수 프로그램으로 계산해 셰이더에 넘기고, 그 규칙(안전 제수 등)이
// 셰이더와 다르다. 굽기도 런타임 함수(EvaluateMaterialConstants)를 그대로 불러 화면과 같은 값을
// 쓴다.
//
// 만들기와 평가가 나뉜다: 만들기는 번역 직후(모듈과 연결이 살아 있을 때), 평가는 텍스처 크기를 안
// 뒤다.
//
// 사용 예:
//   // 번역 직후(BuildBakeMaterialValues)
//   MakeBakeMaterialConstants(allocator, module, links, values.program);
//   // 텍스처를 빌드한 뒤
//   BakeMaterialConstantInputs inputs;
//   inputs.program = &values.program;
//   inputs.parameters = values.parameters.View();
//   inputs.textures = extents;
//   inputs.sizedTextures = scan.sizedTextures.View();
//   EvaluateBakeMaterialConstants(allocator, inputs, values.constants);
namespace rocks::bake_material {

// module의 상수 부분(floatVectors·constants·program·parameters·textures)을 out에 만든다. links는 이
// 조합의 연결이고 profile 연결은 읽지 않는다(모두 기본 행 — 결정 IGD53). 오류: 할당 실패, 손상
// 모듈·연결 위반(InvalidArgument).
ROCKS_IGNIS_API Result<void> MakeBakeMaterialConstants(Allocator& allocator,
                                                       const material::IrModule& module,
                                                       const MaterialArtifactLinks& links,
                                                       material::MaterialArtifact& out) noexcept;

// 상수 블록 float(floatVectors × 4개)를 out에 채운다(앞 내용은 지운다). 결정적 부동소수 환경에서
// 계산한다. 오류: 할당 실패, 프로그램 손상(CorruptData), 입력 위반(InvalidArgument — 텍스처 크기
// 수가 slot 수와 다름, sizedTextures의 크기가 0이거나 번호가 범위 밖, profile 행이 255를 넘음).
ROCKS_IGNIS_API Result<void> EvaluateBakeMaterialConstants(Allocator& allocator,
                                                           const BakeMaterialConstantInputs& inputs,
                                                           Array<float>& out) noexcept;

} // namespace rocks::bake_material
