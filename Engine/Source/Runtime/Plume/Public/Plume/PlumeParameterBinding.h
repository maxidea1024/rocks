#pragma once

#include <Core/Memory/Allocator.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>
#include <Meta/Annotations.h>

namespace rocks {

// 입자가 아닌 매개변수 하나를 가리키는 binding이다(UE FNiagaraParameterBinding — Docs/Design/Plume/
// 10-Renderers/10.14-Pu7RibbonMeshLight.ko.md 10.14.2·10.14.4절). 메시 렌더러의 메시·LOD 값 같은
// 자리가 쓴다. 쓰는 사람이 고른 이름만 저장하고 쓸 때 PlumeResolveParameterBinding이 "Emitter."를
// 이미터 고유 이름으로 푼다(PUD217 — 이미터 이름이 바뀌어도 깨지지 않는다). 허용 쓰임은 쓰는 자리
// 필드 metadata로 편집기(PU19)가 거른다.
// - name: "User.X"·"System.X"·"Emitter.X"·static 변수 이름. 비면 기본값(묶이지 않음)이다.
//   "Particles."는 받지 않는다(풀이가 InvalidArgument).
// - type: 5.8.1절 타입 등록표 이름(예: "int"·"StaticMesh").
//
// 사용 예:
//   PlumeParameterBinding binding(allocator, StringView(), "int");
//   (void)binding.name.TryAssign("User.MeshLod");
//
// 수명: 문자열은 allocator에서 빌린다.
ROCKS_STRUCT()
struct ROCKS_PLUME_API PlumeParameterBinding {
    ROCKS_GENERATED_BODY()

    explicit PlumeParameterBinding(Allocator& allocator) noexcept
        : name(allocator), type(allocator) {
    }

    PlumeParameterBinding(Allocator& allocator, StringView nameValue, StringView typeName) noexcept;

    ROCKS_PROPERTY() String name;
    ROCKS_PROPERTY() String type;
};

} // namespace rocks
