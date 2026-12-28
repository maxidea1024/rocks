#include <WorldIntegration/Textures/TextureStreamer.h>

#include <Core/Math/MathUtility.h>

// 필요한 mip이 다 올라왔는지의 판단이다. 사용자 하나를 기다리는 것(Docs/Design/TextureStreaming
// 5.7.4절)과, 텍스처를 새로 쓰기 시작한 뒤 처음 다 올라올 때까지 지켜보는 것(5.7.7절)이다.
namespace rocks {

bool TextureStreamer::HasReached(const TextureRow& row, uint64 serial,
                                 uint32& wantedMips) const noexcept {
    const uint32 kept = KeptMipsOf(row);
    if (kept >= AvailableMips(row)) {
        return true;
    }

    if (const uint32 target = FixedTarget(row); target != 0) {
        return kept >= target || row.fixedFailed;
    }

    if (planFailureLogged_ || cycleRunning_ || !row.planned || serial > finishedSerial_) {
        return false;
    }

    const auto residency = planner_.FindResidency(row.planHandle);
    if (!residency) {
        return false;
    }

    const uint32 budgeted = residency.Value().budgetedMips;
    wantedMips = wantedMips == 0 ? budgeted : math::Min(wantedMips, budgeted);
    return kept >= wantedMips;
}

// ---- 사용자 하나의 기다림(IsUserSettled) ----

bool TextureStreamer::IsUseSettled(UseRow& use, const UserRow& user) const noexcept {
    // 장치에 없는 텍스처와 크기를 정하지 않는 쓰임은 기다릴 목표가 없다.
    const TextureRow* row = textures_.Find(assets_.ElementAt(use.asset).primary.slot);
    if (row == nullptr || use.kind == TextureUseKind::Ignored) {
        return true;
    }

    // 계산이나 전송이 메모리가 모자라 멈췄으면 언제 올라올지 모른다.
    const bool isShort = shortTicks_ != 0 || (planFailureLogged_ && FixedTarget(*row) == 0);
    return isShort || HasReached(*row, user.usesSerial, use.wantedMips);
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

// ---- 처음 올라오기 ----

bool TextureStreamer::HasUses(const AssetRow& asset) noexcept {
    return asset.firstUse != NoIndex || asset.unmeasured != 0;
}

void TextureStreamer::WatchAsset(uint32 index, bool restart) noexcept {
    AssetRow& asset = assets_.ElementAt(index);
    const TextureRow* row = textures_.Find(asset.primary.slot);
    if (row == nullptr || KeptMipsOf(*row) >= AvailableMips(*row)) {
        return;
    }

    AssetWatch& watch = asset.watch;
    if (watch.active && !restart) {
        // 지금 지켜보는 것이 끝난 뒤에 본다. 매 프레임 새로 쓰기 시작해도 앞의 것은 끝난다.
        watch.nextSerial = changeSerial_;
        return;
    }

    const bool listed = watch.active;
    watch = {.serial = changeSerial_, .startMips = KeptMipsOf(*row), .active = true};
    if (!listed) {
        // 자리는 에셋을 더할 때 잡아 두었다.
        (void)watchedAssets_.TryPushBack(assets_.HandleAt(index));
        ++settlingAssets_;
    }
}

bool TextureStreamer::StepWatch(AssetRow& asset) noexcept {
    const TextureRow* row = textures_.Find(asset.primary.slot);
    if (row == nullptr || !HasUses(asset)) {
        return true;
    }

    // 관찰 지점이 없던 계산은 재는 사용자에게 필요한 크기를 모른다. 이미 다 올라왔거나 고정
    // 목표면 계산과 상관없다.
    AssetWatch& watch = asset.watch;
    const bool blind = cycleViewpoints_.IsEmpty() && asset.unmeasured == 0 &&
                       FixedTarget(*row) == 0 && KeptMipsOf(*row) < AvailableMips(*row);
    if (blind || !HasReached(*row, watch.serial, watch.wantedMips)) {
        return false;
    }

    const uint32 kept = KeptMipsOf(*row);
    if (kept > watch.startMips) {
        asset.settledRevision = ++settledRevision_;
    }

    if (watch.nextSerial == 0) {
        return true;
    }

    watch = {.serial = watch.nextSerial, .startMips = kept, .active = true};
    return false;
}

void TextureStreamer::SettleWatchedAssets() noexcept {
    usize kept = 0;
    for (usize index = 0; index < watchedAssets_.Size(); ++index) {
        const SlotHandle handle = watchedAssets_[index];
        AssetRow* asset = assets_.Find(handle);
        if (asset == nullptr) {
            continue;
        }

        if (StepWatch(*asset)) {
            asset->watch = {};
            --settlingAssets_;
            continue;
        }

        watchedAssets_[kept++] = handle;
    }

    (void)watchedAssets_.TryResize(kept);
}

uint32 TextureStreamer::SettlingTextures() const noexcept {
    // 메모리가 모자라면 언제 올라올지 모르므로 기다리게 하지 않는다.
    return shortTicks_ != 0 || planFailureLogged_ ? 0 : settlingAssets_;
}

uint64 TextureStreamer::SettledRevisionOf(AssetId texture) const noexcept {
    const uint32* found = assetIndices_.Find(texture);
    return found != nullptr ? assets_.ElementAt(*found).settledRevision : 0;
}

} // namespace rocks
