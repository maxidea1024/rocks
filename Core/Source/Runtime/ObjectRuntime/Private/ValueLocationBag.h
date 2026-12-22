#pragma once

#include <Object/ValueLocation.h>

namespace rocks {

class PropertyBagLayout;

// 묶음(PropertyBag) struct의 멤버를 고르는 경로 단계를 푼다(Docs/Design/StateTree 8.2절). 묶음
// 멤버는 생성 주소 thunk가 없고 칸(detail::ErasedSlot)에 있으므로 멤버 번호와 칸 안 자리로 단계를
// 만든다. root가 묶음인 첫 단계와 PropertyBag 값 다음 단계에 부른다(ResolveValueLocation).
class ValueLocationBag {
public:
    // 풀지 못한 사유와, 이 단계에서 센 단계 번호다(PropertyPathFailure로 옮긴다).
    struct StepFailure {
        PropertyPathError reason = PropertyPathError::None;
        usize step = 0;
    };

    // step(정규형, key 단계가 아님)을 풀어 out에 단계를 더한다. last면 끝 값 정보를 채우고, 아니면
    // next에 다음 단계가 볼 struct를 준다. 실패하면 failure를 채우고 out은 반쯤 찬 채다(부르는 쪽이
    // 비운다). 오류: 없는 멤버 NotFound(UnknownField), 배열이 아닌 멤버의 원소 단계
    // TypeMismatch(NotArray), struct가 아닌 값 안으로 내려감 TypeMismatch(NotStruct — 다음 단계).
    static Result<void> ResolveStep(const PropertyBagLayout& bag, const PathStep& step, bool last,
                                    ValueLocation& out, StructView& next,
                                    StepFailure& failure) noexcept;
};

} // namespace rocks
