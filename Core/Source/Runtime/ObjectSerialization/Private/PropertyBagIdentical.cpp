#include <ObjectSerialization/PropertyBagIdentical.h>
#include <Core/Text/Name.h>
#include <ObjectSerialization/StructRecord.h>
#include <Platform/Memory.h>

// 매개변수 묶음 값 같음 구현이다(Docs/Design/ReflectionExtensions.ko.md 28.4절). 계약은
// ObjectSerialization/PropertyBagIdentical.h다.
namespace rocks {
namespace {

// 비교 하나의 문맥이다.
struct BagIdenticalContext {
    Allocator& scratch;
    ObjectRegistry& registry;
    const ObjectAccessContext& access;
    const PropertyBag& left;
    const PropertyBag& right;
};

// struct Record를 쓰는 동안의 진단을 오류로 바꾼다: 살아 있는 weak 대상(ExternalReference —
// Record는 null로 쓴다)은 비교할 수 없으므로 Unsupported, 그 밖의 진단은 진단이 필요한 저장 정책과
// 같이 InvalidArgument다.
struct BagIdenticalDiagnostics final : FieldCodecHooks {
    Result<void> Report(const FieldDiagnostic& diagnostic) noexcept override {
        return Result<void>::Failure(diagnostic.kind == FieldDiagnosticKind::ExternalReference
                                         ? ErrorCode::Unsupported
                                         : ErrorCode::InvalidArgument);
    }
};

bool BagIdenticalDesc(const PropertyBagPropertyDesc& left,
                      const PropertyBagPropertyDesc& right) noexcept {
    return left.id == right.id && left.valueType == right.valueType &&
           left.valueTypeId == right.valueTypeId && left.container == right.container &&
           left.keyType == right.keyType && left.keyTypeId == right.keyTypeId &&
           NameTextEquals(left.name.View(), right.name.View());
}

// 단일 값 둘(새 FieldValue에 읽은 값 — 쓰지 않은 칸은 기본 값)이 같은지다. 실수는 비트로 본다.
bool BagIdenticalValue(const FieldValue& left, const FieldValue& right) noexcept {
    return left.kind == right.kind && left.type == right.type && left.boolean == right.boolean &&
           left.signedInteger == right.signedInteger &&
           left.unsignedInteger == right.unsignedInteger &&
           platform::BitCast<uint32>(left.float32) == platform::BitCast<uint32>(right.float32) &&
           platform::BitCast<uint64>(left.float64) == platform::BitCast<uint64>(right.float64) &&
           left.guid == right.guid && left.reference == right.reference &&
           left.string.View() == right.string.View() && left.name == right.name &&
           left.present == right.present && left.text.IsIdentical(right.text);
}

// 같은 struct 형식의 값 둘을 Record byte로 비교한다.
Result<bool> BagIdenticalStruct(BagIdenticalContext& context, TypeId type, const void* left,
                                const void* right) noexcept {
    auto lease = context.registry.Types().AcquireValueType(type, TypeKind::Struct);
    if (!lease) {
        return Result<bool>::Failure(lease.Error());
    }

    BagIdenticalDiagnostics diagnostics;
    StructRecordOptions options;
    options.hooks = &diagnostics;
    auto leftRecord = SaveStructRecord(context.scratch, context.registry, context.access,
                                       lease.Value(), left, options);
    if (!leftRecord) {
        return Result<bool>::Failure(leftRecord.Error());
    }

    auto rightRecord = SaveStructRecord(context.scratch, context.registry, context.access,
                                        lease.Value(), right, options);
    if (!rightRecord) {
        return Result<bool>::Failure(rightRecord.Error());
    }

    const Span<const uint8> leftBytes = leftRecord.Value().View();
    const Span<const uint8> rightBytes = rightRecord.Value().View();
    return Result<bool>::Success(
        leftBytes.Size() == rightBytes.Size() &&
        platform::MemoryEquals(leftBytes.Data(), rightBytes.Data(), leftBytes.Size()));
}

// 단일 값 멤버다.
Result<bool> BagIdenticalSingle(BagIdenticalContext& context, const PropertyBagPropertyDesc& left,
                                const PropertyBagPropertyDesc& right) noexcept {
    if (left.valueType == PropertyBagPropertyType::Struct) {
        auto leftValue = context.left.GetStruct(left.name.View(), left.valueTypeId);
        if (!leftValue) {
            return Result<bool>::Failure(leftValue.Error());
        }

        auto rightValue = context.right.GetStruct(right.name.View(), right.valueTypeId);
        if (!rightValue) {
            return Result<bool>::Failure(rightValue.Error());
        }

        return BagIdenticalStruct(context, left.valueTypeId, leftValue.Value(), rightValue.Value());
    }

    FieldValue leftValue(context.scratch);
    if (auto read = context.left.GetValue(left.name.View(), leftValue); !read) {
        return Result<bool>::Failure(read.Error());
    }

    FieldValue rightValue(context.scratch);
    if (auto read = context.right.GetValue(right.name.View(), rightValue); !read) {
        return Result<bool>::Failure(read.Error());
    }

    return Result<bool>::Success(BagIdenticalValue(leftValue, rightValue));
}

// Array 멤버다(길이와 원소별).
Result<bool> BagIdenticalArray(BagIdenticalContext& context, const PropertyBagPropertyDesc& left,
                               const PropertyBagPropertyDesc& right) noexcept {
    auto leftArray = context.left.GetArray(left.name.View());
    if (!leftArray) {
        return Result<bool>::Failure(leftArray.Error());
    }

    auto rightArray = context.right.GetArray(right.name.View());
    if (!rightArray) {
        return Result<bool>::Failure(rightArray.Error());
    }

    const usize count = leftArray.Value().Num();
    if (count != rightArray.Value().Num()) {
        return Result<bool>::Success(false);
    }

    const bool structs = left.valueType == PropertyBagPropertyType::Struct;
    for (usize index = 0; index < count; ++index) {
        if (structs) {
            auto leftValue = leftArray.Value().GetStruct(index, left.valueTypeId);
            if (!leftValue) {
                return Result<bool>::Failure(leftValue.Error());
            }

            auto rightValue = rightArray.Value().GetStruct(index, left.valueTypeId);
            if (!rightValue) {
                return Result<bool>::Failure(rightValue.Error());
            }

            auto same = BagIdenticalStruct(context, left.valueTypeId, leftValue.Value(),
                                           rightValue.Value());
            if (!same || !same.Value()) {
                return same;
            }

            continue;
        }

        FieldValue leftValue(context.scratch);
        if (auto read = leftArray.Value().GetValue(index, leftValue); !read) {
            return Result<bool>::Failure(read.Error());
        }

        FieldValue rightValue(context.scratch);
        if (auto read = rightArray.Value().GetValue(index, rightValue); !read) {
            return Result<bool>::Failure(read.Error());
        }

        if (!BagIdenticalValue(leftValue, rightValue)) {
            return Result<bool>::Success(false);
        }
    }

    return Result<bool>::Success(true);
}

// Set 멤버다(수가 같고 왼쪽 원소가 모두 오른쪽에 있음 — 순서 무관).
Result<bool> BagIdenticalSet(BagIdenticalContext& context, const PropertyBagPropertyDesc& left,
                             const PropertyBagPropertyDesc& right) noexcept {
    auto leftSet = context.left.GetSet(left.name.View());
    if (!leftSet) {
        return Result<bool>::Failure(leftSet.Error());
    }

    auto rightSet = context.right.GetSet(right.name.View());
    if (!rightSet) {
        return Result<bool>::Failure(rightSet.Error());
    }

    if (leftSet.Value().Num() != rightSet.Value().Num()) {
        return Result<bool>::Success(false);
    }

    Array<FieldValue> values(context.scratch);
    if (auto read = leftSet.Value().GetValues(values); !read) {
        return Result<bool>::Failure(read.Error());
    }

    for (const FieldValue& value : values) {
        auto present = rightSet.Value().Contains(value);
        if (!present || !present.Value()) {
            return present;
        }
    }

    return Result<bool>::Success(true);
}

// Map 멤버다(수가 같고 왼쪽 키마다 오른쪽에 있고 값이 같음 — 순서 무관).
Result<bool> BagIdenticalMap(BagIdenticalContext& context, const PropertyBagPropertyDesc& left,
                             const PropertyBagPropertyDesc& right) noexcept {
    auto leftMap = context.left.GetMap(left.name.View());
    if (!leftMap) {
        return Result<bool>::Failure(leftMap.Error());
    }

    auto rightMap = context.right.GetMap(right.name.View());
    if (!rightMap) {
        return Result<bool>::Failure(rightMap.Error());
    }

    if (leftMap.Value().Num() != rightMap.Value().Num()) {
        return Result<bool>::Success(false);
    }

    Array<FieldValue> keys(context.scratch);
    if (auto read = leftMap.Value().GetKeys(keys); !read) {
        return Result<bool>::Failure(read.Error());
    }

    const bool structs = left.valueType == PropertyBagPropertyType::Struct;
    for (const FieldValue& key : keys) {
        auto present = rightMap.Value().Contains(key);
        if (!present || !present.Value()) {
            return present;
        }

        if (structs) {
            auto leftValue = leftMap.Value().FindStruct(key, left.valueTypeId);
            if (!leftValue) {
                return Result<bool>::Failure(leftValue.Error());
            }

            auto rightValue = rightMap.Value().FindStruct(key, left.valueTypeId);
            if (!rightValue) {
                return Result<bool>::Failure(rightValue.Error());
            }

            auto same = BagIdenticalStruct(context, left.valueTypeId, leftValue.Value(),
                                           rightValue.Value());
            if (!same || !same.Value()) {
                return same;
            }

            continue;
        }

        FieldValue leftValue(context.scratch);
        if (auto read = leftMap.Value().Find(key, leftValue); !read) {
            return Result<bool>::Failure(read.Error());
        }

        FieldValue rightValue(context.scratch);
        if (auto read = rightMap.Value().Find(key, rightValue); !read) {
            return Result<bool>::Failure(read.Error());
        }

        if (!BagIdenticalValue(leftValue, rightValue)) {
            return Result<bool>::Success(false);
        }
    }

    return Result<bool>::Success(true);
}

Result<bool> BagIdenticalMember(BagIdenticalContext& context, const PropertyBagPropertyDesc& left,
                                const PropertyBagPropertyDesc& right) noexcept {
    switch (left.container) {
    case PropertyBagContainerType::None:
        return BagIdenticalSingle(context, left, right);
    case PropertyBagContainerType::Array:
        return BagIdenticalArray(context, left, right);
    case PropertyBagContainerType::Set:
        return BagIdenticalSet(context, left, right);
    case PropertyBagContainerType::Map:
        return BagIdenticalMap(context, left, right);
    }

    // 배치가 받은 서술은 컨테이너 번호 범위 안이다(배치 검사 — 2.3절). 범위 밖은 깨진 묶음이다.
    return Result<bool>::Failure(ErrorCode::InvalidArgument);
}

} // namespace

Result<bool> PropertyBagIdentical(Allocator& scratch, ObjectRegistry& registry,
                                  const ObjectAccessContext& access, const PropertyBag& left,
                                  const PropertyBag& right) noexcept {
    if (left.IsEmpty() || right.IsEmpty()) {
        return Result<bool>::Success(left.IsEmpty() && right.IsEmpty());
    }

    const Span<const PropertyBagPropertyDesc> leftDescs = left.Descs();
    const Span<const PropertyBagPropertyDesc> rightDescs = right.Descs();
    if (leftDescs.Size() != rightDescs.Size()) {
        return Result<bool>::Success(false);
    }

    for (usize index = 0; index < leftDescs.Size(); ++index) {
        if (!BagIdenticalDesc(leftDescs[index], rightDescs[index])) {
            return Result<bool>::Success(false);
        }
    }

    BagIdenticalContext context{scratch, registry, access, left, right};
    for (usize index = 0; index < leftDescs.Size(); ++index) {
        auto same = BagIdenticalMember(context, leftDescs[index], rightDescs[index]);
        if (!same || !same.Value()) {
            return same;
        }
    }

    return Result<bool>::Success(true);
}

} // namespace rocks
