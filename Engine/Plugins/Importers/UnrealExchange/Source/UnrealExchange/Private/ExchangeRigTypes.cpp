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

Result<bool> ExchangeRigTypes::Flatten(JsonValue typed, Array<ExchangeRigCell>& out) noexcept {
    Walk walk{out, out.Size(), exchange_rig_types::MaxFieldReads, false, 0};
    auto added = AddType(typed, StringView(), 0, walk);
    if (!added || !added.Value()) {
        while (out.Size() > walk.first) {
            (void)out.TryPopBack();
        }
    }

    return added;
}

Result<bool> ExchangeRigTypes::AddType(JsonValue typed, StringView path, uint32 depth,
                                       Walk& walk) noexcept {
    StringView name;
    StringView object;
    bool isArray = false;
    if (!ReadString(Member(typed, "type"), name) || !ReadBool(Member(typed, "isArray"), isArray) ||
        depth >= exchange_rig_types::MaxDepth || (isArray && walk.isInArray)) {
        return Result<bool>::Success(false);
    }

    (void)ReadString(Member(typed, "typeObject"), object);
    if (isArray) {
        walk.isInArray = true;
        walk.arrayBytes = path.ByteCount();
    }

    auto added = Result<bool>::Success(false);
    if (object.IsEmpty()) {
        const auto* const plain =
            exchange_rig_types::FindLeaf(exchange_rig_types::PlainTypes, name);
        if (plain != nullptr) {
            added = AddLeaf(plain->leaf, JsonValue(), path, walk);
        }
    } else if (const auto* const known =
                   exchange_rig_types::FindLeaf(exchange_rig_types::KnownStructs, object)) {
        added = AddLeaf(known->leaf, JsonValue(), path, walk);
    } else if (const JsonValue* const type = types_.Find(object)) {
        const JsonValue fields = Member(*type, "fields");
        added = fields.IsValid()
                    ? AddFields(fields, path, depth + 1, walk)
                    : AddLeaf(ExchangeRigLeaf::Enum, Member(*type, "values"), path, walk);
    }

    if (isArray) {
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
                                         Walk& walk) noexcept {
    for (usize index = 0; index < fields.Size(); ++index) {
        StringView name;
        if (walk.budget == 0 || !ReadString(Member(fields.At(index), "name"), name)) {
            return Result<bool>::Success(false);
        }

        --walk.budget;
        StringBuilder<128> place(walk.out.GetAllocator());
        const auto placed =
            path.IsEmpty() ? place.TryAppend(name) : place.TryAppendFormat("{}.{}", path, name);
        if (!placed) {
            return Result<bool>::Failure(placed.Error());
        }

        auto added = AddType(fields.At(index), place.View(), depth, walk);
        if (!added || !added.Value()) {
            return added;
        }
    }

    // 칸이 없는 구조는 나를 값이 없다.
    return Result<bool>::Success(fields.Size() != 0);
}

} // namespace rocks::exchange_detail
