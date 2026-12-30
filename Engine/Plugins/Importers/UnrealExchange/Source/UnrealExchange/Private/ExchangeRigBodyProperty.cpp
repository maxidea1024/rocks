#include "ExchangeRigBodyProperty.h"

#include <Base/InitializerList.h>
#include <Core/Containers/Array.h>
#include <Core/Move.h>
#include <CoreTypeBindings/CoreValueTypes.generated.h>
#include <IkRig/FullBodyIkBone.generated.h>
#include <IkRig/FullBodyIkGoal.generated.h>
#include <IkRig/FullBodyIkLimit.generated.h>
#include <IkRig/FullBodyIkLimitMode.generated.h>
#include <IkRig/FullBodyIkRootPrePull.generated.h>
#include <Meta/GeneratedType.h>

#include "ExchangeJsonRead.h"

namespace rocks::exchange_detail {

namespace exchange_rig_body_property {

using Writer = nodegraph::NodePropertyWriter;
using Bytes = Result<Array<uint8>>;

// Rocks의 필드와 UE의 필드다.
struct NumberField {
    StringView field;
    StringView from;
};

// 적힌 수만 쓴다. 나머지는 두 쪽의 기본값이 같다.
Result<void> WriteNumbers(Writer& writer, JsonValue value,
                          Span<const NumberField> fields) noexcept {
    auto done = Result<void>::Success();
    for (const NumberField& item : fields) {
        const JsonValue number = DumpedMember(value, item.from);
        const auto found = number.IsNumber() ? number.TryGetDouble()
                                             : Result<double>::Failure(ErrorCode::NotFound);
        done = done && found ? writer.WriteFloat(item.field, static_cast<float>(found.Value()))
                             : Move(done);
    }

    return done;
}

Result<void> Finish(Writer& writer, StringView field, const Writer& record,
                    const TypeSchema& schema) noexcept {
    const auto bytes = record.Finish();
    return bytes ? writer.WriteRecord(field, schema, bytes.Value().View())
                 : Result<void>::Failure(bytes.Error());
}

Result<void> WriteVector(Writer& writer, StringView field, JsonValue value, StringView x,
                         StringView y, StringView z, Allocator& allocator) noexcept {
    const TypeSchema& schema = GeneratedType<Vec3>::Schema();
    Writer record(allocator, schema);
    const NumberField fields[] = {{"x", x}, {"y", y}, {"z", z}};
    auto done = WriteNumbers(record, value, fields);
    return done ? Finish(writer, field, record, schema) : Move(done);
}

Bytes WriteGoal(JsonValue value, StringView bone, Allocator& allocator) noexcept {
    Writer writer(allocator, GeneratedType<FullBodyIkGoal>::Schema());
    int32 depth = 0;
    (void)ReadInt32(DumpedMember(value, "ChainDepth"), depth);
    const NumberField fields[] = {{"strengthAlpha", "StrengthAlpha"},
                                  {"pullChainAlpha", "PullChainAlpha"},
                                  {"pinRotation", "PinRotation"}};
    auto done = writer.WriteText("goal", bone);
    done = done ? writer.WriteInteger("chainDepth", depth) : Move(done);
    done = done ? WriteNumbers(writer, value, fields) : Move(done);
    return done ? writer.Finish() : Bytes::Failure(done.Error());
}

Result<void> WriteLimit(Writer& writer, StringView field, JsonValue value, StringView axis,
                        const NumberField& minimum, const NumberField& maximum,
                        Allocator& allocator) noexcept {
    const TypeSchema& schema = GeneratedType<FullBodyIkLimit>::Schema();
    Writer record(allocator, schema);
    StringView mode;
    (void)ReadString(DumpedMember(value, axis), mode);
    const FullBodyIkLimitMode limit = mode == "Limited"  ? FullBodyIkLimitMode::Limited
                                      : mode == "Locked" ? FullBodyIkLimitMode::Locked
                                                         : FullBodyIkLimitMode::Free;
    const NumberField fields[] = {minimum, maximum};
    auto done = record.WriteEnum("mode", limit);
    done = done ? WriteNumbers(record, value, fields) : Move(done);
    return done ? Finish(writer, field, record, schema) : Move(done);
}

Bytes WriteBone(JsonValue value, StringView bone, Allocator& allocator) noexcept {
    Writer writer(allocator, GeneratedType<FullBodyIkBone>::Schema());
    bool prefersAngles = false;
    (void)ReadBool(DumpedMember(value, "bUsePreferredAngles"), prefersAngles);
    const NumberField fields[] = {{"rotationStiffness", "RotationStiffness"},
                                  {"positionStiffness", "PositionStiffness"}};
    auto done = writer.WriteText("bone", bone);
    done = done ? WriteNumbers(writer, value, fields) : Move(done);
    done = done ? WriteLimit(writer, "limitX", value, "X", {"minimum", "MinX"}, {"maximum", "MaxX"},
                             allocator)
                : Move(done);
    done = done ? WriteLimit(writer, "limitY", value, "Y", {"minimum", "MinY"}, {"maximum", "MaxY"},
                             allocator)
                : Move(done);
    done = done ? WriteLimit(writer, "limitZ", value, "Z", {"minimum", "MinZ"}, {"maximum", "MaxZ"},
                             allocator)
                : Move(done);
    done = done ? writer.WriteBool("usesPreferredAngles", prefersAngles) : Move(done);
    done = done ? WriteVector(writer, "preferredAngles", DumpedMember(value, "PreferredAngles"),
                              "X", "Y", "Z", allocator)
                : Move(done);
    return done ? writer.Finish() : Bytes::Failure(done.Error());
}

Result<void> WriteList(Writer& writer, StringView name, const TypeSchema& schema, JsonValue value,
                       Bytes (*write)(JsonValue value, StringView bone,
                                      Allocator& allocator) noexcept,
                       Allocator& allocator) noexcept {
    Array<Array<uint8>> items(allocator);
    for (usize index = 0; value.IsArray() && index < value.Size(); ++index) {
        StringView bone;
        (void)ReadString(DumpedMember(value.At(index), "Bone"), bone);
        if (bone.IsEmpty() || bone == "None") {
            continue;
        }

        auto item = write(value.At(index), bone, allocator);
        auto kept =
            item ? items.TryPushBack(Move(item.Value())) : Result<void>::Failure(item.Error());
        if (!kept) {
            return kept;
        }
    }

    return writer.WriteRecordArray(name, schema, items.View());
}

Result<void> WritePrePull(Writer& writer, StringView name, JsonValue value,
                          Allocator& allocator) noexcept {
    const TypeSchema& schema = GeneratedType<FullBodyIkRootPrePull>::Schema();
    Writer record(allocator, schema);
    const NumberField fields[] = {{"positionAlpha", "PositionAlpha"},
                                  {"rotationAlpha", "RotationAlpha"}};
    auto done = WriteNumbers(record, value, fields);
    done = done ? WriteVector(record, "positionAxisAlpha", value, "PositionAlphaX",
                              "PositionAlphaY", "PositionAlphaZ", allocator)
                : Move(done);
    done = done ? WriteVector(record, "rotationAxisAlpha", value, "RotationAlphaX",
                              "RotationAlphaY", "RotationAlphaZ", allocator)
                : Move(done);
    return done ? Finish(writer, name, record, schema) : Move(done);
}

} // namespace exchange_rig_body_property

bool IsExchangeRigBodyField(const FieldSchema& field) noexcept {
    const TypeId type =
        field.value.kind == ValueKind::Array ? field.element.type : field.value.type;
    return type == GeneratedType<FullBodyIkGoal>::Id() ||
           type == GeneratedType<FullBodyIkBone>::Id() ||
           type == GeneratedType<FullBodyIkRootPrePull>::Id();
}

Result<void> WriteExchangeRigBodyProperty(nodegraph::NodePropertyWriter& writer,
                                          const FieldSchema& field, StringView name,
                                          JsonValue value, Allocator& allocator) noexcept {
    using namespace exchange_rig_body_property;

    if (field.value.type == GeneratedType<FullBodyIkRootPrePull>::Id()) {
        return WritePrePull(writer, name, value, allocator);
    }

    if (field.element.type == GeneratedType<FullBodyIkGoal>::Id()) {
        return WriteList(writer, name, GeneratedType<FullBodyIkGoal>::Schema(), value, &WriteGoal,
                         allocator);
    }

    return field.element.type == GeneratedType<FullBodyIkBone>::Id()
               ? WriteList(writer, name, GeneratedType<FullBodyIkBone>::Schema(), value, &WriteBone,
                           allocator)
               : Result<void>::Failure(ErrorCode::TypeMismatch);
}

} // namespace rocks::exchange_detail
