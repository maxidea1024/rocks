#include <ControlRigTools/ControlRigTypeRecord.h>

#include <ControlRigTools/ControlRigConstantProperties.generated.h>
#include <ControlRigTools/ControlRigPinType.h>
#include <Core/Move.h>
#include <Meta/GeneratedType.h>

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

Result<void> WriteControlRigType(const ControlRigPinTypeTable& types, nodegraph::PinTypeId type,
                                 nodegraph::NodePropertyWriter& writer) noexcept {
    const ControlRigEnum* const enumType = types.Enum(type);
    auto typed = writer.WriteEnum("type", RigPinValueType(type));
    auto sized = writer.WriteBool("isArray", IsRigArrayPinType(type));
    auto named =
        writer.WriteText("enumType", enumType != nullptr ? enumType->name.View() : StringView());
    return !typed ? Move(typed) : !sized ? Move(sized) : Move(named);
}

Result<Array<uint8>> WriteControlRigConstant(const ControlRigPinTypeTable& types,
                                             nodegraph::PinTypeId type,
                                             Allocator& allocator) noexcept {
    nodegraph::NodePropertyWriter writer(allocator,
                                         GeneratedType<ControlRigConstantProperties>::Schema());
    auto written = WriteControlRigType(types, type, writer);
    return written ? writer.Finish() : Result<Array<uint8>>::Failure(written.Error());
}

} // namespace rocks
