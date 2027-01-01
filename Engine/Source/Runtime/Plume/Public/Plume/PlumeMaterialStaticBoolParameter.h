#pragma once

#include <Base/Compiler.h>
#include <Core/Optional.h>
#include <Core/Text/Name.h>
#include <Meta/Annotations.h>

namespace rocks {

// 머티리얼 static bool 매개변수를 Plume static 값에 묶는다(UE
// FNiagaraRendererMaterialStaticBoolParameter — Docs/Design/Plume/10-Renderers.ko.md 10.8절,
// 10-Renderers/10.19-Pu6dMaterialContract.ko.md 10.19.5절). 값은 UE의 두 모드로 정한다.
// - 상수 모드: staticValue가 있으면 그 값이다(staticVariableName도 있으면 staticValue가 이기고 쿠킹
//   Warning).
// - 변수 모드: staticVariableName만 있으면 그 Plume static 변수의 값이다. 저장 때 쓰는 사본은
//   EditorOnly resolvedStaticValue이고
//   plume-refresh-static-values(PlumeRefreshRendererStaticValues)가 컴파일 값으로 채운다. 쿠킹은
//   사본과 컴파일 값이 다르거나 빠지면 Error다.
// 쿠킹이 정한 값으로 static 변형 머티리얼(파생 에셋 PlumeStaticSwitchMaterial)을 고른다. 실행
// 중에는 바꾸지 않는다.
ROCKS_STRUCT()
struct PlumeMaterialStaticBoolParameter {
    ROCKS_GENERATED_BODY()

    ROCKS_PROPERTY() Name materialParameterName;
    ROCKS_PROPERTY() Name staticVariableName;
    ROCKS_PROPERTY() Optional<bool> staticValue;
#if ROCKS_WITH_EDITOR_DATA
    ROCKS_PROPERTY(EditorOnly) Optional<bool> resolvedStaticValue;
#endif
};

} // namespace rocks
