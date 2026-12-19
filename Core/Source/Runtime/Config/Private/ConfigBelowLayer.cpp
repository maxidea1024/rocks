#include "ConfigState.h"
#include <Core/ScopeExit.h>
#include <Platform/Clock.h>

// 층 아래 값 조회(ConfigContext::ExportBelowLayer — Docs/Design/RocksStrata/31 STD132 개정 23)다.
namespace rocks::config {

Result<void> ConfigContext::ExportBelowLayer(ConfigLayer layer, StringView branch,
                                             StringView section, String& out) noexcept {
    detail::ConfigState* state = state_.Get();
    if (state == nullptr || static_cast<uint32>(layer) >= ConfigLayerCount) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (platform::CurrentThreadId() != state->owner) {
        return Result<void>::Failure(ErrorCode::WrongThread);
    }

    const usize branchIndex = state->FindBranch(branch);
    const usize sectionIndex =
        branchIndex == IndexNone ? IndexNone : state->FindSection(branchIndex, section);
    if (sectionIndex == IndexNone) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    // 적용 순서(층, 넣은 순서)로 정렬한 입력에서 layer보다 약한 앞부분만 쓴다.
    Array<detail::ConfigEntry*> entries(state->allocator);
    if (auto sorted = detail::SortedEntries(*state, nullptr, entries); !sorted) {
        return sorted;
    }

    usize below = 0;
    while (below < entries.Size() && entries[below]->layer < layer) {
        ++below;
    }

    detail::SectionState& target = *state->sections[sectionIndex];
    detail::SectionResult lower(state->allocator);
    auto release = MakeScopeExit([&]() noexcept {
        if (lower.value != nullptr) {
            target.ops.destroy(state->allocator, lower.value);
        }
    });
    if (auto computed = detail::RecomputeSection(
            *state, target, sectionIndex, Span<detail::ConfigEntry* const>(entries.Data(), below),
            lower);
        !computed) {
        return computed;
    }

    return detail::ExportSection(*state, target, lower.value, out);
}

} // namespace rocks::config
