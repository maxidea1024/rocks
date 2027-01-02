#pragma once

#include <Material/MaterialBase.h>
#include <Object/ObjectRefs.h>
#include <Plume/PlumeRendererMaterialParameters.h>
#include <Plume/PlumeUserParameterBinding.h>

namespace rocks {

// 머티리얼 하나로 그리는 렌더러(Sprite·Ribbon)의 머티리얼 자리다(Docs/Design/Plume/10-Renderers/
// 10.21-Pu7eRenderConnection.ko.md 10.21.6절 — 저장 태그 hook·쿠킹 처리기가 종류와 상관없이
// 읽는다).
// - material·userBinding·parameters: 렌더러의 같은 이름 필드(렌더러 객체를 가리킨다).
// - ribbon: Ribbon 렌더러면 참이다(아니면 Sprite — 정점 입력 이름을 고를 때 쓴다).
//
// 사용 예:
//   PlumeSingleMaterialFields fields;
//   if (PlumeSingleMaterialOf(properties, fields)) { use(fields.material->Handle()); }
//
// 수명: 가리키는 렌더러 객체를 빌린 동안만 유효하다.
struct PlumeSingleMaterialFields {
    const ObjectRef<MaterialBase>* material = nullptr;
    const PlumeUserParameterBinding* userBinding = nullptr;
    const PlumeRendererMaterialParameters* parameters = nullptr;
    bool ribbon = false;
};

} // namespace rocks
