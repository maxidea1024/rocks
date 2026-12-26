#include <AbilitiesCook/AbilityCueTypeHooks.h>

#include <AbilityCues/AbilityCue.generated.h>
#include <AbilityCues/AbilityCue.h>
#include <Core/Containers/Span.h>
#include <Core/Move.h>
#include <Core/Text/StringBuilder.h>
#include <Object/ObjectRegistry.h>

namespace rocks {

namespace {

// Guid의 표준 문자열(36자)을 담는 칸이다.
constexpr usize CueTagTextBytes = 40;

Result<void> AbilityCuePackageTags(const AssetTypeHookContext& context,
                                   AssetTagSink& sink) noexcept {
    if (auto base = context.CallBaseTags(sink); !base) {
        return base;
    }

    auto borrowed = context.registry.Resolve<AbilityCue>(context.access, context.object);
    if (!borrowed) {
        return Result<void>::Failure(borrowed.Error());
    }

    auto data = borrowed.Value().Get();
    if (!data) {
        return Result<void>::Failure(data.Error());
    }

    const tags::Tag tag = data.Value()->tag;
    if (tag == tags::Tag{}) {
        return Result<void>::Success();
    }

    char storage[CueTagTextBytes];
    FixedStringBuilder text{Span<char>(storage)};
    if (auto formatted = text.TryAppendFormat("{}", tag.id); !formatted) {
        return formatted;
    }

    return sink.Add(AbilityCueTagKey, text.View());
}

} // namespace

Result<void> RegisterAbilityCueTypeHooks(AssetTypeHookTable& table,
                                         Array<AssetTypeHookRegistration>& tokens) noexcept {
    if (auto reserved = tokens.TryReserve(tokens.Size() + 1); !reserved) {
        return reserved;
    }

    AssetTypeHooks hooks;
    hooks.tags = &AbilityCuePackageTags;
    auto registered = table.Register(TypeIdOf<AbilityCue>(), hooks);
    if (!registered) {
        return Result<void>::Failure(registered.Error());
    }

    return tokens.TryPushBack(Move(registered.Value()));
}

} // namespace rocks
