#pragma once

#include <AnimationRuntime/Composition/AnimationCompositionStretchMarker.h>
#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>

namespace rocks {

struct TangentCurve;

// 시간 늘이기 커브를 표식으로 굽는다(Docs/Design/AnimationComposition 5.5절, UE
// FTimeStretchCurve::BakeFromFloatCurve). 초당 60번 값을 재고, 음수는 0으로 보고, 가장 큰 값으로
// 나눈 뒤 비슷한 이웃을 합친다.
//
// 인자: length는 컴포지션 길이(초, 0보다 크고 유한)다.
// 결과: 커브가 재생을 바꾸지 않으면(모두 0 이하이거나 모든 구간이 같으면) out은 비어 있다.
// 오류: length가 규칙에 어긋나면 InvalidArgument, 할당 실패. 실패하면 out 내용은 정하지 않는다.
ROCKS_ANIMATIONRUNTIME_API Result<void>
BakeAnimationCompositionStretch(const TangentCurve& curve, float length,
                                Array<AnimationCompositionStretchMarker>& out) noexcept;

// 배율 하나에서 구간마다의 빠르기를 정한 것이다(5.5절). 전체 재생 시간은 배율대로 두고, 표식의
// strength가 큰 구간이 더 많이 빨라지거나 느려지게 나눈다.
//
// 타임라인 위치를 "고른 위치"로 옮긴다. 고른 위치는 재생하는 동안 일정한 빠르기(|배율|)로 움직이고,
// 범위는 똑같이 0부터 길이까지다. 그래서 위치 계산(AnimationCompositionLocation.h)은 고른 위치에서
// 하고 결과만 되돌린다. 순서는 바뀌지 않는다.
//
// 사용 예:
//   AnimationCompositionStretch stretch(allocator);
//   if (auto set = stretch.Update(data.stretchMarkers.View(), data.length, start.rate); !set) {
//       return set;
//   }
//   start.stretch = &stretch;
//
// 수명: 할당기는 이 객체보다 오래 살아야 한다. 스레드: Update와 겹치지 않으면 여러 스레드가 동시에
// 읽어도 된다.
class ROCKS_ANIMATIONRUNTIME_API AnimationCompositionStretch {
public:
    explicit AnimationCompositionStretch(Allocator& allocator) noexcept : knots_(allocator) {
    }

    // 배율이 바뀔 때마다 부른다. rate는 재생 배율 × rateScale이다(유한). 크기가 1이거나 0이면, 또는
    // 표식이 둘보다 적으면 모든 구간의 빠르기가 같다.
    //
    // 인자: markers는 BakeAnimationCompositionStretch의 결과이고 length도 그때의 값이다. markers를
    // 갖고 있지 않는다.
    // 오류: 할당 실패뿐이고 그때 그대로다. 같은 개수의 markers로 한 번 성공했으면 다시 할당하지
    // 않는다.
    Result<void> Update(Span<const AnimationCompositionStretchMarker> markers, float length,
                        float rate) noexcept;

    // 모든 구간의 빠르기가 같은지다. 참이면 고른 위치가 타임라인 위치와 같다.
    bool IsUniform() const noexcept {
        return knots_.IsEmpty();
    }

    // 타임라인 위치(0–길이)의 고른 위치다. 커지는 순서를 지킨다.
    double ToEven(double position) const noexcept;

    // 고른 위치(0–길이)의 타임라인 위치다. ToEven의 반대이고 커지는 순서를 지킨다.
    double ToPosition(double even) const noexcept;

private:
    // 구간의 경계다. 구간 안에서는 두 값이 비례한다.
    struct Knot {
        double position = 0.0;
        double even = 0.0;
    };

    // value의 구간을 from 값으로 찾아 to 값으로 옮긴다.
    double Map(double value, double Knot::* from, double Knot::* to) const noexcept;

    // 비어 있거나 둘 이상이다. 처음은 0, 마지막은 길이다.
    Array<Knot> knots_;
};

} // namespace rocks
