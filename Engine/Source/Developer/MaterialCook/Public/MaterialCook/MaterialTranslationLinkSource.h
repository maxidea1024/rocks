#pragma once

#include <Base/Guid.h>
#include <Core/Containers/Span.h>
#include <MaterialCompiler/MaterialIrCollection.h>
#include <MaterialCompiler/MaterialIrParameter.h>
#include <MaterialCompiler/MaterialIrParameterOrigin.h>
#include <MaterialCompiler/MaterialIrTexture.h>
#include <MaterialCompiler/MaterialIrValue.h>

// 번역 하나에서 MaterialTranslationLinker::Link가 읽는 표다(번역 값 MaterialTranslationValue 또는
// 번역 모듈 IrModule에서 빌린다). 잇지 않을 표는 비워 둔다.
namespace rocks {

struct MaterialTranslationLinkSource {
    // 파라미터 출처다(정체 순 — IrModule::ParameterOrigins 순서).
    Span<const material::IrParameterOrigin> origins{};
    Span<const material::IrParameter> parameters{};
    Span<const material::IrTexture> textures{};
    Span<const material::IrCollection> collections{};
    // 상수 식 단계다(profile 연산 셋만 읽는다).
    Span<const material::IrValue> steps{};
    // 물리 재질 출력마다의 재질 에셋이다(출력 번호 순 — MaterialTranslation).
    Span<const Guid> physicalMaterialOutputs{};
};

} // namespace rocks
