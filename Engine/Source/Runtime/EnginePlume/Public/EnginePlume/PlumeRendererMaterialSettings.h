#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Text/String.h>
#include <EnginePlume/PlumeSpriteMaterialEntry.h>
#include <Object/ObjectHandle.h>
#include <Plume/PlumeRendererParameterBinding.h>
#include <Plume/PlumeRendererParameterReader.h>
#include <Plume/PlumeUserObjectReader.h>

namespace rocks {

// 실행 설정이 복사해 가진 렌더러의 머티리얼 설정이다(지금은 Sprite — 10.21절 PU7e가 Ribbon·Mesh에도
// 쓴다, Docs/Design/Plume/10-Renderers/ 10.18-Pu6cRenderData.ko.md 10.18.6절 — 렌더러 객체를 프레임
// 사이에 빌리지 않는다). 장면 표현이 tick 직후 참조를 풀고 묶음을 낼 때 덮어쓰기를 싣는다.
// - material: 렌더러 material(에셋 Registry handle — 비면 null 머티리얼, 엔진 기본).
// - userBinding·user: materialUserParamBinding 이름("User." 이름, 비면 없음)과 그 User 객체
//   리더(늘 원소 하나 — 값이 머티리얼이면 material보다 먼저다, UE GetUsedMaterials).
// - entries: 덮어쓰기 항목(UE 차례), entryNames: 항목마다 매개변수 이름 문자열(경고 문구에 쓴다 —
//   렌더 쪽은 NamePool을 갖지 않는다).
// - valueBindings·objectBindings: 리더를 만들 binding 이름·타입 목록(values·objects 원소 차례 —
//   실행 설정 읽기가 인스턴스 layout·User 선언으로 리더를 만든다). objectBindings 원소는 "User."
//   이름이고 slot을 쓰지 않는다.
// - values: 수 binding 리더(속성 정책), objects: 텍스처 binding 리더(Asset 공간).
//
// 사용 예:
//   const PlumeRendererMaterialSettings& material = data.spriteRenderers[0].material;
//   const ObjectHandle used = material.user.Read(&instance.Users(), userIndices, 0);
//
// 수명: 실행 설정이 가진다. 문자열은 allocator에서 빌린다.
struct PlumeRendererMaterialSettings {
    explicit PlumeRendererMaterialSettings(Allocator& allocator) noexcept
        : userBinding(allocator), user(allocator), entries(allocator), entryNames(allocator),
          valueBindings(allocator), objectBindings(allocator), values(allocator),
          objects(allocator) {
    }

    ObjectHandle material;
    String userBinding;
    PlumeUserObjectReader user;
    Array<PlumeSpriteMaterialEntry> entries;
    Array<String> entryNames;
    Array<PlumeRendererParameterBinding> valueBindings;
    Array<PlumeRendererParameterBinding> objectBindings;
    PlumeRendererParameterReader values;
    PlumeUserObjectReader objects;
};

} // namespace rocks
