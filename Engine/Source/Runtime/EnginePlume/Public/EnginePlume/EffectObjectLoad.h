#pragma once

#include <Base/Types.h>

namespace rocks {

// 효과 컴포넌트 객체 User 매개변수 override 하나의 로드 상태다(Docs/Design/Plume/10-Renderers/
// 10.17-Pu7dMeshPrep.ko.md 10.17.4절 PU7d3b). 활성 때 Ready인 override만 인스턴스에 넣는다.
// - Idle: 요청 전(등록 전).
// - Pending: 로더 준비 통지를 기다린다(기본 객체를 쓴다).
// - Ready: 준비됨(빈 참조는 바로 Ready이고 객체 없음).
// - Failed: 요청·로드 실패(Warning을 냈다 — 기본 객체를 쓴다).
// - Skipped: slot 범위를 넘어 쓰지 않는다(Warning을 냈다).
enum class EffectObjectLoad : uint8 {
    Idle = 0,
    Pending = 1,
    Ready = 2,
    Failed = 3,
    Skipped = 4,
};

} // namespace rocks
