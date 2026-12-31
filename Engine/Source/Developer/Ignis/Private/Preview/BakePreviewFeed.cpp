#include "BakePreviewFeed.h"

#include "../IgnisAllocator.h"
#include "../Session/FindLevelByAsset.h"

#include <Core/Algorithms.h>
#include <Core/Diagnostics/Log.h>
#include <Ignis/BakeExtractResult.h>
#include <Ignis/BakeWorkerRunDesc.h>
#include <IgnisCore/Estimate/BakeSampleCounts.h>
#include <IgnisCore/Preview/BakePriority.h>
#include <Platform/PlatformMath.h>
#include <StaticLighting/Lightmap/LightmapConstants.h>
#include <StaticLightingWorld/LevelLightingRegistry.h>
#include <World/World.h>
#include <WorldIntegration/Rendering/LightmapPreviewLimits.h>

namespace rocks::bake_preview {

namespace BakePreviewFeed_cpp {

namespace {

constexpr LogCategory LogIgnisPreview{"Ignis"};

// 밝기 1의 초록이다(UE GPU Lightmass의 진행 막대). 색은 √UVW와 LogL, 방향은 상수 항뿐이다.
void SetBarTexel(LightmapPreviewDesc& desc) noexcept {
    desc.barTexel[0][1] = Float16::FromFloat(1.0f);
    desc.barTexel[0][3] =
        Float16::FromFloat(platform::PlatformMath::Log2(1.0f + LightmapHqLogBlackPoint));
    desc.barTexel[1][3] = Float16::FromFloat(0.5f);
}

} // namespace

} // namespace BakePreviewFeed_cpp

BakePreviewFeed::BakePreviewFeed() noexcept
    : control_(detail::IgnisAllocator()), isReceived_(detail::IgnisAllocator()) {
}

void BakePreviewFeed::Begin(World& world, const BakeExtractResult& extracted,
                            const ContentHash& sceneRevision, StringView outDirectory,
                            const CancelToken& cancel) noexcept {
    using namespace BakePreviewFeed_cpp;
    extracted_ = &extracted;
    status_ = LightBakePreviewStatus{};
    if (auto started = Start(world, sceneRevision, outDirectory, cancel); !started) {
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
                                    StringView outDirectory, const CancelToken& cancel) noexcept {
    auto* registry = world.GetSubsystem<LevelLightingRegistry>();
    if (registry == nullptr) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    LightmapPreviewDesc desc(detail::IgnisAllocator());
    if (auto laidOut = LayOutBakePreview(*extracted_, desc, layout_); !laidOut) {
        return laidOut;
    }

    if (auto sized = isReceived_.TryResize(layout_.units.Size()); !sized) {
        return sized;
    }

    auto linked = CancelSource::CreateLinked(detail::IgnisAllocator(), cancel);
    if (!linked) {
        return Result<void>::Failure(linked.Error());
    }

    if (auto opened = receiver_.Open(extracted_->scene, sceneRevision, layout_, outDirectory,
                                     linked.Value().Token());
        !opened) {
        return opened;
    }

    BakePreviewFeed_cpp::SetBarTexel(desc);
    desc.maximumBytes = MaximumLightmapPreviewBytes();
    desc.cancel = linked.Value().Token();
    auto begun = registry->BeginPreview(Move(desc));
    if (!begun) {
        return Result<void>::Failure(begun.Error());
    }

    if (auto listed = SetLevels(world, *begun.Value()); !listed) {
        registry->EndPreview();
        return listed;
    }

    cancel_ = Move(linked.Value());
    serial_ = begun.Value()->Serial();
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
    auto* registry = world != nullptr ? world->GetSubsystem<LevelLightingRegistry>() : nullptr;
    LightmapPreview* preview = registry != nullptr ? registry->Preview() : nullptr;
    return preview != nullptr && preview->Serial() == serial_ ? preview : nullptr;
}

void BakePreviewFeed::Update(World* world) noexcept {
    if (!IsActive()) {
        return;
    }

    LightmapPreview* preview = Find(world);
    if (preview == nullptr || cancel_.IsCancellationRequested()) {
        End(world);
        return;
    }

    preview->SetHidden(isHidden_);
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

    const LightmapPreviewDisplay& display = preview->Display();
    status_.isShown = display.isShown;
    status_.blockedEntries = display.blockedEntries;
    // 까닭은 렌더 장면이 이미 로그에 남겼다.
    if (display.error != ErrorCode::None) {
        End(world, display.error);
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

    receiver_.Close();
    batch_ = BakePreviewBatch();
    nextTile_ = 0;
    status_ = LightBakePreviewStatus{};
    world->GetSubsystem<LevelLightingRegistry>()->FinishPreview(levels.View());
}

void BakePreviewFeed::End(World* world, ErrorCode error) noexcept {
    if (!IsActive()) {
        return;
    }

    receiver_.Close();
    cancel_.Cancel();
    batch_ = BakePreviewBatch();
    nextTile_ = 0;
    volume_ = {};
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
