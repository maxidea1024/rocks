#include <ScriptRuntime/ScriptHost.h>

#include "ScriptMath.h"
#include "ScriptTagValues.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Object/ObjectRegistry.h>
#include <Object/PathKey.h>
#include <Object/PathTarget.h>
#include <Object/PropertyPath.h>
#include <Object/RuntimeTypeOps.h>
#include <SparksVm/Opcode.h>
#include <SparksVm/Vm.h>

// ScriptHost의 컨테이너 필드(Array·Map·Set) 읽기·쓰기다(Docs/Design/ScriptRuntime/README.ko.md 12절
// EI2f6a): 원소마다 경로로 읽어 VM 컨테이너(NewContainer)를 만들고, 쓰기는 상자 안에서 Clear 뒤
// 원소마다 넣는다(CommitAggregate — setter 한 번 또는 자리 교환·통지 한 번).
namespace rocks {

namespace {

constexpr LogCategory LogScriptHostContainer{"ScriptHost"};

constexpr uint8 ContainerScalarBank = 0;
constexpr uint8 ContainerRefBank = 1;
constexpr uint8 ContainerBufBank = 2;

// 원소·키·값 하나의 VM 모양 종류다(struct 멤버와 같은 규칙 — 원소에는 `?`가 없다).
enum class ElementKind : uint8 {
    None,
    Scalar,
    Soft,
    Math,
    Weak,
    StrongRef,
    String,
    Struct,
    // 엔진 Tag 원소(`n` — Scalar 1, 없음이 없다 — 18장 22.5절 EI5a2b).
    Tag,
    // 엔진 ClassRef 원소(`zs1` — 이름 번호, null은 0 — 23장 27.9절 g4c1-D3).
    Class
};

ElementKind ElementKindOf(const ValueType& type) noexcept {
    switch (type.kind) {
    case ValueKind::Bool:
    case ValueKind::Int8:
    case ValueKind::Int16:
    case ValueKind::Int32:
    case ValueKind::Int64:
    case ValueKind::UInt8:
    case ValueKind::UInt16:
    case ValueKind::UInt32:
    case ValueKind::UInt64:
    case ValueKind::Float32:
    case ValueKind::Float64:
    case ValueKind::Enum:
        return ElementKind::Scalar;
    case ValueKind::SoftObjectReference:
        return ElementKind::Soft;
    case ValueKind::ClassReference:
        return ElementKind::Class;
    case ValueKind::WeakObjectReference:
        return ElementKind::Weak;
    case ValueKind::ObjectReference:
        return ElementKind::StrongRef; // Registry 컨테이너 원소(12절 EI2f6b)
    case ValueKind::Utf8String:
        return ElementKind::String;
    case ValueKind::Struct:
        // TagSet 원소는 중첩 컨테이너라 대응이 없다(묶기가 거부한다).
        switch (script_tags::TagValueOf(type)) {
        case script_tags::TagValueKind::Tag:
            return ElementKind::Tag;
        case script_tags::TagValueKind::TagSet:
            return ElementKind::None;
        default:
            break;
        }

        return script_math::FindMathMirror(type.type) != nullptr ? ElementKind::Math
                                                                 : ElementKind::Struct;
    default:
        return ElementKind::None;
    }
}

// 원소 모양의 VM bank·slot 수다(Soft 원소는 AssetLo·AssetHi 2 — `zs2`).
void ElementShape(const ValueType& type, uint8& bank, uint8& slots) noexcept {
    switch (ElementKindOf(type)) {
    case ElementKind::Scalar:
    case ElementKind::Tag:
    case ElementKind::Class:
        bank = ContainerScalarBank;
        slots = 1;
        return;
    case ElementKind::Soft:
        bank = ContainerScalarBank;
        slots = 2;
        return;
    case ElementKind::Math:
        bank = ContainerScalarBank;
        slots = script_math::FindMathMirror(type.type)->slots;
        return;
    case ElementKind::Weak:
    case ElementKind::StrongRef:
        bank = ContainerRefBank;
        slots = 1;
        return;
    default:
        bank = ContainerBufBank;
        slots = 1;
        return;
    }
}

sparks::VmBufferKind ContainerKindOf(ValueKind kind) noexcept {
    return kind == ValueKind::Map   ? sparks::VmBufferKind::Map
           : kind == ValueKind::Set ? sparks::VmBufferKind::Set
                                    : sparks::VmBufferKind::Array;
}

// key(Map 키·Set 원소 FieldValue)의 경로 키 wire다(wire는 경로를 쓰는 동안 살아 있어야 한다).
Result<void> KeyWire(const FieldValue& key, Array<uint8>& wire) noexcept {
    PathKeyValue value;
    value.kind = key.kind;
    value.boolean = key.boolean;
    value.unsignedInteger = key.unsignedInteger;
    value.signedInteger = key.signedInteger;
    value.guid = key.guid;
    value.text = key.string.View();
    return AppendPathKey(value, wire);
}

uint64 BufferBits(const sparks::VmBuffer* buffer) noexcept {
    return static_cast<uint64>(reinterpret_cast<usize>(buffer));
}

const sparks::VmBuffer* BufferOf(uint64 bits) noexcept {
    return reinterpret_cast<const sparks::VmBuffer*>(static_cast<usize>(bits));
}

} // namespace

Result<void> ScriptHost::ReadElement(sparks::VmExecution& execution, const PathTarget& target,
                                     PropertyPath path, const ValueType& type, uint32 layout,
                                     uint64* slots, Array<sparks::VmBuffer*>& children) noexcept {
    const ElementKind kind = ElementKindOf(type);
    if (kind == ElementKind::Struct) {
        // struct 원소는 그림으로 읽는다(접두는 배열 원소 단계 — Map 값 struct는 묶기에서 거부한다).
        if (!path.keys.IsEmpty() || path.steps.Size() >= MaxPropertyPathSteps) {
            return Result<void>::Failure(ErrorCode::Unsupported);
        }

        PathStep steps[MaxPropertyPathSteps];
        for (usize index = 0; index < path.steps.Size(); ++index) {
            steps[index] = path.steps[index];
        }

        const usize sizes[] = {images_.Size(),       imageSlots_.Size(), imageChildren_.Size(),
                               imageStrings_.Size(), imageBoxes_.Size(), imageTexts_.Size()};
        auto image = BuildImage(target, steps, path.steps.Size(), layout);
        if (!image) {
            TruncateImages(sizes);
            return Result<void>::Failure(image.Error());
        }

        auto made = MaterializeImage(execution, image.Value());
        TruncateImages(sizes);
        if (!made) {
            return Result<void>::Failure(made.Error());
        }

        if (auto pushed = children.TryPushBack(made.Value()); !pushed) {
            execution.Release(made.Value());
            return pushed;
        }

        slots[0] = BufferBits(made.Value());
        return Result<void>::Success();
    }

    if (kind == ElementKind::Tag) {
        return ReadTagElement(target, path, slots[0]);
    }

    if (kind == ElementKind::Math) {
        const script_math::MathMirror& mirror = *script_math::FindMathMirror(type.type);
        auto ids = MathLeafIds(mirror);
        if (!ids) {
            return Result<void>::Failure(ids.Error());
        }

        if (path.steps.Size() + script_math::MaxLeafDepth > MaxPropertyPathSteps) {
            return Result<void>::Failure(ErrorCode::CapacityExceeded);
        }

        double values[script_math::MaxMathSlots] = {};
        PathStep steps[MaxPropertyPathSteps];
        for (usize index = 0; index < path.steps.Size(); ++index) {
            steps[index] = path.steps[index];
        }

        for (uint32 leaf = 0; leaf < mirror.slots; ++leaf) {
            const Guid* entry = ids.Value() + leaf * script_math::MaxLeafDepth;
            usize count = path.steps.Size();
            steps[count++] = PathStep{entry[0]};
            if (!(entry[1] == Guid{})) {
                steps[count++] = PathStep{entry[1]};
            }

            FieldValue value(*allocator_);
            if (auto read =
                    PathRead(*registry_, access_, target,
                             PropertyPath{Span<const PathStep>(steps, count), path.keys}, value);
                !read) {
                return read;
            }

            values[leaf] = value.kind == ValueKind::Float32 ? value.float32 : value.float64;
        }

        return script_math::SlotsFromValues(mirror, values, slots)
                   ? Result<void>::Success()
                   : Result<void>::Failure(ErrorCode::TypeMismatch);
    }

    FieldValue value(*allocator_);
    if (auto read = PathRead(*registry_, access_, target, path, value); !read) {
        return read;
    }

    return ElementValueSlots(execution, type, value, slots, children);
}

Result<void> ScriptHost::ElementValueSlots(sparks::VmExecution& execution, const ValueType& type,
                                           const FieldValue& value, uint64* slots,
                                           Array<sparks::VmBuffer*>& children) noexcept {
    switch (ElementKindOf(type)) {
    case ElementKind::Scalar: {
        uint64 scalar[MaxValueSlots] = {};
        if (!ScalarsOf(type, value, scalar)) {
            return Result<void>::Failure(ErrorCode::TypeMismatch);
        }

        slots[0] = scalar[0];
        return Result<void>::Success();
    }
    case ElementKind::Soft:
        // 원소 `Soft<T>`에는 없음이 없고 에셋 단위다(12절 EI2f3·f6 — null·경로 있는 값은 계약
        // 위반).
        if (value.guid == Guid{} || value.string.ByteCount() != 0) {
            Log::Error(LogScriptHostContainer,
                       "An engine soft reference element is null or has an object path; a Sparks "
                       "Soft element cannot hold it");
            return Result<void>::Failure(ErrorCode::TypeMismatch);
        }

        AssetSlots(value.guid, slots[0], slots[1]);
        return Result<void>::Success();
    case ElementKind::Class:
        return ClassSlotsOf(value.guid, 1, slots);
    case ElementKind::Weak:
    case ElementKind::StrongRef: {
        auto encoded = ToVm(value.reference);
        if (!encoded) {
            return Result<void>::Failure(encoded.Error());
        }

        slots[0] = encoded.Value();
        return Result<void>::Success();
    }
    case ElementKind::String: {
        auto made = execution.NewString(value.string.View());
        if (!made) {
            return Result<void>::Failure(made.Error());
        }

        if (auto pushed = children.TryPushBack(made.Value()); !pushed) {
            execution.Release(made.Value());
            return pushed;
        }

        slots[0] = BufferBits(made.Value());
        return Result<void>::Success();
    }
    default:
        return Result<void>::Failure(ErrorCode::Unsupported);
    }
}

Result<void> ScriptHost::WriteElement(const PathTarget& target, PropertyPath path,
                                      const ValueType& type, uint32 layout,
                                      const uint64* slots) noexcept {
    const ElementKind kind = ElementKindOf(type);
    if (kind == ElementKind::Struct) {
        if (!path.keys.IsEmpty() || path.steps.Size() >= MaxPropertyPathSteps) {
            return Result<void>::Failure(ErrorCode::Unsupported);
        }

        PathStep steps[MaxPropertyPathSteps];
        for (usize index = 0; index < path.steps.Size(); ++index) {
            steps[index] = path.steps[index];
        }

        return WriteStructMembers(target, steps, path.steps.Size(), layout, *BufferOf(slots[0]));
    }

    if (kind == ElementKind::Tag) {
        return WriteTagElement(target, path, slots[0]);
    }

    if (kind == ElementKind::Math) {
        const script_math::MathMirror& mirror = *script_math::FindMathMirror(type.type);
        auto ids = MathLeafIds(mirror);
        if (!ids) {
            return Result<void>::Failure(ids.Error());
        }

        double values[script_math::MaxMathSlots] = {};
        if (!script_math::ValuesFromSlots(mirror, slots, values)) {
            return Result<void>::Failure(ErrorCode::TypeMismatch);
        }

        if (path.steps.Size() + script_math::MaxLeafDepth > MaxPropertyPathSteps) {
            return Result<void>::Failure(ErrorCode::CapacityExceeded);
        }

        PathStep steps[MaxPropertyPathSteps];
        for (usize index = 0; index < path.steps.Size(); ++index) {
            steps[index] = path.steps[index];
        }

        for (uint32 leaf = 0; leaf < mirror.slots; ++leaf) {
            const Guid* entry = ids.Value() + leaf * script_math::MaxLeafDepth;
            usize count = path.steps.Size();
            steps[count++] = PathStep{entry[0]};
            if (!(entry[1] == Guid{})) {
                steps[count++] = PathStep{entry[1]};
            }

            FieldValue component(*allocator_);
            if (mirror.narrow) {
                component.kind = ValueKind::Float32;
                component.float32 = static_cast<float>(values[leaf]);
            } else {
                component.kind = ValueKind::Float64;
                component.float64 = values[leaf];
            }

            if (auto written = PathWrite(
                    *registry_, access_, target,
                    PropertyPath{Span<const PathStep>(steps, count), path.keys}, component);
                !written) {
                return written;
            }
        }

        return Result<void>::Success();
    }

    FieldValue value(*allocator_);
    if (auto made = ElementValue(type, slots, value); !made) {
        return made;
    }

    return PathWrite(*registry_, access_, target, path, value);
}

Result<void> ScriptHost::ElementValue(const ValueType& type, const uint64* slots,
                                      FieldValue& out) noexcept {
    out.kind = type.kind;
    out.type = type.type;
    switch (ElementKindOf(type)) {
    case ElementKind::Scalar:
        return FromScalars(type, slots, out) ? Result<void>::Success()
                                             : Result<void>::Failure(ErrorCode::TypeMismatch);
    case ElementKind::Soft:
        out.guid = AssetOfSlots(slots[0], slots[1]);
        out.string.Clear();
        if (out.guid == Guid{}) {
            Log::Error(LogScriptHostContainer,
                       "Script Soft element without an asset is not a value the VM makes");
            return Result<void>::Failure(ErrorCode::TypeMismatch);
        }

        return Result<void>::Success();
    case ElementKind::Class:
        return ClassOfSlots(slots, 1, "a container element", out.guid)
                   ? Result<void>::Success()
                   : Result<void>::Failure(ErrorCode::TypeMismatch);
    case ElementKind::Weak:
    case ElementKind::StrongRef:
        out.reference = slots[0] != 0 && Observable(slots[0]) ? FromVm(slots[0]) : ObjectHandle{};
        return Result<void>::Success();
    case ElementKind::String:
        return out.string.TryAssign(sparks::VmStringOf(BufferOf(slots[0])));
    default:
        return Result<void>::Failure(ErrorCode::Unsupported);
    }
}

sparks::VmFaultKind ScriptHost::GetContainerField(sparks::VmHostCall& call, const Binding& binding,
                                                  ObjectHandle object) noexcept {
    const PathStep top{binding.member};
    const PropertyPath path{Span<const PathStep>(&top, 1)};
    const bool map = binding.value.kind == ValueKind::Map;
    const bool set = binding.value.kind == ValueKind::Set;
    auto count = PathCount(*registry_, access_, object, path);
    if (!count) {
        return Fault(call, binding, "read the field", count.Error());
    }

    uint8 valueBank = 0;
    uint8 valueSlots = 0;
    uint8 keyBank = 0;
    uint8 keySlots = 0;
    ElementShape(binding.element, valueBank, valueSlots);
    if (map) {
        ElementShape(binding.key, keyBank, keySlots);
    }

    const usize stride = usize(valueSlots) + keySlots;
    sparks::VmExecution& execution = call.Execution();
    Array<uint64> elements(*allocator_);
    Array<sparks::VmBuffer*> children(*allocator_);
    const auto release = [&]() noexcept {
        for (sparks::VmBuffer* child : children) {
            execution.Release(child);
        }
    };
    if (auto reserved = elements.TryResize(count.Value() * stride); !reserved) {
        call.Fail(reserved.Error());
        return sparks::VmFaultKind::None;
    }

    Result<void> read = Result<void>::Success();
    if (!map && !set) {
        for (usize index = 0; read && index < count.Value(); ++index) {
            const PathStep step{binding.member, static_cast<uint32>(index), PathSelector::Index};
            read = ReadElement(execution, object, PropertyPath{Span<const PathStep>(&step, 1)},
                               binding.element, binding.structLayout,
                               elements.Data() + index * stride, children);
            if (!read) {
                Log::Error(LogScriptHostContainer, "Engine field '{Member}' element {Index} failed",
                           binding.name, index);
            }
        }
    } else {
        Array<FieldValue> keys(*allocator_);
        read = PathReadKeys(*registry_, access_, object, path, keys);
        // 같은 소유 스레드라 키 수는 원소 수와 같다(다르면 0 slot이 남아 중복 key가 된다 — 계약
        // 위반).
        if (read && keys.Size() != count.Value()) {
            read = Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        for (usize index = 0; read && index < keys.Size() && index < count.Value(); ++index) {
            uint64* slots = elements.Data() + index * stride;
            // Set은 원소를 값 자리에 둔다(NewContainer — keySlots 0).
            const ValueType& keyType = map ? binding.key : binding.element;
            Array<uint8> wire(*allocator_);
            if (auto made = KeyWire(keys[index], wire); !made) {
                read = Result<void>::Failure(made.Error());
                break;
            }

            const PathKey key{keys[index].kind, wire.View()};
            const PathStep step{binding.member, 0, PathSelector::Key};
            const PropertyPath keyed{Span<const PathStep>(&step, 1), Span<const PathKey>(&key, 1)};
            // 키 slot: 값을 이미 읽었으므로 그 FieldValue에서 바꾼다.
            if (ElementKindOf(keyType) == ElementKind::String) {
                auto made = execution.NewString(keys[index].string.View());
                if (!made) {
                    read = Result<void>::Failure(made.Error());
                    break;
                }

                if (auto pushed = children.TryPushBack(made.Value()); !pushed) {
                    execution.Release(made.Value());
                    read = Result<void>::Failure(pushed.Error());
                    break;
                }

                slots[0] = BufferBits(made.Value());
            } else if (ElementKindOf(keyType) == ElementKind::Soft) {
                if (keys[index].guid == Guid{} || keys[index].string.ByteCount() != 0) {
                    Log::Error(LogScriptHostContainer,
                               "Engine field '{Member}' key {Index} is a soft reference that is "
                               "null or has an object path; a Sparks Soft key cannot hold it",
                               binding.name, index);
                    read = Result<void>::Failure(ErrorCode::TypeMismatch);
                    break;
                }

                AssetSlots(keys[index].guid, slots[0], slots[1]);
            } else if (ElementKindOf(keyType) == ElementKind::Class) {
                // 키 `Class<T>`는 이름 번호 하나다(23장 27.11절 g4d-D4 — ScalarsOf는 최상위 모양).
                if (auto numbered = ClassSlotsOf(keys[index].guid, 1, slots); !numbered) {
                    read = Result<void>::Failure(numbered.Error());
                    break;
                }
            } else {
                uint64 scalar[MaxValueSlots] = {};
                if (!ScalarsOf(keyType, keys[index], scalar)) {
                    read = Result<void>::Failure(ErrorCode::TypeMismatch);
                    break;
                }

                slots[0] = scalar[0];
            }

            if (map) {
                read = ReadElement(execution, object, keyed, binding.element, binding.structLayout,
                                   slots + keySlots, children);
            }
        }
    }

    if (!read) {
        release();
        Log::Error(LogScriptHostContainer,
                   "Engine container field '{Member}' could not be read into a script value "
                   "({Error}); the element log above names the element",
                   binding.name, ErrorCodeName(read.Error()));
        if (read.Error() == ErrorCode::OutOfMemory) {
            call.Fail(read.Error());
            return sparks::VmFaultKind::None;
        }

        return Fault(call, binding, "read the field", read.Error());
    }

    // Set은 원소를 값 자리에 둔다(NewContainer — keySlots 0). Buf 원소는 빌려 주므로 만든 것을
    // 성공·실패와 무관하게 놓는다(NewStruct의 소유 이전과 반대).
    const uint32 marker =
        sparks::EncodeContainerMarker(valueBank, valueSlots, map ? keyBank : 0, map ? keySlots : 0);
    auto made =
        execution.NewContainer(ContainerKindOf(binding.value.kind), marker, elements.View());
    release();
    if (!made) {
        if (made.Error() == ErrorCode::OutOfMemory) {
            call.Fail(made.Error());
            return sparks::VmFaultKind::None;
        }

        return Fault(call, binding, "make the container value", made.Error());
    }

    return call.PutBuffer(0, made.Value()) ? sparks::VmFaultKind::None
                                           : sparks::VmFaultKind::ContractViolation;
}

bool ScriptHost::ContainerShapeMatches(ValueKind kind, const ValueType& key,
                                       const ValueType& element, usize layout,
                                       const sparks::VmBuffer* value) noexcept {
    if (value == nullptr) {
        return true; // 빈 컨테이너
    }

    if (value->kind != ContainerKindOf(kind)) {
        return false;
    }

    if (value->count == 0) {
        return true;
    }

    const bool map = kind == ValueKind::Map;
    uint8 valueBank = 0;
    uint8 valueSlots = 0;
    uint8 keyBank = 0;
    uint8 keySlots = 0;
    ElementShape(element, valueBank, valueSlots);
    if (map) {
        ElementShape(key, keyBank, keySlots);
    }

    // VM의 Set은 원소를 key 자리에 둔다(LC5b2 — NewContainer도 Set 표지의 값 자리를 key로 옮긴다).
    const bool layoutMatches =
        kind == ValueKind::Set
            ? value->keyBank == valueBank && value->keySlots == valueSlots && value->valueSlots == 0
            : value->valueBank == valueBank && value->valueSlots == valueSlots &&
                  value->keyBank == keyBank && value->keySlots == keySlots;
    if (!layoutMatches) {
        return false;
    }

    // 버퍼를 가리키는 원소만 안을 본다(큰 수·수학 배열은 여기서 끝난다).
    const ElementKind kinds[] = {map ? ElementKindOf(key) : ElementKind::None,
                                 ElementKindOf(element)};
    const usize offsets[] = {0, keySlots};
    for (usize part = 0; part < 2; ++part) {
        if (kinds[part] != ElementKind::String && kinds[part] != ElementKind::Struct) {
            continue;
        }

        for (uint32 index = 0; index < value->count; ++index) {
            const sparks::VmBuffer* child =
                BufferOf(sparks::VmContainerElement(value, index)[offsets[part]]);
            const bool shaped =
                kinds[part] == ElementKind::String
                    ? child == nullptr || child->kind == sparks::VmBufferKind::String
                    : StructShapeMatches(child, layout);
            if (!shaped) {
                return false;
            }
        }
    }

    return true;
}

sparks::VmFaultKind ScriptHost::SetArrayArgument(sparks::VmHostCall& call, const Binding& binding,
                                                 FunctionCall& invocation, usize index,
                                                 const sparks::VmBuffer* value) noexcept {
    const ValueType& type = invocation.Function().Schema().parameters[index].element;
    const RuntimeArrayView* view = nullptr;
    void* array = nullptr;
    if (!invocation.ArrayArgument(index, view, array)) {
        return Fault(call, binding, "set an argument", ErrorCode::TypeMismatch);
    }

    const ElementKind kind = ElementKindOf(type);
    usize layout = 0;
    TypeLease structType;
    if (kind == ElementKind::Struct) {
        auto found = StructLayoutIndex(type.type);
        if (!found) {
            return Fault(call, binding, "lay out an array argument element", found.Error());
        }

        auto lease = registry_->Types().AcquireValueType(type.type, TypeKind::Struct);
        if (!lease) {
            return Fault(call, binding, "acquire an array argument element type", lease.Error());
        }

        layout = found.Value();
        structType = Move(lease.Value());
    }

    if (!ContainerShapeMatches(ValueKind::Array, ValueType{}, type, layout, value)) {
        return Fault(call, binding, "convert a script container value", ErrorCode::TypeMismatch);
    }

    const uint32 count = value == nullptr ? 0 : value->count;
    if (auto made = view->reset(array, count); !made) {
        return Fault(call, binding, "set an argument", made.Error());
    }

    const script_math::MathMirror* mirror =
        kind == ElementKind::Math ? script_math::FindMathMirror(type.type) : nullptr;
    FieldValue element(*allocator_);
    for (uint32 at = 0; at < count; ++at) {
        const uint64* slots = sparks::VmContainerElement(value, at);
        void* target = view->elementAt(array, at);
        Result<void> written = Result<void>::Success();
        if (kind == ElementKind::Struct) {
            // reset이 만든 기본값 원소에 대응 멤버만 쓴다(숨은 멤버는 기본값 — SetStructArgument와
            // 같다).
            PathStep steps[MaxPropertyPathSteps];
            written = WriteStructMembers(
                PathTarget::Value(structType, structType.Struct(), target, *allocator_), steps, 0,
                layout, *BufferOf(slots[0]));
        } else if (mirror != nullptr) {
            double values[script_math::MaxMathSlots] = {};
            if (script_math::ValuesFromSlots(*mirror, slots, values)) {
                mirror->toBox(values, target);
            } else {
                written = Result<void>::Failure(ErrorCode::TypeMismatch);
            }
        } else if (view->writeElement != nullptr) {
            written = ElementValue(type, slots, element);
            if (written) {
                written = view->writeElement(*registry_, access_, target, element, *allocator_);
            }
        } else {
            written = Result<void>::Failure(ErrorCode::Unsupported);
        }

        if (!written) {
            if (written.Error() != ErrorCode::OutOfMemory) {
                Log::Error(LogScriptHostContainer,
                           "Element {Element} of array argument {Argument} of engine function "
                           "'{Member}' could not be converted ({Error})",
                           at, index, binding.name, ErrorCodeName(written.Error()));
            }

            return Fault(call, binding, "set an argument", written.Error());
        }
    }

    return sparks::VmFaultKind::None;
}

sparks::VmFaultKind ScriptHost::SetContainerField(sparks::VmHostCall& call, const Binding& binding,
                                                  const PathTarget& target) noexcept {
    if (call.Buffers().Size() == 0) {
        return Fault(call, binding, "read the script value window", ErrorCode::InvalidArgument);
    }

    const sparks::VmBuffer* value = call.Buffers()[0];
    if (!ContainerShapeMatches(binding.value.kind, binding.key, binding.element,
                               binding.structLayout, value)) {
        return Fault(call, binding, "convert a script container value", ErrorCode::TypeMismatch);
    }

    const uint32 count = value == nullptr ? 0 : value->count;

    // 원소 수가 필드 상한을 넘으면 상자를 분리하기 전에 거부한다(B33 경고·값 유지 — 엔진의 데이터
    // 상한, 12절 EI2f6).
    if (binding.maxElements != 0 && count > binding.maxElements && IsConstructionTarget(target)) {
        Log::Error(LogScriptHostContainer,
                   "Script component argument '{Member}' has {Count} elements, over its limit "
                   "{Limit}",
                   binding.name, count, binding.maxElements);
        return Fault(call, binding, "write the field", ErrorCode::CapacityExceeded);
    }

    if (binding.maxElements != 0 && count > binding.maxElements) {
        Log::Warning(LogScriptHostContainer,
                     "Script assignment to engine field '{Member}' has {Count} elements, over its "
                     "limit {Limit}; the field keeps its value",
                     binding.name, count, binding.maxElements);
        return sparks::VmFaultKind::None;
    }

    // Registry 컨테이너(강한 참조·참조 struct 원소)는 상자로 분리할 수 없다(12절 EI2f6b).
    const ElementKind elementKind = ElementKindOf(binding.element);
    if (elementKind == ElementKind::StrongRef ||
        (elementKind == ElementKind::Struct && LayoutHasStrongReference(binding.structLayout))) {
        return WriteRegistryContainer(call, binding, target, value);
    }

    auto kind = FieldWriteKind(target, binding.member);
    if (!kind) {
        return Fault(call, binding, "write the field", kind.Error());
    }

    // 빈 컨테이너(null)도 넣는다 — Clear만 한다.
    AggregateSource source;
    source.containerWrite = true;
    source.container = value;
    return CommitAggregate(call, binding, target, (kind.Value() & SetterField) != 0, source);
}

Result<void> ScriptHost::FillContainer(const PathTarget& box, const Binding& binding,
                                       const sparks::VmBuffer* value) noexcept {
    const PathStep top{binding.member};
    if (auto cleared =
            PathClear(*registry_, access_, box, PropertyPath{Span<const PathStep>(&top, 1)});
        !cleared) {
        return cleared;
    }

    const bool map = binding.value.kind == ValueKind::Map;
    const bool set = binding.value.kind == ValueKind::Set;
    uint8 keyBank = 0;
    uint8 keySlots = 0;
    if (map) {
        ElementShape(binding.key, keyBank, keySlots);
    }

    const uint32 count = value == nullptr ? 0 : value->count;
    for (uint32 index = 0; index < count; ++index) {
        const uint64* slots = sparks::VmContainerElement(value, index);
        if (!map && !set) {
            const PathStep step{binding.member, index, PathSelector::Index};
            const PropertyPath path{Span<const PathStep>(&step, 1)};
            const ElementKind kind = ElementKindOf(binding.element);
            if (kind == ElementKind::Struct || kind == ElementKind::Math ||
                kind == ElementKind::Tag) {
                // aggregate 원소는 기본 원소를 넣은 뒤 멤버를 쓴다(숨은·ReadOnly 멤버는 기본값,
                // Tag는 저장 id 멤버).
                if (auto inserted = PathInsertElement(*registry_, access_, box, path, nullptr);
                    !inserted) {
                    return inserted;
                }

                if (auto written =
                        WriteElement(box, path, binding.element, binding.structLayout, slots);
                    !written) {
                    return written;
                }

                continue;
            }

            FieldValue element(*allocator_);
            if (auto made = ElementValue(binding.element, slots, element); !made) {
                return made;
            }

            if (auto inserted = PathInsertElement(*registry_, access_, box, path, &element);
                !inserted) {
                return inserted;
            }

            continue;
        }

        // Map 키·Set 원소: 경로 키로 넣는다(Set은 원소가 값 자리).
        FieldValue key(*allocator_);
        if (auto made = ElementValue(map ? binding.key : binding.element, slots, key); !made) {
            return made;
        }

        Array<uint8> wire(*allocator_);
        if (auto made = KeyWire(key, wire); !made) {
            return made;
        }

        const PathKey pathKey{key.kind, wire.View()};
        const PathStep step{binding.member, 0, PathSelector::Key};
        const PropertyPath keyed{Span<const PathStep>(&step, 1), Span<const PathKey>(&pathKey, 1)};
        // Set 원소와 aggregate 값(수학 미러)의 Map 항목은 키를 넣는다. 단일 값 Map 항목은 경로
        // 쓰기가 넣기·교체를 함께 한다(PropertyPath.h — Sparks `m[k] = v`).
        const bool aggregateValue = map && (ElementKindOf(binding.element) == ElementKind::Math ||
                                            ElementKindOf(binding.element) == ElementKind::Tag);
        if (!map || aggregateValue) {
            if (auto inserted = PathInsertKey(*registry_, access_, box, keyed); !inserted) {
                return Result<void>::Failure(inserted.Error());
            }
        }

        if (map) {
            if (auto written = WriteElement(box, keyed, binding.element, binding.structLayout,
                                            slots + keySlots);
                !written) {
                return written;
            }
        }
    }

    return Result<void>::Success();
}

sparks::VmFaultKind ScriptHost::WriteRegistryContainer(sparks::VmHostCall& call,
                                                       const Binding& binding,
                                                       const PathTarget& target,
                                                       const sparks::VmBuffer* value) noexcept {
    // 모든 원소를 미리 검증한 뒤 통지 묶음 하나 안에서 객체 경로로 Clear 뒤 넣는다(12절 EI2f6b —
    // f5f 참조 struct와 같은 논리). 검증: 참조는 살아 있으면 원소 기대 클래스, 참조 struct 원소는
    // CheckStructReferences, 키·단일 값은 ElementValue.
    const bool map = binding.value.kind == ValueKind::Map;
    const ElementKind kind = ElementKindOf(binding.element);
    uint8 keyBank = 0;
    uint8 keySlots = 0;
    if (map) {
        ElementShape(binding.key, keyBank, keySlots);
    }

    const uint32 count = value == nullptr ? 0 : value->count;
    for (uint32 index = 0; index < count; ++index) {
        const uint64* slots = sparks::VmContainerElement(value, index);
        Result<void> checked = Result<void>::Success();
        if (map) {
            FieldValue key(*allocator_);
            checked = ElementValue(binding.key, slots, key);
        }

        const uint64* element = slots + keySlots;
        if (checked && kind == ElementKind::StrongRef && element[0] != 0 &&
            Observable(element[0]) && binding.element.type != TypeId{}) {
            auto lease = registry_->AcquireType(access_, FromVm(element[0]));
            // interface 대상은 구현 표다(12절 EI2f10 f10-D6).
            if (!lease || (!lease.Value().IsA(binding.element.type) &&
                           !lease.Value().Implements(binding.element.type))) {
                checked = Result<void>::Failure(ErrorCode::TypeMismatch);
            }
        } else if (checked && kind == ElementKind::Struct) {
            checked = CheckStructReferences(binding.structLayout, *BufferOf(element[0]));
        }

        if (!checked) {
            Log::Error(LogScriptHostContainer,
                       "Script value for engine field '{Member}' element {Index} cannot be written",
                       binding.name, index);
            return Fault(call, binding, "convert a script container value", checked.Error());
        }
    }

    // setter·객체 밖 Registry 컨테이너 필드는 받지 않는다(CN2b 등록 거부 — 방어).
    if (auto writeKind = FieldWriteKind(target, binding.member);
        !writeKind || (writeKind.Value() & SetterField) != 0) {
        return Fault(call, binding, "write the field",
                     writeKind ? ErrorCode::Unsupported : writeKind.Error());
    }

    // 비우기는 파괴 요청된 owner에도 되지만 넣기는 Alive가 필요하다 — Clear 전에 본다(넣기 실패로
    // 필드가 빈 채로 남지 않게). staged 객체(EI2f9 재생)는 공개 전이라 통지 묶음도 없다.
    const bool staged = IsConstructionTarget(target);
    if (!staged) {
        auto lifecycle = registry_->InspectLifecycle(access_, target.Object());
        if (!lifecycle || lifecycle.Value() != ObjectLifecycle::Alive) {
            return Fault(call, binding, "write the field", ErrorCode::Destroyed);
        }
    }

    // ObjectRefMap 값은 키 경로 쓰기가 넣기·교체를 함께 한다(PropertyPath의 Map 항목 규칙 —
    // Registry Map도 같다).
    Result<NotifyGroup> group = Result<NotifyGroup>::Failure(ErrorCode::Unsupported);
    if (!staged) {
        group = registry_->BeginNotifyGroup(access_);
        if (!group) {
            return Fault(call, binding, "write the field", group.Error());
        }
    }

    const PathStep top{binding.member};
    Result<void> written =
        PathClear(*registry_, access_, target, PropertyPath{Span<const PathStep>(&top, 1)});
    for (uint32 index = 0; written && index < count; ++index) {
        const uint64* slots = sparks::VmContainerElement(value, index);
        if (map) {
            FieldValue key(*allocator_);
            Array<uint8> wire(*allocator_);
            written = ElementValue(binding.key, slots, key);
            if (written) {
                written = KeyWire(key, wire);
            }

            if (written) {
                const PathKey pathKey{key.kind, wire.View()};
                const PathStep step{binding.member, 0, PathSelector::Key};
                written = WriteElement(
                    target,
                    PropertyPath{Span<const PathStep>(&step, 1), Span<const PathKey>(&pathKey, 1)},
                    binding.element, binding.structLayout, slots + keySlots);
            }

            continue;
        }

        const PathStep step{binding.member, index, PathSelector::Index};
        const PropertyPath path{Span<const PathStep>(&step, 1)};
        if (kind == ElementKind::Struct) {
            written = PathInsertElement(*registry_, access_, target, path, nullptr);
            if (written) {
                written = WriteElement(target, path, binding.element, binding.structLayout, slots);
            }

            continue;
        }

        FieldValue element(*allocator_);
        written = ElementValue(binding.element, slots, element);
        if (written) {
            written = PathInsertElement(*registry_, access_, target, path, &element);
        }
    }

    if (!staged) {
        group.Value().End();
    }
    if (written) {
        return sparks::VmFaultKind::None;
    }

    // 미리 검증한 뒤 남는 실패(원소 버퍼 성장 OOM·재진입 Busy·관찰자 Registry의 참조 키 예약 —
    // 12절 한계)는 Clear 뒤라 옛 원소가 지워지고 새 원소 일부만 남는다.
    Log::Error(LogScriptHostContainer,
               "Script assignment to engine reference container field '{Member}' failed ({Error}); "
               "the field's old elements were cleared and only some new elements were written",
               binding.name, ErrorCodeName(written.Error()));
    return Fault(call, binding, "write the field", written.Error());
}

sparks::VmFaultKind ScriptHost::WriteArrayResult(sparks::VmHostCall& call, const Binding& binding,
                                                 const FunctionCall& invocation) noexcept {
    const ValueType& type = invocation.Function().Schema().result.element;
    const RuntimeArrayView* view = nullptr;
    const void* array = nullptr;
    if (!invocation.ArrayResult(view, array)) {
        return Fault(call, binding, "read the result", ErrorCode::TypeMismatch);
    }

    sparks::VmExecution& execution = call.Execution();
    const ElementKind kind = ElementKindOf(type);
    uint8 bank = 0;
    uint8 stride = 0;
    ElementShape(type, bank, stride);
    const usize count = view->size(array);
    Array<uint64> elements(*allocator_);
    Array<sparks::VmBuffer*> children(*allocator_);
    const auto release = [&]() noexcept {
        for (sparks::VmBuffer* child : children) {
            execution.Release(child);
        }
    };
    Result<void> read = elements.TryResize(count * stride);
    auto layout = kind == ElementKind::Struct ? StructLayoutIndex(type.type)
                                              : Result<usize>::Failure(ErrorCode::NotFound);
    auto lease = kind == ElementKind::Struct
                     ? registry_->Types().AcquireValueType(type.type, TypeKind::Struct)
                     : Result<TypeLease>::Failure(ErrorCode::NotFound);
    if (read && kind == ElementKind::Struct && (!layout || !lease)) {
        read = Result<void>::Failure(ErrorCode::TypeMismatch);
    }

    for (usize index = 0; read && index < count; ++index) {
        const void* element = view->at(array, index);
        uint64* slots = elements.Data() + index * stride;
        if (kind == ElementKind::Struct) {
            auto made = StructBufferOf(execution,
                                       PathTarget::Value(lease.Value(), lease.Value().Struct(),
                                                         const_cast<void*>(element), *allocator_),
                                       layout.Value());
            if (!made) {
                read = Result<void>::Failure(made.Error());
                break;
            }

            if (auto pushed = children.TryPushBack(made.Value()); !pushed) {
                execution.Release(made.Value());
                read = Move(pushed);
                break;
            }

            slots[0] = BufferBits(made.Value());
        } else if (kind == ElementKind::Math) {
            const script_math::MathMirror& mirror = *script_math::FindMathMirror(type.type);
            double values[script_math::MaxMathSlots] = {};
            mirror.fromBox(element, values);
            if (!script_math::SlotsFromValues(mirror, values, slots)) {
                read = Result<void>::Failure(ErrorCode::TypeMismatch);
            }
        } else if (view->readElement != nullptr) {
            FieldValue value(*allocator_);
            read = view->readElement(element, value);
            if (read) {
                read = ElementValueSlots(execution, type, value, slots, children);
            }
        } else {
            read = Result<void>::Failure(ErrorCode::Unsupported);
        }
    }

    if (!read) {
        release();
        if (read.Error() == ErrorCode::OutOfMemory) {
            call.Fail(read.Error());
            return sparks::VmFaultKind::None;
        }

        Log::Error(LogScriptHostContainer,
                   "Engine function '{Member}' returned an array that could not be converted into "
                   "a script value ({Error})",
                   binding.name, ErrorCodeName(read.Error()));
        return Fault(call, binding, "convert the result", read.Error());
    }

    auto made =
        execution.NewContainer(sparks::VmBufferKind::Array,
                               sparks::EncodeContainerMarker(bank, stride, 0, 0), elements.View());
    release(); // Buf 원소는 빌려 주었다(컨테이너가 참조를 더했다)
    if (!made) {
        if (made.Error() == ErrorCode::OutOfMemory) {
            call.Fail(made.Error());
            return sparks::VmFaultKind::None;
        }

        return Fault(call, binding, "make the container value", made.Error());
    }

    return call.PutBuffer(0, made.Value()) ? sparks::VmFaultKind::None
                                           : sparks::VmFaultKind::ContractViolation;
}

sparks::VmFaultKind ScriptHost::WriteEmptyArray(sparks::VmHostCall& call,
                                                const ValueType& element) noexcept {
    uint8 bank = 0;
    uint8 stride = 0;
    ElementShape(element, bank, stride);
    auto made = call.Execution().NewContainer(sparks::VmBufferKind::Array,
                                              sparks::EncodeContainerMarker(bank, stride, 0, 0),
                                              Span<const uint64>());
    if (!made) {
        call.Fail(made.Error());
        return sparks::VmFaultKind::None;
    }

    return call.PutBuffer(0, made.Value()) ? sparks::VmFaultKind::None
                                           : sparks::VmFaultKind::ContractViolation;
}

} // namespace rocks
