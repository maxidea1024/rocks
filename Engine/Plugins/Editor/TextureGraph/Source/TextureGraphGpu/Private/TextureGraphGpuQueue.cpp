#include "TextureGraphGpuState.h"

#include <Core/Move.h>
#include <RenderBase/RenderLane.h>
#include <TextureGraphGpu/TextureGraphGpuQueue.h>

// 텍스처 그래프의 계산을 렌더 lane에 맡기는 쪽이다(Docs/Design/TextureGraph.ko.md 6.4절).
namespace rocks::texturegraph {

TextureGraphGpuQueue::TextureGraphGpuQueue(Allocator& allocator, render::RenderLane& lane) noexcept
    : allocator_(allocator), lane_(lane) {
}

TextureGraphGpuQueue::~TextureGraphGpuQueue() noexcept {
    if (!state_) {
        return;
    }

    if (auto posted = lane_.PostResource(TextureGraphGpuStateTask{.state = state_},
                                         &CloseTextureGraphsOnLane);
        !posted && state_->runner) {
        // 렌더 lane이 이미 닫혔다. 장치를 이 스레드에서 만지지 않는다.
        state_->runner->Abandon();
    }
}

bool TextureGraphGpuQueue::IsSupported() const noexcept {
    if (!state_) {
        return true;
    }

    const platform::LockGuard lock(state_->gate);
    return !state_->unsupported;
}

Result<uint64> TextureGraphGpuQueue::Submit(TextureGraphProgram&& program) noexcept {
    using Submitted = Result<uint64>;
    if (program.IsConstant()) {
        return Submitted::Failure(ErrorCode::InvalidArgument);
    }

    if (!IsSupported()) {
        return Submitted::Failure(ErrorCode::Unsupported);
    }

    if (!state_) {
        auto state = SharedPtr<TextureGraphGpuState>::TryMake(allocator_, allocator_);
        if (!state) {
            return Submitted::Failure(state.Error());
        }

        state_ = Move(state.Value());
    }

    const uint64 id = ++lastId_;
    {
        const platform::LockGuard lock(state_->gate);
        auto added = state_->entries.TryEmplaceBack(allocator_);
        if (!added) {
            return Submitted::Failure(added.Error());
        }

        added.Value()->id = id;
    }

    auto posted = lane_.PostResource(
        TextureGraphGpuSubmitTask{.state = state_, .id = id, .program = Move(program)},
        &SubmitTextureGraphOnLane);
    if (!posted) {
        const platform::LockGuard lock(state_->gate);
        state_->Remove(id);
        return Submitted::Failure(posted.Error());
    }

    return Submitted::Success(id);
}

Result<bool> TextureGraphGpuQueue::Poll(uint64 id, TextureImage& out) noexcept {
    using Polled = Result<bool>;
    if (!state_) {
        return Polled::Failure(ErrorCode::NotFound);
    }

    {
        const platform::LockGuard lock(state_->gate);
        TextureGraphGpuState::Entry* entry = state_->Find(id);
        if (entry == nullptr || entry->cancelled) {
            return Polled::Failure(ErrorCode::NotFound);
        }

        if (entry->phase == TextureGraphGpuState::Phase::Done) {
            out = Move(entry->image);
            state_->Remove(id);
            return Polled::Success(true);
        }

        if (entry->phase == TextureGraphGpuState::Phase::Failed) {
            const ErrorCode error = entry->error;
            state_->Remove(id);
            return Polled::Failure(error);
        }

        if (state_->collectPosted) {
            return Polled::Success(false);
        }

        state_->collectPosted = true;
    }

    auto posted =
        lane_.PostResource(TextureGraphGpuStateTask{.state = state_}, &CollectTextureGraphsOnLane);
    if (!posted) {
        const platform::LockGuard lock(state_->gate);
        state_->collectPosted = false;
        state_->Find(id)->cancelled = true;
        return Polled::Failure(posted.Error());
    }

    return Polled::Success(false);
}

void TextureGraphGpuQueue::Cancel(uint64 id) noexcept {
    if (!state_) {
        return;
    }

    const platform::LockGuard lock(state_->gate);
    TextureGraphGpuState::Entry* entry = state_->Find(id);
    if (entry == nullptr) {
        return;
    }

    if (entry->phase == TextureGraphGpuState::Phase::Done ||
        entry->phase == TextureGraphGpuState::Phase::Failed) {
        state_->Remove(id);
        return;
    }

    // 렌더 lane이 다음 작업에서 지운다.
    entry->cancelled = true;
}

Result<void> TextureGraphGpuQueue::RunAndWait(TextureGraphProgram&& program,
                                              TextureImage& out) noexcept {
    auto submitted = Submit(Move(program));
    if (!submitted) {
        return Result<void>::Failure(submitted.Error());
    }

    auto waited = lane_.PostSurfaceAndWait(TextureGraphGpuStateTask{.state = state_, .waits = true},
                                           &CollectTextureGraphsOnLane);
    if (!waited) {
        Cancel(submitted.Value());
        return waited;
    }

    auto polled = Poll(submitted.Value(), out);
    if (!polled) {
        return Result<void>::Failure(polled.Error());
    }

    return polled.Value() ? Result<void>::Success() : Result<void>::Failure(ErrorCode::NotReady);
}

} // namespace rocks::texturegraph
