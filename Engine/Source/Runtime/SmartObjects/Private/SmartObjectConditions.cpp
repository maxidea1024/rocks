#include "SmartObjectConditions.h"

#include <Meta/GeneratedType.h>
#include <Meta/TypeSchema.h>
#include <Object/ObjectRefs.h>
#include <Object/RuntimeTypeOps.h>
#include <SmartObjects/SmartObjectConditionSchema.h>
#include <SmartObjects/SmartObjectHandle.generated.h>
#include <SmartObjects/SmartObjectSlotHandle.generated.h>
#include <World/World.h>

// Smart Object의 선택 조건에 문맥을 채우고 부른다(Docs/Design/SmartObject 4.10절).
namespace rocks {

Result<void> LinkSmartObjectUser(const InstancedStruct<>& user,
                                 const WorldConditionContextLayout& layout,
                                 Array<SmartObjectUserLink>& out) noexcept {
    out.Clear();
    if (user.IsEmpty()) {
        return Result<void>::Success();
    }

    const Span<const FieldSchema> fields = user.Type().Schema().fields;
    for (usize data = 0; data < layout.Size(); ++data) {
        const StringView name = layout.NameAt(data);
        const WorldConditionDataRef ref = layout.Find(name);
        if (ref.IsPersistent()) {
            continue;
        }

        const Span<const char> wanted(name.Data(), name.ByteCount());
        for (usize index = 0; index < fields.Size(); ++index) {
            const FieldSchema& field = fields[index];
            const bool fits = layout.IsClassAt(data)
                                  ? field.value.kind == ValueKind::WeakObjectReference
                                  : field.value.kind == ValueKind::Struct &&
                                        field.value.type == layout.TypeAt(data);
            if (!fits || !EqualsIgnoringAsciiCase(field.name, wanted)) {
                continue;
            }

            if (auto added = out.TryPushBack({index, ref}); !added) {
                return added;
            }

            break;
        }
    }

    return Result<void>::Success();
}

SmartObjectConditionContext::SmartObjectConditionContext(SmartObjectSubsystem& objects,
                                                         World& world,
                                                         const SmartObjectRuntime& object,
                                                         SmartObjectHandle handle) noexcept
    : context_(world.Objects(), world.Access(), *object.definition->ConditionLayout()),
      object_(handle) {
    (void)context_.SetService(objects);
    (void)context_.SetService(world);
    (void)context_.SetStruct(SmartObjectConditionSchema::SmartObjectHandleName, object_);
    if (!object.component.IsNull()) {
        (void)context_.SetObject(SmartObjectConditionSchema::SmartObjectActorName,
                                 world.GetOwningActor(object.component));
    }
}

void SmartObjectConditionContext::SetUser(const InstancedStruct<>& user,
                                          Span<const SmartObjectUserLink> links) noexcept {
    for (const SmartObjectUserLink& link : links) {
        const FieldSchema& field = user.Type().Schema().fields[link.field];
        // 읽기만 한다. 주소 함수는 고치는 쪽과 함께 쓰므로 const가 아니다.
        const void* const member =
            user.Type().StructOps().fields[link.field].address(const_cast<void*>(user.Data()));
        if (field.value.kind == ValueKind::Struct) {
            (void)context_.SetStruct(link.data, field.value.type, member);
        } else {
            // 이미 없어졌거나 다른 클래스의 객체면 비어 있다.
            (void)context_.SetObject(link.data,
                                     static_cast<const WeakObjectRef<>*>(member)->Handle());
        }
    }
}

void SmartObjectConditionContext::SetSlot(SmartObjectSlotHandle slot) noexcept {
    slot_ = slot;
    (void)context_.SetStruct(SmartObjectConditionSchema::SlotHandleName,
                             TypeIdOf<SmartObjectSlotHandle>(), slot.IsSet() ? &slot_ : nullptr);
}

bool SmartObjectConditionContext::IsTrue(WorldConditionState& state) noexcept {
    return !state.IsInitialized() || (state.Activate(context_) && state.IsTrue(context_));
}

void SmartObjectConditionContext::Activate(WorldConditionState& state) noexcept {
    if (state.IsInitialized()) {
        (void)state.Activate(context_);
    }
}

void SmartObjectConditionContext::Deactivate(WorldConditionState& state) noexcept {
    if (state.IsInitialized()) {
        state.Deactivate(context_);
    }
}

} // namespace rocks
