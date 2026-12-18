#include "TypeRegistryInterfaces.h"

#include <Base/PlacementNew.h>

// interface 구현 표의 등록 검사·복사다(Docs/Design/InterfaceReflection.ko.md IR-D5). TypeRegistry::
// Register가 잠금 밖에서 ValidateInterfaceList로 모양을, 잠금 안에서 InheritsInterfaces로 base
// 표와 interface 레코드를 보고, 레코드를 채울 때 CopyInterfaces를 부른다.
namespace rocks::detail {

namespace {

constexpr usize AlignInterfaceOffset(usize value, usize alignment) noexcept {
    return (value + alignment - 1) & ~(alignment - 1);
}

bool SameImplementation(const InterfaceImplSchema& left,
                        const InterfaceImplSchema& right) noexcept {
    if (left.interfaceType != right.interfaceType || left.thisOffset != right.thisOffset ||
        left.flags != right.flags || left.slots.Size() != right.slots.Size()) {
        return false;
    }

    for (usize index = 0; index < left.slots.Size(); ++index) {
        if (left.slots[index] != right.slots[index]) {
            return false;
        }
    }

    return true;
}

} // namespace

usize InterfaceBlockLayout::Place(usize offset) noexcept {
    schemaOffset = AlignInterfaceOffset(offset, alignof(InterfaceImplSchema));
    slotsOffset =
        AlignInterfaceOffset(schemaOffset + count * sizeof(InterfaceImplSchema), alignof(Guid));
    typesOffset = AlignInterfaceOffset(slotsOffset + slotCount * sizeof(Guid), alignof(void*));
    return typesOffset + count * sizeof(void*);
}

Result<InterfaceBlockLayout> ValidateInterfaceList(const TypeSchema& schema,
                                                   const RuntimeTypeOps& ops) noexcept {
    InterfaceBlockLayout layout;
    layout.count = schema.interfaces.Size();
    if (layout.count > MaxClassInterfaces) {
        return Result<InterfaceBlockLayout>::Failure(ErrorCode::CapacityExceeded);
    }

    // offset은 Object 하위 객체 기준이라 음수일 수 있다. 등록 때는 저장소 안 Object 위치
    // (TypeLease::ObjectOffset)를 아직 모르므로 크기로만 느슨하게 막고, 첫 객체 생성이 저장소 기준
    // 범위를 확인한다(TypeLease::RecordObjectOffset).
    //
    // ScriptImplemented 항목(Sparks 클래스 구현 — ScriptRuntime 45장 e-D2)은 C++ 하위 객체가 없어
    // offset이 0이고, interface 호출이 host로 가야 하므로 외부 instance의 invoke·overrides가 있어야
    // 한다.
    const int64 size = static_cast<int64>(ops.size);
    constexpr uint32 KnownFlags = static_cast<uint32>(InterfaceImplFlags::ScriptImplemented);
    const bool scriptCallable =
        ops.externalInstance.invoke != nullptr && ops.externalInstance.overrides != nullptr;
    for (usize index = 0; index < layout.count; ++index) {
        const InterfaceImplSchema& entry = schema.interfaces[index];
        if (entry.interfaceType == TypeId{} || (entry.flags & ~KnownFlags) != 0 ||
            entry.thisOffset <= -size || entry.thisOffset >= size) {
            return Result<InterfaceBlockLayout>::Failure(ErrorCode::InvalidArgument);
        }

        const bool scripted = (entry.flags & KnownFlags) != 0;
        if (scripted && (entry.thisOffset != 0 || !scriptCallable)) {
            return Result<InterfaceBlockLayout>::Failure(ErrorCode::InvalidArgument);
        }

        for (const Guid& slot : entry.slots) {
            if (slot == Guid{}) {
                return Result<InterfaceBlockLayout>::Failure(ErrorCode::InvalidArgument);
            }
        }

        for (usize previous = 0; previous < index; ++previous) {
            if (schema.interfaces[previous].interfaceType == entry.interfaceType) {
                return Result<InterfaceBlockLayout>::Failure(ErrorCode::InvalidArgument);
            }
        }

        layout.slotCount += entry.slots.Size();
    }

    return Result<InterfaceBlockLayout>::Success(layout);
}

bool InheritsInterfaces(const TypeSchema& base, const TypeSchema& derived) noexcept {
    if (base.interfaces.Size() > derived.interfaces.Size()) {
        return false;
    }

    for (usize index = 0; index < base.interfaces.Size(); ++index) {
        if (!SameImplementation(base.interfaces[index], derived.interfaces[index])) {
            return false;
        }
    }

    return true;
}

void CopyInterfaces(const InterfaceBlockLayout& layout, uint8* block, const TypeSchema& schema,
                    Span<const InterfaceImplSchema>& interfaces) noexcept {
    auto* copied = reinterpret_cast<InterfaceImplSchema*>(block + layout.schemaOffset);
    auto* slots = reinterpret_cast<Guid*>(block + layout.slotsOffset);
    usize next = 0;
    for (usize index = 0; index < layout.count; ++index) {
        const InterfaceImplSchema& entry = schema.interfaces[index];
        Guid* first = slots + next;
        for (const Guid& slot : entry.slots) {
            ::new (slots + next++) Guid(slot);
        }

        ::new (copied + index) InterfaceImplSchema{
            entry.interfaceType, entry.thisOffset, {first, entry.slots.Size()}, entry.flags};
    }

    interfaces = {copied, layout.count};
}

} // namespace rocks::detail
