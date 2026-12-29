#pragma once

#include <Base/NumericLimits.h>
#include <Base/Types.h>
#include <Core/Text/Name.h>

namespace rocks {

// 조립 rig의 모듈 목록에 적은 것의 잘못 하나다(Docs/Design/ControlRig 18.5절).
struct ControlRigModuleProblem {
    enum class Kind : uint8 {
        // --- 오류: 조립 rig를 쓸 수 없다 ---

        // 조립 rig에 커넥터가 있다.
        HasConnectors,
        TooManyModules,
        // 모듈의 이름이 비었거나 '/'가 들어 있다.
        InvalidName,
        // 앞의 모듈과 이름이 같다.
        RepeatedName,
        // 모듈 rig를 고르지 않았거나 찾지 못했다.
        MissingRig,
        // 조립 rig 자신이다.
        SelfRig,
        // 커넥터가 없거나, 그것도 조립 rig다.
        NotModuleRig,
        // 모듈 rig에 잘못이 있거나 컴파일하지 않았다.
        BrokenRig,
        // 부모 모듈이 없다. name은 부모의 이름이다.
        UnknownParent,
        // 모듈이 서로를 부모로 삼는다.
        ParentCycle,
        // 전체 이름이 너무 길다. name은 모듈 rig 안의 이름이다.
        NameTooLong,
        // 조립 rig 자신의 요소가 이미 그 전체 이름을 갖는다. name은 모듈 rig 안의 이름이다.
        TakenName,
        // connections[item]의 대상의 종류나 이름을 쓸 수 없다.
        InvalidTarget,
        // connections[item]의 대상이 이 모듈이나 뒤에 도는 모듈의 것이다.
        LaterTarget,
        // bindings[item]이 돌고 돌아 자기 값을 받는다.
        BindingCycle,

        // --- 경고: 그 항목만 쓰지 않는다 ---

        // 꼭 이어야 하는 커넥터 name을 잇지 않았다. 모듈이 돌지 않는다.
        Unconnected,
        // connections[item]의 커넥터가 모듈 rig에 없다.
        UnknownConnector,
        // 앞의 항목이 이미 이은 커넥터다.
        RepeatedConnection,
        // 하나만 잇는 커넥터에 여럿을 적었다.
        TooManyTargets,
        // values[item]의 변수가 모듈 rig에 없거나 공개가 아니다.
        UnknownValue,
        // 앞의 항목이 이미 값을 준 변수다.
        RepeatedValue,
        // values[item]의 타입이나 값이 변수와 맞지 않는다.
        WrongValue,
        // bindings[item]의 변수가 모듈 rig에 없거나 공개가 아니다.
        UnknownBinding,
        // 앞의 항목이 이미 잇는 변수다.
        RepeatedBinding,
        // bindings[item]이 값을 받을 모듈이나 변수가 없거나 공개가 아니다.
        UnknownSource,
        // bindings[item]의 두 변수의 타입이 맞지 않는다.
        WrongBinding,
        // bindings[item]이 뒤에 도는 모듈에서 받는다. 쓰지만, 앞 이벤트에서의 값이다.
        LaterSource
    };

    static constexpr uint32 None = NumericLimits<uint32>::Max();

    bool IsError() const noexcept {
        return kind < Kind::Unconnected;
    }

    Kind kind = Kind::InvalidName;
    // ControlRig::modules의 번호다. 조립 rig 전체의 잘못이면 None이다.
    uint32 module = None;
    // 그 모듈의 connections, values, bindings의 번호다. 어느 목록인지는 kind가 정한다.
    uint32 item = None;
    // 알릴 때 함께 적을 이름이다: 커넥터, 변수, 요소, 부모.
    Name name;

    friend bool operator==(const ControlRigModuleProblem&,
                           const ControlRigModuleProblem&) noexcept = default;
};

// kind의 영어 설명이다(정적 문자열). 예: "the parent module does not exist".
ROCKS_CONTROLRIG_API const char*
DescribeControlRigModuleProblem(ControlRigModuleProblem::Kind kind) noexcept;

} // namespace rocks
