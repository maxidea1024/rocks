#pragma once

#include <Material/MaterialBase.h>
#include <Object/ObjectRefs.h>
#include <Plume/PlumeRendererMaterialParameters.h>
#include <Plume/PlumeRendererProperties.h>
#include <Plume/PlumeSingleMaterialFields.h>

// 렌더러 종류와 상관없이 머티리얼 자리를 읽는 함수다(Docs/Design/Plume/10-Renderers/
// 10.21-Pu7eRenderConnection.ko.md 10.21.6절 PU7e5a — 태그 hook·쿠킹 처리기·정적 값 새로 고침이
// 종류마다 갈래를 두지 않는다).
namespace rocks {

// Sprite·Ribbon이면 머티리얼 자리를 out에 두고 참이다. 다른 종류는 거짓이다(out은 기본값).
ROCKS_PLUME_API bool PlumeSingleMaterialOf(const PlumeRendererProperties& properties,
                                           PlumeSingleMaterialFields& out) noexcept;

// Sprite·Ribbon의 material 참조 필드다(쓰기 — SetReference에 넘긴다). 다른 종류는 null이다.
ROCKS_PLUME_API ObjectRef<MaterialBase>*
PlumeSingleMaterialRefOf(PlumeRendererProperties& properties) noexcept;

// Sprite·Ribbon·Mesh의 머티리얼 매개변수 목록이다(static bool binding 포함). Light·기반은 null이다.
ROCKS_PLUME_API const PlumeRendererMaterialParameters*
PlumeRendererMaterialParametersOf(const PlumeRendererProperties& properties) noexcept;
ROCKS_PLUME_API PlumeRendererMaterialParameters*
PlumeRendererMaterialParametersOf(PlumeRendererProperties& properties) noexcept;

} // namespace rocks
