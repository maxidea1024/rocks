#include <Base/NumericLimits.h>
#include <ControlRigTools/ControlRigPinTypeTable.h>
#include <Core/Move.h>

namespace rocks {

namespace {

// 번호는 RigPinTypeOf와 ControlRigPinType.h의 상수다.
constexpr nodegraph::PinTypeInfo FixedPinTypes[] = {
    {"Bool"},     {"Bool[]"},     {"Int"},        {"Int[]"},        {"Float"},     {"Float[]"},
    {"Name"},     {"Name[]"},     {"Vec2"},       {"Vec2[]"},       {"Vec3"},      {"Vec3[]"},
    {"Rotator"},  {"Rotator[]"},  {"Quaternion"}, {"Quaternion[]"}, {"Transform"}, {"Transform[]"},
    {"Color"},    {"Color[]"},    {"Element"},    {"Element[]"},    {"Enum"},      {"Enum[]"},
    {"PoseItem"}, {"PoseItem[]"}, {"Execution"},  {"Any"},          {"Any[]"},
};
static_assert(sizeof(FixedPinTypes) / sizeof(FixedPinTypes[0]) == RigFirstEnumPinType,
              "every rig pin type needs a name");

StringView TextOf(Span<const char> text) noexcept {
    return StringView(text.Data(), text.Size());
}

Result<void> AppendText(Array<String>& texts, StringView text) noexcept {
    String copy(texts.GetAllocator());
    if (auto assigned = copy.TryAssign(text); !assigned) {
        return assigned;
    }

    return texts.TryPushBack(Move(copy));
}

Result<void> FillEnum(const EnumSchema& schema, ControlRigEnum& out) noexcept {
    if (auto named = out.name.TryAssign(TextOf(schema.name)); !named) {
        return named;
    }

    String* const typeNames[] = {&out.pinTypeName, &out.arrayPinTypeName};
    for (String* text : typeNames) {
        if (auto added = text->TryAppend("Enum:"); !added) {
            return added;
        }

        if (auto added = text->TryAppend(out.name.View()); !added) {
            return added;
        }
    }

    if (auto added = out.arrayPinTypeName.TryAppend("[]"); !added) {
        return added;
    }

    for (const EnumeratorSchema& item : schema.values) {
        // 숨긴 값은 고를 수 없다. 핀의 값은 int32다.
        if (HasFlag(item.flags, EnumeratorFlags::Hidden) ||
            item.value < NumericLimits<int32>::Min() || item.value > NumericLimits<int32>::Max()) {
            continue;
        }

        const StringView name = TextOf(item.name);
        const StringView shown = TextOf(item.displayName);
        if (auto added = AppendText(out.texts, name); !added) {
            return added;
        }

        if (auto added = AppendText(out.texts, shown.IsEmpty() ? name : shown); !added) {
            return added;
        }

        if (auto added = out.entries.TryPushBack({item.value, StringView()}); !added) {
            return added;
        }
    }

    // texts가 다 자란 뒤라 글이 옮겨지지 않는다.
    for (usize index = 0; index < out.entries.Size(); ++index) {
        out.entries[index].name = out.texts[index * 2 + 1].View();
    }

    return Result<void>::Success();
}

} // namespace

ControlRigPinTypeTable::ControlRigPinTypeTable(Allocator& allocator) noexcept
    : enums_(allocator), infos_(allocator),
      table_{Span<const nodegraph::PinTypeInfo>(FixedPinTypes)} {
}

Result<void> ControlRigPinTypeTable::AddEnum(const EnumSchema& schema) noexcept {
    Allocator& allocator = enums_.GetAllocator();
    auto made = UniquePtr<ControlRigEnum>::TryMake(allocator, allocator);
    if (!made) {
        return Result<void>::Failure(made.Error());
    }

    if (auto filled = FillEnum(schema, *made.Value()); !filled) {
        return filled;
    }

    for (UniquePtr<ControlRigEnum>& existing : enums_) {
        if (existing->name.View() == made.Value()->name.View()) {
            // 표가 가리키는 핀 타입의 이름은 그대로 두고 값만 바꾼다.
            existing->texts = Move(made.Value()->texts);
            existing->entries = Move(made.Value()->entries);
            return Result<void>::Success();
        }
    }

    const usize count = RigFirstEnumPinType + (enums_.Size() + 1) * 2;
    if (auto reserved = enums_.TryReserve(enums_.Size() + 1); !reserved) {
        return reserved;
    }

    if (auto reserved = infos_.TryReserve(count); !reserved) {
        // 늘리지 못한 배열은 그대로라 앞의 표도 유효하다.
        return reserved;
    }

    if (infos_.IsEmpty()) {
        (void)infos_.TryAppend(Span<const nodegraph::PinTypeInfo>(FixedPinTypes));
    }

    (void)infos_.TryPushBack({made.Value()->pinTypeName.View()});
    (void)infos_.TryPushBack({made.Value()->arrayPinTypeName.View()});
    (void)enums_.TryPushBack(Move(made.Value()));
    table_.types = infos_.View();
    return Result<void>::Success();
}

nodegraph::PinTypeId ControlRigPinTypeTable::FindEnum(StringView name,
                                                      bool isArray) const noexcept {
    for (usize index = 0; index < enums_.Size(); ++index) {
        if (enums_[index]->name.View() == name) {
            return RigFirstEnumPinType + static_cast<nodegraph::PinTypeId>(index) * 2 +
                   (isArray ? 1 : 0);
        }
    }

    return RigPinTypeOf(RigValueType::Enum, isArray);
}

const ControlRigEnum* ControlRigPinTypeTable::Enum(nodegraph::PinTypeId type) const noexcept {
    if (!IsRigEnumPinType(type)) {
        return nullptr;
    }

    const usize index = (type - RigFirstEnumPinType) / 2;
    return index < enums_.Size() ? enums_[index].Get() : nullptr;
}

} // namespace rocks
