#include <ScriptRuntime/ScriptHost.h>

#include "ScriptMath.h"

#include <Base/NumericLimits.h>
#include <Core/Error.h>
#include <Object/ObjectRegistry.h>
#include <Object/PathTarget.h>
#include <Object/PropertyPath.h>
#include <Object/RuntimeTypeOps.h>
#include <Object/TypeRegistry.h>
#include <SparksVm/Vm.h>

// ScriptHost의 엔진 struct 배치·값 그림·NEWS 기본값이다(Docs/Design/ScriptRuntime.ko.md 12절
// EI2f5b): struct 스키마로 멤버 배치(bank·slot·절대 위치)를 만들고, 값은 경로로 읽어
// 그림(Scalar·Ref slot과 Buf 자식 묘사)에 둔 뒤 VM 버퍼로 만든다. 기본값 그림은 struct 타입마다 한
// 번 만든다.
namespace rocks {

namespace {

constexpr uint8 StructScalarBank = 0;
constexpr uint8 StructRefBank = 1;
constexpr uint8 StructBufBank = 2;

// 멤버 값 형식의 VM bank·slot 수다(컴파일러 IrBuilder Layout과 같다 — 링크가 대조한다). 대응이
// 없으면 거짓이다(배치에서 뺀다).
bool MemberShape(const ValueType& value, uint8& bank, uint8& slots) noexcept {
    switch (value.kind) {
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
        bank = StructScalarBank;
        slots = 1;
        return true;
    case ValueKind::SoftObjectReference:
        bank = StructScalarBank;
        slots = 3;
        return true;
    case ValueKind::ObjectReference:
    case ValueKind::WeakObjectReference:
        bank = StructRefBank;
        slots = 1;
        return true;
    case ValueKind::Utf8String:
        bank = StructBufBank;
        slots = 1;
        return true;
    case ValueKind::Struct: {
        const script_math::MathMirror* mirror = script_math::FindMathMirror(value.type);
        bank = mirror != nullptr ? StructScalarBank : StructBufBank;
        slots = mirror != nullptr ? mirror->slots : 1;
        return true;
    }
    default:
        return false;
    }
}

} // namespace

Result<usize> ScriptHost::StructLayoutIndex(TypeId type) noexcept {
    for (usize index = 0; index < structLayouts_.Size(); ++index) {
        if (structLayouts_[index].type == type) {
            return Result<usize>::Success(index);
        }
    }

    auto lease = registry_->Types().AcquireValueType(type, TypeKind::Struct);
    if (!lease) {
        return Result<usize>::Failure(lease.Error());
    }

    // Registry 컨테이너를 담은 struct는 값 경로의 시작 위치가 될 수 없어(PathTarget::Value —
    // NoPathAccess) 기본값·필드 읽기를 할 수 없다 — 묶을 때 거부한다(컨테이너 멤버는 f6).
    if (lease.Value().Struct().ContainsReferenceArray()) {
        return Result<usize>::Failure(ErrorCode::Unsupported);
    }

    // 스키마 필드 순으로 bank별 수를 센 뒤 절대 위치를 준다(Ref는 Scalar 수부터, Buf는 Scalar 수 +
    // Ref 수부터 — VmHostBinding::offset). 생성 스키마는 기반 struct 필드를 앞에 펼쳐 담는다
    // (StructInheritance_SchemaFlattensBaseFields).
    const Span<const FieldSchema> fields = lease.Value().Schema().fields;
    StructLayout layout;
    layout.type = type;
    layout.firstMember = static_cast<uint32>(structMembers_.Size());
    uint32 counts[sparks::BytecodeBankCount] = {};
    for (const FieldSchema& field : fields) {
        uint8 bank = 0;
        uint8 slots = 0;
        if (MemberShape(field.value, bank, slots)) {
            counts[bank] += slots;
        }
    }

    const uint32 total = counts[0] + counts[1] + counts[2];
    if (total == 0) {
        // NEWS는 0 slot 엔진 struct를 계약 위반으로 본다(SparksVm 6.5절) — 묶지 않는다.
        return Result<usize>::Failure(ErrorCode::Unsupported);
    }

    if (total > NumericLimits<uint16>::Max()) {
        return Result<usize>::Failure(ErrorCode::CapacityExceeded);
    }

    if (auto reserved = structMembers_.TryReserve(structMembers_.Size() + fields.Size());
        !reserved) {
        return Result<usize>::Failure(reserved.Error());
    }

    uint32 next[sparks::BytecodeBankCount] = {0, counts[0], counts[0] + counts[1]};
    for (const FieldSchema& field : fields) {
        StructMember member;
        if (!MemberShape(field.value, member.bank, member.slots)) {
            continue;
        }

        member.field = field.id;
        member.value = field.value;
        member.offset = static_cast<uint16>(next[member.bank]);
        next[member.bank] += member.slots;
        static_cast<void>(structMembers_.TryPushBack(member)); // 예약했다
        ++layout.memberCount;
    }

    for (uint32 bank = 0; bank < sparks::BytecodeBankCount; ++bank) {
        layout.slots[bank] = static_cast<uint16>(counts[bank]);
    }

    if (auto pushed = structLayouts_.TryPushBack(layout); !pushed) {
        static_cast<void>(structMembers_.TryRemoveAt(layout.firstMember, layout.memberCount));
        return Result<usize>::Failure(pushed.Error());
    }

    return Result<usize>::Success(structLayouts_.Size() - 1);
}

const ScriptHost::StructMember* ScriptHost::FindStructMember(usize layout,
                                                             Guid field) const noexcept {
    const StructLayout& entry = structLayouts_[layout];
    for (uint32 index = 0; index < entry.memberCount; ++index) {
        const StructMember& member = structMembers_[entry.firstMember + index];
        if (member.field == field) {
            return &member;
        }
    }

    return nullptr;
}

Result<uint32> ScriptHost::BuildImage(const PathTarget& target, PathStep* steps, usize depth,
                                      usize layout) noexcept {
    using Out = Result<uint32>;
    if (depth + 1 + script_math::MaxLeafDepth > MaxPropertyPathSteps) {
        return Out::Failure(ErrorCode::CapacityExceeded);
    }

    // 그림 자리를 먼저 잡는다(배열은 늘어나며 옮겨질 수 있으므로 아래는 번호로만 쓴다).
    const uint32 scalarRefSlots =
        uint32(structLayouts_[layout].slots[0]) + structLayouts_[layout].slots[1];
    const uint32 childCount = structLayouts_[layout].slots[2];
    StructImage image;
    image.layout = static_cast<uint32>(layout);
    image.firstSlot = static_cast<uint32>(imageSlots_.Size());
    image.firstChild = static_cast<uint32>(imageChildren_.Size());
    if (auto slots = imageSlots_.TryResize(imageSlots_.Size() + scalarRefSlots); !slots) {
        return Out::Failure(slots.Error());
    }

    if (auto children = imageChildren_.TryResize(imageChildren_.Size() + childCount); !children) {
        return Out::Failure(children.Error());
    }

    if (auto pushed = images_.TryPushBack(image); !pushed) {
        return Out::Failure(pushed.Error());
    }

    const uint32 index = static_cast<uint32>(images_.Size() - 1);
    const uint32 memberCount = structLayouts_[layout].memberCount;
    for (uint32 at = 0; at < memberCount; ++at) {
        const StructMember member = structMembers_[structLayouts_[layout].firstMember + at];
        steps[depth] = PathStep{member.field};
        const PropertyPath memberPath{Span<const PathStep>(steps, depth + 1)};
        if (member.bank == StructBufBank) {
            const uint32 child = member.offset - scalarRefSlots;
            if (member.value.kind == ValueKind::Utf8String) {
                FieldValue value(*allocator_);
                if (auto read = PathRead(*registry_, access_, target, memberPath, value); !read) {
                    return Out::Failure(read.Error());
                }

                if (auto pushed = imageStrings_.TryPushBack(Move(value.string)); !pushed) {
                    return Out::Failure(pushed.Error());
                }

                imageChildren_[image.firstChild + child] =
                    ImageChild{ImageChildKind::String, uint32(imageStrings_.Size() - 1)};
                continue;
            }

            auto nested = StructLayoutIndex(member.value.type);
            if (!nested) {
                return Out::Failure(nested.Error());
            }

            auto built = BuildImage(target, steps, depth + 1, nested.Value());
            if (!built) {
                return built;
            }

            imageChildren_[image.firstChild + child] =
                ImageChild{ImageChildKind::Struct, built.Value()};
            continue;
        }

        uint64* slots = imageSlots_.Data() + image.firstSlot + member.offset;
        const script_math::MathMirror* mirror = member.value.kind == ValueKind::Struct
                                                    ? script_math::FindMathMirror(member.value.type)
                                                    : nullptr;
        if (mirror != nullptr) {
            // 수학 미러 멤버: "멤버 접두 + 미러 잎" 경로(12절 EI2f5 — EI2f4 잎 일반화).
            auto ids = MathLeafIds(*mirror);
            if (!ids) {
                return Out::Failure(ids.Error());
            }

            double values[script_math::MaxMathSlots] = {};
            for (uint32 leaf = 0; leaf < mirror->slots; ++leaf) {
                const Guid* entry = ids.Value() + leaf * script_math::MaxLeafDepth;
                usize count = depth + 1;
                steps[count++] = PathStep{entry[0]};
                if (!(entry[1] == Guid{})) {
                    steps[count++] = PathStep{entry[1]};
                }

                FieldValue value(*allocator_);
                auto read = PathRead(*registry_, access_, target,
                                     PropertyPath{Span<const PathStep>(steps, count)}, value);
                if (!read) {
                    return Out::Failure(read.Error());
                }

                values[leaf] = value.kind == ValueKind::Float32 ? value.float32 : value.float64;
            }

            if (!script_math::SlotsFromValues(*mirror, values, slots)) {
                return Out::Failure(ErrorCode::InvalidArgument);
            }

            continue;
        }

        FieldValue value(*allocator_);
        if (auto read = PathRead(*registry_, access_, target, memberPath, value); !read) {
            return Out::Failure(read.Error());
        }

        if (member.bank == StructRefBank) {
            auto encoded = ToVm(value.reference);
            if (!encoded) {
                return Out::Failure(encoded.Error());
            }

            slots[0] = encoded.Value();
            continue;
        }

        uint64 scalar[MaxValueSlots] = {};
        if (!ScalarsOf(member.value, value, scalar)) {
            return Out::Failure(ErrorCode::InvalidArgument);
        }

        for (uint32 slot = 0; slot < member.slots; ++slot) {
            slots[slot] = scalar[slot];
        }
    }

    return Out::Success(index);
}

Result<sparks::VmBuffer*> ScriptHost::MaterializeChild(sparks::VmExecution& execution, uint32 image,
                                                       uint32 index) noexcept {
    const ImageChild child = imageChildren_[images_[image].firstChild + index];
    switch (child.kind) {
    case ImageChildKind::String:
        return execution.NewString(imageStrings_[child.index].View());
    case ImageChildKind::Struct:
        return MaterializeImage(execution, child.index);
    default:
        return Result<sparks::VmBuffer*>::Success(nullptr);
    }
}

Result<sparks::VmBuffer*> ScriptHost::MaterializeImage(sparks::VmExecution& execution,
                                                       uint32 image) noexcept {
    using Out = Result<sparks::VmBuffer*>;
    const StructImage entry = images_[image];
    const StructLayout& layout = structLayouts_[entry.layout];
    const uint32 scalars = layout.slots[0];
    const uint32 refs = layout.slots[1];
    const uint32 childCount = layout.slots[2];
    Array<sparks::VmBuffer*> children(*allocator_);
    if (auto reserved = children.TryReserve(childCount); !reserved) {
        return Out::Failure(reserved.Error());
    }

    for (uint32 index = 0; index < childCount; ++index) {
        auto child = MaterializeChild(execution, image, index);
        if (!child) {
            // 아직 부모에 넣지 않은 자식을 놓는다(부모는 만들지 않는다).
            for (sparks::VmBuffer* made : children) {
                execution.Release(made);
            }

            return child;
        }

        static_cast<void>(children.TryPushBack(child.Value())); // 예약했다
    }

    // NewStruct는 실패해도 자식을 넘겨받는다.
    const uint64* slots = imageSlots_.Data() + entry.firstSlot;
    return execution.NewStruct(Span<const uint64>(slots, scalars),
                               Span<const uint64>(slots + scalars, refs), children.View());
}

void ScriptHost::TruncateImages(const usize (&sizes)[4]) noexcept {
    // 끝 구간 제거는 실패하지 않는다(범위 안 — capacity 유지).
    if (images_.Size() > sizes[0]) {
        static_cast<void>(images_.TryRemoveAt(sizes[0], images_.Size() - sizes[0]));
    }

    if (imageSlots_.Size() > sizes[1]) {
        static_cast<void>(imageSlots_.TryRemoveAt(sizes[1], imageSlots_.Size() - sizes[1]));
    }

    if (imageChildren_.Size() > sizes[2]) {
        static_cast<void>(imageChildren_.TryRemoveAt(sizes[2], imageChildren_.Size() - sizes[2]));
    }

    if (imageStrings_.Size() > sizes[3]) {
        static_cast<void>(imageStrings_.TryRemoveAt(sizes[3], imageStrings_.Size() - sizes[3]));
    }
}

sparks::VmFaultKind ScriptHost::InitializeStruct(sparks::VmHostCall& call) noexcept {
    if (call.Binding() >= bindings_.Size() ||
        bindings_[call.Binding()].kind != sparks::BytecodeRefKind::Type) {
        return sparks::VmFaultKind::ContractViolation;
    }

    const Binding& binding = bindings_[call.Binding()];
    auto layout = StructLayoutIndex(binding.owner);
    if (!layout) {
        return Fault(call, binding, "lay out the engine struct", layout.Error());
    }

    // schema 기본값 그림은 struct 타입마다 한 번 만든다(기본 생성한 값에서 멤버를 읽는다).
    if (structLayouts_[layout.Value()].defaults == NoImage) {
        auto lease = registry_->Types().AcquireValueType(binding.owner, TypeKind::Struct);
        if (!lease) {
            return Fault(call, binding, "acquire the engine struct", lease.Error());
        }

        const RuntimeStructOps& ops = lease.Value().StructOps();
        auto storage = allocator_->Allocate(ops.size, ops.alignment);
        if (!storage) {
            return Fault(call, binding, "make the default value", storage.Error());
        }

        ops.construct(storage.Value(), *allocator_);
        const usize sizes[] = {images_.Size(), imageSlots_.Size(), imageChildren_.Size(),
                               imageStrings_.Size()};
        PathStep steps[MaxPropertyPathSteps];
        auto built = BuildImage(
            PathTarget::Value(lease.Value(), lease.Value().Struct(), storage.Value(), *allocator_),
            steps, 0, layout.Value());
        ops.destroy(storage.Value());
        static_cast<void>(allocator_->Deallocate(storage.Value()));
        if (!built) {
            TruncateImages(sizes);
            return Fault(call, binding, "read the default value", built.Error());
        }

        structLayouts_[layout.Value()].defaults = built.Value();
    }

    const StructLayout& entry = structLayouts_[layout.Value()];
    const StructImage image = images_[entry.defaults];
    if (call.Scalars().Size() != entry.slots[0] || call.Refs().Size() != entry.slots[1] ||
        call.StructBuffer() == nullptr) {
        return Fault(call, binding, "fill the new struct", ErrorCode::InvalidArgument);
    }

    for (uint32 slot = 0; slot < entry.slots[0]; ++slot) {
        call.Scalars()[slot] = imageSlots_[image.firstSlot + slot];
    }

    for (uint32 slot = 0; slot < entry.slots[1]; ++slot) {
        call.Refs()[slot] = imageSlots_[image.firstSlot + entry.slots[0] + slot];
    }

    for (uint32 index = 0; index < entry.slots[2]; ++index) {
        auto child = MaterializeChild(call.Execution(), entry.defaults, index);
        if (!child) {
            return Fault(call, binding, "make a default member", child.Error());
        }

        if (!call.Execution().SetStructChild(call.StructBuffer(), index, child.Value())) {
            return Fault(call, binding, "fill the new struct", ErrorCode::InvalidArgument);
        }
    }

    return sparks::VmFaultKind::None;
}

} // namespace rocks
