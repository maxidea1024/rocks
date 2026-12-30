#include <Renderer/TemporalUpscalerViewStates.h>

// view마다 temporal 업스케일러 상태다(Docs/Design/Renderer 50.5절 3·6).
namespace rocks::render {

TemporalUpscalerViewStates::TemporalUpscalerViewStates(Allocator& allocator) noexcept
    : entries_(allocator) {
}

void TemporalUpscalerViewStates::BeginFrame() noexcept {
    for (Entry& entry : entries_) {
        entry.seen = false;
    }
}

TemporalUpscalerViewStates::Entry* TemporalUpscalerViewStates::Find(ViewId view) noexcept {
    for (Entry& entry : entries_) {
        if (entry.view == view) {
            return &entry;
        }
    }

    return nullptr;
}

TemporalUpscalerMethod TemporalUpscalerViewStates::MethodOf(ViewId view) const noexcept {
    for (const Entry& entry : entries_) {
        if (entry.view == view) {
            return entry.method;
        }
    }

    return TemporalUpscalerMethod::Builtin;
}

Result<TemporalUpscalerViewUpdate>
TemporalUpscalerViewStates::Update(ViewId view, TemporalUpscalerMethod requested,
                                   const TemporalUpscalerResolution& resolution) noexcept {
    Entry* entry = Find(view);
    if (entry == nullptr) {
        auto added = entries_.TryEmplaceBack();
        if (!added) {
            return Result<TemporalUpscalerViewUpdate>::Failure(added.Error());
        }

        entry = added.Value();
        entry->view = view;
    } else if (entry->seen) {
        return Result<TemporalUpscalerViewUpdate>::Failure(ErrorCode::InvalidArgument);
    }

    TemporalUpscalerViewUpdate update;
    if (resolution.reason == TemporalUpscalerUnavailableReason::None) {
        entry->warnedReason = TemporalUpscalerUnavailableReason::None;
    } else if (entry->warnedReason != resolution.reason || entry->warnedMethod != requested) {
        update.warn = true;
        entry->warnedMethod = requested;
        entry->warnedReason = resolution.reason;
    }

    if (entry->method != resolution.method && entry->method != TemporalUpscalerMethod::Builtin) {
        update.retire = true;
        update.retireMethod = entry->method;
    }

    entry->method = resolution.method;
    entry->seen = true;
    return Result<TemporalUpscalerViewUpdate>::Success(update);
}

Result<void>
TemporalUpscalerViewStates::EndFrame(Array<TemporalUpscalerViewRetire>& retired) noexcept {
    retired.Clear();
    Result<void> result = Result<void>::Success();
    usize index = 0;
    while (index < entries_.Size()) {
        const Entry& entry = entries_[index];
        if (entry.seen) {
            ++index;
            continue;
        }

        if (entry.method != TemporalUpscalerMethod::Builtin && result) {
            if (auto pushed = retired.TryPushBack({entry.view, entry.method}); !pushed) {
                result = Move(pushed);
            }
        }

        (void)entries_.TryRemoveAtSwap(index);
    }

    return result;
}

void TemporalUpscalerViewStates::Clear() noexcept {
    entries_.Clear();
}

} // namespace rocks::render
