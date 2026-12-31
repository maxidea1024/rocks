#include "BakePreviewFeed.h"

#include "../IgnisAllocator.h"
#include "../Session/FindLevelByAsset.h"

#include <Core/Algorithms.h>
#include <Core/Diagnostics/Log.h>
#include <Ignis/BakeExtractResult.h>
#include <Ignis/BakeWorkerRunDesc.h>
#include <IgnisCore/Estimate/BakeSampleCounts.h>
#include <IgnisCore/Preview/BakePriority.h>
#include <StaticLightingWorld/LevelLightingRegistry.h>
#include <World/World.h>

namespace rocks::bake_preview {

namespace BakePreviewFeed_cpp {

namespace {

constexpr LogCategory LogIgnisPreview{"Ignis"};

LevelLightingRegistry* RegistryOf(World* world) noexcept {
    return world != nullptr ? world->GetSubsystem<LevelLightingRegistry>() : nullptr;
}

} // namespace

} // namespace BakePreviewFeed_cpp

BakePreviewFeed::BakePreviewFeed() noexcept
    : control_(detail::IgnisAllocator()), isReceived_(detail::IgnisAllocator()) {
}

void BakePreviewFeed::Begin(World& world, const BakeExtractResult& extracted,
                            const ContentHash& sceneRevision, StringView outDirectory,
                            PreparedBakePreview&& prepared, CancelSource& cancel) noexcept {
    using namespace BakePreviewFeed_cpp;
    extracted_ = &extracted;
    cancel_ = &cancel;
    status_ = LightBakePreviewStatus{};
    if (auto started = Start(world, sceneRevision, outDirectory, Move(prepared)); !started) {
        status_.state = LightBakePreviewState::Stopped;
        status_.error = started.Error();
        Log::Warning(LogIgnisPreview,
                     "The lighting is baked without a preview: {Error}; a preview needs a render "
                     "scene and lightmaps within render.lightmap_preview.max_mib",
                     ErrorCodeName(started.Error()));
        return;
    }

    status_.state = LightBakePreviewState::Preparing;
}

Result<void> BakePreviewFeed::Start(World& world, const ContentHash& sceneRevision,
                                    StringView outDirectory,
                                    PreparedBakePreview&& prepared) noexcept {
    if (prepared.preview.Get() == nullptr) {
        return Result<void>::Failure(prepared.error);
    }

    auto* registry = world.GetSubsystem<LevelLightingRegistry>();
    if (registry == nullptr) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    layout_ = Move(prepared.layout);
    if (auto sized = isReceived_.TryResize(layout_.units.Size()); !sized) {
        return sized;
    }

    if (auto opened = receiver_.Open(extracted_->scene, sceneRevision, layout_, outDirectory,
                                     cancel_->Token());
        !opened) {
        return opened;
    }

    LightmapPreview& preview = *prepared.preview;
    if (auto listed = SetLevels(world, preview); !listed) {
        return listed;
    }

    preview.SetHidden(isHidden_);
    preview.ShowBars(areBarsShown_);
    const uint64 serial = preview.Serial();
    auto begun = registry->BeginNextPreview(Move(prepared.preview));
    if (!begun) {
        return Result<void>::Failure(begun.Error());
    }

    serial_ = serial;
    targetSamples_ = ignis::BakeTargetSamples(extracted_->scene.settings);
    return Result<void>::Success();
}

Result<void> BakePreviewFeed::SetLevels(World& world, LightmapPreview& preview) const noexcept {
    Array<ObjectHandle> levels(detail::IgnisAllocator());
    for (const AssetId& asset : extracted_->publishLevels) {
        const ObjectHandle level = bake_session::FindLevelByAsset(world, asset);
        if (level.IsNull()) {
            continue;
        }

        if (auto pushed = levels.TryPushBack(level); !pushed) {
            return pushed;
        }
    }

    return preview.SetLevels(levels.View());
}

void BakePreviewFeed::Connect(BakeWorkerRunDesc& desc) noexcept {
    if (!IsActive()) {
        return;
    }

    desc.preview = true;
    desc.extension = &BakePreviewReceiver::HandleEvent;
    desc.extensionContext = &receiver_;
    desc.control = &control_;
}

LightmapPreview* BakePreviewFeed::Find(World* world) const noexcept {
    LevelLightingRegistry* registry = BakePreviewFeed_cpp::RegistryOf(world);
    return registry != nullptr ? registry->FindPreview(serial_) : nullptr;
}

void BakePreviewFeed::UpdateLevels(World& world) noexcept {
    LightmapPreview* preview = IsActive() ? Find(&world) : nullptr;
    if (preview == nullptr) {
        return;
    }

    if (auto listed = SetLevels(world, *preview); !listed) {
        End(&world, listed.Error());
    }
}

void BakePreviewFeed::StopReceiving(World* world) noexcept {
    if (!IsActive()) {
        return;
    }

    isReceiving_ = false;
    CloseReceiver();
    if (LightmapPreview* preview = Find(world)) {
        preview->ShowBars(false);
    }
}

void BakePreviewFeed::CloseReceiver() noexcept {
    receiver_.Close();
    batch_ = BakePreviewBatch();
    nextTile_ = 0;
    volume_ = {};
}

void BakePreviewFeed::Update(World* world) noexcept {
    if (!IsActive()) {
        return;
    }

    if (cancel_->IsCancellationRequested()) {
        End(world);
        return;
    }

    if (LevelLightingRegistry* registry = BakePreviewFeed_cpp::RegistryOf(world)) {
        UpdateDisplay(*registry);
    }

    if (!isReceiving_) {
        return;
    }

    LightmapPreview* preview = Find(world);
    if (preview == nullptr) {
        End(world);
        return;
    }

    preview->ShowBars(areBarsShown_);
    if (nextTile_ == batch_.tiles.Size()) {
        receiver_.Take(batch_);
        nextTile_ = 0;
    }

    if (batch_.hasStopped) {
        End(world, batch_.error);
        return;
    }

    if (auto applied = Apply(*preview); !applied) {
        End(world, applied.Error());
        return;
    }

    // 까닭은 렌더 장면이 이미 로그에 남겼다.
    if (const ErrorCode error = preview->Display().error; error != ErrorCode::None) {
        End(world, error);
    }
}

void BakePreviewFeed::UpdateDisplay(LevelLightingRegistry& registry) noexcept {
    // 앞의 시도가 남긴 것이 화면에 있을 수 있다. 함께 숨긴다.
    LightmapPreview* shown = registry.Preview();
    if (LightmapPreview* next = registry.NextPreview()) {
        next->SetHidden(isHidden_);
    }

    status_.isShown = shown != nullptr && shown->Display().isShown;
    status_.blockedEntries = shown != nullptr ? shown->Display().blockedEntries : 0;
    if (shown != nullptr) {
        shown->SetHidden(isHidden_);
    }
}

Result<void> BakePreviewFeed::ApplyTiles(LightmapPreview& preview) noexcept {
    for (usize texels = 0; texels < MaximumTexelsPerUpdate && nextTile_ < batch_.tiles.Size();
         ++nextTile_) {
        const ignis::BakePreviewTile& tile = batch_.tiles[nextTile_];
        const uint32 side = extracted_->scene.allocations[tile.allocation].resolution;
        if (auto written = writer_.Write(tile, layout_.placements[tile.allocation], side,
                                         targetSamples_, preview);
            !written) {
            return written;
        }

        texels += tile.rect.TexelCount();
        bool& isReceived = isReceived_[batch_.units[nextTile_]];
        receivedCount_ += isReceived ? 0u : 1u;
        isReceived = true;
    }

    return Result<void>::Success();
}

Result<void> BakePreviewFeed::Apply(LightmapPreview& preview) noexcept {
    if (auto applied = ApplyTiles(preview); !applied) {
        return applied;
    }

    const bool isInitial = status_.state == LightBakePreviewState::Preparing;
    if (batch_.volume) {
        volume_ = Move(batch_.volume);
        if (!isInitial) {
            preview.SetVolume(Move(volume_));
        }
    }

    // 초벌 파일 하나를 잃어도 그 단위의 다음 그림이 오면 켜진다.
    if (isInitial && batch_.hasInitialEnded && receivedCount_ == isReceived_.Size()) {
        preview.CompleteInitial(Move(volume_));
        status_.state = LightBakePreviewState::Ready;
    }

    return Result<void>::Success();
}

void BakePreviewFeed::Finish(World* world, Span<const BakePublishLevelResult> published) noexcept {
    if (!IsActive()) {
        return;
    }

    if (Find(world) == nullptr) {
        End(world);
        return;
    }

    Array<PublishedLevelLighting> levels(detail::IgnisAllocator());
    for (const BakePublishLevelResult& result : published) {
        if (!result.isPublished) {
            continue;
        }

        PublishedLevelLighting level;
        level.level = bake_session::FindLevelByAsset(*world, result.level);
        level.publishId = result.publishId;
        if (level.level.IsNull()) {
            continue;
        }

        if (auto pushed = levels.TryPushBack(level); !pushed) {
            End(world, pushed.Error());
            return;
        }
    }

    CloseReceiver();
    status_ = LightBakePreviewStatus{};
    world->GetSubsystem<LevelLightingRegistry>()->FinishPreview(levels.View());
}

void BakePreviewFeed::End(World* world, ErrorCode error) noexcept {
    if (!IsActive()) {
        return;
    }

    CloseReceiver();
    cancel_->Cancel();
    status_ = LightBakePreviewStatus{};
    status_.state = LightBakePreviewState::Stopped;
    status_.error = error;
    if (Find(world) != nullptr) {
        world->GetSubsystem<LevelLightingRegistry>()->EndPreview();
    }
}

Result<void> BakePreviewFeed::SetPriority(Span<const LightBakeKey> objects) noexcept {
    if (!IsActive()) {
        return Result<void>::Success();
    }

    const BakeScene& scene = extracted_->scene;
    const Span<const BakeAllocation> allocations = scene.allocations.View();
    Array<uint32> numbers(detail::IgnisAllocator());
    // 할당은 인스턴스의 키 순서다(BakeScene).
    const auto isBefore = [&](const BakeAllocation& allocation, const LightBakeKey& key) noexcept {
        return LightBakeKeyLess(scene.instances[allocation.instance].key, key);
    };
    for (const LightBakeKey& object : objects) {
        for (usize index = algo::LowerBound(allocations, object, isBefore);
             index < allocations.Size() && numbers.Size() < MaximumPriorityAllocations &&
             scene.instances[allocations[index].instance].key == object;
             ++index) {
            if (auto pushed = numbers.TryPushBack(static_cast<uint32>(index)); !pushed) {
                return pushed;
            }
        }
    }

    auto text = ignis::FormatBakePriority(numbers.View(), detail::IgnisAllocator());
    return text ? control_.Send(ignis::BakePriorityCommandName, text.Value().View())
                : Result<void>::Failure(text.Error());
}

} // namespace rocks::bake_preview
