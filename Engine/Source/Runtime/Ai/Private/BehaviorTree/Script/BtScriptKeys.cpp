#include "../../AiLog.h"
#include "../../Blackboard/BlackboardKeyRules.h"
#include "BtScriptKeys.h"

#include <Ai/BehaviorTree/BehaviorTreeTemplate.h>
#include <Ai/BehaviorTree/Runtime/BtRuntimeNode.h>
#include <Ai/Blackboard/BlackboardKeySelector.h>
#include <Ai/Blackboard/BlackboardLayout.h>
#include <Ai/Blackboard/BlackboardScriptKey.generated.h>
#include <Ai/Blackboard/BlackboardScriptKey.h>
#include <Core/Text/NamePool.h>
#include <Object/ObjectAccessContext.h>
#include <Object/ObjectFieldEdit.h>
#include <Object/ObjectFieldView.h>
#include <Object/ObjectRegistry.h>
#include <Object/TypeLease.h>
#include <World/World.h>

// 스크립트 노드 객체의 blackboard key 필드다(Docs/Design/AiRuntime 14.9절 AI7c2).
namespace rocks {

namespace {

bool IsScriptKeyField(const FieldSchema& field) noexcept {
    return field.kind == FieldKind::Value && field.value.kind == ValueKind::Struct &&
           field.value.type == TypeIdOf<BlackboardScriptKey>();
}

// 관찰할 필드다. `@edit`도 `@save`도 없는 Sparks 필드는 Transient다.
bool IsObservedScriptKeyField(const FieldSchema& field) noexcept {
    return IsScriptKeyField(field) &&
           (field.flags & static_cast<uint32>(FieldFlags::Transient)) == 0;
}

// key를 layout으로 풀고, 이름을 골랐으면 key에 쓴 뒤 picked를 참으로 한다.
Result<void> ResolveScriptKey(BlackboardScriptKey& key, const BlackboardLayout& layout,
                              TypeRegistry& types, Allocator& allocator, bool& picked) noexcept {
    picked = false;
    NamePool* const names = layout.Names();
    if (names == nullptr) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    BlackboardKeySelector selector(allocator);
    selector.noneIsAllowedValue = key.noneIsAllowed;
    if (!key.keyName.IsEmpty()) {
        // 없는 이름의 Warning이 그 이름을 보이도록 pool에 넣는다(에셋에 적힌 이름이라 수가 적다).
        auto name = names->TryIntern(key.keyName.View());
        if (!name) {
            return Result<void>::Failure(name.Error());
        }

        selector.selectedKeyName = name.Value();
    }

    static_cast<void>(selector.ResolveSelectedKey(layout, types));
    if (!key.keyName.IsEmpty() || selector.selectedKeyName.IsNone()) {
        return Result<void>::Success();
    }

    String chosen(allocator);
    if (auto text = blackboard::AppendNameText(names, selector.selectedKeyName, chosen); !text) {
        return text;
    }

    if (auto assigned = key.keyName.TryAssign(chosen.View()); !assigned) {
        return assigned;
    }

    picked = true;
    return Result<void>::Success();
}

} // namespace

void BtScriptKeys::Resolve(World& world, ObjectHandle object, const TypeLease& type,
                           const BtRuntimeNode& node) noexcept {
    const SharedPtr<const BlackboardLayout>& layout = node.OwnerTemplate().Blackboard();
    if (!layout) {
        return;
    }

    ObjectRegistry& registry = world.Objects();
    Allocator& allocator = registry.ObjectAllocator();
    for (const FieldSchema& field : type.Schema().fields) {
        if (!IsScriptKeyField(field)) {
            continue;
        }

        ObjectFieldEdit edit(allocator);
        Result<void> resolved = edit.Open(registry, world.Access(), object, type.Id(), field.id);
        if (resolved) {
            bool picked = false;
            resolved = ResolveScriptKey(*static_cast<BlackboardScriptKey*>(edit.Value()), *layout,
                                        registry.Types(), allocator, picked);
            if (resolved && picked) {
                resolved = edit.Commit();
            }
        }

        if (!resolved) {
            Log::Error(LogBehaviorTree,
                       "Behavior tree script node {Node} could not resolve the blackboard key "
                       "{Member} ({Error})",
                       node.NodeName(), StringView(field.name.Data(), field.name.Size()),
                       ErrorCodeName(resolved.Error()));
        }
    }
}

bool BtScriptKeys::HasObserved(const TypeLease& type) noexcept {
    for (const FieldSchema& field : type.Schema().fields) {
        if (IsObservedScriptKeyField(field)) {
            return true;
        }
    }

    return false;
}

Result<void> BtScriptKeys::CollectObserved(World& world, ObjectHandle object, const TypeLease& type,
                                           const BlackboardLayout& layout,
                                           Array<BlackboardKey>& keys) noexcept {
    ObjectRegistry& registry = world.Objects();
    for (const FieldSchema& field : type.Schema().fields) {
        if (!IsObservedScriptKeyField(field)) {
            continue;
        }

        ObjectFieldView view(registry.ObjectAllocator());
        auto opened = view.Open(registry, world.Access(), object, type.Id(), field.id);
        if (!opened) {
            return opened;
        }

        const BlackboardScriptKey& value = *static_cast<const BlackboardScriptKey*>(view.Value());
        const BlackboardKey key = layout.KeyIdByText(value.keyName.View());
        if (key == InvalidBlackboardKey || keys.Contains(key)) {
            continue;
        }

        if (auto added = keys.TryPushBack(key); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

} // namespace rocks
