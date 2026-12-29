#pragma once

#include <Base/NumericLimits.h>
#include <Base/Types.h>

namespace rocks {

// 에셋에 적은 계층의 잘못 하나다(Docs/Design/ControlRig 8.2절). 편집기와 컴파일러가 이 값으로 해당
// 칸을 알린다.
struct ControlRigProblem {
    enum class Kind : uint8 {
        // 종류를 적은 수가 범위 밖이다.
        InvalidKind,
        // 이름이 비었다.
        EmptyName,
        // 앞의 것과 종류와 이름이 같다.
        RepeatedName,
        // 유한하지 않은 변환이나 가중이나 모양이다.
        InvalidTransform,
        // parents[item]이 요소 목록에 없다.
        UnknownParent,
        // parents[item]을 따를 수 없다: 커브의 부모, 본의 둘째 부모, 커브나 채널인 부모.
        InvalidParent,
        // parents[item]이 앞에 또 있다.
        RepeatedParent,
        // parents[item]을 따르면 서로를 따르게 된다.
        ParentCycle,
        // 컨트롤인 요소의 설정이 controls에 없다.
        MissingControl,
        // controls[control]을 쓰는 요소가 없다.
        UnusedControl,
        // 제한의 수가 값의 수와 다르거나 유한하지 않다.
        InvalidLimits,
        // 처음 값의 수가 값의 수와 다르거나 유한하지 않다.
        InvalidValue,
        // tags[item]이 비었다.
        EmptyTag,
        // metadata[item]의 이름이 비었거나 앞에 또 있거나 값이 타입과 맞지 않는다.
        InvalidMetadata,
        // 모듈 rig의 요소가 스켈레톤에서 가져온 본인 parents[item]을 따른다. 모듈은 커넥터로
        // 붙는다.
        SkeletonParent,
        // 커넥터가 있는데 기본 커넥터가 없다.
        MissingPrimary,
        // 기본 커넥터가 앞에 또 있다.
        RepeatedPrimary,
        // 기본 커넥터가 선택이거나, 여럿을 잇거나, 만든 뒤에 잇는다.
        InvalidPrimary,
        // previewTargets[item]의 종류나 이름을 쓸 수 없거나, 하나만 잇는 커넥터의 둘째다.
        InvalidTarget,
        // rules[item]의 값이나 parent가 틀렸다.
        InvalidRule
    };

    static constexpr uint32 None = NumericLimits<uint32>::Max();

    Kind kind = Kind::InvalidKind;
    // ControlRig::elements의 번호다. 요소의 잘못이 아니면 None이다.
    uint32 element = None;
    // ControlRig::controls의 번호다. 설정의 잘못이 아니면 None이다.
    uint32 control = None;
    // 요소의 부모, 태그, 메타데이터나 커넥터의 대상, 규칙의 번호다.
    uint32 item = None;
    // ControlRig::connectors의 번호다. 커넥터의 잘못이 아니면 None이다.
    uint32 connector = None;

    friend constexpr bool operator==(const ControlRigProblem&,
                                     const ControlRigProblem&) noexcept = default;
};

// kind의 영어 설명이다(정적 문자열). 예: "the parent is not in the rig".
ROCKS_CONTROLRIG_API const char* DescribeControlRigProblem(ControlRigProblem::Kind kind) noexcept;

} // namespace rocks
