#include <ControlRigTools/ControlRigNodePinList.h>
#include <Core/Move.h>
#include <Core/Text/StringBuilder.h>

namespace rocks {

namespace {

nodegraph::PinTypeId PinTypeOf(const RigNodePin& pin,
                               const ControlRigPinTypeTable& types) noexcept {
    if (pin.kind == RigPinKind::Execution) {
        return RigExecutionPinType;
    }

    if (pin.kind == RigPinKind::Any) {
        return pin.isArray ? RigAnyArrayPinType : RigAnyPinType;
    }

    if (pin.enumType == nullptr) {
        return RigPinTypeOf(pin.type, pin.isArray);
    }

    const Span<const char> name = pin.enumType().name;
    return types.FindEnum(StringView(name.Data(), name.Size()), pin.isArray);
}

} // namespace

Result<void> ControlRigNodePinList::Add(const RigNodePin& pin) noexcept {
    return Add(pin, PinTypeOf(pin, types_));
}

Result<void> ControlRigNodePinList::Add(const RigNodePin& pin, nodegraph::PinTypeId type) noexcept {
    return pins_.Size() < RigNodePinList::MaxPins
               ? pins_.TryPushBack({pin, type})
               : Result<void>::Failure(ErrorCode::InvalidArgument);
}

Result<StringView> ControlRigNodePinList::Join(StringView first, StringView second) noexcept {
    using Joined = Result<StringView>;
    Array<char> text(texts_.GetAllocator());
    if (auto reserved = text.TryReserve(first.ByteCount() + second.ByteCount()); !reserved) {
        return Joined::Failure(reserved.Error());
    }

    (void)text.TryAppend(Span<const char>(first.Data(), first.ByteCount()));
    (void)text.TryAppend(Span<const char>(second.Data(), second.ByteCount()));
    if (auto added = texts_.TryPushBack(Move(text)); !added) {
        return Joined::Failure(added.Error());
    }

    const Array<char>& last = texts_.Last();
    return Joined::Success(StringView(last.Data(), last.Size()));
}

Result<StringView> ControlRigNodePinList::Join(StringView text, uint32 number) noexcept {
    StringBuilder<> digits(texts_.GetAllocator());
    if (auto added = digits.TryAppendFormat("{}", number); !added) {
        return Result<StringView>::Failure(added.Error());
    }

    return Join(text, digits.View());
}

} // namespace rocks
