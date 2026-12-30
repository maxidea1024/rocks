#pragma once

namespace rocks {

// ControlRigInstance::Bind의 선택이다.
struct ControlRigInstanceOptions {
    // 만들 때 메시와 이름이 같은 본의 Initial에 메시의 기준 자세를 넣는다. rig를 만든 스켈레톤과
    // 몸의 비율이 다른 메시에 쓴다. 거짓이면 rig 에셋의 자세다.
    bool usesMeshReferencePose = false;

    friend constexpr bool operator==(const ControlRigInstanceOptions&,
                                     const ControlRigInstanceOptions&) noexcept = default;
};

} // namespace rocks
