#pragma once

#include <Base/Guid.h>
#include <Base/Types.h>
#include <Core/Text/Json.h>
#include <Meta/TypeSchema.h>

namespace rocks {

// 스크립트 원본 version.portDefaults 원소 하나를 읽은 값이다(Docs/Design/Plume/09-DataPorts/
// 09.11-Pu8eCurvePorts.ko.md 9.11.8절).
// - node: Plume.Input 노드 id.
// - portClass: 원소 class 이름이 가리키는 포트 리플렉션 class(PlumePortClassDesc::objectType).
// - properties: 리플렉션 JSON 표기 객체(없으면 무효 값 — 클래스 기본값 그대로). 원본 JSON 문서
//   안 값이라 그 문서가 살아 있는 동안만 쓴다.
// - detail: 오류 detail 번호(속성 수 + 버전 속성 수 + 원소 번호 — 1부터).
struct PlumeScriptSourcePortDefault {
    Guid node;
    TypeId portClass;
    JsonValue properties;
    uint64 detail = 0;
};

} // namespace rocks
