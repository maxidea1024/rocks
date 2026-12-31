#include "ExchangeRigTypes.h"

#include "ExchangeJsonRead.h"

#include <Core/Move.h>
#include <Core/Text/StringBuilder.h>

namespace rocks::exchange_detail {

namespace exchange_rig_types {

using Leaf = ExchangeRigLeaf;

struct NamedLeaf {
    StringView name;
    Leaf leaf;
};

constexpr NamedLeaf PlainTypes[] = {
    {"bool", Leaf::Bool},    {"int32", Leaf::Int},  {"uint8", Leaf::Int},    {"float", Leaf::Float},
    {"double", Leaf::Float}, {"FName", Leaf::Name}, {"FString", Leaf::Text}, {"FText", Leaf::Text},
};

// 칸으로 펼치지 않는 UE 구조다.
constexpr NamedLeaf KnownStructs[] = {
    {"/Script/CoreUObject.Vector2D", Leaf::Vec2},
    {"/Script/CoreUObject.Vector", Leaf::Vec3},
    {"/Script/CoreUObject.Rotator", Leaf::Rotator},
    {"/Script/CoreUObject.Quat", Leaf::Quaternion},
    {"/Script/CoreUObject.Transform", Leaf::Transform},
    {"/Script/CoreUObject.LinearColor", Leaf::Color},
    {"/Script/AnimationCore.EulerTransform", Leaf::EulerTransform},
    {"/Script/ControlRig.RigElementKey", Leaf::Element},
    {"/Script/ControlRig.RigElementKeyCollection", Leaf::ElementList},
    {"/Script/ControlRig.RigPose", Leaf::Pose},
    {"/Script/ControlRigSpline.ControlRigSpline", Leaf::Spline},
};

template <usize Count>
const NamedLeaf* FindLeaf(const NamedLeaf (&leaves)[Count], StringView name) noexcept {
    for (const NamedLeaf& leaf : leaves) {
        if (leaf.name == name) {
            return &leaf;
        }
    }

    return nullptr;
}

// 값 하나인 구조의 칸이다. 이름은 UE의 것이고 차례는 Rocks의 값에 수를 적는 차례다.
struct KnownField {
    StringView owner;
    ExchangeRigField field;
};

constexpr ExchangeRigTypeRef Double{"double", {}, false};
constexpr ExchangeRigTypeRef Float{"float", {}, false};
constexpr ExchangeRigTypeRef Vector{"FVector", "/Script/CoreUObject.Vector", false};
constexpr ExchangeRigTypeRef Rotator{"FRotator", "/Script/CoreUObject.Rotator", false};
constexpr ExchangeRigTypeRef Quat{"FQuat", "/Script/CoreUObject.Quat", false};

constexpr KnownField KnownFields[] = {
    {"/Script/CoreUObject.Vector2D", {"X", Double}},
    {"/Script/CoreUObject.Vector2D", {"Y", Double}},
    {"/Script/CoreUObject.Vector", {"X", Double}},
    {"/Script/CoreUObject.Vector", {"Y", Double}},
    {"/Script/CoreUObject.Vector", {"Z", Double}},
    {"/Script/CoreUObject.Rotator", {"Pitch", Double}},
    {"/Script/CoreUObject.Rotator", {"Yaw", Double}},
    {"/Script/CoreUObject.Rotator", {"Roll", Double}},
    {"/Script/CoreUObject.Quat", {"X", Double}},
    {"/Script/CoreUObject.Quat", {"Y", Double}},
    {"/Script/CoreUObject.Quat", {"Z", Double}},
    {"/Script/CoreUObject.Quat", {"W", Double}},
    {"/Script/CoreUObject.Transform", {"Rotation", Quat}},
    {"/Script/CoreUObject.Transform", {"Translation", Vector}},
    {"/Script/CoreUObject.Transform", {"Scale3D", Vector}},
    {"/Script/CoreUObject.LinearColor", {"R", Float}},
    {"/Script/CoreUObject.LinearColor", {"G", Float}},
    {"/Script/CoreUObject.LinearColor", {"B", Float}},
    {"/Script/CoreUObject.LinearColor", {"A", Float}},
    {"/Script/AnimationCore.EulerTransform", {"Rotation", Rotator}},
    {"/Script/AnimationCore.EulerTransform", {"Location", Vector}},
    {"/Script/AnimationCore.EulerTransform", {"Scale", Vector}},
    {"/Script/ControlRig.RigElementKey",
     {"Type", {"ERigElementType", "/Script/ControlRig.ERigElementType", false}}},
    {"/Script/ControlRig.RigElementKey", {"Name", {"FName", {}, false}}},
    {"/Script/ControlRig.RigElementKeyCollection",
     {"Keys", {"FRigElementKey", "/Script/ControlRig.RigElementKey", true}}},
};

constexpr uint32 MaxDepth = 16;
constexpr usize MaxFieldReads = 1024;

} // namespace exchange_rig_types

RigValueType ExchangeRigValueType(ExchangeRigLeaf leaf) noexcept {
    using Leaf = ExchangeRigLeaf;
    switch (leaf) {
    case Leaf::Bool:
        return RigValueType::Bool;
    case Leaf::Int:
    case Leaf::Enum:
        return RigValueType::Int;
    case Leaf::Float:
        return RigValueType::Float;
    case Leaf::Name:
    case Leaf::Text:
        return RigValueType::Name;
    case Leaf::Vec2:
        return RigValueType::Vec2;
    case Leaf::Vec3:
        return RigValueType::Vec3;
    case Leaf::Rotator:
        return RigValueType::Rotator;
    case Leaf::Quaternion:
        return RigValueType::Quaternion;
    case Leaf::Transform:
    case Leaf::EulerTransform:
    case Leaf::Spline:
        return RigValueType::Transform;
    case Leaf::Color:
        return RigValueType::Color;
    case Leaf::Element:
    case Leaf::ElementList:
        return RigValueType::Element;
    case Leaf::Pose:
        return RigValueType::PoseItem;
    }

    return RigValueType::Float;
}

bool ExchangeRigTypeRef::Read(JsonValue typed, ExchangeRigTypeRef& out) noexcept {
    out = {};
    (void)ReadString(Member(typed, "typeObject"), out.object);
    return ReadString(Member(typed, "type"), out.type) &&
           ReadBool(Member(typed, "isArray"), out.isArray);
}

Result<bool> ExchangeRigTypes::Read(JsonValue types) noexcept {
    types_.Clear();
    if (!types.IsValid()) {
        return Result<bool>::Success(true);
    }

    if (!types.IsArray()) {
        return Result<bool>::Success(false);
    }

    for (usize index = 0; index < types.Size(); ++index) {
        const JsonValue type = types.At(index);
        StringView path;
        StringView kind;
        if (!ReadString(Member(type, "path"), path) || !ReadString(Member(type, "kind"), kind) ||
            !(kind == "Struct" ? Member(type, "fields").IsArray()
                               : kind == "Enum" && Member(type, "values").IsArray())) {
            return Result<bool>::Success(false);
        }

        if (auto inserted = types_.Insert(path, type); !inserted) {
            return Result<bool>::Failure(inserted.Error());
        }
    }

    return Result<bool>::Success(true);
}

Result<bool> ExchangeRigTypes::Flatten(JsonValue typed,
                                       Array<ExchangeRigCell>& out) const noexcept {
    ExchangeRigTypeRef type;
    return ExchangeRigTypeRef::Read(typed, type) ? Flatten(type, out)
                                                 : Result<bool>::Success(false);
}

Result<bool> ExchangeRigTypes::Flatten(const ExchangeRigTypeRef& type,
                                       Array<ExchangeRigCell>& out) const noexcept {
    Walk walk{out, out.Size(), exchange_rig_types::MaxFieldReads, false, 0};
    auto added = AddType(type, StringView(), 0, walk);
    if (!added || !added.Value()) {
        while (out.Size() > walk.first) {
            (void)out.TryPopBack();
        }
    }

    return added;
}

Result<bool> ExchangeRigTypes::CellTypes(const ExchangeRigTypeRef& type,
                                         Array<ExchangeRigTypeRef>& out) const noexcept {
    Array<ExchangeRigCell> cells(out.GetAllocator());
    auto isKnown = Flatten(type, cells);
    if (!isKnown || !isKnown.Value()) {
        return isKnown;
    }

    const auto added = AddCellTypes(type, out);
    return added ? Move(isKnown) : Result<bool>::Failure(added.Error());
}

Result<void> ExchangeRigTypes::AddCellTypes(const ExchangeRigTypeRef& type,
                                            Array<ExchangeRigTypeRef>& out) const noexcept {
    ExchangeRigLeaf leaf = ExchangeRigLeaf::Float;
    JsonValue enumValues;
    if (FindLeaf(type, leaf, enumValues)) {
        return out.TryPushBack(type);
    }

    ExchangeRigField field;
    for (usize index = 0; FieldAt(type, index, field); ++index) {
        if (auto added = AddCellTypes(field.type, out); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

bool ExchangeRigTypes::FindLeaf(const ExchangeRigTypeRef& type, ExchangeRigLeaf& leaf,
                                JsonValue& enumValues) const noexcept {
    enumValues = JsonValue();
    const auto* const found =
        type.object.IsEmpty()
            ? exchange_rig_types::FindLeaf(exchange_rig_types::PlainTypes, type.type)
            : exchange_rig_types::FindLeaf(exchange_rig_types::KnownStructs, type.object);
    if (found != nullptr) {
        leaf = found->leaf;
        return true;
    }

    const JsonValue* const known = types_.Find(type.object);
    if (known == nullptr || Member(*known, "fields").IsValid()) {
        return false;
    }

    leaf = ExchangeRigLeaf::Enum;
    enumValues = Member(*known, "values");
    return true;
}

bool ExchangeRigTypes::FieldAt(const ExchangeRigTypeRef& owner, usize index,
                               ExchangeRigField& out) const noexcept {
    // 아는 구조는 덤프에 적혀 있어도 이 표를 쓴다. UE의 칸 차례가 Rocks 값의 수 차례와 다를 수
    // 있다.
    bool isKnown = false;
    bool isFound = false;
    usize left = index;
    for (const exchange_rig_types::KnownField& field : exchange_rig_types::KnownFields) {
        if (field.owner != owner.object) {
            continue;
        }

        isKnown = true;
        if (left-- == 0) {
            out = field.field;
            isFound = true;
            break;
        }
    }

    const JsonValue* const dumped = isKnown ? nullptr : types_.Find(owner.object);
    if (dumped != nullptr) {
        const JsonValue fields = Member(*dumped, "fields");
        isFound = fields.IsArray() && index < fields.Size() &&
                  ReadString(Member(fields.At(index), "name"), out.name) &&
                  ExchangeRigTypeRef::Read(fields.At(index), out.type);
    }

    if (!isFound || (owner.isArray && out.type.isArray)) {
        return false;
    }

    out.type.isArray = out.type.isArray || owner.isArray;
    return true;
}

Result<bool> ExchangeRigTypes::AddType(const ExchangeRigTypeRef& type, StringView path,
                                       uint32 depth, Walk& walk) const noexcept {
    if (depth >= exchange_rig_types::MaxDepth || (type.isArray && walk.isInArray)) {
        return Result<bool>::Success(false);
    }

    if (type.isArray) {
        walk.isInArray = true;
        walk.arrayBytes = path.ByteCount();
    }

    auto added = Result<bool>::Success(false);
    ExchangeRigLeaf leaf = ExchangeRigLeaf::Float;
    JsonValue enumValues;
    if (FindLeaf(type, leaf, enumValues)) {
        added = AddLeaf(leaf, enumValues, path, walk);
    } else if (const JsonValue* const known = types_.Find(type.object)) {
        added = AddFields(Member(*known, "fields"), path, depth + 1, walk);
    }

    if (type.isArray) {
        walk.isInArray = false;
        walk.arrayBytes = 0;
    }

    return added;
}

Result<bool> ExchangeRigTypes::AddLeaf(ExchangeRigLeaf leaf, JsonValue enumValues, StringView path,
                                       Walk& walk) noexcept {
    const bool isList = IsExchangeRigList(leaf);
    if ((isList && walk.isInArray) || walk.out.Size() - walk.first >= MaxCells) {
        return Result<bool>::Success(false);
    }

    ExchangeRigCell cell(walk.out.GetAllocator());
    if (auto assigned = cell.path.TryAssign(path); !assigned) {
        return Result<bool>::Failure(assigned.Error());
    }

    cell.leaf = leaf;
    cell.isArray = isList || walk.isInArray;
    cell.arrayBytes = isList ? path.ByteCount() : walk.arrayBytes;
    cell.enumValues = enumValues;
    if (auto pushed = walk.out.TryPushBack(Move(cell)); !pushed) {
        return Result<bool>::Failure(pushed.Error());
    }

    return Result<bool>::Success(true);
}

Result<bool> ExchangeRigTypes::AddFields(JsonValue fields, StringView path, uint32 depth,
                                         Walk& walk) const noexcept {
    for (usize index = 0; index < fields.Size(); ++index) {
        StringView name;
        ExchangeRigTypeRef type;
        if (walk.budget == 0 || !ReadString(Member(fields.At(index), "name"), name) ||
            !ExchangeRigTypeRef::Read(fields.At(index), type)) {
            return Result<bool>::Success(false);
        }

        --walk.budget;
        StringBuilder<128> place(walk.out.GetAllocator());
        const auto placed =
            path.IsEmpty() ? place.TryAppend(name) : place.TryAppendFormat("{}.{}", path, name);
        if (!placed) {
            return Result<bool>::Failure(placed.Error());
        }

        auto added = AddType(type, place.View(), depth, walk);
        if (!added || !added.Value()) {
            return added;
        }
    }

    // 칸이 없는 구조는 나를 값이 없다.
    return Result<bool>::Success(fields.Size() != 0);
}

} // namespace rocks::exchange_detail
