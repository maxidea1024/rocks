#include <Base/PlacementNew.h>
#include <Object/ExternalFieldOps.h>
#include <Object/FieldValueParse.h>
#include <Object/FieldValueWire.h>
#include <Object/PathCursor.h>
#include <Object/StructFieldCodec.h>

// 형식 지움 배열 상자(Docs/Design/ExternalFieldStorage.ko.md XF-D18 — XF8)다: C++ 형식 없이 런타임
// TypeId로만 아는 원소(엔진 enum·엔진 struct)의 Array 값을 객체 밖 필드로 주고받는다. codec과
// 경로는 생성 Array<E>(ArrayFieldCodec·PathContainer)와 같은 wire·규칙을 따른다 — 원소와 무관한
// 부분(writer· reader·enum 판정 집합·원소 수 누계·2단계 몫)은 같은 공용 함수를 쓴다.
namespace rocks::detail {

namespace {

constexpr char ErasedArrayKey = 0;

// enum 원소 하나의 저장 크기다(enumerator 값 int64).
constexpr usize EnumElementBytes = sizeof(int64);

} // namespace

// ---- ErasedArray ----

usize ErasedArray::Stride() const noexcept {
    if (!isStruct_) {
        return EnumElementBytes;
    }

    const usize alignment = inner_->alignment;
    return (inner_->size + alignment - 1) / alignment * alignment;
}

void ErasedArray::SetEnumElements(TypeId enumeration) noexcept {
    if (isStruct_ || enumeration_ != enumeration) {
        Release();
        isStruct_ = false;
        inner_ = nullptr;
        enumeration_ = enumeration;
    }
}

void ErasedArray::SetStructElements(const RuntimeValueOps& inner) noexcept {
    if (!isStruct_ || inner_ != &inner) {
        Release();
        isStruct_ = true;
        enumeration_ = TypeId{};
        inner_ = &inner;
    }
}

void* ErasedArray::StructAt(usize index) const noexcept {
    return data_ + index * Stride();
}

int64 ErasedArray::EnumAt(usize index) const noexcept {
    int64 value = 0;
    platform::MemoryCopy(&value, data_ + index * EnumElementBytes, sizeof(value));
    return value;
}

void ErasedArray::SetEnumAt(usize index, int64 value) noexcept {
    platform::MemoryCopy(data_ + index * EnumElementBytes, &value, sizeof(value));
}

int64* ErasedArray::EnumCellAt(usize index) const noexcept {
    // 저장소는 alignof(int64)로 할당한다(Reserve).
    return reinterpret_cast<int64*>(data_ + index * EnumElementBytes);
}

Result<void> ErasedArray::Reserve(usize capacity) noexcept {
    if (!HasElementType()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (capacity <= capacity_) {
        return Result<void>::Success();
    }

    const usize stride = Stride();
    if (capacity > MaxSize / stride) {
        return Result<void>::Failure(ErrorCode::Overflow);
    }

    const usize alignment = isStruct_ ? inner_->alignment : alignof(int64);
    auto memory = allocator_->Allocate(capacity * stride, alignment);
    if (!memory) {
        return Result<void>::Failure(memory.Error());
    }

    auto* data = static_cast<uint8*>(memory.Value());
    if (isStruct_) {
        // 새 자리를 모두 기본 값으로 만든 뒤(실패하면 만든 것을 소멸하고 새 저장소를 돌려준다 — 옛
        // 원소 그대로) 교환으로 옮기고 옛 원소(이제 기본 값)를 소멸한다.
        for (usize index = 0; index < count_; ++index) {
            if (auto made = ConstructValue(*inner_, data + index * stride, *allocator_); !made) {
                for (usize undo = 0; undo < index; ++undo) {
                    inner_->destroy(data + undo * stride);
                }

                static_cast<void>(allocator_->Deallocate(data));
                return made;
            }
        }

        for (usize index = 0; index < count_; ++index) {
            void* target = data + index * stride;
            inner_->swap(target, StructAt(index));
            inner_->destroy(StructAt(index));
        }
    } else if (count_ != 0) {
        platform::MemoryCopy(data, data_, count_ * stride);
    }

    if (data_ != nullptr) {
        static_cast<void>(allocator_->Deallocate(data_));
    }

    data_ = data;
    capacity_ = capacity;
    return Result<void>::Success();
}

Result<void> ErasedArray::AppendDefault() noexcept {
    if (count_ == capacity_) {
        if (auto grown = Reserve(ArrayGrowthCapacity(capacity_, count_ + 1, Stride())); !grown) {
            return grown;
        }
    }

    if (isStruct_) {
        if (auto made = ConstructValue(*inner_, StructAt(count_), *allocator_); !made) {
            return made;
        }
    } else {
        SetEnumAt(count_, 0);
    }

    ++count_;
    return Result<void>::Success();
}

Result<void> ErasedArray::InsertDefaultWithinCapacity(usize index) noexcept {
    if (index > count_ || count_ == capacity_ || !HasElementType()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (isStruct_) {
        if (auto made = ConstructValue(*inner_, StructAt(count_), *allocator_); !made) {
            return made;
        }

        for (usize at = count_; at > index; --at) {
            inner_->swap(StructAt(at), StructAt(at - 1));
        }
    } else {
        for (usize at = count_; at > index; --at) {
            SetEnumAt(at, EnumAt(at - 1));
        }

        SetEnumAt(index, 0);
    }

    ++count_;
    return Result<void>::Success();
}

void ErasedArray::RemoveAt(usize index) noexcept {
    if (isStruct_) {
        for (usize at = index; at + 1 < count_; ++at) {
            inner_->swap(StructAt(at), StructAt(at + 1));
        }

        inner_->destroy(StructAt(count_ - 1));
    } else {
        for (usize at = index; at + 1 < count_; ++at) {
            SetEnumAt(at, EnumAt(at + 1));
        }
    }

    --count_;
}

void ErasedArray::Release() noexcept {
    if (isStruct_) {
        for (usize index = 0; index < count_; ++index) {
            inner_->destroy(StructAt(index));
        }
    }

    if (data_ != nullptr) {
        static_cast<void>(allocator_->Deallocate(data_));
    }

    data_ = nullptr;
    count_ = 0;
    capacity_ = 0;
}

void ErasedArray::Swap(ErasedArray& other) noexcept {
    ErasedArray* first = this;
    ErasedArray* second = &other;
    const bool isStruct = first->isStruct_;
    const TypeId enumeration = first->enumeration_;
    const RuntimeValueOps* inner = first->inner_;
    uint8* data = first->data_;
    const usize count = first->count_;
    const usize capacity = first->capacity_;
    Allocator* allocator = first->allocator_;
    first->isStruct_ = second->isStruct_;
    first->enumeration_ = second->enumeration_;
    first->inner_ = second->inner_;
    first->data_ = second->data_;
    first->count_ = second->count_;
    first->capacity_ = second->capacity_;
    first->allocator_ = second->allocator_;
    second->isStruct_ = isStruct;
    second->enumeration_ = enumeration;
    second->inner_ = inner;
    second->data_ = data;
    second->count_ = count;
    second->capacity_ = capacity;
    second->allocator_ = allocator;
}

namespace {

// ---- 상자 값 연산 ----

void ConstructArray(void* storage, Allocator& allocator) noexcept {
    ::new (storage) ErasedArray(allocator);
}

void DestroyArray(void* value) noexcept {
    static_cast<ErasedArray*>(value)->~ErasedArray();
}

// 원소 형식을 옮긴다(원소 없이).
void CopyElementType(ErasedArray& to, const ErasedArray& from) noexcept {
    if (from.IsStruct() && from.Inner() != nullptr) {
        to.SetStructElements(*from.Inner());
    } else if (!from.IsStruct()) {
        to.SetEnumElements(from.EnumType());
    }
}

// 대상 상자의 allocator로 새 배열에 깊은 복사한 뒤 교환한다(강한 보장).
Result<void> CopyArray(void* destination, const void* source, Allocator&) noexcept {
    ErasedArray& to = *static_cast<ErasedArray*>(destination);
    const ErasedArray& from = *static_cast<const ErasedArray*>(source);
    ErasedArray staged(to.GetAllocator());
    CopyElementType(staged, from);
    if (from.Size() != 0) {
        if (auto reserved = staged.Reserve(from.Size()); !reserved) {
            return reserved;
        }

        for (usize index = 0; index < from.Size(); ++index) {
            if (auto appended = staged.AppendDefault(); !appended) {
                return appended;
            }

            if (from.IsStruct()) {
                if (auto copied = from.Inner()->copy(staged.StructAt(index), from.StructAt(index),
                                                     staged.GetAllocator());
                    !copied) {
                    return copied;
                }
            } else {
                staged.SetEnumAt(index, from.EnumAt(index));
            }
        }
    }

    to.Swap(staged);
    return Result<void>::Success();
}

void SwapArray(void* first, void* second) noexcept {
    static_cast<ErasedArray*>(first)->Swap(*static_cast<ErasedArray*>(second));
}

Result<void> ValidateArray(const void* value) noexcept {
    const ErasedArray& array = *static_cast<const ErasedArray*>(value);
    if (!array.IsStruct() || array.Inner() == nullptr || !array.Inner()->validateTree) {
        return Result<void>::Success();
    }

    for (usize index = 0; index < array.Size(); ++index) {
        if (auto valid = array.Inner()->validateTree(array.StructAt(index)); !valid) {
            return valid;
        }
    }

    return Result<void>::Success();
}

const RuntimeValueOps ArrayOps = {sizeof(ErasedArray), alignof(ErasedArray), &ErasedArrayKey,
                                  &ConstructArray,     &DestroyArray,        &CopyArray,
                                  &SwapArray,          &ValidateArray};

// ---- codec(생성 EncodeArrayField·DecodeArrayField와 같은 wire·규칙) ----

Result<uint32> EncodeArray(const RuntimeExternalFieldOps& self, const void* box, ArchiveWriter& out,
                           FieldEncodeContext& context) noexcept {
    const ErasedArray& array = *static_cast<const ErasedArray*>(box);
    const FieldSchema& field = context.Field();
    const bool structure = field.element.kind == ValueKind::Struct;
    if (structure != (self.inner != nullptr) || array.IsStruct() != structure) {
        return Result<uint32>::Failure(ErrorCode::TypeMismatch);
    }

    if (structure) {
        const FieldCodecFrame* frame = context.Current();
        if (!frame || frame->structure.IsEmpty() ||
            frame->structure.StructOps().nativeType != self.inner->nativeType) {
            return Result<uint32>::Failure(ErrorCode::TypeMismatch);
        }
    }

    // 필드별 상한은 저장(과 경로 쓰기)에서만 건다.
    const usize count = array.Size();
    if (count > field.maxElements && !context.IsRequiredCheck()) {
        if (auto reported =
                context.Report(FieldDiagnosticKind::ArrayTooLong, static_cast<int64>(count));
            !reported) {
            return Result<uint32>::Failure(reported.Error());
        }

        return Result<uint32>::Failure(ErrorCode::CapacityExceeded);
    }

    if (auto counted = context.AddElements(count); !counted) {
        return Result<uint32>::Failure(counted.Error());
    }

    const usize maxBytes = context.NestedRecordLimits().archive.maxTotalBytes;
    if (structure) {
        const StructView view = context.Current()->structure;
        auto list = RecordListWriter::Begin(out, static_cast<uint32>(count),
                                            ArrayRecordListLimits(maxBytes));
        if (!list) {
            return Result<uint32>::Failure(list.Error());
        }

        ElementIndexScope element(context);
        for (usize index = 0; index < count; ++index) {
            element.Set(static_cast<uint32>(index));
            if (auto begun = list.Value().BeginItem(); !begun) {
                return Result<uint32>::Failure(begun.Error());
            }

            if (auto written = EncodeStructRecord(view, array.StructAt(index), out, context);
                !written) {
                return written;
            }

            if (auto ended = list.Value().EndItem(); !ended) {
                return Result<uint32>::Failure(ended.Error());
            }
        }

        if (auto ended = list.Value().End(); !ended) {
            return Result<uint32>::Failure(ended.Error());
        }

        return Result<uint32>::Success(static_cast<uint32>(WireType::RecordList));
    }

    auto elementWire = FieldWireType(field.element.kind, context.ReferenceWireType());
    if (!elementWire) {
        return elementWire;
    }

    auto writer =
        ValueArrayWriter::Begin(out, elementWire.Value(), static_cast<uint32>(count), maxBytes,
                                MaxArrayElements, ElementArrayShape(field.element.kind));
    if (!writer) {
        return Result<uint32>::Failure(writer.Error());
    }

    Result<EnumValueSet> set = Result<EnumValueSet>::Failure(ErrorCode::Unsupported);
    if (auto prepared = PrepareEnumElements(context, context.FieldEnum(), count, set); !prepared) {
        return Result<uint32>::Failure(prepared.Error());
    }

    const EnumValueSet* lookup = set ? &set.Value() : nullptr;
    FieldValue value(context.Scratch());
    ElementIndexScope element(context);
    for (usize index = 0; index < count; ++index) {
        element.Set(static_cast<uint32>(index));
        value.kind = ValueKind::Enum;
        value.type = field.element.type;
        value.signedInteger = array.EnumAt(index);
        if (auto written = WriteValueWire(out, context, field.element, context.FieldEnum(), value,
                                          StringView(), nullptr, lookup);
            !written) {
            return Result<uint32>::Failure(written.Error());
        }
    }

    if (auto ended = writer.Value().End(); !ended) {
        return Result<uint32>::Failure(ended.Error());
    }

    return Result<uint32>::Success(static_cast<uint32>(WireType::ValueArray));
}

// enum 원소 배열 decode다(생성 DecodeValueArray의 enum 가지와 같다).
Result<void> DecodeEnumArray(ErasedArray* target, const FieldView& field,
                             FieldDecodeContext& context) noexcept {
    const FieldSchema& schema = context.Field();
    const ValueType& type = schema.element;
    auto elementWire = FieldWireType(type.kind, context.ReferenceWireType());
    if (!elementWire) {
        return Result<void>::Failure(elementWire.Error());
    }

    auto opened = context.OpenValueArray(field, elementWire.Value(), MaxArrayElements,
                                         ElementArrayShape(type.kind));
    if (!opened) {
        return Result<void>::Failure(opened.Error());
    }

    ValueArrayReader& reader = opened.Value();
    const usize count = reader.Count();
    if (auto counted = context.AddElements(count); !counted) {
        return counted;
    }

    Result<EnumValueSet> set = Result<EnumValueSet>::Failure(ErrorCode::Unsupported);
    if (auto prepared = PrepareEnumElements(context, context.FieldEnum(), count, set); !prepared) {
        return prepared;
    }

    if (target) {
        target->SetEnumElements(type.type);
        target->Release();
        if (auto reserved = target->Reserve(count); !reserved) {
            return reserved;
        }
    }

    const EnumValueSet* lookup = set ? &set.Value() : nullptr;
    ElementIndexScope element(context);
    for (usize index = 0; index < count; ++index) {
        element.Set(static_cast<uint32>(index));
        ParsedValue parsed;
        if (auto read = ReadValueWire(reader.Elements(), context, type, context.FieldEnum(), lookup,
                                      nullptr, parsed);
            !read) {
            return read;
        }

        if (auto resolved = ResolveUndeclaredEnum(context, *context.FieldEnum(), lookup, parsed);
            !resolved) {
            return resolved;
        }

        if (auto reported = ReportParsedValue(context, type, parsed); !reported) {
            return reported;
        }

        if (target) {
            if (auto appended = target->AppendDefault(); !appended) {
                return appended;
            }

            target->SetEnumAt(index, parsed.signedInteger);
        }
    }

    if (auto finished = reader.Finish(); !finished) {
        return finished;
    }

    return ReserveArrayApply(context, count, EnumElementBytes, 0);
}

// struct 원소 배열 decode다(생성 DecodeStructArray의 Array<S> 가지와 같다).
Result<void> DecodeStructElements(const RuntimeValueOps& inner, ConstructionContext* construction,
                                  ObjectHandle owner, ErasedArray* target, const FieldView& field,
                                  FieldDecodeContext& context) noexcept {
    const StructView view = context.Current()->structure;
    auto opened = context.OpenRecordList(field, view.Schema().id);
    if (!opened) {
        return Result<void>::Failure(opened.Error());
    }

    RecordListReader& list = opened.Value();
    const usize count = list.ItemCount();
    if (auto counted = context.AddElements(count); !counted) {
        return counted;
    }

    if (target) {
        target->SetStructElements(inner);
        target->Release();
        if (auto reserved = target->Reserve(count); !reserved) {
            return reserved;
        }
    }

    ElementIndexScope element(context);
    for (usize index = 0; index < count; ++index) {
        element.Set(static_cast<uint32>(index));
        void* value = nullptr;
        if (target) {
            if (auto appended = target->AppendDefault(); !appended) {
                return appended;
            }

            value = target->StructAt(index);
        }

        StructRecordSource source;
        source.list = &list;
        source.index = index;
        if (auto decoded = DecodeStructValue(view, construction, owner, value, source, context);
            !decoded) {
            return decoded;
        }
    }

    return ReserveArrayApply(context, count, inner.size, 0);
}

Result<void> DecodeArray(const RuntimeExternalFieldOps& self, ConstructionContext* construction,
                         ObjectHandle owner, void* box, const FieldView& field,
                         FieldDecodeContext& context) noexcept {
    const FieldSchema& schema = context.Field();
    auto wire = FieldWireType(schema, context.ReferenceWireType());
    if (!wire) {
        return Result<void>::Failure(wire.Error());
    }

    if (field.wireType != wire.Value()) {
        return Result<void>::Failure(ErrorCode::TypeMismatch);
    }

    ErasedArray* target = static_cast<ErasedArray*>(box);
    if (schema.element.kind == ValueKind::Struct) {
        const FieldCodecFrame* frame = context.Current();
        if (self.inner == nullptr || !frame || frame->structure.IsEmpty() ||
            frame->structure.StructOps().nativeType != self.inner->nativeType) {
            return Result<void>::Failure(ErrorCode::TypeMismatch);
        }

        return DecodeStructElements(*self.inner, construction, owner, target, field, context);
    }

    if (schema.element.kind != ValueKind::Enum || self.inner != nullptr) {
        return Result<void>::Failure(ErrorCode::TypeMismatch);
    }

    return DecodeEnumArray(target, field, context);
}

// ---- 경로(생성 PathContainer·InsertArrayElement·RemoveArrayElement와 같은 규칙) ----

// 고정 아래 준비한 새 원소를 index 자리에 넣어 게시한다(삽입·복제 공용 — 생성 PlaceArrayElement와
// 같은 규칙). enum 원소는 value를 쓰고, struct 원소는 기본 값 자리를 filled(미리 만든 값 — null이면
// 기본 값 그대로)와 무할당으로 맞바꾼다(맞바꾼 기본 값은 호출자가 게시 뒤 소멸한다).
Result<void> PlaceElement(PathCursor& cursor, ErasedArray& array, usize index, int64 value,
                          void* filled) noexcept {
    const usize size = array.Size();
    // 용량 안 삽입은 owner 확인 뒤 빈 칸에 기본 값을 만든다 — 그 생성이 실패할 수 없을 때만 쓴다
    // (constructWith가 있는 런타임 struct는 할당·실패할 수 있으므로 새 버퍼 경로로 게시 전에
    // 만든다).
    const bool infallible = !array.IsStruct() || array.Inner()->constructWith == nullptr;
    if (size < array.Capacity() && infallible) {
        if (auto alive = cursor.CheckOwner(); !alive) {
            return alive;
        }

        if (!array.InsertDefaultWithinCapacity(index)) {
            platform::Fatal("path erased array insertion within capacity failed");
        }

        if (!array.IsStruct()) {
            array.SetEnumAt(index, value);
        } else if (filled != nullptr) {
            array.Inner()->swap(array.StructAt(index), filled);
        }

        cursor.ReleasePin();
        return Result<void>::Success();
    }

    // 용량이 모자라면 같은 allocator의 새 배열에 성장 규칙대로 예약하고 원소를 옮긴 뒤 게시한다
    // (옛 버퍼는 고정을 푼 뒤 반환한다).
    ErasedArray grown(array.GetAllocator());
    if (array.IsStruct()) {
        grown.SetStructElements(*array.Inner());
    } else {
        grown.SetEnumElements(array.EnumType());
    }

    const usize stride = array.IsStruct() ? array.Inner()->size : EnumElementBytes;
    const usize capacity = size < array.Capacity()
                               ? array.Capacity()
                               : ArrayGrowthCapacity(array.Capacity(), size + 1, stride);
    if (auto reserved = grown.Reserve(capacity); !reserved) {
        return cursor.Fail(reserved.Error());
    }

    // 새 버퍼의 기본 값은 게시 전에 모두 만든다(실패하면 새 버퍼만 버리고 배열은 그대로다).
    for (usize position = 0; position <= size; ++position) {
        if (auto appended = grown.AppendDefault(); !appended) {
            return cursor.Fail(appended.Error());
        }
    }

    if (auto alive = cursor.CheckOwner(); !alive) {
        return alive;
    }

    for (usize position = 0; position <= size; ++position) {
        if (position == index) {
            if (!array.IsStruct()) {
                grown.SetEnumAt(position, value);
            } else if (filled != nullptr) {
                array.Inner()->swap(grown.StructAt(position), filled);
            }

            continue;
        }

        const usize from = position < index ? position : position - 1;
        if (array.IsStruct()) {
            array.Inner()->swap(grown.StructAt(position), array.StructAt(from));
        } else {
            grown.SetEnumAt(position, array.EnumAt(from));
        }
    }

    array.Swap(grown);
    cursor.ReleasePin();
    return Result<void>::Success();
}

Result<void> InsertElement(PathCursor& cursor, ErasedArray& array) noexcept {
    const usize index = cursor.Frame().index;
    const usize size = array.Size();
    if (auto valid = cursor.CheckIndex(size); !valid) {
        return valid;
    }

    if (auto fits = cursor.CheckLength(size + 1); !fits) {
        return fits;
    }

    int64 value = 0;
    if (!array.IsStruct()) {
        const FieldValue& input = *cursor.Input();
        if (input.kind != ValueKind::Enum || input.type != array.EnumType()) {
            return cursor.FailValue(ErrorCode::TypeMismatch);
        }

        value = input.signedInteger;
    } else if (auto fits =
                   cursor.CheckDataDepth(ErasedDefaultDataDepth(*array.Inner(), MaxStructDepth));
               !fits) {
        // 런타임 struct 원소의 기본 값 깊이(XF-D31)다.
        return fits;
    }

    if (auto pinned = cursor.Pin(); !pinned) {
        return pinned;
    }

    return PlaceElement(cursor, array, index, value, nullptr);
}

// 런타임 struct 원소 사본 하나의 임시 저장소다(배열의 allocator — 소멸 때 값을 소멸하고 저장소를
// 반환한다). 복제가 고정 아래 원본을 여기에 복사한 뒤 새 자리와 맞바꾼다.
class ErasedArrayElementCopy {
public:
    explicit ErasedArrayElementCopy(Allocator& allocator) noexcept : allocator_(allocator) {
    }

    ~ErasedArrayElementCopy() {
        if (constructed_) {
            ops_->destroy(storage_);
        }

        if (storage_ != nullptr) {
            static_cast<void>(allocator_.Deallocate(storage_));
        }
    }

    ErasedArrayElementCopy(const ErasedArrayElementCopy&) = delete;
    ErasedArrayElementCopy& operator=(const ErasedArrayElementCopy&) = delete;

    // ops 형식의 기본 값을 만든 뒤 source를 깊게 복사한다.
    Result<void> CopyFrom(const RuntimeValueOps& ops, const void* source) noexcept {
        auto memory = allocator_.Allocate(ops.size, ops.alignment);
        if (!memory) {
            return Result<void>::Failure(memory.Error());
        }

        storage_ = memory.Value();
        ops_ = &ops;
        if (auto made = ConstructValue(ops, storage_, allocator_); !made) {
            return made;
        }

        constructed_ = true;
        return ops.copy(storage_, source, allocator_);
    }

    void* Value() noexcept {
        return storage_;
    }

private:
    Allocator& allocator_;
    const RuntimeValueOps* ops_ = nullptr;
    void* storage_ = nullptr;
    bool constructed_ = false;
};

// 원소 복제다(리플렉션 27절 — 생성 DuplicateArrayElement와 같은 규칙): enum 원소는 값을, struct
// 원소는 고정 아래 임시 저장소에 깊게 복사한 값을 바로 뒤 자리에 넣는다. 복사 함수가 없는 struct는
// Unsupported(NotCopyable)다.
Result<void> DuplicateElement(PathCursor& cursor, ErasedArray& array) noexcept {
    const usize index = cursor.Frame().index;
    const usize size = array.Size();
    if (auto valid = cursor.CheckIndex(size); !valid) {
        return valid;
    }

    if (auto fits = cursor.CheckLength(size + 1); !fits) {
        return fits;
    }

    if (array.IsStruct() && array.Inner()->copy == nullptr) {
        return cursor.Fail(ErrorCode::Unsupported, PropertyPathError::NotCopyable);
    }

    if (auto pinned = cursor.Pin(); !pinned) {
        return pinned;
    }

    if (!array.IsStruct()) {
        return PlaceElement(cursor, array, index + 1, array.EnumAt(index), nullptr);
    }

    ErasedArrayElementCopy copy(array.GetAllocator());
    if (auto copied = copy.CopyFrom(*array.Inner(), array.StructAt(index)); !copied) {
        return cursor.Fail(copied.Error());
    }

    return PlaceElement(cursor, array, index + 1, 0, copy.Value());
}

Result<void> RemoveElement(PathCursor& cursor, ErasedArray& array) noexcept {
    const usize index = cursor.Frame().index;
    if (auto valid = cursor.CheckIndex(array.Size()); !valid) {
        return valid;
    }

    FieldValue* removed = cursor.Output();
    FieldValue captured(removed ? removed->GetAllocator() : array.GetAllocator());
    if (!array.IsStruct() && removed) {
        captured.kind = ValueKind::Enum;
        captured.type = array.EnumType();
        captured.signedInteger = array.EnumAt(index);
    }

    // struct 원소는 옛 값을 지역 자리로 옮겨 붙잡은 뒤 배열에서 빼고(배열이 일관된 상태에서) 게시
    // 뒤 소멸한다(생성 RemoveArrayElement의 `E element(Move(array[index]))`와 같은 순서).
    void* held = nullptr;
    const RuntimeValueOps* inner = array.Inner();
    if (array.IsStruct()) {
        auto memory = array.GetAllocator().Allocate(inner->size, inner->alignment);
        if (!memory) {
            return cursor.Fail(memory.Error());
        }

        held = memory.Value();
        if (auto made = ConstructValue(*inner, held, array.GetAllocator()); !made) {
            static_cast<void>(array.GetAllocator().Deallocate(held));
            return cursor.Fail(made.Error());
        }

        inner->swap(held, array.StructAt(index));
    }

    array.RemoveAt(index);
    cursor.ReleasePin();
    if (held != nullptr) {
        inner->destroy(held);
        static_cast<void>(array.GetAllocator().Deallocate(held));
    }

    if (!array.IsStruct() && removed) {
        cursor.PublishOutput(captured);
    }

    return Result<void>::Success();
}

} // namespace

const RuntimeValueOps& ErasedArrayValueOps() noexcept {
    return ArrayOps;
}

const void* ErasedArrayNativeType() noexcept {
    return &ErasedArrayKey;
}

RuntimeExternalFieldOps MakeErasedArrayExternalFieldOps(const RuntimeParameterOps& slot,
                                                        const RuntimeValueOps* inner) noexcept {
    RuntimeExternalFieldOps ops;
    ops.slot = &slot;
    ops.inner = inner;
    ops.enter = &PathEnterErasedArray;
    ops.encodeValue = &EncodeArray;
    ops.decodeValue = &DecodeArray;
    return ops;
}

// 불변식: 상자의 원소 형식은 host load·decode 2단계가 채웠다(진입은 상자 자신의 원소 형식을 대상
// 기준으로 삼는다 — XF5·XF6과 같다).
Result<void> PathEnterErasedArray(PathCursor& cursor, void* value) noexcept {
    ErasedArray& array = *static_cast<ErasedArray*>(value);
    const ValueKind kind = array.IsStruct() ? ValueKind::Struct : ValueKind::Enum;
    if (auto checked = cursor.CheckTarget(kind, ValueKind::Array); !checked) {
        return checked;
    }

    if (array.IsStruct()) {
        if (array.Inner() == nullptr) {
            return cursor.Fail(ErrorCode::InvalidArgument);
        }

        if (auto checked = cursor.CheckStruct(array.Inner()->nativeType); !checked) {
            return checked;
        }
    } else if (auto checked = cursor.CheckEnum(array.EnumType()); !checked) {
        return checked;
    }

    const PathFrame& frame = cursor.Frame();
    const PathOperation operation = cursor.Operation();
    if (frame.selector == PathSelector::None) {
        if ((operation == PathOperation::Detach || operation == PathOperation::Attach) &&
            cursor.IsLast()) {
            const RuntimeValueOps* ops = cursor.RootBoxValueOps();
            if (ops == nullptr || ops->nativeType != &ErasedArrayKey) {
                return cursor.Fail(ErrorCode::Unsupported, PropertyPathError::NoPathAccess);
            }

            return operation == PathOperation::Detach
                       ? cursor.DetachValue(*ops, value, &PathEnterErasedArray)
                       : cursor.AttachValue(*ops, value);
        }

        if (operation == PathOperation::Length) {
            cursor.SetLength(array.Size());
            return Result<void>::Success();
        }

        if (operation == PathOperation::Clear) {
            // 옛 원소·버퍼는 게시 뒤 소멸한다(원소 형식은 둔다).
            ErasedArray old(array.GetAllocator());
            array.Swap(old);
            if (old.IsStruct()) {
                array.SetStructElements(*old.Inner());
            } else {
                array.SetEnumElements(old.EnumType());
            }

            return Result<void>::Success();
        }

        return cursor.Fail(ErrorCode::Unsupported, PropertyPathError::AggregateValue);
    }

    if (!cursor.IsLast()) {
        if (!array.IsStruct()) {
            return cursor.Fail(ErrorCode::TypeMismatch, PropertyPathError::NotStruct);
        }

        if (auto valid = cursor.CheckIndex(array.Size()); !valid) {
            return valid;
        }

        return cursor.Descend(array.StructAt(frame.index));
    }

    switch (operation) {
    case PathOperation::Insert:
        return InsertElement(cursor, array);
    case PathOperation::Duplicate:
        return DuplicateElement(cursor, array);
    case PathOperation::Remove:
        return RemoveElement(cursor, array);
    case PathOperation::Read:
    case PathOperation::Write: {
        if (array.IsStruct()) {
            return cursor.Fail(ErrorCode::Unsupported, PropertyPathError::AggregateValue);
        }

        if (auto valid = cursor.CheckIndex(array.Size()); !valid) {
            return valid;
        }

        if (operation == PathOperation::Read) {
            FieldValue candidate(cursor.Output()->GetAllocator());
            candidate.kind = ValueKind::Enum;
            candidate.type = array.EnumType();
            candidate.signedInteger = array.EnumAt(frame.index);
            return cursor.PublishRead(candidate);
        }

        const FieldValue& input = *cursor.Input();
        if (input.kind != ValueKind::Enum || input.type != array.EnumType()) {
            return cursor.FailValue(ErrorCode::TypeMismatch);
        }

        FieldValue* previous = cursor.Output();
        FieldValue captured(previous ? previous->GetAllocator() : input.GetAllocator());
        if (previous) {
            captured.kind = ValueKind::Enum;
            captured.type = array.EnumType();
            captured.signedInteger = array.EnumAt(frame.index);
        }

        // 생성 thunk의 게시 순서다: owner 확인 → 대입 → 고정 풀기 → 옛 값 게시.
        if (auto alive = cursor.CheckOwner(); !alive) {
            return alive;
        }

        array.SetEnumAt(frame.index, input.signedInteger);
        cursor.ReleasePin();
        cursor.PublishOutput(captured);
        return Result<void>::Success();
    }
    default:
        return cursor.Fail(ErrorCode::InvalidArgument, PropertyPathError::IndexNotAllowed);
    }
}

} // namespace rocks::detail
