#include <Object/ExternalFieldOps.h>
#include <Object/FieldValueParse.h>
#include <Object/FieldValueWire.h>
#include <Object/PathCursor.h>
#include <Object/StructFieldCodec.h>
#include <Serialization/MapWire.h>
#include <Serialization/SetWire.h>

// 형식 지움 Set·Map 상자(Docs/Design/ExternalFieldStorage.ko.md 19절 XF-D20 — XF9)다: C++ 형식 없이
// 런타임 형식으로만 아는 키·값의 OrderedSet·OrderedMap 값을 객체 밖 필드로 주고받는다. codec과
// 경로는 생성 OrderedMap<K, V>·OrderedSet<T>(MapFieldCodec·PathKeyedContainer)와 같은
// wire·규칙·게시 순서를 따른다 — 키·값 종류와 무관한 부분(wire writer·reader, enum 판정 집합, 값
// wire 쓰기·읽기, 2단계 몫)은 같은 공용 함수를 쓴다.
namespace rocks::detail {

namespace {

constexpr char ErasedMapKey = 0;

// weak 객체 handle을 칸 guid로 담는다(high = registry, low = slot << 32 | generation).
Guid HandleGuid(ObjectHandle handle) noexcept {
    return Guid{handle.registry, (uint64{handle.slot} << 32) | handle.generation};
}

ObjectHandle GuidHandle(const Guid& guid) noexcept {
    ObjectHandle handle;
    handle.registry = guid.high;
    handle.slot = static_cast<uint32>(guid.low >> 32);
    handle.generation = static_cast<uint32>(guid.low);
    return handle;
}

bool SignedKind(ValueKind kind) noexcept {
    return kind == ValueKind::Int8 || kind == ValueKind::Int16 || kind == ValueKind::Int32 ||
           kind == ValueKind::Int64 || kind == ValueKind::Enum;
}

bool UnsignedKind(ValueKind kind) noexcept {
    return kind == ValueKind::UInt8 || kind == ValueKind::UInt16 || kind == ValueKind::UInt32 ||
           kind == ValueKind::UInt64;
}

bool TextKind(ValueKind kind) noexcept {
    return kind == ValueKind::Utf8String || kind == ValueKind::SoftObjectReference;
}

// 칸의 guid가 값인 종류다(Soft 에셋·ClassRef 클래스 TypeId — XF-D34·Guid 값 — XF-D36).
bool GuidKind(ValueKind kind) noexcept {
    return kind == ValueKind::SoftObjectReference || kind == ValueKind::ClassReference ||
           kind == ValueKind::Guid;
}

// 칸에 둘 수 있는 키(Set 원소) 종류다(19절 범위, ClassRef는 XF10e — 클래스 TypeId를 guid에,
// Guid는 XF10f).
bool KeyKind(ValueKind kind) noexcept {
    return SignedKind(kind) || UnsignedKind(kind) || kind == ValueKind::Bool || TextKind(kind) ||
           kind == ValueKind::ClassReference || kind == ValueKind::Guid;
}

// 칸에 둘 수 있는 Map 값 종류다(19절 범위).
bool MapValueKind(ValueKind kind) noexcept {
    return KeyKind(kind) || kind == ValueKind::Float32 || kind == ValueKind::Float64 ||
           kind == ValueKind::WeakObjectReference || kind == ValueKind::Struct ||
           kind == ValueKind::Text;
}

// 단일 값 칸의 정규형 비트·guid를 view에 둔다(텍스트는 따로).
void ScalarBits(ValueKind kind, bool boolean, int64 signedValue, uint64 unsignedValue, float f32,
                double f64, uint64& bits) noexcept {
    if (kind == ValueKind::Bool) {
        bits = boolean ? 1 : 0;
    } else if (SignedKind(kind)) {
        bits = static_cast<uint64>(signedValue);
    } else if (UnsignedKind(kind)) {
        bits = unsignedValue;
    } else if (kind == ValueKind::Float32) {
        bits = platform::BitCast<uint32>(f32);
    } else if (kind == ValueKind::Float64) {
        bits = platform::BitCast<uint64>(f64);
    } else {
        bits = 0;
    }
}

// 경로 key 단계 키 값(실행기가 해석·검증한 정규형)의 조회 view다.
ErasedSlotView KeyView(ValueKind kind, const PathKeyValue& key) noexcept {
    ErasedSlotView view;
    ScalarBits(kind, key.boolean, key.signedInteger, key.unsignedInteger, 0, 0, view.bits);
    if (GuidKind(kind)) {
        view.guid = key.guid;
    }

    if (TextKind(kind)) {
        view.text = key.text;
    }

    return view;
}

// 해석한 wire 값의 조회 view다(입력 byte를 빌린다).
ErasedSlotView ParsedView(ValueKind kind, const ParsedValue& parsed) noexcept {
    ErasedSlotView view;
    ScalarBits(kind, parsed.boolean, parsed.signedInteger, parsed.unsignedInteger, parsed.float32,
               parsed.float64, view.bits);
    if (GuidKind(kind)) {
        view.guid = parsed.guid;
    } else if (kind == ValueKind::WeakObjectReference) {
        view.guid = HandleGuid(parsed.reference.handle);
    }

    if (TextKind(kind)) {
        view.text = parsed.text;
    }

    return view;
}

// view를 칸에 복사한다(텍스트는 칸 allocator로 — OutOfMemory).
Result<void> AssignView(const ErasedSlotView& view, ErasedSlot& slot) noexcept {
    slot.bits = view.bits;
    slot.guid = view.guid;
    return slot.text.TryAssign(view.text);
}

// 입력 FieldValue(경로 쓰기 — 종류·내용은 실행기가 봤다)의 칸 값이다.
Result<void> AssignInput(ValueKind kind, const FieldValue& value, ErasedSlot& slot) noexcept {
    ErasedSlotView view;
    ScalarBits(kind, value.boolean, value.signedInteger, value.unsignedInteger, value.float32,
               value.float64, view.bits);
    // ClassRef 칸은 클래스 TypeId다(런타임 struct 멤버 — ScriptRuntime 23장 27.7절 g4a-D3). Guid
    // 칸은 값 그대로다(XF-D36).
    if (GuidKind(kind)) {
        view.guid = value.guid;
    } else if (kind == ValueKind::WeakObjectReference) {
        view.guid = HandleGuid(value.reference);
    }

    if (TextKind(kind)) {
        view.text = value.string.View();
    }

    // Text는 노드를 공유한다(할당 없음 — XF9b).
    if (kind == ValueKind::Text) {
        slot.localized = value.text.Clone();
    }

    return AssignView(view, slot);
}

// 칸을 type의 FieldValue 칸으로 옮긴다(텍스트는 text view로 — 할당 없음, encode가 쓴다).
void SlotValue(const ValueType& type, const ErasedSlot& slot, FieldValue& out,
               StringView& text) noexcept {
    out.kind = type.kind;
    out.present = true;
    out.type = type.kind == ValueKind::Enum ? type.type : TypeId{};
    switch (type.kind) {
    case ValueKind::Bool:
        out.boolean = slot.bits != 0;
        break;
    case ValueKind::Float32:
        out.float32 = platform::BitCast<float>(static_cast<uint32>(slot.bits));
        break;
    case ValueKind::Float64:
        out.float64 = platform::BitCast<double>(slot.bits);
        break;
    case ValueKind::SoftObjectReference:
    case ValueKind::ClassReference:
    case ValueKind::Guid:
        out.guid = slot.guid;
        break;
    case ValueKind::WeakObjectReference:
        out.reference = GuidHandle(slot.guid);
        break;
    case ValueKind::Text:
        out.text = slot.localized.Clone();
        break;
    default:
        if (SignedKind(type.kind)) {
            out.signedInteger = static_cast<int64>(slot.bits);
        } else if (UnsignedKind(type.kind)) {
            out.unsignedInteger = slot.bits;
        }

        break;
    }

    text = TextKind(type.kind) ? slot.text.View() : StringView();
}

// 칸을 out(그 allocator로 텍스트 복사 — OutOfMemory)에 담는다(경로 읽기·키 목록·옛 값).
Result<void> CopySlotValue(const ValueType& type, const ErasedSlot& slot,
                           FieldValue& out) noexcept {
    StringView text;
    SlotValue(type, slot, out, text);
    return TextKind(type.kind) ? out.string.TryAssign(text) : Result<void>::Success();
}

// struct 값 칸을 만든다(inner 기본 값 — 상자 allocator).
Result<void> MakeStructSlot(const RuntimeValueOps& inner, Allocator& allocator,
                            ErasedSlot& slot) noexcept {
    auto memory = allocator.Allocate(inner.size, inner.alignment);
    if (!memory) {
        return Result<void>::Failure(memory.Error());
    }

    if (auto made = ConstructValue(inner, memory.Value(), allocator); !made) {
        static_cast<void>(allocator.Deallocate(memory.Value()));
        return made;
    }

    slot.structure = memory.Value();
    slot.inner = &inner;
    return Result<void>::Success();
}

// 키 종류의 서로 다른 값 수 상한으로 count를 줄인다(생성 KeyDomainLimit와 같은 규칙 — Flags enum은
// 키로 오지 않는다).
usize KeyDomainLimit(ValueKind kind, const EnumSchema* enumeration, usize count) noexcept {
    usize limit = count;
    if (kind == ValueKind::Bool) {
        limit = 2;
    } else if (kind == ValueKind::Int8 || kind == ValueKind::UInt8) {
        limit = usize{NumericLimits<uint8>::Max()} + 1;
    } else if (kind == ValueKind::Int16 || kind == ValueKind::UInt16) {
        limit = usize{NumericLimits<uint16>::Max()} + 1;
    } else if (kind == ValueKind::Enum && enumeration &&
               !HasFlag(enumeration->flags, EnumFlags::Flags)) {
        limit = enumeration->values.Size();
    }

    return limit < count ? limit : count;
}

// 필드 스키마의 상자 형식이다.
ErasedMapShape ShapeOf(const FieldSchema& field, const RuntimeValueOps* inner) noexcept {
    ErasedMapShape shape;
    shape.set = field.value.kind == ValueKind::Set;
    shape.key = shape.set ? field.element : field.key;
    if (!shape.set) {
        shape.value = field.element;
        shape.valueInner = field.element.kind == ValueKind::Struct ? inner : nullptr;
    }

    return shape;
}

bool SameType(const ValueType& left, const ValueType& right) noexcept {
    return left.kind == right.kind && left.type == right.type;
}

bool SameShape(const ErasedMapShape& left, const ErasedMapShape& right) noexcept {
    return left.set == right.set && SameType(left.key, right.key) &&
           SameType(left.value, right.value) && left.valueInner == right.valueInner;
}

// 1단계 중복 판정 view의 같음이다(입력 byte를 빌린다).
struct ViewEqual {
    bool operator()(const ErasedSlotView& left, const ErasedSlotView& right) const noexcept {
        return left.bits == right.bits && left.guid == right.guid && left.text == right.text;
    }
};

struct ViewHash : SeededHashBase {
    using SeededHashBase::SeededHashBase;

    ViewHash() noexcept = default;

    uint64 operator()(const ErasedSlotView& view) const noexcept {
        return ErasedSlotHash(Seed())(view);
    }
};

// ---- 상자 값 연산 ----

void ConstructMap(void* storage, Allocator& allocator) noexcept {
    ::new (storage) ErasedMap(allocator);
}

void DestroyMap(void* value) noexcept {
    static_cast<ErasedMap*>(value)->~ErasedMap();
}

// 칸 하나를 to(대상 allocator)에 깊은 복사한다(struct 값은 inner copy).
Result<void> CopySlot(const ErasedSlot& from, ErasedSlot& to) noexcept {
    to.bits = from.bits;
    to.guid = from.guid;
    to.localized = from.localized.Clone();
    if (auto copied = to.text.TryAssign(from.text.View()); !copied) {
        return copied;
    }

    if (from.structure == nullptr) {
        return Result<void>::Success();
    }

    Allocator& allocator = to.text.GetAllocator();
    if (auto made = MakeStructSlot(*from.inner, allocator, to); !made) {
        return made;
    }

    return from.inner->copy(to.structure, from.structure, allocator);
}

// 대상 상자의 allocator로 새 상자에 깊은 복사한 뒤 교환한다(강한 보장).
Result<void> CopyMap(void* destination, const void* source, Allocator&) noexcept {
    ErasedMap& to = *static_cast<ErasedMap*>(destination);
    const ErasedMap& from = *static_cast<const ErasedMap*>(source);
    ErasedMap staged(to.GetAllocator());
    staged.SetShape(from.Shape());
    if (from.IsSet()) {
        if (auto reserved = staged.Set().Reserve(from.Count()); !reserved) {
            return reserved;
        }

        for (const ErasedSlot& element : from.Set()) {
            ErasedSlot copy = staged.MakeSlot();
            if (auto copied = CopySlot(element, copy); !copied) {
                return copied;
            }

            if (auto added = staged.Set().Add(Move(copy)); !added) {
                return Result<void>::Failure(added.Error());
            }
        }
    } else {
        if (auto reserved = staged.Map().Reserve(from.Count()); !reserved) {
            return reserved;
        }

        for (auto entry : from.Map()) {
            ErasedSlot key = staged.MakeSlot();
            ErasedSlot value = staged.MakeSlot();
            if (auto copied = CopySlot(entry.key, key); !copied) {
                return copied;
            }

            if (auto copied = CopySlot(entry.value, value); !copied) {
                return copied;
            }

            if (auto added = staged.Map().Insert(Move(key), Move(value)); !added) {
                return Result<void>::Failure(added.Error());
            }
        }
    }

    to.Swap(staged);
    return Result<void>::Success();
}

void SwapMap(void* first, void* second) noexcept {
    static_cast<ErasedMap*>(first)->Swap(*static_cast<ErasedMap*>(second));
}

Result<void> ValidateMap(const void* value) noexcept {
    const ErasedMap& map = *static_cast<const ErasedMap*>(value);
    const RuntimeValueOps* inner = map.Shape().valueInner;
    if (map.IsSet() || inner == nullptr || !inner->validateTree) {
        return Result<void>::Success();
    }

    for (auto entry : map.Map()) {
        if (auto valid = inner->validateTree(entry.value.structure); !valid) {
            return valid;
        }
    }

    return Result<void>::Success();
}

const RuntimeValueOps MapOps = {sizeof(ErasedMap), alignof(ErasedMap), &ErasedMapKey, &ConstructMap,
                                &DestroyMap,       &CopyMap,           &SwapMap,      &ValidateMap};

// ---- codec(생성 EncodeMapField·DecodeMapField와 같은 wire·규칙) ----

// 상자 형식이 필드 스키마·함수표와 맞는지다.
bool ShapeMatches(const RuntimeExternalFieldOps& self, const ErasedMap& map,
                  const FieldSchema& field) noexcept {
    const ErasedMapShape expected = ShapeOf(field, self.inner);
    const bool structure = !expected.set && expected.value.kind == ValueKind::Struct;
    return SameShape(map.Shape(), expected) && structure == (self.inner != nullptr);
}

// 지금 프레임의 struct view가 inner와 같은 native인지다.
bool FrameMatches(const FieldCodecContext& context, const RuntimeValueOps& inner) noexcept {
    const FieldCodecFrame* frame = context.Current();
    return frame && !frame->structure.IsEmpty() &&
           frame->structure.StructOps().nativeType == inner.nativeType;
}

Result<uint32> EncodeMap(const RuntimeExternalFieldOps& self, const void* box, ArchiveWriter& out,
                         FieldEncodeContext& context) noexcept {
    const ErasedMap& map = *static_cast<const ErasedMap*>(box);
    const FieldSchema& field = context.Field();
    const ErasedMapShape& shape = map.Shape();
    const bool set = shape.set;
    const bool structure = !set && shape.value.kind == ValueKind::Struct;
    if (!ShapeMatches(self, map, field) || (structure && !FrameMatches(context, *self.inner))) {
        return Result<uint32>::Failure(ErrorCode::TypeMismatch);
    }

    // 필드별 상한은 저장(과 경로 쓰기)에서만 건다.
    const usize count = map.Count();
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

    const ValueType& keyType = shape.key;
    const EnumSchema* keyEnum = set ? context.FieldEnum() : context.FieldKeyEnum();
    auto keyWire = FieldWireType(keyType.kind, context.ReferenceWireType());
    if (!keyWire) {
        return keyWire;
    }

    const usize maxBytes = context.NestedRecordLimits().archive.maxTotalBytes;
    const bool variable =
        TextKind(keyType.kind) ||
        (!set && (TextKind(shape.value.kind) || shape.value.kind == ValueKind::Text || structure));
    Result<EnumValueSet> keySet = Result<EnumValueSet>::Failure(ErrorCode::Unsupported);
    if (keyType.kind == ValueKind::Enum) {
        if (auto prepared = PrepareEnumElements(context, keyEnum, count, keySet); !prepared) {
            return Result<uint32>::Failure(prepared.Error());
        }
    }

    Result<EnumValueSet> valueSet = Result<EnumValueSet>::Failure(ErrorCode::Unsupported);
    if (!set && shape.value.kind == ValueKind::Enum) {
        if (auto prepared = PrepareEnumElements(context, context.FieldEnum(), count, valueSet);
            !prepared) {
            return Result<uint32>::Failure(prepared.Error());
        }
    }

    const EnumValueSet* keyLookup = keySet ? &keySet.Value() : nullptr;
    const EnumValueSet* valueLookup = valueSet ? &valueSet.Value() : nullptr;
    FieldValue keyValue(context.Scratch());
    FieldValue entryValue(context.Scratch());
    // 키 하나를 쓴다(Map 키는 Required 검사 없음, Set 원소는 필드의 Required를 원소마다 본다).
    const auto writeKey = [&](const ErasedSlot& key) noexcept -> Result<void> {
        StringView text;
        SlotValue(keyType, key, keyValue, text);
        return WriteValueWire(out, context, keyType, keyEnum, keyValue, text, nullptr, keyLookup,
                              !set);
    };

    ElementIndexScope element(context);
    uint32 index = 0;
    if (set) {
        auto writer =
            SetWireWriter::Begin(out, keyWire.Value(), static_cast<uint32>(count), maxBytes,
                                 MaxArrayElements, ElementArrayShape(keyType.kind));
        if (!writer) {
            return Result<uint32>::Failure(writer.Error());
        }

        for (const ErasedSlot& key : map.Set()) {
            element.Set(index++);
            if (auto written = writeKey(key); !written) {
                return Result<uint32>::Failure(written.Error());
            }

            if (variable) {
                if (auto checked = writer.Value().Check(); !checked) {
                    return Result<uint32>::Failure(checked.Error());
                }
            }
        }

        if (auto ended = writer.Value().End(); !ended) {
            return Result<uint32>::Failure(ended.Error());
        }

        return Result<uint32>::Success(static_cast<uint32>(WireType::Set));
    }

    uint32 valueWire = static_cast<uint32>(WireType::Record);
    if (!structure) {
        auto wire = FieldWireType(shape.value.kind, context.ReferenceWireType());
        if (!wire) {
            return wire;
        }

        valueWire = wire.Value();
    }

    auto writer =
        MapWireWriter::Begin(out, keyWire.Value(), valueWire, static_cast<uint32>(count), maxBytes,
                             MaxArrayElements, ElementArrayShape(keyType.kind),
                             structure ? WireValueShape{} : ElementArrayShape(shape.value.kind));
    if (!writer) {
        return Result<uint32>::Failure(writer.Error());
    }

    const StructView view = structure ? context.Current()->structure : StructView{};
    for (auto entry : map.Map()) {
        element.Set(index++);
        if (auto written = writeKey(entry.key); !written) {
            return Result<uint32>::Failure(written.Error());
        }

        if (structure) {
            auto record = PrefixedRecordWriter::Begin(out, WireType::Record);
            if (!record) {
                return Result<uint32>::Failure(record.Error());
            }

            auto wire = EncodeStructRecord(view, entry.value.structure, out, context);
            if (!wire) {
                return wire;
            }

            if (wire.Value() != static_cast<uint32>(WireType::Record)) {
                return Result<uint32>::Failure(ErrorCode::TypeMismatch);
            }

            if (auto ended = record.Value().End(); !ended) {
                return Result<uint32>::Failure(ended.Error());
            }
        } else {
            StringView text;
            SlotValue(shape.value, entry.value, entryValue, text);
            if (auto written = WriteValueWire(out, context, shape.value, context.FieldEnum(),
                                              entryValue, text, nullptr, valueLookup);
                !written) {
                return Result<uint32>::Failure(written.Error());
            }
        }

        if (variable) {
            if (auto checked = writer.Value().Check(); !checked) {
                return Result<uint32>::Failure(checked.Error());
            }
        }
    }

    if (auto ended = writer.Value().End(); !ended) {
        return Result<uint32>::Failure(ended.Error());
    }

    return Result<uint32>::Success(static_cast<uint32>(WireType::Map));
}

// 항목 열을 해석한다(생성 DecodeMapEntries와 같은 순서). applyWork에 2단계 몫(문자열 복사 2배 +
// weak 연결 수)을 쓴다.
Result<void> DecodeEntries(const ErasedMapShape& shape, ConstructionContext* construction,
                           ObjectHandle owner, ErasedMap* target, ArchiveReader& entries,
                           usize count, FieldDecodeContext& context, uint64& applyWork) noexcept {
    const bool set = shape.set;
    const bool structure = !set && shape.value.kind == ValueKind::Struct;
    const ValueType& keyType = shape.key;
    const EnumSchema* keyEnum = set ? context.FieldEnum() : context.FieldKeyEnum();
    if (auto counted = context.AddElements(count); !counted) {
        return counted;
    }

    Result<EnumValueSet> keySet = Result<EnumValueSet>::Failure(ErrorCode::Unsupported);
    if (keyType.kind == ValueKind::Enum) {
        if (auto prepared = PrepareEnumElements(context, keyEnum, count, keySet); !prepared) {
            return prepared;
        }
    }

    Result<EnumValueSet> valueSet = Result<EnumValueSet>::Failure(ErrorCode::Unsupported);
    if (!set && shape.value.kind == ValueKind::Enum) {
        if (auto prepared = PrepareEnumElements(context, context.FieldEnum(), count, valueSet);
            !prepared) {
            return prepared;
        }
    }

    const EnumValueSet* keyLookup = keySet ? &keySet.Value() : nullptr;
    const EnumValueSet* valueLookup = valueSet ? &valueSet.Value() : nullptr;
    // 1단계(기록하는 단계)의 키 중복 판정 색인이다(입력 byte를 빌리는 view를 seed 해시로 — 생성과
    // 같은 ObservationScratch·키 값 영역 상한). 2단계는 판정하지 않는다.
    const usize reserve = KeyDomainLimit(keyType.kind, keyEnum, count);
    OrderedSet<ErasedSlotView, ViewHash, ViewEqual> seen(context.ObservationScratch());
    const bool recording = context.IsRecording();
    if (recording) {
        if (auto reserved = seen.Reserve(reserve); !reserved) {
            return reserved;
        }
    }

    if (target) {
        target->Clear();
        auto reserved = set ? target->Set().Reserve(reserve) : target->Map().Reserve(reserve);
        if (!reserved) {
            return reserved;
        }
    }

    usize textBytes = 0;
    usize references = 0;
    ElementIndexScope element(context);
    for (usize index = 0; index < count; ++index) {
        element.Set(static_cast<uint32>(index));
        ParsedValue key;
        if (auto read =
                ReadValueWire(entries, context, keyType, keyEnum, keyLookup, nullptr, key, true);
            !read) {
            return read;
        }

        // 키 자리는 미선언 enum을 정책과 무관하게 거부한다(등록 스키마 기준 — 19절).
        if (keyType.kind == ValueKind::Enum && key.undeclared) {
            return Result<void>::Failure(ErrorCode::CorruptData);
        }

        if (recording) {
            if (auto spent = context.Spend(uint64{key.text.ByteCount()} + 1); !spent) {
                return spent;
            }

            auto added = seen.Add(ParsedView(keyType.kind, key));
            if (!added) {
                return Result<void>::Failure(added.Error());
            }

            if (added.Value() == InsertOutcome::AlreadyPresent) {
                return Result<void>::Failure(ErrorCode::CorruptData);
            }
        }

        if (auto reported = ReportParsedValue(context, keyType, key); !reported) {
            return reported;
        }

        if (!TryAdd(textBytes, key.text.ByteCount(), textBytes)) {
            return Result<void>::Failure(ErrorCode::Overflow);
        }

        ErasedSlot keySlot(target ? target->GetAllocator() : context.Scratch());
        if (target) {
            if (auto copied = AssignView(ParsedView(keyType.kind, key), keySlot); !copied) {
                return copied;
            }
        }

        if (set) {
            if (target) {
                auto added = target->Set().Add(Move(keySlot));
                if (!added) {
                    return Result<void>::Failure(added.Error());
                }

                // 1단계가 중복을 거부했으므로 계약 위반이다.
                if (added.Value() == InsertOutcome::AlreadyPresent) {
                    return Result<void>::Failure(ErrorCode::InvalidArgument);
                }
            }

            continue;
        }

        if (structure) {
            auto record = ReadPrefixedRecord(entries);
            if (!record) {
                return Result<void>::Failure(record.Error());
            }

            // 적용·관찰 자리면 키와 기본 값을 먼저 넣고 그 자리에 해석한다(struct 값은 따로 할당한
            // 저장소라 Map이 옮겨도 주소가 그대로다).
            void* value = nullptr;
            if (target) {
                ErasedSlot valueSlot = target->MakeSlot();
                if (auto made =
                        MakeStructSlot(*shape.valueInner, target->GetAllocator(), valueSlot);
                    !made) {
                    return made;
                }

                value = valueSlot.structure;
                auto added = target->Map().Insert(Move(keySlot), Move(valueSlot));
                if (!added) {
                    return Result<void>::Failure(added.Error());
                }

                if (added.Value() == InsertOutcome::AlreadyPresent) {
                    return Result<void>::Failure(ErrorCode::InvalidArgument);
                }
            }

            StructRecordSource source;
            source.record = record.Value();
            if (auto decoded = DecodeStructValue(context.Current()->structure, construction, owner,
                                                 value, source, context);
                !decoded) {
                return decoded;
            }

            continue;
        }

        ParsedValue parsed;
        if (auto read = ReadValueWire(entries, context, shape.value, context.FieldEnum(),
                                      valueLookup, nullptr, parsed);
            !read) {
            return read;
        }

        // weak 값은 non-null마다 2단계의 연결 몫이 있다(배열과 같은 규칙).
        if (shape.value.kind == ValueKind::WeakObjectReference) {
            references += parsed.reference.isNull ? 0 : 1;
        }

        if (shape.value.kind == ValueKind::Enum) {
            if (auto resolved =
                    ResolveUndeclaredEnum(context, *context.FieldEnum(), valueLookup, parsed);
                !resolved) {
                return resolved;
            }
        }

        if (auto reported = ReportParsedValue(context, shape.value, parsed); !reported) {
            return reported;
        }

        if (!TryAdd(textBytes, parsed.text.ByteCount(), textBytes)) {
            return Result<void>::Failure(ErrorCode::Overflow);
        }

        if (target) {
            ErasedSlot valueSlot = target->MakeSlot();
            if (auto copied = AssignView(ParsedView(shape.value.kind, parsed), valueSlot);
                !copied) {
                return copied;
            }

            // Text 값은 영속 형태로 노드를 만든다(생성 MakeParsedValue<Text>와 같다 — XF9b).
            if (shape.value.kind == ValueKind::Text) {
                auto made = MakeParsedText(parsed);
                if (!made) {
                    return Result<void>::Failure(made.Error());
                }

                valueSlot.localized = Move(made.Value());
            }

            auto added = target->Map().Insert(Move(keySlot), Move(valueSlot));
            if (!added) {
                return Result<void>::Failure(added.Error());
            }

            if (added.Value() == InsertOutcome::AlreadyPresent) {
                return Result<void>::Failure(ErrorCode::InvalidArgument);
            }
        }
    }

    if (!TryMultiply(uint64{textBytes}, uint64{2}, applyWork) ||
        !TryAdd(applyWork, uint64{references}, applyWork)) {
        return Result<void>::Failure(ErrorCode::Overflow);
    }

    return Result<void>::Success();
}

Result<void> DecodeMap(const RuntimeExternalFieldOps& self, ConstructionContext* construction,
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

    const ErasedMapShape shape = ShapeOf(schema, self.inner);
    const bool structure = !shape.set && shape.value.kind == ValueKind::Struct;
    if (!KeyKind(shape.key.kind) || (!shape.set && !MapValueKind(shape.value.kind)) ||
        structure != (self.inner != nullptr) ||
        (structure && !FrameMatches(context, *self.inner))) {
        return Result<void>::Failure(ErrorCode::TypeMismatch);
    }

    // weak 값은 1단계에 대상 handle이 없어 관찰할 수 없다(생성과 같다).
    ErasedMap* target = static_cast<ErasedMap*>(box);
    if (!shape.set && shape.value.kind == ValueKind::WeakObjectReference && target &&
        context.IsRecording()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (target) {
        target->SetShape(shape);
    }

    auto keyWire = FieldWireType(shape.key.kind, context.ReferenceWireType());
    if (!keyWire) {
        return Result<void>::Failure(keyWire.Error());
    }

    auto opened = context.OpenValue(field);
    if (!opened) {
        return Result<void>::Failure(opened.Error());
    }

    uint64 applyWork = 0;
    usize count = 0;
    usize storage = 0;
    if (shape.set) {
        auto reader = SetWireReader::Open(Move(opened.Value()), keyWire.Value(), MaxArrayElements,
                                          ElementArrayShape(shape.key.kind));
        if (!reader) {
            return Result<void>::Failure(reader.Error());
        }

        count = reader.Value().Count();
        if (auto decoded = DecodeEntries(shape, construction, owner, target,
                                         reader.Value().Elements(), count, context, applyWork);
            !decoded) {
            return decoded;
        }

        if (auto finished = reader.Value().Finish(); !finished) {
            return finished;
        }

        if (!ErasedMap::Elements::ReservedBytes(count, storage)) {
            return Result<void>::Failure(ErrorCode::Overflow);
        }
    } else {
        uint32 valueWire = static_cast<uint32>(WireType::Record);
        if (!structure) {
            auto elementWire = FieldWireType(shape.value.kind, context.ReferenceWireType());
            if (!elementWire) {
                return Result<void>::Failure(elementWire.Error());
            }

            valueWire = elementWire.Value();
        }

        auto reader =
            MapWireReader::Open(Move(opened.Value()), keyWire.Value(), valueWire, MaxArrayElements,
                                ElementArrayShape(shape.key.kind),
                                structure ? WireValueShape{} : ElementArrayShape(shape.value.kind));
        if (!reader) {
            return Result<void>::Failure(reader.Error());
        }

        count = reader.Value().Count();
        if (auto decoded = DecodeEntries(shape, construction, owner, target,
                                         reader.Value().Entries(), count, context, applyWork);
            !decoded) {
            return decoded;
        }

        if (auto finished = reader.Value().Finish(); !finished) {
            return finished;
        }

        if (!ErasedMap::Entries::ReservedBytes(count, storage)) {
            return Result<void>::Failure(ErrorCode::Overflow);
        }
    }

    // 2단계 몫: 상자 Reserve(count)의 저장소 byte + 항목 수 + 1 + 문자열 복사·weak 연결 몫 + struct
    // 값 저장소(항목마다 inner 크기 — 생성 OrderedMap<K, S>는 항목 배열 안이라 storage에 들었다).
    uint64 extra = 0;
    uint64 structures = 0;
    if (structure && !TryMultiply(uint64{count}, uint64{self.inner->size}, structures)) {
        return Result<void>::Failure(ErrorCode::Overflow);
    }

    if (!TryAdd(uint64{storage}, applyWork, extra) || !TryAdd(extra, structures, extra)) {
        return Result<void>::Failure(ErrorCode::Overflow);
    }

    return ReserveArrayApply(context, count, 0, extra);
}

// ---- 경로(생성 PathKeyedValueContainer·InsertPathKey·ErasePathKey와 같은 규칙) ----

// 없던 키를 넣기 전의 공통 준비다(생성 BeginKeyInsertion — 정적 키 검사 없음): 길이(MaxElements)
// 검사 → 고정 → 넣을 키 준비. 저장소 준비·확인은 생성과 같은 ReserveForInsertion을 쓴다.
Result<void> BeginErasedKeyInsertion(PathCursor& cursor, const ErasedMap& map) noexcept {
    if (auto fits = cursor.CheckLength(map.Count() + 1); !fits) {
        return fits;
    }

    if (auto pinned = cursor.Pin(); !pinned) {
        return pinned;
    }

    return cursor.PrepareInsertedKey();
}

// 지금 단계의 키 칸을 만든다(상자 allocator — 고정 아래).
Result<void> MakeKeySlot(PathCursor& cursor, const ErasedMap& map, ErasedSlot& key) noexcept {
    if (auto copied = AssignView(KeyView(map.Shape().key.kind, cursor.Frame().key), key); !copied) {
        return cursor.Fail(copied.Error());
    }

    return Result<void>::Success();
}

// 단일 값 Map에 없던 키의 항목을 넣는다(PathWrite — 생성 InsertMapValue와 같은 순서).
Result<void> InsertMapValue(PathCursor& cursor, ErasedMap& map) noexcept {
    if (auto begun = BeginErasedKeyInsertion(cursor, map); !begun) {
        return begun;
    }

    ErasedSlot key = map.MakeSlot();
    if (auto made = MakeKeySlot(cursor, map, key); !made) {
        return made;
    }

    const ValueType& type = map.Shape().value;
    if (type.kind == ValueKind::WeakObjectReference) {
        if (auto checked = cursor.CheckWeakTargetType(type.type); !checked) {
            return checked;
        }
    }

    // ClassRef 값은 생성 InsertMapValue처럼 본다(정적 Base는 Object — 등록·스키마 Base는 검증
    // 지점, XF10e).
    if (type.kind == ValueKind::ClassReference) {
        if (auto checked = cursor.CheckClassTarget(NativeTypeKey<Object>()); !checked) {
            return checked;
        }
    }

    ErasedSlot value = map.MakeSlot();
    if (auto written = AssignInput(type.kind, *cursor.Input(), value); !written) {
        return cursor.FailValue(written.Error());
    }

    if (auto reserved = ReserveForInsertion(cursor, map.Map()); !reserved) {
        return reserved;
    }

    auto inserted = map.Map().Insert(Move(key), Move(value));
    if (!inserted || inserted.Value() != InsertOutcome::Inserted) {
        platform::Fatal("path erased map insertion into a reserved map failed");
    }

    cursor.ReleasePin();
    if (FieldValue* previous = cursor.Output()) {
        FieldValue captured(previous->GetAllocator());
        captured.kind = type.kind;
        captured.present = false;
        if (type.kind == ValueKind::Enum) {
            captured.type = type.type;
        }

        cursor.PublishOutput(captured);
    }

    return Result<void>::Success();
}

// PathInsertKey의 본체다(생성 InsertPathKey와 같은 순서).
Result<void> InsertKey(PathCursor& cursor, ErasedMap& map, const ErasedSlotView& lookup,
                       bool known) noexcept {
    const ErasedMapShape& shape = map.Shape();
    if (shape.set) {
        if (known && map.Set().Contains(lookup)) {
            cursor.SetLength(0);
            return Result<void>::Success();
        }
    } else if (shape.value.kind != ValueKind::Struct) {
        return cursor.Fail(ErrorCode::InvalidArgument, PropertyPathError::InvalidValue);
    } else if (auto fits =
                   cursor.CheckDataDepth(ErasedDefaultDataDepth(*shape.valueInner, MaxStructDepth));
               !fits) {
        // 런타임 struct 값의 기본 값 깊이(XF-D31)다.
        return fits;
    } else if (ErasedSlot* existing = known ? map.Map().Find(lookup) : nullptr) {
        // 있는 키는 자리를 지키며 기본 값으로 바꾼다(옛 값은 고정을 푼 뒤 소멸 — 생성과 같다).
        if (auto pinned = cursor.Pin(); !pinned) {
            return pinned;
        }

        ErasedSlot created = map.MakeSlot();
        if (auto made = MakeStructSlot(*shape.valueInner, map.GetAllocator(), created); !made) {
            return cursor.Fail(made.Error());
        }

        if (auto alive = cursor.CheckOwner(); !alive) {
            return alive;
        }

        ErasedSlot previous(Move(*existing));
        *existing = Move(created);
        cursor.ReleasePin();
        cursor.SetLength(0);
        return Result<void>::Success();
    }

    if (auto begun = BeginErasedKeyInsertion(cursor, map); !begun) {
        return begun;
    }

    ErasedSlot key = map.MakeSlot();
    if (auto made = MakeKeySlot(cursor, map, key); !made) {
        return made;
    }

    if (shape.set) {
        if (auto reserved = ReserveForInsertion(cursor, map.Set()); !reserved) {
            return reserved;
        }

        auto added = map.Set().Add(Move(key));
        if (!added || added.Value() != InsertOutcome::Inserted) {
            platform::Fatal("path erased set insertion into a reserved set failed");
        }
    } else {
        ErasedSlot created = map.MakeSlot();
        if (auto made = MakeStructSlot(*shape.valueInner, map.GetAllocator(), created); !made) {
            return cursor.Fail(made.Error());
        }

        if (auto reserved = ReserveForInsertion(cursor, map.Map()); !reserved) {
            return reserved;
        }

        auto inserted = map.Map().Insert(Move(key), Move(created));
        if (!inserted || inserted.Value() != InsertOutcome::Inserted) {
            platform::Fatal("path erased map insertion into a reserved map failed");
        }
    }

    cursor.ReleasePin();
    cursor.SetLength(1);
    return Result<void>::Success();
}

// PathEraseKey의 본체다(생성 ErasePathKey와 같은 순서 — 옛 값은 고정 아래 복사하고 게시 뒤 소멸).
Result<void> EraseKey(PathCursor& cursor, ErasedMap& map, const ErasedSlotView& lookup,
                      bool known) noexcept {
    const ErasedMapShape& shape = map.Shape();
    FieldValue* removed = cursor.Output();
    const ErasedSlot* stored = nullptr;
    ErasedSlot* value = nullptr;
    if (shape.set) {
        stored = known ? map.Set().Find(lookup) : nullptr;
    } else {
        value = known ? map.Map().Find(lookup) : nullptr;
        stored = value;
    }

    if (!stored) {
        return cursor.FailMissingKey();
    }

    if (auto pinned = cursor.Pin(); !pinned) {
        return pinned;
    }

    const bool structure = !shape.set && shape.value.kind == ValueKind::Struct;
    FieldValue captured(removed ? removed->GetAllocator() : map.GetAllocator());
    if (removed && !structure) {
        if (auto copied = CopySlotValue(shape.set ? shape.key : shape.value, *stored, captured);
            !copied) {
            return cursor.Fail(copied.Error());
        }
    }

    // 고정 뒤 늘 owner를 다시 본다(XF5·XF7과 같은 규약). 키는 Erase가 항목을 지운 뒤 그 안에서
    // 소멸한다(생성 ErasePathKey와 같다 — 해시 색인에 있어 미리 옮길 수 없다).
    if (auto alive = cursor.CheckOwner(); !alive) {
        return alive;
    }

    // 값은 지역으로 옮겨 붙잡고(소멸은 고정을 푼 뒤) 항목을 지운다.
    ErasedSlot previous = map.MakeSlot();
    if (value) {
        previous = Move(*value);
    }

    const bool erased = shape.set ? map.Set().Erase(lookup) : map.Map().Erase(lookup);
    if (!erased) {
        platform::Fatal("path erased map erase of a found entry failed");
    }

    cursor.ReleasePin();
    if (removed && !structure) {
        cursor.PublishOutput(captured);
    }

    return Result<void>::Success();
}

// 키를 넣은 순서대로 모두 읽는다(PathReadKeys — 생성 ReadPathKeys).
Result<void> ReadKeys(PathCursor& cursor, const ErasedMap& map) noexcept {
    Allocator& allocator = cursor.KeysOutput()->GetAllocator();
    Array<FieldValue> copies(allocator);
    if (auto reserved = copies.TryReserve(map.Count()); !reserved) {
        return cursor.Fail(reserved.Error());
    }

    const ValueType& keyType = map.Shape().key;
    const auto copy = [&](const ErasedSlot& key) noexcept -> Result<void> {
        FieldValue value(allocator);
        if (auto copied = CopySlotValue(keyType, key, value); !copied) {
            return copied;
        }

        return copies.TryPushBack(Move(value));
    };

    if (map.IsSet()) {
        for (const ErasedSlot& key : map.Set()) {
            if (auto copied = copy(key); !copied) {
                return cursor.Fail(copied.Error());
            }
        }
    } else {
        for (auto entry : map.Map()) {
            if (auto copied = copy(entry.key); !copied) {
                return cursor.Fail(copied.Error());
            }
        }
    }

    return cursor.PublishKeys(copies);
}

// 단일 값 Map 값의 읽기·쓰기다(생성 PathValue와 같다 — String·Soft는 cursor가 고정 아래 새 값을
// 만들어 게시하고 그 밖은 할당 없이 제자리에 쓴다).
Result<void> ValueAccess(PathCursor& cursor, const ValueType& type, ErasedSlot& slot) noexcept {
    const bool read = cursor.Operation() == PathOperation::Read;
    if (type.kind == ValueKind::Utf8String) {
        return read ? cursor.ReadText(slot.text, nullptr) : cursor.WriteText(slot.text, nullptr);
    }

    if (type.kind == ValueKind::SoftObjectReference) {
        AssetId asset{slot.guid};
        if (read) {
            return cursor.ReadText(slot.text, &asset);
        }

        auto written = cursor.WriteText(slot.text, &asset);
        slot.guid = asset.value;
        return written;
    }

    // Text는 고정 아래 새 노드를 만들고 고정 밖에서 옛 노드를 반환한다(생성 PathValue<Text>).
    if (type.kind == ValueKind::Text) {
        return read ? cursor.ReadTextValue(slot.localized) : cursor.WriteTextValue(slot.localized);
    }

    if (read) {
        FieldValue candidate(cursor.Output()->GetAllocator());
        if (auto copied = CopySlotValue(type, slot, candidate); !copied) {
            return cursor.Fail(copied.Error());
        }

        return cursor.PublishRead(candidate);
    }

    // 할당하지 않는 쓰기다(옛 값 복사도 할당 없음). weak 대상은 정적 C++ 대상이 없어 TypeId로
    // 본다(CheckWeakTargetType — 같은 C++ 기반의 다른 런타임 클래스를 가른다, 21절 리뷰 반영).
    if (type.kind == ValueKind::WeakObjectReference) {
        if (auto checked = cursor.CheckWeakTargetType(type.type); !checked) {
            return checked;
        }
    }

    // ClassRef 칸은 정적 Base가 없어 Object로 본다(등록·스키마 Base 파생은 검증 지점이 봤다).
    // Deprecated 클래스는 지금 값과 같을 때만 받는다(생성 PathValue<ClassRef>와 같은 규칙 — 런타임
    // struct 멤버, ScriptRuntime 23장 27.7절 g4a-D3).
    if (type.kind == ValueKind::ClassReference) {
        if (auto checked = cursor.CheckClassTarget(NativeTypeKey<Object>(), slot.guid); !checked) {
            return checked;
        }
    }

    FieldValue* previous = cursor.Output();
    FieldValue captured(previous ? previous->GetAllocator() : cursor.Input()->GetAllocator());
    if (previous) {
        if (auto copied = CopySlotValue(type, slot, captured); !copied) {
            return cursor.Fail(copied.Error());
        }
    }

    if (auto written = AssignInput(type.kind, *cursor.Input(), slot); !written) {
        return cursor.FailValue(written.Error());
    }

    cursor.PublishOutput(captured);
    return Result<void>::Success();
}

} // namespace

// ---- ErasedSlot·ErasedMap ----

void ErasedSlotWireValue(const ValueType& type, const ErasedSlot& slot, FieldValue& value,
                         StringView& text) noexcept {
    SlotValue(type, slot, value, text);
}

Result<void> CopyErasedSlot(const ErasedSlot& from, ErasedSlot& to) noexcept {
    return CopySlot(from, to);
}

Result<void> PathErasedSlotValue(PathCursor& cursor, const ValueType& type,
                                 ErasedSlot& slot) noexcept {
    return ValueAccess(cursor, type, slot);
}

Result<void> AssignErasedSlot(ValueKind kind, const FieldValue& value, ErasedSlot& slot) noexcept {
    return AssignInput(kind, value, slot);
}

Result<void> CopyErasedSlotValue(const ValueType& type, const ErasedSlot& slot,
                                 FieldValue& out) noexcept {
    return CopySlotValue(type, slot, out);
}

Result<void> MakeErasedStructSlot(const RuntimeValueOps& inner, Allocator& allocator,
                                  ErasedSlot& slot) noexcept {
    return MakeStructSlot(inner, allocator, slot);
}

ErasedMapShape ErasedMapShapeOf(const FieldSchema& field, const RuntimeValueOps* inner) noexcept {
    return ShapeOf(field, inner);
}

ErasedSlot::ErasedSlot(ErasedSlot&& other) noexcept
    : bits(other.bits), guid(other.guid), text(Move(other.text)), localized(Move(other.localized)),
      structure(other.structure), inner(other.inner) {
    other.bits = 0;
    other.guid = Guid{};
    other.structure = nullptr;
    other.inner = nullptr;
}

ErasedSlot& ErasedSlot::operator=(ErasedSlot&& other) noexcept {
    // 칸을 맞바꾼다 — 옛 값(struct 저장소 포함)은 other가 소멸할 때 반환한다.
    if (this != &other) {
        const uint64 heldBits = bits;
        const Guid heldGuid = guid;
        void* heldStructure = structure;
        const RuntimeValueOps* heldInner = inner;
        bits = other.bits;
        guid = other.guid;
        structure = other.structure;
        inner = other.inner;
        other.bits = heldBits;
        other.guid = heldGuid;
        other.structure = heldStructure;
        other.inner = heldInner;
        text.Swap(other.text);
        Text heldText = Move(localized);
        localized = Move(other.localized);
        other.localized = Move(heldText);
    }

    return *this;
}

void ErasedSlot::ReleaseStructure() noexcept {
    if (structure != nullptr) {
        inner->destroy(structure);
        static_cast<void>(text.GetAllocator().Deallocate(structure));
        structure = nullptr;
    }
}

uint64 ErasedSlotHash::Of(uint64 bits, const Guid& guid, StringView text) const noexcept {
    const uint64 words[4] = {bits, guid.high, guid.low,
                             SipHash24(Seed(), text.Data(), text.ByteCount())};
    return SipHash24Words(Seed(), words, 4);
}

void ErasedMap::SetShape(const ErasedMapShape& shape) noexcept {
    if (!SameShape(shape_, shape)) {
        Clear();
        shape_ = shape;
    }
}

void ErasedMap::Clear() noexcept {
    entries_.Clear();
    elements_.Clear();
}

void ErasedMap::Swap(ErasedMap& other) noexcept {
    const ErasedMapShape shape = shape_;
    shape_ = other.shape_;
    other.shape_ = shape;
    Entries entries(Move(entries_));
    entries_ = Move(other.entries_);
    other.entries_ = Move(entries);
    Elements elements(Move(elements_));
    elements_ = Move(other.elements_);
    other.elements_ = Move(elements);
    Allocator* allocator = allocator_;
    allocator_ = other.allocator_;
    other.allocator_ = allocator;
}

const RuntimeValueOps& ErasedMapValueOps() noexcept {
    return MapOps;
}

const void* ErasedMapNativeType() noexcept {
    return &ErasedMapKey;
}

RuntimeExternalFieldOps MakeErasedMapExternalFieldOps(const RuntimeParameterOps& slot,
                                                      const RuntimeValueOps* inner) noexcept {
    RuntimeExternalFieldOps ops;
    ops.slot = &slot;
    ops.inner = inner;
    ops.enter = &PathEnterErasedMap;
    ops.encodeValue = &EncodeMap;
    ops.decodeValue = &DecodeMap;
    return ops;
}

// 불변식: 상자의 형식은 host load·decode 2단계가 채웠다(진입은 상자 자신의 형식을 대상 기준으로
// 삼는다 — XF8과 같다).
Result<void> PathEnterErasedMap(PathCursor& cursor, void* value) noexcept {
    ErasedMap& map = *static_cast<ErasedMap*>(value);
    if (!map.HasShape()) {
        return cursor.Fail(ErrorCode::InvalidArgument);
    }

    const ErasedMapShape& shape = map.Shape();
    const bool set = shape.set;
    const bool structure = !set && shape.value.kind == ValueKind::Struct;
    const ValueType& target = set ? shape.key : shape.value;
    if (auto checked = cursor.CheckTarget(target.kind, set ? ValueKind::Set : ValueKind::Map);
        !checked) {
        return checked;
    }

    if (target.kind == ValueKind::Enum) {
        if (auto checked = cursor.CheckEnum(target.type); !checked) {
            return checked;
        }
    }

    if (!set) {
        if (auto checked = cursor.CheckKey(shape.key.kind, shape.key.type); !checked) {
            return checked;
        }
    }

    if (structure) {
        if (shape.valueInner == nullptr) {
            return cursor.Fail(ErrorCode::InvalidArgument);
        }

        if (auto checked = cursor.CheckStruct(shape.valueInner->nativeType); !checked) {
            return checked;
        }
    }

    const PathFrame& frame = cursor.Frame();
    const PathOperation operation = cursor.Operation();
    if (frame.selector == PathSelector::None) {
        if ((operation == PathOperation::Detach || operation == PathOperation::Attach) &&
            cursor.IsLast()) {
            const RuntimeValueOps* ops = cursor.RootBoxValueOps();
            if (ops == nullptr || ops->nativeType != &ErasedMapKey) {
                return cursor.Fail(ErrorCode::Unsupported, PropertyPathError::NoPathAccess);
            }

            return operation == PathOperation::Detach
                       ? cursor.DetachValue(*ops, value, &PathEnterErasedMap)
                       : cursor.AttachValue(*ops, value);
        }

        if (operation == PathOperation::Length) {
            cursor.SetLength(map.Count());
            return Result<void>::Success();
        }

        if (operation == PathOperation::Clear) {
            // 고정 아래 항목을 지역으로 옮기고(빈 컨테이너 게시) 옛 항목·저장소는 고정을 푼 뒤
            // 반환한다(형식은 둔다).
            if (auto pinned = cursor.Pin(); !pinned) {
                return pinned;
            }

            ErasedMap::Entries oldEntries(Move(map.Map()));
            ErasedMap::Elements oldElements(Move(map.Set()));
            cursor.ReleasePin();
            return Result<void>::Success();
        }

        if (operation == PathOperation::ReadKeys) {
            return ReadKeys(cursor, map);
        }

        return cursor.Fail(ErrorCode::Unsupported, PropertyPathError::AggregateValue);
    }

    // enum 키는 등록 스키마로 선언을 본다(생성은 정적 IsDeclared — 19절).
    if (shape.key.kind == ValueKind::Enum) {
        const EnumSchema* keyEnum = set ? frame.enumeration : frame.keyEnumeration;
        if (!keyEnum || !IsDeclaredEnumValue(*keyEnum, frame.key.signedInteger)) {
            return cursor.Fail(ErrorCode::InvalidArgument, PropertyPathError::InvalidKey);
        }
    }

    const ErasedSlotView lookup = KeyView(shape.key.kind, frame.key);
    const bool known = frame.keyFound;
    if (!cursor.IsLast()) {
        if (!structure) {
            return cursor.Fail(ErrorCode::TypeMismatch, PropertyPathError::NotStruct);
        }

        ErasedSlot* found = known ? map.Map().Find(lookup) : nullptr;
        if (!found) {
            return cursor.FailMissingKey();
        }

        return cursor.Descend(found->structure);
    }

    switch (operation) {
    case PathOperation::Contains: {
        const bool present =
            known && (set ? map.Set().Contains(lookup) : map.Map().Contains(lookup));
        cursor.SetLength(present ? 1 : 0);
        return Result<void>::Success();
    }
    case PathOperation::InsertKey:
        return InsertKey(cursor, map, lookup, known);
    case PathOperation::EraseKey:
        return EraseKey(cursor, map, lookup, known);
    case PathOperation::Read:
    case PathOperation::Write: {
        if (set) {
            return cursor.Fail(ErrorCode::TypeMismatch, PropertyPathError::NotMap);
        }

        if (structure) {
            return cursor.Fail(ErrorCode::Unsupported, PropertyPathError::AggregateValue);
        }

        ErasedSlot* found = known ? map.Map().Find(lookup) : nullptr;
        if (found) {
            return ValueAccess(cursor, shape.value, *found);
        }

        if (operation == PathOperation::Read) {
            return cursor.FailMissingKey();
        }

        return InsertMapValue(cursor, map);
    }
    default:
        return cursor.Fail(ErrorCode::InvalidArgument, PropertyPathError::KeyRequired);
    }
}

} // namespace rocks::detail
