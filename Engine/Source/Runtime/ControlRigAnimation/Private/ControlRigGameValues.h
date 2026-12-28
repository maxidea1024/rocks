#pragma once

#include <Base/Types.h>
#include <ControlRig/RigArray.h>
#include <ControlRig/RigControlType.h>
#include <ControlRig/RigControlValue.h>
#include <ControlRig/RigValueView.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Move.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>
#include <Object/AssetId.h>

namespace rocks {

class ControlRigInstance;

namespace detail {

// given의 값을 actual 컨트롤에 넣을 수 있는지다. 수 하나인 Float는 ScaleFloat에도 넣는다.
constexpr bool FitsRigControl(RigControlType given, RigControlType actual) noexcept {
    return given == actual ||
           (given == RigControlType::Float && actual == RigControlType::ScaleFloat);
}

// 게임이 함수로 준 변수와 컨트롤의 값이다(Docs/Design/ControlRig 12.6절). 이름마다 마지막 것
// 하나다. rig를 다시 연결하면 다시 넣는다.
class ControlRigGameValues {
public:
    explicit ControlRigGameValues(Allocator& allocator) noexcept
        : controls_(allocator), variables_(allocator) {
    }

    // 이 값을 준 rig다. 다른 rig면 모두 잊는다.
    void UseRig(const AssetId& rig) noexcept;

    // isWaiting이면 다음 WriteControls가 rig에 넣는다. 오류: OutOfMemory. 그때는 앞의 것이 남는다.
    Result<void> KeepControl(Name name, RigControlType type, const RigControlValue& value,
                             bool isWaiting) noexcept;
    // 오류: OutOfMemory. 그때는 앞의 것이 남는다.
    Result<void> KeepVariable(Name name, const RigValueView& value) noexcept;

    // 새로 연결한 rig에 변수를 모두 넣고, 컨트롤을 모두 기다리게 한다. 넣을 수 없는 것은 알리고
    // 잊는다. 오류: OutOfMemory. 그때는 일부만 넣었다.
    Result<void> WriteVariables(ControlRigInstance& rig) noexcept;
    // 만든 rig에 기다리던 컨트롤을 넣는다. 넣을 수 없는 것은 알리고 잊는다.
    void WriteControls(ControlRigInstance& rig) noexcept;

private:
    struct Control {
        Name name;
        RigControlType type = RigControlType::Float;
        RigControlValue value;
        bool isWaiting = false;
    };

    struct Variable {
        Variable(Name variable, RigArray&& stored, bool isArray) noexcept
            : name(variable), value(Move(stored)), isArray(isArray) {
        }

        // 배열이 아니면 원소 하나로 담는다.
        RigValueView View() const noexcept {
            return isArray ? RigValueView(value) : RigValueView(value.Type(), value.At(0));
        }

        Name name;
        RigArray value;
        bool isArray = false;
    };

    // 거짓이면 rig에 넣을 곳이 없다.
    static bool WriteControl(ControlRigInstance& rig, const Control& control) noexcept;

    AssetId rig_;
    Array<Control> controls_;
    Array<Variable> variables_;
};

} // namespace detail
} // namespace rocks
