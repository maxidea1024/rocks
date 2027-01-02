#include "InlineObjectFields.h"

#include <Core/Text/StringBuilder.h>
#include <Meta/EditorMetadata.h>
#include <Object/ObjectRegistry.h>
#include <Object/PathKey.h>
#include <Object/PropertyPath.h>
#include <Object/RuntimeTypeOps.h>
#include <Object/TypeLease.h>
#include <Object/TypeRegistry.h>

namespace rocks::editor::detail {

namespace {

// 필드(배열이면 원소, Map이면 값)가 담는 struct의 타입이다. struct가 아니면 0이다.
TypeId HeldStruct(const FieldSchema& field) noexcept {
    if (field.value.kind == ValueKind::Struct) {
        return field.value.type;
    }

    const bool elements = field.value.kind == ValueKind::Array ||
                          field.value.kind == ValueKind::StaticArray ||
                          field.value.kind == ValueKind::Map;
    return elements && field.element.kind == ValueKind::Struct ? field.element.type : TypeId{};
}

// 한 최상위 필드 안을 돌며 안쪽 객체를 모은다.
class InlineObjectReader {
public:
    InlineObjectReader(ObjectRegistry& registry, const ObjectAccessContext& access,
                       ObjectHandle holder, Array<ObjectHandle>& out) noexcept
        : registry_(registry), access_(access), holder_(holder), out_(out),
          keys_(out.GetAllocator()) {
    }

    // field를 읽는다. steps_의 count_개는 field를 가진 struct까지의 경로다.
    Result<void> Read(const FieldSchema& field) noexcept {
        auto holds = HoldsInlineObjects(registry_.Types(), field);
        if (!holds) {
            return Result<void>::Failure(holds.Error());
        }

        if (!holds.Value()) {
            return Result<void>::Success();
        }

        if (count_ == MaxPropertyPathSteps) {
            return Result<void>::Failure(ErrorCode::CapacityExceeded);
        }

        PathStep& step = steps_[count_++];
        step = PathStep{.fieldId = field.id};
        auto read = ReadValues(field, step);
        --count_;
        return read;
    }

private:
    PropertyPath Path() const noexcept {
        return PropertyPath{Span<const PathStep>(steps_, count_), keys_.View()};
    }

    Result<void> ReadValues(const FieldSchema& field, PathStep& step) noexcept {
        switch (field.value.kind) {
        case ValueKind::Array:
            if (IsInlineObjectField(field)) {
                return ReadArray();
            }

            return ReadElements(field, step);
        case ValueKind::StaticArray:
            return ReadElements(field, step);
        case ValueKind::Map:
            return ReadMap(field, step);
        default:
            return ReadOne(field);
        }
    }

    // 지금 경로의 값 하나다. 참조면 더하고 struct면 멤버로 내려간다.
    Result<void> ReadOne(const FieldSchema& field) noexcept {
        if (IsInlineObjectField(field)) {
            FieldValue value(out_.GetAllocator());
            if (auto read = PathRead(registry_, access_, holder_, Path(), value); !read) {
                return read;
            }

            return value.reference.IsNull() ? Result<void>::Success()
                                            : out_.TryPushBack(value.reference);
        }

        auto lease = registry_.Types().AcquireValueType(HeldStruct(field), TypeKind::Struct);
        if (!lease) {
            return Result<void>::Failure(lease.Error());
        }

        for (const FieldSchema& member : lease.Value().Schema().fields) {
            if (auto read = Read(member); !read) {
                return read;
            }
        }

        return Result<void>::Success();
    }

    Result<void> ReadArray() noexcept {
        Array<ObjectHandle> items(out_.GetAllocator());
        if (auto read = PathReadReferences(registry_, access_, holder_, Path(), items); !read) {
            return read;
        }

        for (const ObjectHandle item : items) {
            if (!item.IsNull()) {
                if (auto added = out_.TryPushBack(item); !added) {
                    return added;
                }
            }
        }

        return Result<void>::Success();
    }

    Result<void> ReadElements(const FieldSchema& field, PathStep& step) noexcept {
        auto count = PathCount(registry_, access_, holder_, Path());
        if (!count) {
            return Result<void>::Failure(count.Error());
        }

        for (usize index = 0; index < count.Value(); ++index) {
            step.selector = PathSelector::Index;
            step.index = static_cast<uint32>(index);
            if (auto read = ReadOne(field); !read) {
                return read;
            }
        }

        return Result<void>::Success();
    }

    Result<void> ReadMap(const FieldSchema& field, PathStep& step) noexcept {
        Array<FieldValue> keys(out_.GetAllocator());
        if (auto read = PathReadKeys(registry_, access_, holder_, Path(), keys); !read) {
            return read;
        }

        Array<uint8> wire(out_.GetAllocator());
        for (const FieldValue& key : keys) {
            wire.Clear();
            if (auto made = AppendValuePathKey(registry_.Names(), out_.GetAllocator(), key, wire);
                !made) {
                return made;
            }

            if (auto added = keys_.TryPushBack(PathKey{.kind = key.kind, .wire = wire.View()});
                !added) {
                return added;
            }

            step.selector = PathSelector::Key;
            step.index = static_cast<uint32>(keys_.Size() - 1);
            auto read = ReadOne(field);
            (void)keys_.TryResize(keys_.Size() - 1);
            if (!read) {
                return read;
            }
        }

        return Result<void>::Success();
    }

    ObjectRegistry& registry_;
    const ObjectAccessContext& access_;
    ObjectHandle holder_;
    Array<ObjectHandle>& out_;
    PathStep steps_[MaxPropertyPathSteps] = {};
    usize count_ = 0;
    Array<PathKey> keys_;
};

} // namespace

bool IsInlineObjectField(const FieldSchema& field) noexcept {
    return field.editor != nullptr && HasFlag(field.editor->flags, FieldEditFlags::Instanced);
}

Result<bool> HoldsInlineObjects(TypeRegistry& types, const FieldSchema& field) noexcept {
    if (IsInlineObjectField(field)) {
        return Result<bool>::Success(true);
    }

    const TypeId held = HeldStruct(field);
    if (held == TypeId{}) {
        return Result<bool>::Success(false);
    }

    auto lease = types.AcquireValueType(held, TypeKind::Struct);
    if (!lease) {
        return Result<bool>::Failure(lease.Error());
    }

    // 강한 참조가 없는 struct가 거의 모두다.
    if (!lease.Value().Struct().ContainsStrongReference()) {
        return Result<bool>::Success(false);
    }

    for (const FieldSchema& member : lease.Value().Schema().fields) {
        if (auto holds = HoldsInlineObjects(types, member); !holds || holds.Value()) {
            return holds;
        }
    }

    return Result<bool>::Success(false);
}

Result<void> AppendInlineObjects(ObjectRegistry& registry, const ObjectAccessContext& access,
                                 ObjectHandle holder, const FieldSchema& field,
                                 Array<ObjectHandle>& out) noexcept {
    return InlineObjectReader(registry, access, holder, out).Read(field);
}

Result<void> MakeInlineObjectName(ObjectRegistry& registry, const ObjectAccessContext& access,
                                  ObjectHandle outer, TypeId type, String& out) noexcept {
    auto lease = registry.Types().Acquire(type);
    if (!lease) {
        return Result<void>::Failure(lease.Error());
    }

    const Span<const char> full = lease.Value().Schema().name;
    const StringView base = ShortTypeName(StringView(full.Data(), full.Size()));
    for (uint32 number = 0;; ++number) {
        auto made = TryFormat(out.GetAllocator(), "{}_{}", base, number);
        if (!made) {
            return Result<void>::Failure(made.Error());
        }

        out = Move(made.Value());

        auto taken = registry.IsNameTaken(access, outer, out.View());
        if (!taken) {
            return Result<void>::Failure(taken.Error());
        }

        if (!taken.Value()) {
            return Result<void>::Success();
        }
    }
}

} // namespace rocks::editor::detail
