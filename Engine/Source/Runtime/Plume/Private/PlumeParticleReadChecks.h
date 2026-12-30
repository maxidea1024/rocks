#pragma once

#include <Base/Types.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>

namespace rocks {

class PlumeDataSetLayout;

namespace detail {

// ParticleRead 속성 함수 한 호출의 판정이다(Docs/Design/Plume/09-DataPorts/
// 09.23-Pu8hExternalPortAndIssues.ko.md 9.23.3절 — 9.16.4절 실행 풀이와 같은 타입 규칙).
enum class ParticleReadAttributeState : uint8 {
    // 값 타입이 없는 함수·모르는 함수다(UE AttributeType Invalid — 보지 않는다).
    NotChecked,
    // 읽을 수 있다(position 함수가 vec3 속성을 읽는 경우 포함 — 실행은 경고하고 읽는다).
    Readable,
    // 속성은 있으나 함수 값 타입이 받지 않는다.
    TypeMismatch,
    // 속성이 없다.
    Missing,
};

// 함수 function(포트 함수 이름)이 원천 영속 ID를 써야 뜻이 있는가(9.16.4절 목록 — Get ID At Spawn
// Index 포함, PUD320). 모르는 이름은 거짓이다.
bool ParticleReadNeedsPersistentIds(StringView function) noexcept;

// 속성 함수 function이 layout에서 "Particles." + attribute를 읽을 수 있는가. 오류: 할당 실패.
Result<ParticleReadAttributeState>
ParticleReadCheckAttribute(Allocator& allocator, StringView function, StringView attribute,
                           const PlumeDataSetLayout& layout) noexcept;

} // namespace detail

} // namespace rocks
