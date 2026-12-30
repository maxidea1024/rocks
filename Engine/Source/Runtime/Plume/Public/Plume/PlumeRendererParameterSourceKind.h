#pragma once

#include <Base/Types.h>

namespace rocks {

// 렌더러 매개변수 이름 하나의 값 근원이다(PlumeRendererParameterReader::Build가 정함 — Docs/Design/
// Plume/10-Renderers/10.16-Pu7cLightGather.ko.md 10.16.2절 표).
enum class PlumeRendererParameterSourceKind : uint8 {
    // 인스턴스 데이터셋 속성(System·이미터 값).
    InstanceAttribute = 0,
    // 노출 User 매개변수(인스턴스 User 저장소).
    User = 1,
    // 엔진 값(시스템 문맥 — enabled binding만).
    Engine = 2,
    // 근원 없음 — 슬롯 기본값(속성 binding).
    Default = 3,
    // 근원 없음 — 0(enabled binding).
    Zero = 4,
};

} // namespace rocks
