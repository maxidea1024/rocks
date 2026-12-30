#include "ExchangeRigControls.h"

#include <Core/Error.h>

namespace rocks::exchange_detail {

namespace exchange_rig_controls {

constexpr StringView DisplayNameKey = "DisplayName";

StringView TextOf(RigControlType type) noexcept {
    switch (type) {
    case RigControlType::Bool:
        return "Bool";
    case RigControlType::Int:
        return "Int";
    case RigControlType::Float:
        return "Float";
    case RigControlType::ScaleFloat:
        return "ScaleFloat";
    case RigControlType::Vec2:
        return "Vec2";
    case RigControlType::Position:
        return "Position";
    case RigControlType::Scale:
        return "Scale";
    case RigControlType::Rotator:
        return "Rotator";
    case RigControlType::Transform:
        return "Transform";
    }

    return "Unknown";
}

bool IsChildOf(const ControlRigElement& element, Name control) noexcept {
    for (const ControlRigParent& parent : element.parents) {
        if (parent.kind == RigElementKind::Control && parent.name == control) {
            return true;
        }
    }

    return false;
}

Name DisplayNameOf(const ControlRigElement& element, Name key) noexcept {
    for (const ControlRigMetadata& metadata : element.metadata) {
        if (metadata.name == key && metadata.type == RigValueType::Name &&
            metadata.value.names.Size() == 1) {
            return metadata.value.names[0];
        }
    }

    return element.name;
}

// "모듈/이름"이나 "모듈:이름"의 이름이다.
StringView AfterModule(StringView text) noexcept {
    usize first = 0;
    for (usize index = 0; index < text.ByteCount(); ++index) {
        const char letter = text.Data()[index];
        first = letter == '/' || letter == ':' ? index + 1 : first;
    }

    return text.SliceBytes(first, text.ByteCount() - first);
}

} // namespace exchange_rig_controls

const ControlRigControl* ExchangeRigControls::FindControl(Name name) const noexcept {
    for (const ControlRigControl& item : controls_) {
        if (item.name == name) {
            return &item;
        }
    }

    return nullptr;
}

Result<Name> ExchangeRigControls::Find(StringView text) const noexcept {
    const auto name = names_.TryIntern(text);
    if (!name) {
        return name.Error() == ErrorCode::InvalidArgument ? Result<Name>::Success(Name())
                                                          : Result<Name>::Failure(name.Error());
    }

    return Result<Name>::Success(
        elementNames_.Find(RigElementKey{RigElementKind::Control, name.Value()}));
}

Result<StringView> ExchangeRigControls::TypeOf(StringView control) const noexcept {
    const auto name = Find(control);
    if (!name) {
        return Result<StringView>::Failure(name.Error());
    }

    const ControlRigControl* const item = FindControl(name.Value());
    return Result<StringView>::Success(item != nullptr ? exchange_rig_controls::TextOf(item->type)
                                                       : StringView("Unknown"));
}

Result<bool> ExchangeRigControls::IsLimited(StringView control) const noexcept {
    const auto name = Find(control);
    if (!name) {
        return Result<bool>::Failure(name.Error());
    }

    const ControlRigControl* const item = FindControl(name.Value());
    bool isLimited = item != nullptr && !item->limits.IsEmpty();
    for (usize index = 0; isLimited && index < item->limits.Size(); ++index) {
        const ControlRigLimit& limit = item->limits[index];
        isLimited = limit.hasMinimum && limit.hasMaximum;
    }

    return Result<bool>::Success(isLimited);
}

Result<Name> ExchangeRigControls::FindChannel(StringView control,
                                              StringView channel) const noexcept {
    using namespace exchange_rig_controls;

    const auto owner = Find(control);
    const auto wanted =
        owner ? names_.TryIntern(AfterModule(channel)) : Result<Name>::Failure(owner.Error());
    const auto key =
        wanted ? names_.TryIntern(DisplayNameKey) : Result<Name>::Failure(wanted.Error());
    if (!key) {
        return key.Error() == ErrorCode::InvalidArgument ? Result<Name>::Success(Name())
                                                         : Result<Name>::Failure(key.Error());
    }

    for (const ControlRigElement& element : elements_) {
        if (element.kind != RigElementKind::Control || !IsChildOf(element, owner.Value()) ||
            DisplayNameOf(element, key.Value()) != wanted.Value()) {
            continue;
        }

        const ControlRigControl* const settings = FindControl(element.name);
        if (settings != nullptr && settings->role == RigControlRole::Channel) {
            return Result<Name>::Success(Name(element.name));
        }
    }

    return Result<Name>::Success(Name());
}

} // namespace rocks::exchange_detail
