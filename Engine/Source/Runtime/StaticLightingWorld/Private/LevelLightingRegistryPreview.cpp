#include <Base/Compiler.h>
#include <Core/Move.h>
#include <Platform/Atomics.h>
#include <StaticLightingWorld/LevelLightingRegistry.h>

// 등록부가 쥐는 굽는 중의 미리보기다(Docs/Design/Ignis 14.20.6절). 에디터 데이터 빌드에만 있다.
namespace rocks {

#if ROCKS_WITH_EDITOR_DATA

namespace level_lighting_registry_preview_cpp {

// 여러 World의 게임 스레드가 함께 센다.
platform::Atomic<uint64> nextSerial(1);

} // namespace level_lighting_registry_preview_cpp

Result<LightmapPreview*> LevelLightingRegistry::BeginPreview(LightmapPreviewDesc desc) noexcept {
    using Begun = Result<LightmapPreview*>;
    if (closed_ || world_ == nullptr) {
        return Begun::Failure(ErrorCode::ShuttingDown);
    }

    auto created = LightmapPreview::Create(
        allocator_, Move(desc),
        level_lighting_registry_preview_cpp::nextSerial.FetchAdd<platform::MemoryOrder::Relaxed>(
            1));
    if (!created) {
        return Begun::Failure(created.Error());
    }

    EndPreview();
    preview_ = Move(created.Value());
    return Begun::Success(preview_.Get());
}

void LevelLightingRegistry::EndPreview() noexcept {
    preview_.Reset();
    previewPublishes_.Clear();
    isPreviewFinishing_ = false;
}

void LevelLightingRegistry::FinishPreview(Span<const PublishedLevelLighting> published) noexcept {
    if (preview_.Get() == nullptr) {
        return;
    }

    previewPublishes_.Clear();
    bool isKept = preview_->Display().isShown;
    for (const PublishedLevelLighting& level : published) {
        PreviewPublish publish;
        publish.published = level;
        const LevelData* data = FindData(level.level);
        publish.readFailures = data != nullptr ? data->readFailures : 0;
        isKept = isKept && previewPublishes_.TryPushBack(publish).IsOk();
    }

    // 기다릴 판을 적지 못하면 굽지 않은 모습이 잠깐 보이더라도 놓는다. 언제 놓을지 알 수 없다.
    if (!isKept) {
        EndPreview();
        return;
    }

    isPreviewFinishing_ = true;
}

PublishedLightingState LevelLightingRegistry::FindPublishState(const PreviewPublish& publish,
                                                               uint64& serial) const noexcept {
    const LevelData* data = FindData(publish.published.level);
    if (data == nullptr || data->part != nullptr || manager_ == nullptr) {
        return PublishedLightingState::Missing;
    }

    if (data->state == DataState::Registered &&
        data->tables.publishId == publish.published.publishId) {
        // 판정 테이블이 아직 옛 것이면 FindValid…가 이 판을 주지 않는다. 다음 UpdateValidity가
        // 바로잡는다.
        if (data->isOutdated && data->outdatedUpdates <= MaxOutdatedUpdates) {
            return PublishedLightingState::Waiting;
        }

        serial = data->registration;
        return PublishedLightingState::Registered;
    }

    const bool isReading = data->state == DataState::Requested || data->nextSerial != 0;
    if (isReading) {
        return PublishedLightingState::Waiting;
    }

    // 마지막 판까지 읽어 보고 실패했다. 아직 요청하지 않은 판이 있으면 그것을 기다린다. 끝내기 전에
    // 실패한 것은 옛 판일 수 있어 세지 않는다. 그것이 이 판이었으면 상한에서 끝난다.
    const bool hasFailed = data->readFailures != publish.readFailures;
    const bool isLatestTried = !data->watch.NeedsRequest(*manager_, data->asset, false);
    if (publish.hasArrived || publish.updates > MaxOutdatedUpdates ||
        (hasFailed && isLatestTried)) {
        return PublishedLightingState::Missing;
    }

    return PublishedLightingState::Waiting;
}

void LevelLightingRegistry::UpdatePreviewPublishes() noexcept {
    for (PreviewPublish& publish : previewPublishes_) {
        uint64 serial = 0;
        const PublishedLightingState state = FindPublishState(publish, serial);
        publish.hasArrived = publish.hasArrived || state == PublishedLightingState::Registered;
        const LevelData* data = FindData(publish.published.level);
        const bool isReading =
            data != nullptr && (data->state == DataState::Requested || data->nextSerial != 0);
        if (state == PublishedLightingState::Waiting && !isReading &&
            publish.updates <= MaxOutdatedUpdates) {
            ++publish.updates;
        }
    }
}

Result<ObjectHandle> LevelLightingRegistry::FindLightComponent(const LightBakeKey& key) noexcept {
    ObjectHandle component;
    if (world_ == nullptr) {
        return Result<ObjectHandle>::Success(component);
    }

    return FindLightComponent(key, component)
               ? Result<ObjectHandle>::Success(component)
               : Result<ObjectHandle>::Failure(ErrorCode::OutOfMemory);
}

#endif

} // namespace rocks
