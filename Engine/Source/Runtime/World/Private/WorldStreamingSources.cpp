#include <Core/ScopeExit.h>
#include <World/Streaming/StreamingSource.h>
#include <World/Streaming/IStreamingSourceProvider.h>
#include <World/World.h>

// 셀 스트리밍 소스 제공자 목록이다(Docs/Design/WorldStreaming 4.2절).
namespace rocks {

bool World::IsStreamingSourceProviderAlive(const StreamingProviderEntry& entry) noexcept {
    // World API 밖에서 파괴된 객체는 등록을 풀지 못하고 끝난다.
    return entry.owner.IsNull() || With<Object>(entry.owner, [](Object&) noexcept {}).IsOk();
}

Result<void> World::AddStreamingSourceProvider(IStreamingSourceProvider& provider) noexcept {
    if (collectingStreamingSources_) {
        return Result<void>::Failure(ErrorCode::Busy);
    }

    const StreamingProviderEntry added{&provider, provider.StreamingSourceOwner()};
    for (usize index = 0; index < streamingProviders_.Size(); ++index) {
        if (streamingProviders_[index].provider != &provider) {
            continue;
        }

        if (streamingProviders_[index].owner == added.owner) {
            return Result<void>::Failure(ErrorCode::AlreadyExists);
        }

        // 끝난 객체의 자리에 새 객체가 놓였다.
        (void)streamingProviders_.TryRemoveAt(index);
        break;
    }

    return streamingProviders_.TryPushBack(added) ? Result<void>::Success()
                                                  : Result<void>::Failure(ErrorCode::OutOfMemory);
}

Result<void> World::RemoveStreamingSourceProvider(IStreamingSourceProvider& provider) noexcept {
    if (collectingStreamingSources_) {
        return Result<void>::Failure(ErrorCode::Busy);
    }

    for (usize index = 0; index < streamingProviders_.Size(); ++index) {
        if (streamingProviders_[index].provider == &provider) {
            (void)streamingProviders_.TryRemoveAt(index);
            return Result<void>::Success();
        }
    }

    return Result<void>::Failure(ErrorCode::NotFound);
}

Result<void> World::CollectStreamingSources(Array<StreamingSource>& out) noexcept {
    if (collectingStreamingSources_) {
        return Result<void>::Failure(ErrorCode::Busy);
    }

    for (usize index = streamingProviders_.Size(); index > 0; --index) {
        if (!IsStreamingSourceProviderAlive(streamingProviders_[index - 1])) {
            (void)streamingProviders_.TryRemoveAt(index - 1);
        }
    }

    collectingStreamingSources_ = true;
    auto restore = MakeScopeExit([this]() noexcept { collectingStreamingSources_ = false; });
    bool playersReplaced = false;
    for (const StreamingProviderEntry& entry : streamingProviders_) {
        playersReplaced = playersReplaced || entry.provider->ReplacesPlayerViews();
    }

    const usize start = out.Size();
    for (const StreamingProviderEntry& entry : streamingProviders_) {
        if (playersReplaced && entry.provider->IsPlayerView()) {
            continue;
        }

        const usize first = out.Size();
        if (auto appended = entry.provider->AppendStreamingSources(out); !appended) {
            (void)out.TryRemoveAt(start, out.Size() - start);
            return appended;
        }

        for (usize index = first; index < out.Size(); ++index) {
            out[index].owner = entry.provider->StreamingSourceOwner();
        }
    }

    return Result<void>::Success();
}

} // namespace rocks
