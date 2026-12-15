#pragma once

#include <Core/Text/Name.h>
#include <Plume/PlumeTypeId.h>

// 이미터 입자 속성 하나다(Docs/Design/Plume/06-ScriptGraphAndCompile.ko.md 6.12.4절 요청
// attributes). name은 요청 등록표 NamePool의 이름("Particles.Position" 꼴)이다. storageType은
// 데이터셋 열의 저장 타입이다(06.12.11 PU4e2b 압축 — 무효면 type 그대로). float·vec2·vec3·vec4·
// color·quat만 half·halfVec2·halfVec3·halfVec4(color·quat·vec4 → halfVec4)로 둘 수 있고, 그 밖
// 조합은 UnsupportedType 메시지다. 스크립트 안 값은 type(float 성분)이다.
//
// 사용 예:
//   const PlumeScriptAttribute attributes[] = {{position, PlumeTypes::Position}};
namespace rocks {

struct PlumeScriptAttribute {
    Name name;
    PlumeTypeId type;
    PlumeTypeId storageType = PlumeTypeId();
};

} // namespace rocks
