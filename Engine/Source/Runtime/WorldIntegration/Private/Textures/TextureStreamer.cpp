#include <WorldIntegration/Textures/TextureStreamer.h>

#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <RenderBase/RenderLane.h>
#include <RenderData/TextureStreamingSettings.h>

// 등록과 사용 기록의 표, 공개 함수다. 계산은 TextureStreamerPlan.cpp, 전송은
// TextureStreamerTransfers.cpp에 있다(Docs/Design/TextureStreaming 5.7.2절).
namespace rocks {

namespace {

constexpr LogCategory LogTextureStreamer{"WorldIntegration.TextureStreamer"};

bool IsBoostValid(float boost) noexcept {
    constexpr float MaxBoost = 100.0f;
    return boost > 0.0f && boost <= MaxBoost;
}

} // namespace

TextureStreamer::TextureStreamer(Allocator& allocator, WorkerScheduler* scheduler,
                                 render::RenderLane& lane, graphics::Device& device,
                                 TextureMipProvider& provider) noexcept
    : allocator_(allocator), scheduler_(scheduler), lane_(lane), provider_(provider),
      planner_(allocator), transfers_(allocator, lane, device), textures_(allocator),
      assets_(allocator), users_(allocator), uses_(allocator), assetIndices_(allocator),
      dirtyTextures_(allocator), dirtyUses_(allocator), removedTextures_(allocator),
      removedUses_(allocator), waitingFixed_(allocator), watchedUsers_(allocator),
      texturesByPlan_(allocator), activeTransfers_(allocator), results_(allocator),
      changes_(allocator), viewpoints_(allocator), cycleViewpoints_(allocator) {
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
    residency.poolBytes = settings.poolMebibytes * Mebibyte;
    residency.temporaryBytes = settings.temporaryMebibytes * Mebibyte;
    residency.hiddenScale = settings.hiddenScale;
    residency.maxHiddenBoost = settings.maxHiddenBoost;
    residency.maxEffectiveScreenSize = settings.maxScreenSize;
    // 실패하면 아무것도 바꾸지 않도록 실패할 수 있는 것을 먼저 한다. SetBoost는 여기서 실패하지
    // 않는다.
    const Result<void> set = IsBoostValid(settings.boost)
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

    (void)SetBoost(settings.boost);
    SetMipBias(settings.mipBias);
    SetEnabled(settings.enabled);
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
            ForgetFixedFailures(*row);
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
    }

    UpdateTarget(id.slot.index);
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
    // 재지 않는 사용자는 primary 등록의 desc에만 든다.
    const uint32 changed[2] = {previous, index};
    for (const uint32 each : changed) {
        if (each != NoIndex) {
            textures_.ElementAt(each).descChanged = true;
            MarkTexture(each);
        }
    }
}

void TextureStreamer::SetFixedMips(StreamedTextureId texture, uint32 mips) noexcept {
    const uint32 index = IndexOf(texture);
    if (index == NoIndex) {
        return;
    }

    TextureRow& row = textures_.ElementAt(index);
    ForgetFixedFailures(row);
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
    ++changeSerial_;
    for (usize index = 0; index < textures_.SlotCount(); ++index) {
        if (TextureRow* row = textures_.FindAt(index)) {
            row->failedMips = 0;
            ForgetFixedFailures(*row);
            UpdateTarget(static_cast<uint32>(index));
        }
    }
}

uint32 TextureStreamer::RequiredMips(const TextureRow& row) noexcept {
    return row.desc.plan.mipCount - row.desc.plan.optionalMips;
}

uint32 TextureStreamer::AvailableMips(const TextureRow& row) noexcept {
    const bool optional = row.desc.plan.optionalMipsAvailable && !row.optionalFailed;
    return optional ? row.desc.plan.mipCount : RequiredMips(row);
}

void TextureStreamer::ForgetFixedFailures(TextureRow& row) noexcept {
    row.fixedFailed = false;
    row.optionalFailed = false;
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
    // 세는 것이 남았으면 그 사용자가 뺄 때까지 둔다. ignored의 쓰임은 기록이 있다.
    if (row.textures != 0 || row.unmeasured != 0 || row.firstUse != NoIndex) {
        return;
    }

    (void)assetIndices_.Erase(row.id);
    (void)assets_.TryRemove(assets_.HandleAt(asset));
}

void TextureStreamer::CountUnsized(uint32 asset, TextureUseKind kind, bool add) noexcept {
    AssetRow& row = assets_.ElementAt(asset);
    uint32& count = kind == TextureUseKind::FullMips ? row.unmeasured : row.ignored;
    count += add ? 1u : ~0u;
    const bool crossed = count == (add ? 1u : 0u);
    const uint32 texture = crossed ? IndexOf(row.primary) : NoIndex;
    if (texture != NoIndex) {
        textures_.ElementAt(texture).descChanged = true;
        MarkTexture(texture);
    }
}

// ---- 사용 기록 ----

bool TextureStreamer::AreUsesValid(Span<const TextureUse> uses) noexcept {
    for (const TextureUse& use : uses) {
        const bool factorValid = math::IsFinite(use.texelFactor) && use.texelFactor > 0.0f;
        const bool kindValid = use.kind == TextureUseKind::Ignored ||
                               use.kind == TextureUseKind::Measured ||
                               use.kind == TextureUseKind::FullMips;
        if (use.texture.IsNull() || !kindValid ||
            (use.kind == TextureUseKind::Measured && !factorValid)) {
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

        UseRow row;
        row.user = user;
        row.asset = asset.Value();
        row.texelFactor = use.texelFactor;
        row.kind = use.kind;
        row.nextOfUser = first;
        AssetRow& assetRow = assets_.ElementAt(asset.Value());
        row.nextOfAsset = assetRow.firstUse;
        auto added = uses_.TryAdd(row);
        if (!added) {
            ReleaseAssetIfUnused(asset.Value());
            RemoveUses(first);
            return Result<uint32>::Failure(added.Error());
        }

        first = added.Value().index;
        if (row.nextOfAsset != NoIndex) {
            uses_.ElementAt(row.nextOfAsset).previousOfAsset = first;
        }

        assetRow.firstUse = first;
        if (use.kind == TextureUseKind::Measured) {
            MarkUse(first);
        } else {
            CountUnsized(asset.Value(), use.kind, true);
        }
    }

    return Result<uint32>::Success(first);
}

void TextureStreamer::RemoveUses(uint32 first) noexcept {
    for (uint32 index = first; index != NoIndex;) {
        const UseRow row = uses_.ElementAt(index);
        if (row.planned) {
            (void)removedUses_.TryPushBack(row.planHandle);
        }

        if (row.previousOfAsset != NoIndex) {
            uses_.ElementAt(row.previousOfAsset).nextOfAsset = row.nextOfAsset;
        } else {
            assets_.ElementAt(row.asset).firstUse = row.nextOfAsset;
        }

        if (row.nextOfAsset != NoIndex) {
            uses_.ElementAt(row.nextOfAsset).previousOfAsset = row.previousOfAsset;
        }

        (void)uses_.TryRemove(uses_.HandleAt(index));
        if (row.kind != TextureUseKind::Measured) {
            CountUnsized(row.asset, row.kind, false);
        }

        ReleaseAssetIfUnused(row.asset);
        ++changeSerial_;
        index = row.nextOfUser;
    }
}

Result<TextureUserId> TextureStreamer::AddUser(const Box<double>& bounds,
                                               Span<const TextureUse> uses) noexcept {
    using Added = Result<TextureUserId>;
    if (shutDown_) {
        return Added::Failure(ErrorCode::ShuttingDown);
    }

    if (!bounds.IsValid() || !AreUsesValid(uses)) {
        return Added::Failure(ErrorCode::InvalidArgument);
    }

    // 기다리는 사용자를 적는 일이 실패하지 않게 한다. 지운 사용자의 옛 항목이 남아 있을 수 있다.
    if (auto reserved = watchedUsers_.TryEnsureCapacity(watchedUsers_.Size() + users_.Size() + 1);
        !reserved) {
        return Added::Failure(reserved.Error());
    }

    UserRow row;
    row.bounds = bounds;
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

    const bool startsTexture = KeepWaits(first.Value(), row->firstUse);
    RemoveUses(row->firstUse);
    row->firstUse = first.Value();
    // 배율만 매 프레임 바뀌는 물체도 언젠가 계산이 따라잡도록, 새 텍스처가 없으면 그대로 둔다.
    row->usesSerial = startsTexture ? changeSerial_ : row->usesSerial;
    return Result<void>::Success();
}

bool TextureStreamer::KeepWaits(uint32 first, uint32 previous) noexcept {
    bool startsTexture = false;
    for (uint32 index = first; index != NoIndex; index = uses_.ElementAt(index).nextOfUser) {
        UseRow& use = uses_.ElementAt(index);
        uint32 known = previous;
        while (known != NoIndex && uses_.ElementAt(known).asset != use.asset) {
            known = uses_.ElementAt(known).nextOfUser;
        }

        if (known == NoIndex) {
            startsTexture = true;
            continue;
        }

        use.settled = uses_.ElementAt(known).settled;
        use.wantedMips = uses_.ElementAt(known).wantedMips;
    }

    return startsTexture;
}

Result<void> TextureStreamer::MoveUser(TextureUserId user, const Box<double>& bounds) noexcept {
    UserRow* row = users_.Find(user.slot);
    if (row == nullptr) {
        return Result<void>::Failure(ErrorCode::StaleHandle);
    }

    if (!bounds.IsValid()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    row->bounds = bounds;
    for (uint32 index = row->firstUse; index != NoIndex;
         index = uses_.ElementAt(index).nextOfUser) {
        if (uses_.ElementAt(index).kind == TextureUseKind::Measured) {
            MarkUse(index);
        }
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

    CountUnsized(asset.Value(), TextureUseKind::FullMips, true);
    return Result<void>::Success();
}

void TextureStreamer::RemoveUnmeasuredUser(AssetId texture) noexcept {
    const uint32* found = assetIndices_.Find(texture);
    if (found == nullptr || assets_.ElementAt(*found).unmeasured == 0) {
        return;
    }

    const uint32 asset = *found;
    CountUnsized(asset, TextureUseKind::FullMips, false);
    ReleaseAssetIfUnused(asset);
}

uint32 TextureStreamer::UnmeasuredUsersOf(AssetId texture) const noexcept {
    const uint32* found = assetIndices_.Find(texture);
    return found != nullptr ? assets_.ElementAt(*found).unmeasured : 0u;
}

// ---- 기다림 ----

bool TextureStreamer::IsUseSettled(UseRow& use, const UserRow& user) const noexcept {
    // 장치에 없는 텍스처와 크기를 정하지 않는 쓰임은 기다릴 목표가 없다.
    const TextureRow* row = textures_.Find(assets_.ElementAt(use.asset).primary.slot);
    if (row == nullptr || use.kind == TextureUseKind::Ignored) {
        return true;
    }

    const uint32 kept = KeptMipsOf(*row);
    if (kept >= AvailableMips(*row)) {
        return true;
    }

    if (const uint32 target = FixedTarget(*row); target != 0) {
        return kept >= target || row->fixedFailed || shortTicks_ != 0;
    }

    // 계산이나 전송이 메모리가 모자라 멈췄으면 언제 올라올지 모른다.
    if (planFailureLogged_ || shortTicks_ != 0) {
        return true;
    }

    if (cycleRunning_ || !row->planned || user.usesSerial > finishedSerial_) {
        return false;
    }

    const auto residency = planner_.FindResidency(row->planHandle);
    if (!residency) {
        return false;
    }

    const uint32 budgeted = residency.Value().budgetedMips;
    use.wantedMips = use.wantedMips == 0 ? budgeted : math::Min(use.wantedMips, budgeted);
    return kept >= use.wantedMips;
}

bool TextureStreamer::SettleUses(const UserRow& user) noexcept {
    bool settled = true;
    for (uint32 index = user.firstUse; index != NoIndex;) {
        UseRow& use = uses_.ElementAt(index);
        use.settled = use.settled || IsUseSettled(use, user);
        settled = settled && use.settled;
        index = use.nextOfUser;
    }

    return settled;
}

bool TextureStreamer::IsUserSettled(TextureUserId user, TextureUserId replaced) noexcept {
    UserRow* row = users_.Find(user.slot);
    if (row == nullptr) {
        return true;
    }

    if (const UserRow* drawn = users_.Find(replaced.slot); drawn != nullptr) {
        for (uint32 index = row->firstUse; index != NoIndex;) {
            UseRow& use = uses_.ElementAt(index);
            for (uint32 known = drawn->firstUse; known != NoIndex && !use.settled;
                 known = uses_.ElementAt(known).nextOfUser) {
                use.settled = uses_.ElementAt(known).asset == use.asset;
            }

            index = use.nextOfUser;
        }
    }

    if (SettleUses(*row)) {
        return true;
    }

    // 결정은 계산과 계산 사이에만 읽을 수 있고, 그것은 Tick 안이다. 거기서 견준다.
    if (!row->watched) {
        row->watched = true;
        (void)watchedUsers_.TryPushBack(user);
    }

    return false;
}

void TextureStreamer::SettleWatchedUsers() noexcept {
    usize kept = 0;
    for (usize index = 0; index < watchedUsers_.Size(); ++index) {
        const TextureUserId user = watchedUsers_[index];
        UserRow* row = users_.Find(user.slot);
        if (row == nullptr) {
            continue;
        }

        if (SettleUses(*row)) {
            row->watched = false;
            continue;
        }

        watchedUsers_[kept++] = user;
    }

    (void)watchedUsers_.TryResize(kept);
}

// ---- 표시 ----

void TextureStreamer::MarkTexture(uint32 index) noexcept {
    ++changeSerial_;
    TextureRow& row = textures_.ElementAt(index);
    if (!row.dirty) {
        row.dirty = true;
        (void)dirtyTextures_.TryPushBack(index);
    }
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
        if (uses_.ElementAt(index).kind == TextureUseKind::Measured) {
            MarkUse(index);
        }
    }
}

// ---- 진단 ----

TextureStreamerStats TextureStreamer::Stats() const noexcept {
    TextureStreamerStats stats;
    stats.textures = textures_.Size();
    stats.users = users_.Size();
    stats.uses = uses_.Size();
    for (const TextureRow& row : textures_) {
        const uint32 target = FixedTarget(row);
        stats.plannedTextures += row.planned ? 1u : 0u;
        if (target != 0) {
            stats.fixedBytes += row.desc.plan.BytesFor(row.residentMips);
            stats.fixedFailed += row.fixedFailed ? 1u : 0u;
            stats.fixedWaiting += !row.fixedFailed && row.residentMips < target ? 1u : 0u;
        }
    }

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

} // namespace rocks
