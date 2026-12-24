#include <Object/ObjectAccessContext.h>
#include <World/Navigation/NavigationSystem.h>
#include <World/World.h>

// 스트리밍 셀을 막고 기다리는 자리다(Docs/Design/WorldStreaming 4.7.3절).
namespace rocks {

Result<void> World::SetStreamingBlocker(StreamingBlocker blocker, void* owner) noexcept {
    if (blocker != nullptr && streamingBlocker_ != nullptr) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    streamingBlocker_ = blocker;
    streamingBlockerOwner_ = blocker != nullptr ? owner : nullptr;
    return Result<void>::Success();
}

void World::RequestStreamingBlock(StreamingBlockScope scope) noexcept {
    if (!requestedStreamingBlock_ || requestedStreamingBlock_.Value() < scope) {
        requestedStreamingBlock_.Emplace(scope);
    }
}

Result<void> World::BlockTillStreamed(StreamingBlockScope scope) noexcept {
    if (auto entered = CheckSettle(); !entered) {
        return entered;
    }

    // 기다리는 동안 새로 온 요청은 다음 프레임 몫이다.
    requestedStreamingBlock_.Reset();
    if (streamingBlocker_ != nullptr) {
        ObjectAccessScope access(Access());
        streamingBlocker_(streamingBlockerOwner_, *this, scope);
    }

    // 이미 멈춘 프레임이므로 나눠 붙이던 navigation tile도 여기서 끝낸다(Docs/Design/Navigation
    // 8.6.1절).
    if (navigationSystem_ != nullptr) {
        navigationSystem_->OnStreamingBlocked();
    }

    return Result<void>::Success();
}

} // namespace rocks
