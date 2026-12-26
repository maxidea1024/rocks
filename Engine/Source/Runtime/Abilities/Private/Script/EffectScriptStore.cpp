#include "EffectScriptRunner.h"
#include "EffectScriptStore.h"

#include <Core/Containers/Array.h>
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

    // 놓는 객체의 수명 hook이 다시 여기로 올 수 있으므로 표를 다 고친 뒤에 놓는다. 자리가 없으면
    // 다음에 치운다.
    Array<SharedPtr<EffectScriptRunner>> expired(*allocator_);
    if (expired.TryReserve(entries_.Count())) {
        (void)entries_.EraseIf([&expired](usize, const Entry& entry) noexcept {
            return entry.setup.IsExpired() && expired.TryPushBack(entry.runner).IsOk();
        });
    }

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
