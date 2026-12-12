#include "../../AiLog.h"
#include "../../Blackboard/BlackboardKeyRules.h"
#include "ValueOrBlackboardKeyRules.h"

#include <Ai/BehaviorTree/BtBuildContext.h>
#include <Ai/Blackboard/BlackboardComponent.h>
#include <Ai/Blackboard/BlackboardLayout.h>
#include <Object/ObjectRegistry.h>

namespace rocks {

namespace value_or_key {

namespace {

// key 이름 글자 임시 크기(byte)다(로그 — 넘으면 잘린다).
constexpr usize KeyTextBytes = 128;

// key 이름을 로그 글자로 만든다(읽을 수 없으면 "(unknown name)").
StringView ValueKeyText(const BtBuildContext& context, Name key, String& storage) noexcept {
    (void)blackboard::AppendNameText(context.Assets().Names(), key, storage);
    return storage.View();
}

} // namespace

bool ResolveValueKey(const BtBuildContext& context, Name key, const BlackboardKeyFilter& filter,
                     StringView property, BlackboardKey& out) noexcept {
    out = InvalidBlackboardKey;
    if (key.IsNone()) {
        return true;
    }

    String keyText(context.NodeAllocator());
    (void)keyText.TryReserve(KeyTextBytes);
    const BlackboardLayout* layout = context.Blackboard();
    if (layout == nullptr) {
        // UE PreSave Warning과 같은 뜻이다(UE는 편집기 저장 때 key를 None으로 바꾼다).
        Log::Warning(
            LogBehaviorTree,
            "{Property} in node ({Node}) in behavior tree ({Tree}) is bound to key ({Key}) "
            "but the behavior tree has no blackboard; using the default value",
            property, context.NodeName(), context.TreeName(), ValueKeyText(context, key, keyText));
        return false;
    }

    const BlackboardKey found = layout->KeyId(key);
    if (found == InvalidBlackboardKey) {
        Log::Warning(
            LogBehaviorTree,
            "{Property} in node ({Node}) in behavior tree ({Tree}) is bound to key ({Key}) "
            "that doesn't exist in blackboard ({Blackboard}); using the default value",
            property, context.NodeName(), context.TreeName(), ValueKeyText(context, key, keyText),
            layout->AssetName());
        return false;
    }

    const BlackboardKeyType* type = layout->KeyType(found);
    if (type == nullptr || !filter.Allows(*type, context.Types())) {
        Log::Warning(
            LogBehaviorTree,
            "{Property} in node ({Node}) in behavior tree ({Tree}) is bound to key ({Key}) "
            "but the type doesn't match in blackboard ({Blackboard}); using the default "
            "value",
            property, context.NodeName(), context.TreeName(), ValueKeyText(context, key, keyText),
            layout->AssetName());
        return false;
    }

    out = found;
    return true;
}

bool CanReadValueKey(const BlackboardComponent* blackboard, BlackboardKey key,
                     BlackboardKeyKind kind) noexcept {
    return blackboard != nullptr && key != InvalidBlackboardKey &&
           blackboard->IsKeyOfKind(key, kind);
}

Result<void> AppendKeyDescription(const BtBuildContext& context, Name key, String& out) noexcept {
    auto prefixed = out.TryAppend("Key: ");
    if (!prefixed) {
        return prefixed;
    }

    return blackboard::AppendNameText(context.Assets().Names(), key, out);
}

Result<void> AppendNameConstant(const BtBuildContext& context, Name value, String& out) noexcept {
    return blackboard::AppendNameText(context.Assets().Names(), value, out);
}

Result<void> AppendEnumConstant(const BtBuildContext& context, const Guid& enumType, uint8 value,
                                String& out) noexcept {
    // UE: EnumType ? EnumType->GetNameStringByValue(DefaultValue) : "Invalid Enum"(없는 값은 빈
    // 글자).
    if (enumType == Guid{}) {
        return out.TryAppend("Invalid Enum");
    }

    StringView text;
    if (!blackboard::FindEnumeratorName(&context.Types(), enumType, value, text)) {
        return Result<void>::Success();
    }

    return out.TryAppend(text);
}

Result<void> AppendTypeConstant(const BtBuildContext& context, const Guid& type,
                                String& out) noexcept {
    return blackboard::AppendTypeName(&context.Types(), type, out);
}

} // namespace value_or_key

} // namespace rocks
