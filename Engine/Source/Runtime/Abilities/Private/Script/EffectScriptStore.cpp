#include "EffectScriptRunner.h"
#include "EffectScriptStore.h"

#include <Core/Move.h>

namespace rocks::detail {

EffectScriptStore::EffectScriptStore(World& world, Allocator& allocator) noexcept
    : world_(world), allocator_(&allocator), entries_(allocator) {
}

EffectScriptStore::~EffectScriptStore() = default;

Result<SharedPtr<EffectScriptRunner>>
EffectScriptStore::Open(const SharedPtr<const EffectScriptSetup>& setup) noexcept {
    using Opened = Result<SharedPtr<EffectScriptRunner>>;
    if (closed_) {
        return Opened::Failure(ErrorCode::ShuttingDown);
    }

    const usize key = reinterpret_cast<usize>(setup.Get());
    if (const Entry* const known = entries_.Find(key)) {
        return Opened::Success(known->runner);
    }

    (void)entries_.EraseIf(
        [](usize, const Entry& entry) noexcept { return entry.setup.IsExpired(); });
    auto runner = SharedPtr<EffectScriptRunner>::TryMake(*allocator_, world_);
    if (!runner) {
        return runner;
    }

    auto entry = entries_.FindOrAdd(key);
    if (!entry) {
        return Opened::Failure(entry.Error());
    }

    entry.Value().value->setup = WeakPtr<const EffectScriptSetup>(setup);
    entry.Value().value->runner = runner.Value();
    return runner;
}

void EffectScriptStore::Close() noexcept {
    closed_ = true;
    entries_.Clear();
}

} // namespace rocks::detail
