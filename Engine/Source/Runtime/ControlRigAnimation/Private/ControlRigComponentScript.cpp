#include "ControlRigComponentState.h"
#include "ControlRigGameValues.h"

#include <ControlRig/RigHierarchy.h>
#include <ControlRig/RigProgram.h>
#include <ControlRig/RigValueSlot.h>
#include <ControlRig/RigValueTraits.h>
#include <ControlRigAnimation/ControlRigComponent.generated.h>
#include <ControlRigAnimation/ControlRigComponent.h>
#include <Core/Math/Rotator.h>
#include <Core/Move.h>
#include <Core/Text/NamePool.h>
#include <World/World.h>

#include <Base/InitializerList.h>

// Sparks가 부르는 함수다(Docs/Design/ControlRig 12.6절). 이름을 글로 받는 것 말고는 C++의 함수와
// 같다.
namespace rocks {

Result<Name> ControlRigComponent::ScriptNameOf(StringView text) const noexcept {
    if (text.IsEmpty()) {
        return Result<Name>::Success(Name());
    }

    NamePool* const names = HasWorld() ? GetWorld().Objects().Names() : nullptr;
    return names != nullptr ? names->TryIntern(text)
                            : Result<Name>::Failure(ErrorCode::Unsupported);
}

Result<Name> ControlRigComponent::ScriptItemName(StringView text) const noexcept {
    if (text.IsEmpty()) {
        return Result<Name>::Failure(ErrorCode::NotFound);
    }

    // 만든 rig에 있는 이름은 모두 풀에 있다. 틀린 이름이 풀을 채우지 않게 한다.
    if (IsConstructed() && !IsLoadingAnotherRig()) {
        return state_->rig.Rig().program->Names().TryFind(text);
    }

    return CanKeepValues() ? ScriptNameOf(text) : Result<Name>::Failure(ErrorCode::NotReady);
}

// --- 컨트롤 ---

Result<void> ControlRigComponent::SetScriptControl(StringView name, RigControlType type,
                                                   const RigControlValue& value) noexcept {
    const auto control = ScriptItemName(name);
    return control ? SetControlValue(control.Value(), type, value)
                   : Result<void>::Failure(control.Error());
}

Optional<RigControlValue> ControlRigComponent::ScriptControl(StringView name,
                                                             RigControlType type) const noexcept {
    const auto control =
        IsConstructed() ? ScriptItemName(name) : Result<Name>::Failure(ErrorCode::NotReady);
    if (!control) {
        return {};
    }

    const RigHierarchy& rig = state_->rig.Hierarchy();
    const uint32 element = rig.Find({RigElementKind::Control, control.Value()});
    const bool isFound = element != RigHierarchy::NoElement &&
                         detail::FitsRigControl(type, rig.ControlSettings(element).type);
    return isFound ? Optional<RigControlValue>(rig.ControlValue(element))
                   : Optional<RigControlValue>();
}

Result<void> ControlRigComponent::ScriptSetControlBool(StringView name, bool value) noexcept {
    return SetScriptControl(name, RigControlType::Bool, RigControlValue::FromBool(value));
}

Result<void> ControlRigComponent::ScriptSetControlInt(StringView name, int32 value) noexcept {
    return SetScriptControl(name, RigControlType::Int, RigControlValue::FromInt(value));
}

Result<void> ControlRigComponent::ScriptSetControlFloat(StringView name, double value) noexcept {
    return SetScriptControl(name, RigControlType::Float, RigControlValue::FromFloat(value));
}

Result<void> ControlRigComponent::ScriptSetControlVec2(StringView name, Vec2d value) noexcept {
    return SetScriptControl(name, RigControlType::Vec2, RigControlValue::FromVec2(value));
}

Result<void> ControlRigComponent::ScriptSetControlPosition(StringView name, Vec3d value) noexcept {
    return SetScriptControl(name, RigControlType::Position, RigControlValue::FromVec3(value));
}

Result<void> ControlRigComponent::ScriptSetControlScale(StringView name, Vec3d value) noexcept {
    return SetScriptControl(name, RigControlType::Scale, RigControlValue::FromVec3(value));
}

Result<void> ControlRigComponent::ScriptSetControlRotator(StringView name,
                                                          Rotator<double> value) noexcept {
    return SetScriptControl(name, RigControlType::Rotator, RigControlValue::FromRotator(value));
}

Result<void> ControlRigComponent::ScriptSetControlTransform(StringView name,
                                                            const Transform& value) noexcept {
    const auto angles = Rotator<double>::TryFromQuaternion(value.rotation);
    if (!angles) {
        return Result<void>::Failure(angles.Error());
    }

    return SetScriptControl(
        name, RigControlType::Transform,
        RigControlValue::FromTransform(value.translation, angles.Value(), value.scale));
}

Optional<bool> ControlRigComponent::ScriptControlBool(StringView name) const noexcept {
    const auto value = ScriptControl(name, RigControlType::Bool);
    return value ? Optional<bool>(value->AsBool()) : Optional<bool>();
}

Optional<int32> ControlRigComponent::ScriptControlInt(StringView name) const noexcept {
    const auto value = ScriptControl(name, RigControlType::Int);
    return value ? Optional<int32>(value->AsInt()) : Optional<int32>();
}

Optional<double> ControlRigComponent::ScriptControlFloat(StringView name) const noexcept {
    const auto value = ScriptControl(name, RigControlType::Float);
    return value ? Optional<double>(value->AsFloat()) : Optional<double>();
}

Optional<Vec2d> ControlRigComponent::ScriptControlVec2(StringView name) const noexcept {
    const auto value = ScriptControl(name, RigControlType::Vec2);
    return value ? Optional<Vec2d>(value->AsVec2()) : Optional<Vec2d>();
}

Optional<Vec3d> ControlRigComponent::ScriptControlPosition(StringView name) const noexcept {
    const auto value = ScriptControl(name, RigControlType::Position);
    return value ? Optional<Vec3d>(value->AsVec3()) : Optional<Vec3d>();
}

Optional<Vec3d> ControlRigComponent::ScriptControlScale(StringView name) const noexcept {
    const auto value = ScriptControl(name, RigControlType::Scale);
    return value ? Optional<Vec3d>(value->AsVec3()) : Optional<Vec3d>();
}

Optional<Rotator<double>>
ControlRigComponent::ScriptControlRotator(StringView name) const noexcept {
    const auto value = ScriptControl(name, RigControlType::Rotator);
    return value ? Optional<Rotator<double>>(value->AsRotator()) : Optional<Rotator<double>>();
}

Optional<Transform> ControlRigComponent::ScriptControlTransform(StringView name) const noexcept {
    const auto value = ScriptControl(name, RigControlType::Transform);
    return value ? Optional<Transform>(Transform(value->AsRotator(3).ToQuaternion(),
                                                 value->AsVec3(0), value->AsVec3(6)))
                 : Optional<Transform>();
}

// --- 변수 ---

template <class T>
Result<void> ControlRigComponent::SetScriptVariable(StringView name, const T& value) noexcept {
    const auto variable = ScriptItemName(name);
    return variable ? SetVariable(variable.Value(), RigValueView(RigValueTraits<T>::Type, &value))
                    : Result<void>::Failure(variable.Error());
}

template <class T>
Optional<T> ControlRigComponent::ScriptVariable(StringView name) const noexcept {
    if (Instance() == nullptr) {
        return {};
    }

    const RigProgram& program = *state_->rig.Rig().program;
    const auto variable = program.Names().TryFind(name);
    const uint32 index =
        variable ? state_->rig.FindVariable(variable.Value()) : RigProgram::NoIndex;
    if (index == RigProgram::NoIndex || !program.Variables()[index].isPublic) {
        return {};
    }

    const RigValueSlot slot = state_->rig.Variable(index);
    return !slot.IsArray() && IsRigValueOf<T>(slot.Type())
               ? Optional<T>(*static_cast<const T*>(slot.Data()))
               : Optional<T>();
}

Result<void> ControlRigComponent::ScriptSetVariableBool(StringView name, bool value) noexcept {
    return SetScriptVariable(name, value);
}

Result<void> ControlRigComponent::ScriptSetVariableInt(StringView name, int32 value) noexcept {
    return SetScriptVariable(name, value);
}

Result<void> ControlRigComponent::ScriptSetVariableFloat(StringView name, double value) noexcept {
    return SetScriptVariable(name, value);
}

Result<void> ControlRigComponent::ScriptSetVariableName(StringView name,
                                                        StringView value) noexcept {
    const auto text = ScriptNameOf(value);
    return text ? SetScriptVariable(name, text.Value()) : Result<void>::Failure(text.Error());
}

Result<void> ControlRigComponent::ScriptSetVariableVec2(StringView name, Vec2d value) noexcept {
    return SetScriptVariable(name, value);
}

Result<void> ControlRigComponent::ScriptSetVariableVec3(StringView name, Vec3d value) noexcept {
    return SetScriptVariable(name, value);
}

Result<void> ControlRigComponent::ScriptSetVariableRotator(StringView name,
                                                           Rotator<double> value) noexcept {
    return SetScriptVariable(name, value);
}

Result<void> ControlRigComponent::ScriptSetVariableTransform(StringView name,
                                                             const Transform& value) noexcept {
    return SetScriptVariable(name, value.ToTransform3d());
}

Result<void> ControlRigComponent::ScriptSetVariableColor(StringView name,
                                                         const LinearColor& value) noexcept {
    return SetScriptVariable(name, value);
}

Optional<bool> ControlRigComponent::ScriptVariableBool(StringView name) const noexcept {
    return ScriptVariable<bool>(name);
}

Optional<int32> ControlRigComponent::ScriptVariableInt(StringView name) const noexcept {
    return ScriptVariable<int32>(name);
}

Optional<double> ControlRigComponent::ScriptVariableFloat(StringView name) const noexcept {
    return ScriptVariable<double>(name);
}

Optional<String> ControlRigComponent::ScriptVariableName(StringView name) const noexcept {
    const auto value = ScriptVariable<Name>(name);
    if (!value) {
        return {};
    }

    String text(*allocator_);
    if (!value->IsNone()) {
        const auto lease = state_->rig.Rig().program->Names().Acquire(*value);
        if (!lease || !text.TryAssign(lease.Value().View())) {
            return {};
        }
    }

    return Optional<String>(Move(text));
}

Optional<Vec2d> ControlRigComponent::ScriptVariableVec2(StringView name) const noexcept {
    return ScriptVariable<Vec2d>(name);
}

Optional<Vec3d> ControlRigComponent::ScriptVariableVec3(StringView name) const noexcept {
    return ScriptVariable<Vec3d>(name);
}

Optional<Rotator<double>>
ControlRigComponent::ScriptVariableRotator(StringView name) const noexcept {
    return ScriptVariable<Rotator<double>>(name);
}

Optional<Transform> ControlRigComponent::ScriptVariableTransform(StringView name) const noexcept {
    const auto value = ScriptVariable<Transform3d>(name);
    return value ? Optional<Transform>(value->ToTransform()) : Optional<Transform>();
}

Optional<LinearColor> ControlRigComponent::ScriptVariableColor(StringView name) const noexcept {
    return ScriptVariable<LinearColor>(name);
}

// --- 요소와 이벤트 ---

Optional<Transform>
ControlRigComponent::ScriptElementTransform(RigElementKind kind, StringView name,
                                            ControlRigSpace space) const noexcept {
    const auto element =
        IsConstructed() ? ScriptItemName(name) : Result<Name>::Failure(ErrorCode::NotReady);
    const auto read = element ? ElementTransform({kind, element.Value()}, space)
                              : Result<Transform>::Failure(element.Error());
    return read ? Optional<Transform>(read.Value()) : Optional<Transform>();
}

Result<void> ControlRigComponent::ScriptSetElementTransform(RigElementKind kind, StringView name,
                                                            const Transform& transform,
                                                            ControlRigSpace space,
                                                            float weight) noexcept {
    const auto element = ScriptItemName(name);
    ControlRigSetOptions options;
    options.weight = weight;
    return element ? SetElementTransform({kind, element.Value()}, transform, space, options)
                   : Result<void>::Failure(element.Error());
}

Result<void> ControlRigComponent::ScriptExecute(StringView name, double seconds) noexcept {
    const auto event = Instance() != nullptr ? state_->rig.Rig().program->Names().TryFind(name)
                                             : Result<Name>::Failure(ErrorCode::NotReady);
    if (!event) {
        return Result<void>::Failure(event.Error());
    }

    const auto ran = Execute(event.Value(), seconds);
    if (!ran) {
        return Result<void>::Failure(ran.Error());
    }

    return ran.Value().isComplete ? Result<void>::Success()
                                  : Result<void>::Failure(ErrorCode::CapacityExceeded);
}

// --- 잇기 ---

Result<uint32> ControlRigComponent::ScriptAddLink(const ControlRigScriptLink& link) noexcept {
    const auto componentName = ScriptNameOf(link.componentName.View());
    const auto bone = ScriptNameOf(link.bone.View());
    const auto element = ScriptNameOf(link.element.View());
    for (const Result<Name>* const name : {&componentName, &bone, &element}) {
        if (!*name) {
            return Result<uint32>::Failure(name->Error());
        }
    }

    ControlRigLink made;
    made.usesOtherActor = !link.actor.Handle().IsNull();
    made.actor = link.actor;
    made.componentName = componentName.Value();
    made.bone = bone.Value();
    made.instance = link.instance;
    made.elementKind = link.elementKind;
    made.element = element.Value();
    made.direction = link.direction;
    made.space = link.space;
    made.offset = link.offset;
    made.weight = link.weight;
    return AddLink(made);
}

Result<uint32>
ControlRigComponent::ScriptAddMeshLink(const ControlRigScriptMeshLink& link) noexcept {
    const auto componentName = ScriptNameOf(link.componentName.View());
    if (!componentName) {
        return Result<uint32>::Failure(componentName.Error());
    }

    ControlRigMeshLink made;
    made.usesOtherActor = !link.actor.Handle().IsNull();
    made.actor = link.actor;
    made.componentName = componentName.Value();
    made.direction = link.direction;
    made.space = link.space;
    made.linksCurves = link.linksCurves;
    return AddMeshLink(made);
}

} // namespace rocks
