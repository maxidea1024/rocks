#include "ControlRigTypeRecord.h"

#include <ControlRigTools/ControlRigPinType.h>

namespace rocks {

Result<ControlRigTypeRecord>
ControlRigTypeRecord::Read(nodegraph::NodePropertyReader& properties) noexcept {
    using Read = Result<ControlRigTypeRecord>;
    auto type = properties.ReadInteger("type", static_cast<int64>(RigValueType::Float));
    auto isArray = properties.ReadBool("isArray", false);
    auto enumType = properties.ReadText("enumType");
    if (!type || !isArray || !enumType) {
        return Read::Failure(!type ? type.Error() : !isArray ? isArray.Error() : enumType.Error());
    }

    if (type.Value() < 0 || type.Value() >= RigValueTypeCount) {
        return Read::Failure(ErrorCode::InvalidArgument);
    }

    ControlRigTypeRecord record;
    record.type = static_cast<RigValueType>(type.Value());
    record.isArray = isArray.Value();
    record.enumType = enumType.Value();
    return Read::Success(record);
}

nodegraph::PinTypeId
ControlRigTypeRecord::PinType(const ControlRigPinTypeTable& types) const noexcept {
    return type == RigValueType::Enum ? types.FindEnum(enumType, isArray)
                                      : RigPinTypeOf(type, isArray);
}

bool ControlRigTypeRecord::IsSame(const ControlRigTypeRecord& other) const noexcept {
    return type == other.type && isArray == other.isArray &&
           (type != RigValueType::Enum || enumType == other.enumType);
}

} // namespace rocks
