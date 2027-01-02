#include "ChannelPortPins.h"

#include "PlumeConditionalOperator.h"
#include "PlumePortVmShared.h"

#include <Core/Error.h>
#include <Platform/Memory.h>
#include <Plume/PlumeTypeLayout.h>
#include <Plume/PlumeTypeRegistry.h>

// 채널 포트 가변 핀의 VM ↔ 채널 성분 맞추기다(Docs/Design/Plume/12-GameplayIntegration/
// 12.15-Pu11c1ChannelPorts.ko.md 12.15.5·12.15.6절 값 변환).
namespace rocks {

namespace {

namespace vm = plume_port_vm;

// struct 성분을 펼칠 때의 최대 깊이다(채널 layout과 같다).
constexpr uint32 PinMaxStructDepth = 16;

// 핀 타입 성분 하나다(선언 차례).
struct PinLeaf {
    ChannelPinValue value = ChannelPinValue::Float;
    uint8 axis = 0;
};

Result<void> PushLeaves(Array<PinLeaf>& leaves, ChannelPinValue value, uint32 count) noexcept {
    for (uint32 index = 0; index < count; ++index) {
        PinLeaf leaf;
        leaf.value = value;
        leaf.axis = value == ChannelPinValue::Position ? static_cast<uint8>(index) : 0;
        if (auto pushed = leaves.TryPushBack(leaf); !pushed) {
            return pushed;
        }
    }

    return Result<void>::Success();
}

// 타입의 성분을 선언 차례로 펼친다. 채널에 둘 수 없는 성분(half·matrix)이 있으면 channelable이
// 거짓이 된다(VM 수는 레이아웃이 센다).
Result<void> AppendLeaves(Array<PinLeaf>& leaves, PlumeTypeId type, uint32 depth,
                          bool& channelable) noexcept {
    switch (type.value) {
    case PlumeTypes::Float.value:
        return PushLeaves(leaves, ChannelPinValue::Float, 1);
    case PlumeTypes::Vec2.value:
        return PushLeaves(leaves, ChannelPinValue::Float, 2);
    case PlumeTypes::Vec3.value:
        return PushLeaves(leaves, ChannelPinValue::Float, 3);
    case PlumeTypes::Vec4.value:
    case PlumeTypes::Quat.value:
    case PlumeTypes::Color.value:
        return PushLeaves(leaves, ChannelPinValue::Float, 4);
    case PlumeTypes::Position.value:
        return PushLeaves(leaves, ChannelPinValue::Position, 3);
    case PlumeTypes::Int.value:
        return PushLeaves(leaves, ChannelPinValue::Int, 1);
    case PlumeTypes::Bool.value:
        return PushLeaves(leaves, ChannelPinValue::Bool, 1);
    case PlumeTypes::Id.value:
        return PushLeaves(leaves, ChannelPinValue::Int, 2);
    case PlumeTypes::RandInfo.value:
        return PushLeaves(leaves, ChannelPinValue::Int, 3);
    default:
        break;
    }

    const PlumeTypeLayout* layout = PlumeTypeRegistry::Layout(type);
    if (layout == nullptr) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    if (layout->typeClass == PlumeTypeClass::Enum) {
        return PushLeaves(leaves, ChannelPinValue::Int, 1);
    }

    if (layout->typeClass != PlumeTypeClass::Struct || depth >= PinMaxStructDepth) {
        channelable = false;
        return Result<void>::Success();
    }

    for (const PlumeStructMember& member : PlumeTypeRegistry::StructMembers(type)) {
        if (auto appended = AppendLeaves(leaves, member.type, depth + 1, channelable); !appended) {
            return appended;
        }
    }

    return Result<void>::Success();
}

Result<void> AppendMissingName(String& missing, StringView name) noexcept {
    if (!missing.IsEmpty()) {
        if (auto appended = missing.TryAppend(", "); !appended) {
            return appended;
        }
    }

    return missing.TryAppend(name);
}

double Axis(const Vec3d& value, uint8 axis) noexcept {
    return axis == 0 ? value.x : (axis == 1 ? value.y : value.z);
}

// [a] [op] [b]다(UE NiagaraDataChannelRead EvalConditional). 모르는 op는 거짓이다.
template <typename T>
bool PinCompare(int32 op, T a, T b) noexcept {
    switch (static_cast<PlumeConditionalOperator>(op)) {
    case PlumeConditionalOperator::Equals:
        return a == b;
    case PlumeConditionalOperator::NotEqual:
        return a != b;
    case PlumeConditionalOperator::LessThan:
        return a < b;
    case PlumeConditionalOperator::LessThanOrEqual:
        return a <= b;
    case PlumeConditionalOperator::GreaterThan:
        return a > b;
    case PlumeConditionalOperator::GreaterThanOrEqual:
        return a >= b;
    }

    return false;
}

bool IsFloatValue(ChannelPinValue value) noexcept {
    return value == ChannelPinValue::Float || value == ChannelPinValue::Position;
}

} // namespace

// 가변 핀 목록의 결합 열쇠다(이름과 타입을 차례로 잇는다).
Result<void> ChannelPinKey(Span<const PlumeCompiledVariadicPin> pins, String& out) noexcept {
    out.Clear();
    for (const PlumeCompiledVariadicPin& pin : pins) {
        if (auto appended = out.TryAppend(pin.name.View()); !appended) {
            return appended;
        }

        if (auto appended = out.TryAppend(":"); !appended) {
            return appended;
        }

        if (auto appended = out.TryAppend(pin.type.View()); !appended) {
            return appended;
        }

        if (auto appended = out.TryAppend(";"); !appended) {
            return appended;
        }
    }

    return Result<void>::Success();
}

ChannelPortPins::ChannelPortPins(Allocator& allocator) noexcept
    : pins_(allocator), components_(allocator), floatSlots_(allocator), intSlots_(allocator) {
}

Result<uint32> ChannelPortPins::Build(const PlumeChannelLayout* layout,
                                      Span<const PlumeCompiledVariadicPin> pins, uint32 firstSlot,
                                      String& missing) noexcept {
    using Out = Result<uint32>;
    pins_.Clear();
    components_.Clear();
    floatSlots_.Clear();
    intSlots_.Clear();
    allValid_ = true;
    Array<PinLeaf> leaves(pins_.GetAllocator());
    uint32 slot = firstSlot;
    for (const PlumeCompiledVariadicPin& pin : pins) {
        auto type = PlumeTypeRegistry::Find(pin.type.View());
        if (!type) {
            return Out::Failure(ErrorCode::NotFound);
        }

        const PlumeTypeLayout* typeLayout = PlumeTypeRegistry::Layout(type.Value());
        if (typeLayout == nullptr || !typeLayout->IsDataSetType()) {
            return Out::Failure(ErrorCode::NotFound);
        }

        const uint32 floats = static_cast<uint32>(typeLayout->floatOffsets.Size());
        const uint32 ints = static_cast<uint32>(typeLayout->int32Offsets.Size());
        const uint32 halves = static_cast<uint32>(typeLayout->halfOffsets.Size());
        for (uint32 index = 0; index < floats + halves; ++index) {
            const uint32 at = index < floats ? slot + index : slot + ints + index;
            if (auto pushed = floatSlots_.TryPushBack(at); !pushed) {
                return Out::Failure(pushed.Error());
            }
        }

        for (uint32 index = 0; index < ints; ++index) {
            if (auto pushed = intSlots_.TryPushBack(slot + floats + index); !pushed) {
                return Out::Failure(pushed.Error());
            }
        }

        ChannelPinBinding binding;
        binding.first = static_cast<uint32>(components_.Size());
        leaves.Clear();
        bool channelable = true;
        if (auto appended = AppendLeaves(leaves, type.Value(), 0, channelable); !appended) {
            return Out::Failure(appended.Error());
        }

        const PlumeChannelLayoutVariable* variable = nullptr;
        if (layout != nullptr && channelable) {
            if (auto found = layout->Find(pin.name.View(), type.Value())) {
                binding.slot = found.Value();
                variable = &layout->Variables()[found.Value().variable];
            }
        }

        // 성분 수가 다르면(있을 수 없지만) 맞지 않음으로 둔다.
        if (variable != nullptr && variable->components.Size() == leaves.Size()) {
            binding.valid = true;
            uint32 floatIndex = 0;
            uint32 intIndex = 0;
            uint32 offset = 0;
            for (usize leaf = 0; leaf < leaves.Size(); ++leaf) {
                ChannelPinComponent component;
                component.value = leaves[leaf].value;
                component.axis = leaves[leaf].axis;
                component.stored = variable->components[leaf];
                component.byteOffset = offset;
                component.vmSlot = IsFloatValue(component.value) ? slot + floatIndex++
                                                                 : slot + floats + intIndex++;
                offset += PlumeChannelComponentBytes(component.stored);
                if (auto pushed = components_.TryPushBack(component); !pushed) {
                    return Out::Failure(pushed.Error());
                }
            }

            binding.count = static_cast<uint32>(leaves.Size());
        } else {
            allValid_ = false;
            if (auto appended = AppendMissingName(missing, pin.name.View()); !appended) {
                return Out::Failure(appended.Error());
            }
        }

        if (auto pushed = pins_.TryPushBack(binding); !pushed) {
            return Out::Failure(pushed.Error());
        }

        slot += floats + ints + halves;
    }

    return Out::Success(slot - firstSlot);
}

void ChannelPortPins::WriteRow(const PlumeVmExternalContext& context, int32 row,
                               PlumeChannelStore& store, usize index,
                               const Vec3d& origin) const noexcept {
    for (const ChannelPinBinding& pin : pins_) {
        if (!pin.valid) {
            continue;
        }

        uint8* element = store.Element(pin.slot, index);
        for (uint32 at = pin.first; at < pin.first + pin.count; ++at) {
            const ChannelPinComponent& component = components_[at];
            uint8* target = element + component.byteOffset;
            switch (component.value) {
            case ChannelPinValue::Float:
            case ChannelPinValue::Position: {
                double value = static_cast<double>(context.InputFloat(component.vmSlot, row));
                if (component.value == ChannelPinValue::Position) {
                    value += Axis(origin, component.axis);
                }

                if (component.stored == PlumeChannelComponent::Double) {
                    platform::MemoryCopy(target, &value, sizeof(value));
                } else {
                    const float narrow = static_cast<float>(value);
                    platform::MemoryCopy(target, &narrow, sizeof(narrow));
                }

                break;
            }
            case ChannelPinValue::Int: {
                const int32 value = context.InputInt(component.vmSlot, row);
                platform::MemoryCopy(target, &value, sizeof(value));
                break;
            }
            case ChannelPinValue::Bool: {
                const int32 value = context.InputInt(component.vmSlot, row) != 0 ? 1 : 0;
                platform::MemoryCopy(target, &value, sizeof(value));
                break;
            }
            }
        }
    }
}

void ChannelPortPins::ReadRow(const PlumeVmExternalContext& context, int32 row,
                              const PlumeChannelStore* store, usize index,
                              const Vec3d& origin) const noexcept {
    ZeroRow(context, row);
    if (store == nullptr) {
        return;
    }

    for (const ChannelPinBinding& pin : pins_) {
        if (!pin.valid) {
            continue;
        }

        const uint8* element = store->Element(pin.slot, index);
        for (uint32 at = pin.first; at < pin.first + pin.count; ++at) {
            const ChannelPinComponent& component = components_[at];
            const uint8* source = element + component.byteOffset;
            switch (component.value) {
            case ChannelPinValue::Float:
            case ChannelPinValue::Position: {
                double value = 0.0;
                if (component.stored == PlumeChannelComponent::Double) {
                    platform::MemoryCopy(&value, source, sizeof(value));
                } else {
                    float narrow = 0.0f;
                    platform::MemoryCopy(&narrow, source, sizeof(narrow));
                    value = static_cast<double>(narrow);
                }

                if (component.value == ChannelPinValue::Position) {
                    value -= Axis(origin, component.axis);
                }

                context.SetOutputFloat(component.vmSlot, row, static_cast<float>(value));
                break;
            }
            case ChannelPinValue::Int: {
                int32 value = 0;
                platform::MemoryCopy(&value, source, sizeof(value));
                context.SetOutputInt(component.vmSlot, row, value);
                break;
            }
            case ChannelPinValue::Bool: {
                int32 value = 0;
                platform::MemoryCopy(&value, source, sizeof(value));
                context.SetOutputInt(component.vmSlot, row, value != 0 ? vm::VmTrue : vm::VmFalse);
                break;
            }
            }
        }
    }
}

bool ChannelPortPins::MatchRow(const PlumeVmExternalContext& context, int32 row,
                               const PlumeChannelStore& store, usize index, const Vec3d& origin,
                               int32 op) const noexcept {
    if (!allValid_) {
        return false;
    }

    for (const ChannelPinBinding& pin : pins_) {
        const uint8* element = store.Element(pin.slot, index);
        for (uint32 at = pin.first; at < pin.first + pin.count; ++at) {
            const ChannelPinComponent& component = components_[at];
            const uint8* source = element + component.byteOffset;
            bool match = false;
            switch (component.value) {
            case ChannelPinValue::Float:
            case ChannelPinValue::Position: {
                double value = 0.0;
                if (component.stored == PlumeChannelComponent::Double) {
                    platform::MemoryCopy(&value, source, sizeof(value));
                } else {
                    float narrow = 0.0f;
                    platform::MemoryCopy(&narrow, source, sizeof(narrow));
                    value = static_cast<double>(narrow);
                }

                if (component.value == ChannelPinValue::Position) {
                    value -= Axis(origin, component.axis);
                }

                match = PinCompare(op, context.InputFloat(component.vmSlot, row),
                                   static_cast<float>(value));
                break;
            }
            case ChannelPinValue::Int: {
                int32 value = 0;
                platform::MemoryCopy(&value, source, sizeof(value));
                match = PinCompare(op, context.InputInt(component.vmSlot, row), value);
                break;
            }
            case ChannelPinValue::Bool: {
                int32 value = 0;
                platform::MemoryCopy(&value, source, sizeof(value));
                match = PinCompare(op, context.InputInt(component.vmSlot, row) != 0 ? 1 : 0,
                                   value != 0 ? 1 : 0);
                break;
            }
            }

            if (!match) {
                return false;
            }
        }
    }

    return true;
}

usize ChannelPortPins::ReadComponents(const PlumeChannelStore& store, usize index,
                                      const Vec3d& origin, Span<double> out) const noexcept {
    usize written = 0;
    for (const ChannelPinBinding& pin : pins_) {
        if (!pin.valid) {
            continue;
        }

        const uint8* element = store.Element(pin.slot, index);
        for (uint32 at = pin.first; at < pin.first + pin.count && written < out.Size(); ++at) {
            const ChannelPinComponent& component = components_[at];
            const uint8* source = element + component.byteOffset;
            double value = 0.0;
            switch (component.value) {
            case ChannelPinValue::Float:
            case ChannelPinValue::Position:
                if (component.stored == PlumeChannelComponent::Double) {
                    platform::MemoryCopy(&value, source, sizeof(value));
                } else {
                    float narrow = 0.0f;
                    platform::MemoryCopy(&narrow, source, sizeof(narrow));
                    value = static_cast<double>(narrow);
                }

                if (component.value == ChannelPinValue::Position) {
                    value -= Axis(origin, component.axis);
                }

                break;
            case ChannelPinValue::Int:
            case ChannelPinValue::Bool: {
                int32 stored = 0;
                platform::MemoryCopy(&stored, source, sizeof(stored));
                value = component.value == ChannelPinValue::Bool ? (stored != 0 ? 1.0 : 0.0)
                                                                 : static_cast<double>(stored);
                break;
            }
            }

            out[written++] = value;
        }
    }

    return written;
}

void ChannelPortPins::ZeroRow(const PlumeVmExternalContext& context, int32 row) const noexcept {
    for (const uint32 slot : floatSlots_) {
        context.SetOutputFloat(slot, row, 0.0f);
    }

    for (const uint32 slot : intSlots_) {
        context.SetOutputInt(slot, row, 0);
    }
}

} // namespace rocks
