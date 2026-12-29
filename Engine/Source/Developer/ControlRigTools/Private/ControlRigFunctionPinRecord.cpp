
#include <ControlRigTools/ControlRigFunctionPinRecord.h>
#include <ControlRig/ControlRigValue.generated.h>
#include <ControlRig/RigNodeRegistry.h>
#include <ControlRigTools/ControlRigFunctionPin.generated.h>
#include <ControlRigTools/ControlRigValueRecord.h>
#include <Core/Move.h>
#include <Meta/GeneratedType.h>
#include <NodeGraph/NodePropertyList.h>
#include <NodeGraph/NodePropertyWriter.h>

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

Result<void> ReadControlRigFunctionPins(const TypeSchema& schema, Span<const uint8> properties,
                                        StringView field, Array<ControlRigFunctionPinRecord>& out,
                                        Array<Array<uint8>>* defaults) noexcept {
    Allocator& allocator = out.GetAllocator();
    auto reader = OpenRigNodeProperties(schema, properties, allocator);
    if (!reader) {
        return Result<void>::Failure(reader.Error());
    }

    auto list =
        reader.Value().OpenStructArray(field, GeneratedType<ControlRigFunctionPin>::Schema());
    if (!list) {
        return Result<void>::Failure(list.Error());
    }

    Array<double> numbers(allocator);
    Array<StringView> names(allocator);
    for (usize index = 0; index < list.Value().Count(); ++index) {
        auto element = list.Value().Element(index);
        if (!element) {
            return Result<void>::Failure(element.Error());
        }

        auto pin = ControlRigFunctionPinRecord::Read(element.Value());
        if (!pin) {
            return Result<void>::Failure(pin.Error());
        }

        if (auto added = out.TryPushBack(pin.Value()); !added) {
            return added;
        }

        if (defaults == nullptr) {
            continue;
        }

        if (auto read = ReadControlRigValueField(element.Value(), "defaultValue", numbers, names);
            !read) {
            return read;
        }

        auto value = WriteControlRigValueRecord(numbers.View(), names.View(), allocator);
        if (!value) {
            return Result<void>::Failure(value.Error());
        }

        if (auto added = defaults->TryPushBack(Move(value.Value())); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

Result<Array<uint8>> WriteControlRigFunctionPin(const ControlRigPinTypeTable& types, Guid id,
                                                StringView name, nodegraph::PinTypeId type,
                                                Span<const uint8> value,
                                                Allocator& allocator) noexcept {
    using Written = Result<Array<uint8>>;
    nodegraph::NodePropertyWriter writer(allocator, GeneratedType<ControlRigFunctionPin>::Schema());
    if (auto written = writer.WriteGuid("id", id); !written) {
        return Written::Failure(written.Error());
    }

    if (auto written = writer.WriteText("name", name); !written) {
        return Written::Failure(written.Error());
    }

    if (auto written = WriteControlRigType(types, type, writer); !written) {
        return Written::Failure(written.Error());
    }

    if (!value.IsEmpty()) {
        if (auto written =
                writer.WriteRecord("defaultValue", GeneratedType<ControlRigValue>::Schema(), value);
            !written) {
            return Written::Failure(written.Error());
        }
    }

    return writer.Finish();
}

} // namespace rocks
