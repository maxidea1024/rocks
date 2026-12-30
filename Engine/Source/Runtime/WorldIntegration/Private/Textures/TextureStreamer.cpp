#include "TextureStreamerLog.h"

#include <WorldIntegration/Textures/TextureStreamer.h>

#include <Base/NumericLimits.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <RenderBase/RenderLane.h>
#include <RenderData/TextureStreamingSettings.h>

// 등록과 사용 기록의 표, 공개 함수다. 계산은 TextureStreamerPlan.cpp, 전송은
// TextureStreamerTransfers.cpp, 다 올라왔는지의 판단은 TextureStreamerSettle.cpp, 정해진
// 크기로 그리는 사용자는 TextureStreamerFixedSize.cpp, pin은 TextureStreamerPins.cpp, 장치 메모리가
// 모자랄 때의 일은 TextureStreamerMemory.cpp에 있다(Docs/Design/TextureStreaming 5.7.2절).
namespace rocks {

namespace {

bool IsBoostValid(float boost) noexcept {
    constexpr float MaxBoost = 100.0f;
    return boost > 0.0f && boost <= MaxBoost;
}

// 계수가 뜻이 있는 종류인가다.
bool HasFactor(TextureUseKind kind) noexcept {
    return kind == TextureUseKind::Measured || kind == TextureUseKind::FixedSize;
}

} // namespace

TextureStreamer::TextureStreamer(Allocator& allocator, WorkerScheduler* scheduler,
                                 render::RenderLane& lane, graphics::Device& device,
                                 TextureMipProvider& provider) noexcept
    : allocator_(allocator), scheduler_(scheduler), lane_(lane), device_(device),
      provider_(provider), planner_(allocator), transfers_(allocator, lane, device),
      textures_(allocator), assets_(allocator), assetWorlds_(allocator), users_(allocator),
      uses_(allocator), assetIndices_(allocator), pins_(allocator), dirtyTextures_(allocator),
      dirtyUses_(allocator), removedTextures_(allocator), removedUses_(allocator),
      waitingFixed_(allocator), shortTextures_(allocator), watchedUsers_(allocator),
      watchedWorlds_(allocator), texturesByPlan_(allocator), activeTransfers_(allocator),
      results_(allocator), changes_(allocator), viewpoints_(allocator), cycleViewpoints_(allocator),
      cyclePins_(allocator), cyclePinOwners_(allocator) {
}

TextureStreamer::~TextureStreamer() noexcept {
    Shutdown();
}

// ---- 설정 ----

Result<void>
TextureStreamer::ApplySettings(const render::TextureStreamingSettings& settings) noexcept {
    constexpr uint64 Mebibyte = 1024ull * 1024;
    streaming::ResidencySettings residency = settings_;
    residency.framesPerUpdate = settings.framesPerUpdate;
    residency.poolBytes = settings.poolMebibytes != 0 ? settings.poolMebibytes * Mebibyte
                                                      : NumericLimits<uint64>::Max();
    residency.limitToDevice = settings.limitToVram;
    residency.temporaryBytes = settings.temporaryMebibytes * Mebibyte;
    residency.hiddenScale = settings.hiddenScale;
    residency.maxHiddenBoost = settings.maxHiddenBoost;
    residency.maxEffectiveScreenSize = settings.maxScreenSize;
    // 실패하면 아무것도 바꾸지 않도록 실패할 수 있는 것을 먼저 한다. SetBoost와 SetGroupLevels는
    // 여기서 실패하지 않는다.
    const streaming::TextureGroupLevels levels{.quality = settings.groupQualityLevel,
                                               .maxQuality = settings.groupMaxQualityLevel,
                                               .memoryTier = settings.groupMemoryTier};
    const Result<void> set = IsBoostValid(settings.boost) && settings.vramPercent <= 100 &&
                                     streaming::AreTextureGroupLevelsValid(levels)
                                 ? SetSettings(residency)
                                 : Result<void>::Failure(ErrorCode::InvalidArgument);
    if (!set) {
        if (!settingsFailureLogged_) {
            settingsFailureLogged_ = true;
            Log::Error(LogTextureStreamer,
                       "The texture streaming settings could not be applied: {Error}; the "
                       "previous ones stay",
                       ErrorCodeName(set.Error()));
        }

        return Result<void>::Failure(set.Error());
    }

    deviceSettings_.percent = settings.vramPercent;
    deviceSettings_.reserveBytes = settings.vramReserveMebibytes * Mebibyte;
    (void)SetBoost(settings.boost);
    (void)SetGroupLevels(levels);
    SetMipBias(settings.mipBias);
    SetUploadLimits({.maxUploads = settings.maxUploadsPerFrame,
                     .maxUploadBytes = settings.uploadMebibytesPerFrame * Mebibyte});
    SetEnabled(settings.enabled);
    if (settings.retryRequests != retryRequests_) {
        retryRequests_ = settings.retryRequests;
        ClearFailures();
    }

    return Result<void>::Success();
}

Result<void> TextureStreamer::SetSettings(const streaming::ResidencySettings& settings) noexcept {
    if (settings == settings_) {
        return Result<void>::Success();
    }

    // 검사는 계획과 같은 규칙이다. 도는 계산을 기다리지 않도록 빈 계획으로 본다.
    streaming::ResidencyPlanner checker(allocator_);
    if (auto valid = checker.SetSettings(settings); !valid) {
        return valid;
    }

    settings_ = settings;
    ++changeSerial_;
    return Result<void>::Success();
}

void TextureStreamer::SetEnabled(bool enabled) noexcept {
    if (enabled_ == enabled) {
        return;
    }

    enabled_ = enabled;
    ++enabledChanges_;
    for (usize index = 0; index < textures_.SlotCount(); ++index) {
        if (TextureRow* row = textures_.FindAt(index)) {
            // 목표가 새로 정해지므로 전에 멈춘 것도 한 번 더 해 본다.
            ForgetFailures(*row);
            UpdateTarget(static_cast<uint32>(index));
        }
    }
}

void TextureStreamer::SetMipBias(uint32 mipBias) noexcept {
    // mip 수보다 큰 값은 모두 같은 뜻이다.
    mipBias = math::Min(mipBias, streaming::MaxStreamingMips);
    if (mipBias_ == mipBias) {
        return;
    }

    mipBias_ = mipBias;
    for (usize index = 0; index < textures_.SlotCount(); ++index) {
        if (TextureRow* row = textures_.FindAt(index)) {
            row->descChanged = true;
            MarkTexture(static_cast<uint32>(index));
        }
    }
}

Result<void> TextureStreamer::SetGroupLevels(const streaming::TextureGroupLevels& levels) noexcept {
    if (!streaming::AreTextureGroupLevelsValid(levels)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (groupLevels_ == levels) {
        return Result<void>::Success();
    }

    groupLevels_ = levels;
    for (usize index = 0; index < textures_.SlotCount(); ++index) {
        if (TextureRow* row = textures_.FindAt(index)) {
            row->descChanged = true;
            UpdateTarget(static_cast<uint32>(index));
        }
    }

    return Result<void>::Success();
}

Result<void> TextureStreamer::SetBoost(float boost) noexcept {
    if (!IsBoostValid(boost)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (boost_ != boost) {
        boost_ = boost;
        ++changeSerial_;
    }

    return Result<void>::Success();
}

// ---- 텍스처 ----

uint32 TextureStreamer::IndexOf(StreamedTextureId texture) const noexcept {
    return textures_.Find(texture.slot) != nullptr ? texture.slot.index : NoIndex;
}

Result<StreamedTextureId> TextureStreamer::Add(const StreamedTextureDesc& desc) noexcept {
    using Added = Result<StreamedTextureId>;
    if (shutDown_) {
        return Added::Failure(ErrorCode::ShuttingDown);
    }

    const bool consistent = !desc.asset.IsNull() && !desc.handle.IsNull() &&
                            streaming::ValidateStreamingTextureDesc(desc.plan).IsOk() &&
                            desc.fullDesc.mipLevels == desc.plan.mipCount &&
                            desc.residentMips >= desc.plan.residentTailMips &&
                            desc.residentMips <= desc.plan.mipCount;
    // 전송이 거칠 수 있는 mip 수는 모두 장치가 만들 수 있어야 한다.
    bool resides = consistent;
    for (uint32 mips = desc.plan.residentTailMips; resides && mips <= desc.plan.mipCount; ++mips) {
        resides = streaming::MipTransferQueue::CanReside(desc.fullDesc, mips);
    }

    if (!resides) {
        return Added::Failure(ErrorCode::InvalidArgument);
    }

    // 뒤의 단계가 할당하지 않도록 자리를 모두 먼저 잡는다. 지우기와 전송의 결과는 실패할 수 없다.
    // 목록마다 살아 있는 등록 하나가 한 번만 들고, 지운 등록의 옛 항목이 그 앞에 남아 있을 수 있다.
    const usize count = textures_.Size() + 1;
    Result<void> reserved = dirtyTextures_.TryEnsureCapacity(dirtyTextures_.Size() + count);
    reserved = reserved ? removedTextures_.TryEnsureCapacity(removedTextures_.Size() + count)
                        : Move(reserved);
    reserved =
        reserved ? waitingFixed_.TryEnsureCapacity(waitingFixed_.Size() + count) : Move(reserved);
    reserved =
        reserved ? shortTextures_.TryEnsureCapacity(shortTextures_.Size() + count) : Move(reserved);
    // Tick 하나에서 등록 하나가 전송을 끝내고 다음 전송을 시작하지 못하면 결과가 둘이다.
    reserved = reserved ? changes_.TryEnsureCapacity(count * 2) : Move(reserved);
    if (!reserved) {
        return Added::Failure(reserved.Error());
    }

    auto asset = FindOrAddAsset(desc.asset);
    if (!asset) {
        return Added::Failure(asset.Error());
    }

    AssetRow& assetRow = assets_.ElementAt(asset.Value());
    if (desc.primary && !assetRow.primary.IsNull()) {
        return Added::Failure(ErrorCode::AlreadyExists);
    }

    TextureRow row;
    row.desc = desc;
    // 등록한 순서가 결과를 바꾸지 않게, 같은 우선순위는 에셋으로 가른다.
    row.desc.plan.tieBreaker = AssetIdHash{}(desc.asset);
    row.asset = asset.Value();
    row.residentMips = desc.residentMips;
    row.requestedMips = desc.residentMips;
    auto added = textures_.TryAdd(Move(row));
    if (!added) {
        ReleaseAssetIfUnused(asset.Value());
        return Added::Failure(added.Error());
    }

    const StreamedTextureId id{added.Value()};
    ++assetRow.textures;
    if (desc.primary) {
        assetRow.primary = id;
        MarkUsesOfAsset(asset.Value());
        ForgetDrawnMips(asset.Value());
    }

    UpdateTarget(id.slot.index);
    if (desc.primary) {
        WatchAsset(asset.Value());
    }

    return Added::Success(id);
}

void TextureStreamer::Remove(StreamedTextureId texture) noexcept {
    const uint32 index = IndexOf(texture);
    if (index == NoIndex) {
        return;
    }

    TextureRow& row = textures_.ElementAt(index);
    if (row.transferring) {
        // 결과는 CollectTransfers가 등록에 적은 번호와 견줘 버린다.
        transfers_.Cancel(row.transfer);
    }

    if (row.planned) {
        (void)removedTextures_.TryPushBack(row.planHandle);
        --plannedTextures_;
    }

    const uint32 asset = row.asset;
    AssetRow& assetRow = assets_.ElementAt(asset);
    if (assetRow.primary == texture) {
        assetRow.primary = {};
        MarkUsesOfAsset(asset);
    }

    fixedBytes_ -= row.countedBytes;
    tailBytes_ -= row.countedTailBytes;
    // dirtyTextures_와 waitingFixed_의 옛 항목은 꺼낼 때 살아 있는지 보고 거른다.
    (void)textures_.TryRemove(texture.slot);
    --assetRow.textures;
    ReleaseAssetIfUnused(asset);
    ++changeSerial_;
}

void TextureStreamer::MakePrimary(StreamedTextureId texture) noexcept {
    const uint32 index = IndexOf(texture);
    if (index == NoIndex) {
        return;
    }

    const uint32 asset = textures_.ElementAt(index).asset;
    AssetRow& assetRow = assets_.ElementAt(asset);
    if (assetRow.primary == texture) {
        return;
    }

    const uint32 previous = IndexOf(assetRow.primary);
    assetRow.primary = texture;
    MarkUsesOfAsset(asset);
    ForgetDrawnMips(asset);
    // 자리를 모르는 사용자는 primary 등록의 desc에만 든다.
    if (previous != NoIndex) {
        InheritPlan(textures_.ElementAt(previous), textures_.ElementAt(index));
    }

    const uint32 changed[2] = {previous, index};
    for (const uint32 each : changed) {
        if (each != NoIndex) {
            textures_.ElementAt(each).descChanged = true;
            MarkTexture(each);
        }
    }

    // 새 판은 옛 판만큼만 채우고 바꾼다. mip이 더 많은 판은 이제부터 마저 올라온다.
    WatchAsset(asset);
}

void TextureStreamer::InheritPlan(const TextureRow& previous, TextureRow& row) noexcept {
    // 전체 mip 수가 다르면 옛 판의 결정으로는 새 판에 몇 개가 필요한지 모른다. 꼬리의 길이는
    // 달라도 된다: 새 판은 자기 꼬리보다 적게 갖고 있지 않다.
    if (previous.desc.plan.mipCount == row.desc.plan.mipCount) {
        row.previousPlan = previous.planned ? previous.planHandle : previous.previousPlan;
    }
}

void TextureStreamer::SetFixedMips(StreamedTextureId texture, uint32 mips) noexcept {
    const uint32 index = IndexOf(texture);
    if (index == NoIndex) {
        return;
    }

    TextureRow& row = textures_.ElementAt(index);
    ForgetFailures(row);
    row.desc.fixedMips = mips;
    UpdateTarget(index);
}

uint32 TextureStreamer::ResidentMips(StreamedTextureId texture) const noexcept {
    const TextureRow* row = textures_.Find(texture.slot);
    return row != nullptr ? row->residentMips : 0;
}

uint32 TextureStreamer::KeptMips(StreamedTextureId texture) const noexcept {
    const TextureRow* row = textures_.Find(texture.slot);
    return row != nullptr ? KeptMipsOf(*row) : 0;
}

bool TextureStreamer::HasAllMips(StreamedTextureId texture) const noexcept {
    const TextureRow* row = textures_.Find(texture.slot);
    return row != nullptr && KeptMipsOf(*row) >= AvailableMips(*row);
}

bool TextureStreamer::HasReachedFixedMips(StreamedTextureId texture) const noexcept {
    const TextureRow* row = textures_.Find(texture.slot);
    const uint32 target = row != nullptr ? FixedTarget(*row) : 0;
    return target != 0 && KeptMips(texture) >= target;
}

bool TextureStreamer::HasFixedFailed(StreamedTextureId texture) const noexcept {
    const TextureRow* row = textures_.Find(texture.slot);
    return row != nullptr && row->fixedFailed && FixedTarget(*row) != 0;
}

void TextureStreamer::ClearFailures() noexcept {
    // 계획의 실패 기록은 계산이 멈춘 때에 지운다.
    WaitForCycle();
    planner_.ClearAllFailures();
    pressure_ = {};
    deviceLost_ = false;
    ++changeSerial_;
    for (usize index = 0; index < textures_.SlotCount(); ++index) {
        if (TextureRow* row = textures_.FindAt(index)) {
            ForgetFailures(*row);
            UpdateTarget(static_cast<uint32>(index));
        }
    }
}

uint32 TextureStreamer::RequiredMips(StreamedTextureId texture) const noexcept {
    const TextureRow* row = textures_.Find(texture.slot);
    return row != nullptr ? RequiredMips(*row) : 0;
}

uint32 TextureStreamer::RequiredMips(const TextureRow& row) const noexcept {
    const streaming::StreamingTextureDesc& plan = row.desc.plan;
    const streaming::TextureMipLimit limit =
        streaming::SelectTextureMipLimit(row.desc.group, groupLevels_);
    return math::Min(plan.mipCount - plan.optionalMips,
                     limit.Apply(plan.mipCount, plan.residentTailMips));
}

uint32 TextureStreamer::AvailableMips(const TextureRow& row) const noexcept {
    const streaming::StreamingTextureDesc& plan = row.desc.plan;
    if (!plan.optionalMipsAvailable || row.optionalFailed) {
        return RequiredMips(row);
    }

    return streaming::SelectTextureMipLimit(row.desc.group, groupLevels_)
        .Apply(plan.mipCount, plan.residentTailMips);
}

void TextureStreamer::ForgetFailures(TextureRow& row) noexcept {
    row.fixedFailed = false;
    row.optionalFailed = false;
    // 고정 목표일 때의 실패를 계획에 넘기지 않는다. 넘기면 계획도 그 mip을 다시 올리지 않는다.
    row.failedMips = 0;
    row.forgetsPlanFailures = true;
    ForgetShortage(row);
}

uint32 TextureStreamer::KeptMipsOf(const TextureRow& row) noexcept {
    return row.transferring ? math::Min(row.residentMips, row.requestedMips) : row.residentMips;
}

uint32 TextureStreamer::FixedTarget(const TextureRow& row) const noexcept {
    const uint32 available = AvailableMips(row);
    if (!enabled_) {
        return available;
    }

    return math::Min(row.desc.fixedMips, available);
}

void TextureStreamer::UpdateTarget(uint32 index) noexcept {
    TextureRow& row = textures_.ElementAt(index);
    const uint32 target = FixedTarget(row);
    if (target != 0) {
        // 필요한 mip을 내리는 전송은 멈춘다. 이미 끝났으면 아래의 대기 줄이 다시 올린다.
        if (row.transferring && row.requestedMips < math::Min(row.residentMips, target)) {
            transfers_.Cancel(row.transfer);
        }

        if (!row.waitingFixed && !row.fixedFailed && row.residentMips < target) {
            row.waitingFixed = true;
            (void)waitingFixed_.TryPushBack(StreamedTextureId{textures_.HandleAt(index)});
        }
    }

    MarkTexture(index);
}

// ---- 에셋 ----

Result<uint32> TextureStreamer::FindOrAddAsset(AssetId id) noexcept {
    if (const uint32* found = assetIndices_.Find(id)) {
        return Result<uint32>::Success(*found);
    }

    AssetRow row;
    row.id = id;
    auto added = assets_.TryAdd(row);
    if (!added) {
        return Result<uint32>::Failure(added.Error());
    }

    const uint32 index = added.Value().index;
    if (auto inserted = assetIndices_.Insert(id, index); !inserted) {
        (void)assets_.TryRemove(added.Value());
        return Result<uint32>::Failure(inserted.Error());
    }

    return Result<uint32>::Success(index);
}

void TextureStreamer::ReleaseAssetIfUnused(uint32 asset) noexcept {
    const AssetRow& row = assets_.ElementAt(asset);
    if (row.textures != 0 || HasUses(row)) {
        return;
    }

    (void)assetIndices_.Erase(row.id);
    (void)assets_.TryRemove(assets_.HandleAt(asset));
}

Result<uint32> TextureStreamer::AddAssetWorld(uint32 asset, uint64 world) noexcept {
    for (uint32 index = assets_.ElementAt(asset).firstWorld; index != NoIndex;) {
        AssetWorldRow& known = assetWorlds_.ElementAt(index);
        if (known.world == world) {
            ++known.users;
            return Result<uint32>::Success(index);
        }

        index = known.nextOfAsset;
    }

    // 지켜보기를 시작하는 일이 실패하지 않게 한다. 지운 행의 옛 항목이 남아 있을 수 있다.
    if (auto reserved =
            watchedWorlds_.TryEnsureCapacity(watchedWorlds_.Size() + assetWorlds_.Size() + 1);
        !reserved) {
        return Result<uint32>::Failure(reserved.Error());
    }

    AssetWorldRow row;
    row.asset = asset;
    row.world = world;
    row.users = 1;
    row.nextOfAsset = assets_.ElementAt(asset).firstWorld;
    auto added = assetWorlds_.TryAdd(row);
    if (!added) {
        return Result<uint32>::Failure(added.Error());
    }

    assets_.ElementAt(asset).firstWorld = added.Value().index;
    return Result<uint32>::Success(added.Value().index);
}

void TextureStreamer::RemoveAssetWorld(uint32 assetWorld) noexcept {
    AssetWorldRow& row = assetWorlds_.ElementAt(assetWorld);
    if (--row.users != 0) {
        return;
    }

    uint32* link = &assets_.ElementAt(row.asset).firstWorld;
    while (*link != assetWorld) {
        link = &assetWorlds_.ElementAt(*link).nextOfAsset;
    }

    *link = row.nextOfAsset;
    // watchedWorlds_의 옛 항목은 꺼낼 때 살아 있는지 보고 거른다.
    (void)assetWorlds_.TryRemove(assetWorlds_.HandleAt(assetWorld));
}

void TextureStreamer::NoteUnmeasuredChanged(uint32 asset) noexcept {
    if (const uint32 texture = IndexOf(assets_.ElementAt(asset).primary); texture != NoIndex) {
        textures_.ElementAt(texture).descChanged = true;
        MarkTexture(texture);
    }
}

// ---- 사용 기록 ----

bool TextureStreamer::IsPlaceValid(const TextureUserPlace& place) noexcept {
    return place.bounds.IsValid() && math::IsFinite(place.margin) && place.margin >= 0.0f;
}

bool TextureStreamer::AreUsesValid(Span<const TextureUse> uses) noexcept {
    for (const TextureUse& use : uses) {
        const bool factorValid = math::IsFinite(use.texelFactor) && use.texelFactor > 0.0f;
        const bool kindValid =
            use.kind == TextureUseKind::Ignored || use.kind == TextureUseKind::FullMips;
        if (use.texture.IsNull() || !(kindValid || (HasFactor(use.kind) && factorValid))) {
            return false;
        }
    }

    return true;
}

Result<uint32> TextureStreamer::AddUses(uint32 user, Span<const TextureUse> uses) noexcept {
    // 뒤의 지우기와 표시가 할당하지 않도록 자리를 먼저 잡는다.
    const usize count = uses_.Size() + uses.Size();
    Result<void> reserved = dirtyUses_.TryEnsureCapacity(dirtyUses_.Size() + count);
    reserved =
        reserved ? removedUses_.TryEnsureCapacity(removedUses_.Size() + count) : Move(reserved);
    if (!reserved) {
        return Result<uint32>::Failure(reserved.Error());
    }

    uint32 first = NoIndex;
    for (const TextureUse& use : uses) {
        auto asset = FindOrAddAsset(use.texture);
        if (!asset) {
            RemoveUses(first);
            return asset;
        }

        auto assetWorld = AddAssetWorld(asset.Value(), users_.ElementAt(user).world);
        if (!assetWorld) {
            ReleaseAssetIfUnused(asset.Value());
            RemoveUses(first);
            return assetWorld;
        }

        UseRow row;
        row.user = user;
        row.asset = asset.Value();
        row.assetWorld = assetWorld.Value();
        // 다른 종류의 계수는 뜻이 없다.
        row.texelFactor = HasFactor(use.kind) ? use.texelFactor : 0.0f;
        row.kind = use.kind;
        const TextureRow* texture = textures_.Find(assets_.ElementAt(asset.Value()).primary.slot);
        row.drawnMips = texture != nullptr ? KeptMipsOf(*texture) : 0;
        row.lowestMips = row.drawnMips;
        row.nextOfUser = first;
        AssetRow& assetRow = assets_.ElementAt(asset.Value());
        row.nextOfAsset = assetRow.firstUse;
        auto added = uses_.TryAdd(row);
        if (!added) {
            RemoveAssetWorld(assetWorld.Value());
            ReleaseAssetIfUnused(asset.Value());
            RemoveUses(first);
            return Result<uint32>::Failure(added.Error());
        }

        first = added.Value().index;
        if (row.nextOfAsset != NoIndex) {
            uses_.ElementAt(row.nextOfAsset).previousOfAsset = first;
        }

        assetRow.firstUse = first;
        MarkUse(first);
        if (use.kind == TextureUseKind::FullMips) {
            assetRow.wholeSerial =
                assetRow.unmeasured + assetRow.fullMips == 0 ? changeSerial_ : assetRow.wholeSerial;
            ++assetRow.fullMips;
        }

        assetRow.fixedSizes += use.kind == TextureUseKind::FixedSize ? 1u : 0u;
    }

    return Result<uint32>::Success(first);
}

void TextureStreamer::RemoveUses(uint32 first) noexcept {
    for (uint32 index = first; index != NoIndex;) {
        const UseRow row = uses_.ElementAt(index);
        if (row.planned) {
            (void)removedUses_.TryPushBack(row.planHandle);
        }

        AssetRow& asset = assets_.ElementAt(row.asset);
        if (row.previousOfAsset != NoIndex) {
            uses_.ElementAt(row.previousOfAsset).nextOfAsset = row.nextOfAsset;
        } else {
            asset.firstUse = row.nextOfAsset;
        }

        if (row.nextOfAsset != NoIndex) {
            uses_.ElementAt(row.nextOfAsset).previousOfAsset = row.previousOfAsset;
        }

        asset.fullMips -= row.kind == TextureUseKind::FullMips ? 1u : 0u;
        asset.fixedSizes -= row.kind == TextureUseKind::FixedSize ? 1u : 0u;
        (void)uses_.TryRemove(uses_.HandleAt(index));
        RemoveAssetWorld(row.assetWorld);
        ReleaseAssetIfUnused(row.asset);
        ++changeSerial_;
        index = row.nextOfUser;
    }
}

Result<TextureUserId> TextureStreamer::AddUser(uint32 world, const TextureUserPlace& place,
                                               Span<const TextureUse> uses) noexcept {
    using Added = Result<TextureUserId>;
    if (shutDown_) {
        return Added::Failure(ErrorCode::ShuttingDown);
    }

    if (!IsPlaceValid(place) || !AreUsesValid(uses)) {
        return Added::Failure(ErrorCode::InvalidArgument);
    }

    // 기다리는 사용자를 적는 일이 실패하지 않게 한다. 지운 사용자의 옛 항목이 남아 있을 수 있다.
    if (auto reserved = watchedUsers_.TryEnsureCapacity(watchedUsers_.Size() + users_.Size() + 1);
        !reserved) {
        return Added::Failure(reserved.Error());
    }

    UserRow row;
    row.place = place;
    row.world = world;
    auto added = users_.TryAdd(row);
    if (!added) {
        return Added::Failure(added.Error());
    }

    auto first = AddUses(added.Value().index, uses);
    if (!first) {
        (void)users_.TryRemove(added.Value());
        return Added::Failure(first.Error());
    }

    UserRow& stored = users_.ElementAt(added.Value().index);
    stored.firstUse = first.Value();
    stored.usesSerial = changeSerial_;
    for (uint32 index = stored.firstUse; index != NoIndex;
         index = uses_.ElementAt(index).nextOfUser) {
        WatchWorld(uses_.ElementAt(index).assetWorld);
    }

    StartFixedSizes(added.Value().index);
    return Added::Success(TextureUserId{added.Value()});
}

Result<void> TextureStreamer::SetUses(TextureUserId user, Span<const TextureUse> uses) noexcept {
    UserRow* row = users_.Find(user.slot);
    if (row == nullptr) {
        return Result<void>::Failure(ErrorCode::StaleHandle);
    }

    if (!AreUsesValid(uses)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // 새 목록을 먼저 만든다. 실패하면 옛 목록이 그대로이고, 겹치는 텍스처의 수가 0을 지나지 않는다.
    auto first = AddUses(user.slot.index, uses);
    if (!first) {
        return Result<void>::Failure(first.Error());
    }

    const bool startsTexture = InheritUses(first.Value(), row->firstUse);
    RemoveUses(row->firstUse);
    row->firstUse = first.Value();
    // 배율만 매 프레임 바뀌는 물체도 언젠가 계산이 따라잡도록, 새 텍스처가 없으면 그대로 둔다.
    row->usesSerial = startsTexture ? changeSerial_ : row->usesSerial;
    StartFixedSizes(user.slot.index);
    return Result<void>::Success();
}

bool TextureStreamer::InheritUses(uint32 first, uint32 previous) noexcept {
    bool startsTexture = false;
    for (uint32 index = first; index != NoIndex; index = uses_.ElementAt(index).nextOfUser) {
        UseRow& use = uses_.ElementAt(index);
        bool known = false;
        for (uint32 old = previous; old != NoIndex; old = uses_.ElementAt(old).nextOfUser) {
            UseRow& row = uses_.ElementAt(old);
            if (row.asset != use.asset) {
                continue;
            }

            // 종류가 바뀌면 필요한 크기도 바뀐다. 새로 쓰기 시작한 것처럼 다시 기다린다. 한
            // 사용자가 같은 텍스처를 같은 종류로 여러 번 쓰면 기다린 결과는 모두 같다.
            if (row.kind == use.kind) {
                known = true;
                use.settled = row.settled;
                use.wantedMips = row.wantedMips;
                // 목록을 바꾸면서 다시 그렸는지는 모른다. 어느 쪽이든 흐린 채로 남지 않는 값을
                // 쓴다.
                use.drawnMips = math::Min(use.drawnMips, row.drawnMips);
                use.lowestMips = math::Min(use.lowestMips, row.lowestMips);
            }

            // 계획 기록은 마지막으로 보인 때를 갖고 있다. 하나를 둘이 갖지 않도록 옛 것에서 뗀다.
            if (!use.planned && row.planned) {
                use.planned = true;
                use.planHandle = row.planHandle;
                use.planTexture = row.planTexture;
                row.planned = false;
            }
        }

        if (!known) {
            startsTexture = true;
            WatchWorld(use.assetWorld);
        }
    }

    return startsTexture;
}

Result<void> TextureStreamer::MoveUser(TextureUserId user, const TextureUserPlace& place) noexcept {
    UserRow* row = users_.Find(user.slot);
    if (row == nullptr) {
        return Result<void>::Failure(ErrorCode::StaleHandle);
    }

    if (!IsPlaceValid(place)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    row->place = place;
    for (uint32 index = row->firstUse; index != NoIndex;
         index = uses_.ElementAt(index).nextOfUser) {
        MarkUse(index);
    }

    return Result<void>::Success();
}

void TextureStreamer::RemoveUser(TextureUserId user) noexcept {
    if (const UserRow* row = users_.Find(user.slot)) {
        RemoveUses(row->firstUse);
        // watchedUsers_의 옛 항목은 꺼낼 때 살아 있는지 보고 거른다.
        (void)users_.TryRemove(user.slot);
    }
}

Result<void> TextureStreamer::AddUnmeasuredUser(AssetId texture) noexcept {
    if (texture.IsNull()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (shutDown_) {
        return Result<void>::Failure(ErrorCode::ShuttingDown);
    }

    auto asset = FindOrAddAsset(texture);
    if (!asset) {
        return Result<void>::Failure(asset.Error());
    }

    auto assetWorld = AddAssetWorld(asset.Value(), Anywhere);
    if (!assetWorld) {
        ReleaseAssetIfUnused(asset.Value());
        return Result<void>::Failure(assetWorld.Error());
    }

    AssetRow& row = assets_.ElementAt(asset.Value());
    if (++row.unmeasured == 1) {
        // 그 뒤의 사용자는 이미 요구한 것과 같은 mip을 쓴다.
        NoteUnmeasuredChanged(asset.Value());
        row.wholeSerial = row.fullMips == 0 ? changeSerial_ : row.wholeSerial;
        WatchWorld(assetWorld.Value());
    }

    return Result<void>::Success();
}

void TextureStreamer::RemoveUnmeasuredUser(AssetId texture) noexcept {
    const uint32* found = assetIndices_.Find(texture);
    if (found == nullptr || assets_.ElementAt(*found).unmeasured == 0) {
        return;
    }

    const uint32 asset = *found;
    if (--assets_.ElementAt(asset).unmeasured == 0) {
        NoteUnmeasuredChanged(asset);
    }

    uint32 assetWorld = assets_.ElementAt(asset).firstWorld;
    while (assetWorlds_.ElementAt(assetWorld).world != Anywhere) {
        assetWorld = assetWorlds_.ElementAt(assetWorld).nextOfAsset;
    }

    RemoveAssetWorld(assetWorld);
    ReleaseAssetIfUnused(asset);
}

uint32 TextureStreamer::UnmeasuredUsersOf(AssetId texture) const noexcept {
    const uint32* found = assetIndices_.Find(texture);
    return found != nullptr ? assets_.ElementAt(*found).unmeasured : 0u;
}

// ---- 표시 ----

void TextureStreamer::MarkTexture(uint32 index) noexcept {
    ++changeSerial_;
    TextureRow& row = textures_.ElementAt(index);
    const uint64 bytes = FixedBytesOf(row);
    if (bytes > row.countedBytes) {
        fixedSerial_ = changeSerial_;
    }

    fixedBytes_ += bytes;
    fixedBytes_ -= row.countedBytes;
    row.countedBytes = bytes;
    const uint64 tailBytes =
        FixedTarget(row) == 0 ? row.desc.plan.BytesFor(row.desc.plan.residentTailMips) : 0;
    tailBytes_ += tailBytes;
    tailBytes_ -= row.countedTailBytes;
    row.countedTailBytes = tailBytes;
    if (!row.dirty) {
        row.dirty = true;
        (void)dirtyTextures_.TryPushBack(index);
    }
}

uint64 TextureStreamer::FixedBytesOf(const TextureRow& row) const noexcept {
    if (FixedTarget(row) == 0) {
        return 0;
    }

    // 아직 올리지 않은 것도 목표의 크기로 센다. 그래야 계획이 그만큼 자리를 비운다.
    const uint32 requested = row.transferring ? row.requestedMips : row.residentMips;
    const uint32 wanted = row.fixedFailed ? 0 : FixedTarget(row);
    return row.desc.plan.BytesFor(math::Max(row.residentMips, math::Max(requested, wanted)));
}

void TextureStreamer::MarkUse(uint32 index) noexcept {
    ++changeSerial_;
    UseRow& row = uses_.ElementAt(index);
    if (!row.dirty) {
        row.dirty = true;
        (void)dirtyUses_.TryPushBack(index);
    }
}

void TextureStreamer::MarkUsesOfAsset(uint32 asset) noexcept {
    for (uint32 index = assets_.ElementAt(asset).firstUse; index != NoIndex;
         index = uses_.ElementAt(index).nextOfAsset) {
        MarkUse(index);
    }
}

// ---- 진단 ----

TextureStreamerStats TextureStreamer::Stats() const noexcept {
    TextureStreamerStats stats;
    stats.textures = textures_.Size();
    stats.users = users_.Size();
    stats.uses = uses_.Size();
    stats.pins = pins_.Size();
    for (const TextureRow& row : textures_) {
        const uint32 target = FixedTarget(row);
        stats.plannedTextures += row.planned ? 1u : 0u;
        if (target != 0) {
            stats.fixedFailed += row.fixedFailed ? 1u : 0u;
            stats.fixedWaiting += !row.fixedFailed && row.residentMips < target ? 1u : 0u;
        }
    }

    stats.fixedBytes = fixedBytes_;
    stats.memoryCeiling = MemoryCeiling();
    stats.deviceLimitBytes =
        pressure_.CeilingBytes() != NumericLimits<uint64>::Max() ? pressure_.CeilingBytes() : 0;
    stats.deviceMemoryFailures = deviceMemoryFailures_;
    stats.memoryRests = memoryRests_;
    stats.pendingChanges =
        dirtyTextures_.Size() + dirtyUses_.Size() + removedTextures_.Size() + removedUses_.Size();
    // 계산 작업이 쓰는 중일 수 있으므로 거둘 때 적어 둔 값을 준다.
    stats.plan = planStats_;
    stats.cyclesStarted = cyclesStarted_;

    stats.transfers = transfers_.Stats();
    return stats;
}

Result<streaming::TextureResidency>
TextureStreamer::FindResidency(StreamedTextureId texture) noexcept {
    using Found = Result<streaming::TextureResidency>;
    const TextureRow* row = textures_.Find(texture.slot);
    if (row == nullptr) {
        return Found::Failure(ErrorCode::StaleHandle);
    }

    if (!row->planned) {
        return Found::Failure(ErrorCode::NotFound);
    }

    WaitForCycle();
    return planner_.FindResidency(row->planHandle);
}

Result<void> TextureStreamer::AppendStates(Array<StreamedTextureState>& states) noexcept {
    if (auto reserved = states.TryReserve(states.Size() + textures_.Size()); !reserved) {
        return reserved;
    }

    WaitForCycle();
    for (const TextureRow& row : textures_) {
        StreamedTextureState state;
        state.asset = assets_.ElementAt(row.asset).id;
        state.mipCount = row.desc.plan.mipCount;
        state.residentMips = row.residentMips;
        state.residentBytes = row.desc.plan.BytesFor(row.residentMips);
        state.fixedMips = FixedTarget(row);
        if (const auto residency = planner_.FindResidency(row.planHandle);
            row.planned && state.fixedMips == 0 && residency) {
            state.idealMips = residency.Value().idealMips;
            state.budgetedMips = residency.Value().budgetedMips;
        }

        (void)states.TryPushBack(state);
    }

    return Result<void>::Success();
}

} // namespace rocks
