#pragma once

#include <AnimationRuntime/CurveValue.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>

namespace rocks {

namespace animation_runtime_detail {
struct CurveSetAccess;
} // namespace animation_runtime_detail

// 이름 → 값 커브 묶음이다(Docs/Design/AnimationRuntime 7.7.1절, UE FBlendedCurve). 값은 이름
// 순(Name 같음 판정과 맞는 실행 중 순서 — 저장하지 않는다)으로 정렬되고 이름이 겹치지 않는다.
// 섞기는 CurveBlend.h 함수가 한다.
//
// 사용 예:
//   CurveSet curves(allocator);
//   if (auto reserved = curves.TryReserve(skeletonCurveCount); !reserved) { return reserved; }
//   if (auto filled = EvaluateClipCurveSet(playback, time, curves); !filled) { return filled; }
//   const float blink = curves.Get(blinkName);
//
// 수명: 할당기는 이 객체보다 오래 살아야 한다. 스레드: 동기화하지 않는다(읽기만 하면 동시에 읽어도
// 된다).
class ROCKS_ANIMATIONRUNTIME_API CurveSet {
public:
    explicit CurveSet(Allocator& allocator) noexcept;
    CurveSet(CurveSet&&) noexcept = default;
    CurveSet& operator=(CurveSet&&) noexcept = default;

    // 이름 순 값 목록이다.
    Span<const CurveValue> Values() const noexcept {
        return values_.View();
    }

    uint32 Size() const noexcept {
        return static_cast<uint32>(values_.Size());
    }

    // name의 값이다(없으면 fallback). O(log n).
    float Get(Name name, float fallback = 0.0f) const noexcept;

    bool Contains(Name name) const noexcept;

    // name의 값을 바꾸거나(있으면) 이름 순 자리에 끼운다(없으면). 할당 실패면 묶음은 그대로다.
    Result<void> TrySet(Name name, float value) noexcept;

    // name을 지운다(없으면 아무것도 하지 않는다 — UE InvalidateCurveWeight).
    void Remove(Name name) noexcept;

    void Clear() noexcept {
        values_.Clear();
    }

    // 값 count개 용량을 잡는다(매 프레임 할당을 피하려고 미리 부른다).
    Result<void> TryReserve(uint32 count) noexcept {
        return values_.TryReserve(count);
    }

private:
    friend struct animation_runtime_detail::CurveSetAccess;

    Array<CurveValue> values_;
};

} // namespace rocks
