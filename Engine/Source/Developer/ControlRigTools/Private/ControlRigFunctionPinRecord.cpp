#include "ControlRigFunctionPinRecord.h"

#include <ControlRig/ControlRigValue.generated.h>
#include <Core/Move.h>
#include <Meta/GeneratedType.h>

namespace rocks {

Result<ControlRigFunctionPinRecord>
ControlRigFunctionPinRecord::Read(nodegraph::NodePropertyReader& pin) noexcept {
    using Read = Result<ControlRigFunctionPinRecord>;
    auto id = pin.ReadGuid("id", Guid{});
    auto name = pin.ReadText("name");
    auto type = ControlRigTypeRecord::Read(pin);
    if (!id || !name || !type) {
        return Read::Failure(!id ? id.Error() : !name ? name.Error() : type.Error());
    }

    return id.Value() == Guid{}
               ? Read::Failure(ErrorCode::InvalidArgument)
               : Read::Success(ControlRigFunctionPinRecord{id.Value(), name.Value(), type.Value()});
}

Result<void> ReadControlRigValueField(nodegraph::NodePropertyReader& owner, StringView field,
                                      Array<double>& numbers, Array<StringView>& names) noexcept {
    numbers.Clear();
    names.Clear();
    auto value = owner.OpenStruct(field, GeneratedType<ControlRigValue>::Schema());
    if (!value) {
        return Result<void>::Failure(value.Error());
    }

    auto read = value.Value().ReadDoubleArray("numbers", numbers);
    return read ? value.Value().ReadTextArray("names", names) : Move(read);
}

} // namespace rocks
