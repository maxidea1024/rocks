#include <ControlRig/RigComponentPath.h>
#include <ControlRigTools/ControlRigPinPath.h>
#include <ControlRigTools/ControlRigPinType.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Text/Name.h>
#include <Core/Text/NamePool.h>
#include <Core/Text/StringBuilder.h>

namespace rocks {

namespace {

// 이름이 같으면 뒤에 남은 글을 rest에 넣는다. 남은 글은 비었거나 '.'으로 시작한다.
bool TakePrefix(StringView text, StringView prefix, StringView& rest) noexcept {
    const usize size = prefix.ByteCount();
    if (text.ByteCount() < size || !NameTextEquals(StringView(text.Data(), size), prefix) ||
        (text.ByteCount() > size && text.Data()[size] != '.')) {
        return false;
    }

    rest = StringView(text.Data() + size, text.ByteCount() - size);
    return true;
}

bool HasComponents(const ControlRigNodePin& pin) noexcept {
    return pin.pin.kind == RigPinKind::Value && !pin.pin.isArray;
}

struct PinSide {
    nodegraph::PinDirection direction;
    // 이름 뒤에 붙는 글이다.
    StringView suffix;
};

Result<void> AddSide(const ControlRigNodePin& source, const PinSide& side, NamePool& names,
                     bool copiesNames, nodegraph::PinList& out) noexcept {
    const bool isExecution = source.pin.kind == RigPinKind::Execution;
    const bool isInput = side.direction == nodegraph::PinDirection::Input;
    const StringView shown =
        source.pin.displayName.IsEmpty() ? source.pin.key : source.pin.displayName;
    const auto add = [&](StringView path, StringView text, nodegraph::PinTypeId type) noexcept {
        SystemAllocator scratch;
        StringBuilder<> key(scratch);
        if (auto built = key.TryAppendFormat("{}{}{}{}", source.pin.key, side.suffix,
                                             path.IsEmpty() ? StringView() : StringView("."), path);
            !built) {
            return built;
        }

        auto name = names.TryIntern(key.View());
        if (!name) {
            return Result<void>::Failure(name.Error());
        }

        nodegraph::PinDescriptor pin = isInput ? nodegraph::InputPin(name.Value(), type, text)
                                               : nodegraph::OutputPin(name.Value(), type, text);
        pin.advanced = source.pin.isAdvanced || !path.IsEmpty();
        if (isExecution) {
            pin.kind = nodegraph::PinKind::Flow;
            pin.maxEdges = 1;
        }

        if (isExecution || !path.IsEmpty()) {
            pin.valuePolicy = nodegraph::PinValuePolicy::Hidden;
        }

        return copiesNames ? out.AddWithName(pin, Span<const StringView>(&text, 1)) : out.Add(pin);
    };
    if (auto added = add(StringView(), shown, source.type); !added || !HasComponents(source)) {
        return added;
    }

    for (const RigComponentPath& path : RigComponentPaths(source.pin.type)) {
        RigComponentLayout layout;
        (void)FindRigValueComponent(source.pin.type, path.component, layout);
        if (auto added = add(path.path, path.displayName, RigPinTypeOf(layout.type, false));
            !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

} // namespace

bool FindControlRigPin(Span<const ControlRigNodePin> pins, StringView key,
                       ControlRigPinPath& out) noexcept {
    for (usize index = 0; index < pins.Size(); ++index) {
        const ControlRigNodePin& pin = pins[index];
        StringView rest;
        if (!TakePrefix(key, pin.pin.key, rest)) {
            continue;
        }

        ControlRigPinPath found;
        found.pin = static_cast<uint32>(index);
        found.isOutput = pin.pin.direction == RigPinDirection::Output;
        if (pin.pin.direction == RigPinDirection::InOut) {
            StringView afterSuffix;
            if (TakePrefix(rest, ControlRigOutputSuffix, afterSuffix)) {
                found.isOutput = true;
                rest = afterSuffix;
            }
        }

        if (rest.IsEmpty()) {
            out = found;
            return true;
        }

        if (!HasComponents(pin)) {
            return false;
        }

        const StringView path(rest.Data() + 1, rest.ByteCount() - 1);
        for (const RigComponentPath& each : RigComponentPaths(pin.pin.type)) {
            if (NameTextEquals(each.path, path)) {
                found.component = each.component;
                out = found;
                return true;
            }
        }

        return false;
    }

    return false;
}

Result<void> AddControlRigDocumentPins(const ControlRigNodePin& pin, NamePool& names,
                                       bool copiesNames, nodegraph::PinList& out) noexcept {
    if (pin.pin.direction != RigPinDirection::Output) {
        const PinSide input{nodegraph::PinDirection::Input, StringView()};
        if (auto added = AddSide(pin, input, names, copiesNames, out);
            !added || pin.pin.direction == RigPinDirection::Input) {
            return added;
        }
    }

    const PinSide output{nodegraph::PinDirection::Output,
                         pin.pin.direction == RigPinDirection::InOut ? ControlRigOutputSuffix
                                                                     : StringView()};
    return AddSide(pin, output, names, copiesNames, out);
}

} // namespace rocks
