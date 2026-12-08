#pragma once

#include <AnimationRuntime/CurveSet.h>

// CurveSet 내부 접근과 이름 순서다(Docs/Design/AnimationRuntime 7.7.1절). 섞기 함수가 쓴다.
namespace rocks::animation_runtime_detail {

struct CurveSetAccess {
    static Array<CurveValue>& Values(CurveSet& curves) noexcept {
        return curves.values_;
    }
};

// Name 같음 판정과 맞는 순서다: None 계열(번호 순), 일반 이름((domain, id, number) 순), 구조가
// 틀린 이름(모든 칸 순) 차례다. UE FName::FastLess처럼 실행마다 바뀔 수 있다.
bool CurveNameLess(Name left, Name right) noexcept;

} // namespace rocks::animation_runtime_detail
