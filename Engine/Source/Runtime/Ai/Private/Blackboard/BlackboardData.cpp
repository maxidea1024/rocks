#include <Ai/Blackboard/BlackboardData.generated.h>
#include <Ai/Blackboard/BlackboardData.h>
#include <Ai/Blackboard/BlackboardEntry.generated.h>
#include <Ai/Blackboard/BlackboardKeyType.generated.h>
#include <Base/Compiler.h>
#include <World/Actor.generated.h>
#include <World/Actor.h>

// blackboard 에셋이다(UE UBlackboardData — Docs/Design/AiRuntime 2.3절).
namespace rocks {

Result<void> BlackboardKeyType::TryCopyFrom(const BlackboardKeyType& other) noexcept {
    if (this == &other) {
        return Result<void>::Success();
    }

    // 실패하면 그대로 두려고 할당하는 값을 먼저 사본에 만든다.
    auto structCopy = other.structDefault.TryClone(stringDefault.GetAllocator());
    if (!structCopy) {
        return Result<void>::Failure(structCopy.Error());
    }

    String text(stringDefault.GetAllocator());
    auto copied = text.TryAssign(other.stringDefault.View());
    if (!copied) {
        return copied;
    }

    stringDefault = Move(text);
    structDefault = Move(structCopy.Value());
    kind = other.kind;
    boolDefault = other.boolDefault;
    intDefault = other.intDefault;
    floatDefault = other.floatDefault;
    enumType = other.enumType;
    enumDefault = other.enumDefault;
    nameDefault = other.nameDefault;
    useDefaultValue = other.useDefaultValue;
    vectorDefault = other.vectorDefault;
    rotatorDefault = other.rotatorDefault;
    baseClass = other.baseClass;
    classDefault = other.classDefault;
    return Result<void>::Success();
}

Result<void> BlackboardEntry::TryCopyFrom(const BlackboardEntry& other) noexcept {
    if (this == &other) {
        return Result<void>::Success();
    }

    // 실패하면 그대로 두려고 할당하는 설명을 먼저 사본에 만든다. keyType 복사는 실패하면 그대로다.
#if ROCKS_WITH_EDITOR_DATA
    String description(entryDescription.GetAllocator());
    auto described = description.TryAssign(other.entryDescription.View());
    if (!described) {
        return described;
    }
#endif

    auto typeCopied = keyType.TryCopyFrom(other.keyType);
    if (!typeCopied) {
        return typeCopied;
    }

#if ROCKS_WITH_EDITOR_DATA
    entryDescription = Move(description);
    entryCategory = other.entryCategory;
#endif

    entryName = other.entryName;
    instanceSynced = other.instanceSynced;
    return Result<void>::Success();
}

Result<void> BlackboardData::UpdateSelfKey(Name selfKey) noexcept {
    if (selfKey.IsNone()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    usize found = keys.Size();
    for (usize index = 0; index < keys.Size(); ++index) {
        if (keys[index].entryName == selfKey) {
            found = index;
            break;
        }
    }

    if (!parent.Handle().IsNull()) {
        // 부모 사슬이 가진다(UE UpdatePersistentKey: Parent가 있으면 자기 항목을 지운다).
        if (found != keys.Size()) {
            return keys.TryRemoveAt(found);
        }

        return Result<void>::Success();
    }

    if (found != keys.Size()) {
        return Result<void>::Success();
    }

    auto added = keys.TryEmplaceBack(keys.GetAllocator());
    if (!added) {
        return Result<void>::Failure(added.Error());
    }

    BlackboardEntry& entry = *added.Value();
    entry.entryName = selfKey;
    entry.keyType.kind = BlackboardKeyKind::Object;
    entry.keyType.baseClass = TypeIdOf<Actor>();
    return Result<void>::Success();
}

} // namespace rocks
