#pragma once

#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <Curves/TangentCurve.h>

namespace rocks {

// 값 노드의 계산 함수가 받는 문맥이다(Docs/Design/AnimationGraph 13.3절). 한 인스턴스를 계산하는
// 스레드 하나만 쓴다.
class AnimationValueContext {
public:
    explicit AnimationValueContext(Span<const TangentCurve> curves = {}) noexcept
        : curves_(curves) {
    }

    // 그래프의 커브 표다. index는 AnimationSettingsReader::ReadReference가 준 번호다.
    const TangentCurve& Curve(uint32 index) const noexcept {
        return curves_[index];
    }

    // 0으로 나누기처럼 결과를 정해 둔 값으로 바꾼 계산을 알린다. 로그는 남기지 않는다. 인스턴스를
    // 가진 쪽이 한 번만 경고한다.
    void ReportInvalid() noexcept {
        hasInvalid_ = true;
    }

    bool HasInvalid() const noexcept {
        return hasInvalid_;
    }

private:
    Span<const TangentCurve> curves_;
    bool hasInvalid_ = false;
};

} // namespace rocks
