#pragma once

#include <Base/Types.h>

namespace rocks {

// ParticleRead 포트의 편집기 문제 종류다(Docs/Design/Plume/09-DataPorts/
// 09.23-Pu8hExternalPortAndIssues.ko.md 9.23.3절 — UE GetFeedback, 판정 차례가 이 값 차례다).
enum class PlumeParticleReadIssueKind : uint8 {
    // Warning: 원천 이미터를 찾지 못한다(detail = Other면 결합 이름, Self면 "Self" — UE
    // ResolveUniqueName).
    SourceEmitterNotFound = 0,
    // Info: 원천에 속성은 있으나 함수 값 타입이 받지 않는다(detail = "속성", "함수").
    AttributeTypeMismatch = 1,
    // Info: 원천에 속성이 없다(detail = "속성", "함수").
    AttributeMissing = 2,
    // Error: 영속 ID 함수를 쓰는데 원천 이미터 판의 persistentIds가 거짓이다(detail = 이미터 이름 —
    // 고침은 그 판의 persistentIds 켜기).
    NeedsPersistentIds = 3,
};

} // namespace rocks
