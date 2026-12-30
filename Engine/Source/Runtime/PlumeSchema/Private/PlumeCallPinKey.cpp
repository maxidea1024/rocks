#include <PlumeSchema/PlumeCallPinKey.h>

#include <Core/Memory/SystemAllocator.h>
#include <Core/Text/NamePool.h>
#include <Core/Text/String.h>
#include <PlumeSchema/PlumePinNames.h>

// 호출 출력 핀 키 규칙이다(Docs/Design/Plume/06-ScriptGraphAndCompile.ko.md 6.11.3절 핀 세부,
// PUD100).
namespace rocks {

Result<Name> PlumeCallOutputPinKeyFor(NamePool& names, Name output, bool sharesInputName) noexcept {
    if (!output.IsValid() || output.IsNone()) {
        return Result<Name>::Failure(ErrorCode::InvalidArgument);
    }

    if (!sharesInputName) {
        return Result<Name>::Success(output);
    }

    auto lease = names.Acquire(output);
    if (!lease) {
        return Result<Name>::Failure(lease.Error());
    }

    SystemAllocator scratch;
    String key(scratch);
    if (auto built = key.TryAppend(lease.Value().View()); !built) {
        return Result<Name>::Failure(built.Error());
    }

    if (auto built = key.TryAppend(PlumeCallSharedOutputPinSuffix); !built) {
        return Result<Name>::Failure(built.Error());
    }

    return names.TryIntern(key.View());
}

Result<Name> PlumeCallOutputPinKey(NamePool& names, Span<const PlumeGraphPin> inputs,
                                   Name output) noexcept {
    bool shared = false;
    for (const PlumeGraphPin& pin : inputs) {
        if (pin.name == output) {
            shared = true;
        }
    }

    return PlumeCallOutputPinKeyFor(names, output, shared);
}

} // namespace rocks
