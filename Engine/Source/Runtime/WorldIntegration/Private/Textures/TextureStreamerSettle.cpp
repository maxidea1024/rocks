#include <WorldIntegration/Textures/TextureStreamer.h>

#include <Core/Math/MathUtility.h>

// 필요한 mip이 다 올라왔는지의 판단이다. 사용자 하나를 기다리는 것(Docs/Design/TextureStreaming
// 5.7.4절)과, 텍스처를 새로 쓰기 시작한 뒤 처음 다 올라올 때까지 지켜보는 것(5.7.7절)이다.
namespace rocks {

bool TextureStreamer::HasViewpoint(Span<const streaming::StreamingViewpoint> viewpoints,
                                   uint64 world) noexcept {
    for (const streaming::StreamingViewpoint& viewpoint : viewpoints) {
        if (viewpoint.world == world) {
            return true;
        }
    }

    return false;
}

bool TextureStreamer::HasReached(const TextureRow& row, uint64 serial,
                                 uint32& wantedMips) const noexcept {
    const uint32 kept = KeptMipsOf(row);
    if (kept >= AvailableMips(row)) {
        return true;
    }

    if (const uint32 target = FixedTarget(row); target != 0) {
        return kept >= target || row.fixedFailed;
    }

    if (planFailureLogged_ || cycleRunning_ || serial > finishedSerial_) {
        return false;
    }

    // 방금 바꾼 새 판은 다음 계산에야 들어간다. 그때까지는 옛 판의 결정을 따른다. 매 프레임 새 판이
    // 오면 이 길로만 끝난다. 핸들이 무효이거나 이미 지운 것이면 계획이 모른다고 답한다.
    const auto residency = planner_.FindResidency(row.planned ? row.planHandle : row.previousPlan);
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

    // 정해진 크기로 그리는 쓰임은 그 크기까지만 본다. 다른 쓰임이 바라는 더 큰 mip은 기다리지
    // 않는다.
    if (const uint32 kept = KeptMipsOf(*row);
        use.kind == TextureUseKind::FixedSize &&
        kept >= UsefulMips(*row, use, row->desc.plan.mipCount)) {
        return true;
    }

    // 계산이나 전송이 메모리가 모자라 멈췄으면 언제 올라올지 모른다.
    const bool isShort =
        shortTicks_ != 0 || deviceLost_ || (planFailureLogged_ && FixedTarget(*row) == 0);
    return isShort || HasReached(*row, user.usesSerial, use.wantedMips);
}

bool TextureStreamer::SettleUses(UserRow& user) noexcept {
    bool settled = true;
    for (uint32 index = user.firstUse; index != NoIndex;) {
        UseRow& use = uses_.ElementAt(index);
        use.settled = use.settled || IsUseSettled(use, user);
        settled = settled && use.settled;
        index = use.nextOfUser;
    }

    if (settled && user.settling) {
        user.settling = false;
        user.sharper = HasSharperTextures(user);
        sharperRevision_ += user.sharper ? 1u : 0u;
    }

    return settled;
}

void TextureStreamer::WatchUser(uint32 user) noexcept {
    // 자리는 사용자를 더할 때 잡아 두었다.
    if (UserRow& row = users_.ElementAt(user); !row.watched) {
        row.watched = true;
        (void)watchedUsers_.TryPushBack(TextureUserId{users_.HandleAt(user)});
    }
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
    WatchUser(user.slot.index);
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

        if (SettleUses(*row) && !row->sharper) {
            row->watched = false;
            continue;
        }

        watchedUsers_[kept++] = user;
    }

    (void)watchedUsers_.TryResize(kept);
}

// ---- 처음 올라오기 ----

bool TextureStreamer::HasUses(const AssetRow& asset) noexcept {
    return asset.firstWorld != NoIndex;
}

void TextureStreamer::WatchWorld(uint32 index) noexcept {
    AssetWorldRow& watch = assetWorlds_.ElementAt(index);
    const TextureRow* row = textures_.Find(assets_.ElementAt(watch.asset).primary.slot);
    if (row == nullptr || KeptMipsOf(*row) >= AvailableMips(*row)) {
        return;
    }

    if (watch.watched) {
        // 아직 계산이 시작하지 않았으면 같은 계산이 둘을 함께 본다. 이미 시작했으면 지금 것이 끝난
        // 뒤에 본다. 그래서 매 프레임 새로 쓰기 시작하거나 새 판이 와도 앞의 것은 끝난다.
        uint64& serial = watch.serial > cycleSerial_ ? watch.serial : watch.nextSerial;
        serial = changeSerial_;
        return;
    }

    watch.watched = true;
    watch.serial = changeSerial_;
    watch.nextSerial = 0;
    watch.startMips = KeptMipsOf(*row);
    watch.wantedMips = 0;
    // 자리는 행을 더할 때 잡아 두었다.
    (void)watchedWorlds_.TryPushBack(assetWorlds_.HandleAt(index));
}

void TextureStreamer::WatchAsset(uint32 asset) noexcept {
    for (uint32 index = assets_.ElementAt(asset).firstWorld; index != NoIndex;
         index = assetWorlds_.ElementAt(index).nextOfAsset) {
        WatchWorld(index);
    }
}

bool TextureStreamer::StepWatch(AssetWorldRow& watch) noexcept {
    AssetRow& asset = assets_.ElementAt(watch.asset);
    const TextureRow* row = textures_.Find(asset.primary.slot);
    if (row == nullptr) {
        return true;
    }

    // 관찰 지점이 없는 World가 재는 쓰임은 필요한 크기를 모른다. 고정 목표이거나, 끝난 계산이 모든
    // mip을 요구했거나, 이미 다 올라왔으면 관찰 지점과 상관없다. 방금 생긴 요구는 다음 계산을
    // 기다린다. 그 전의 결정은 지금 있는 mip으로 충분하다고 말한다.
    const uint32 kept = KeptMipsOf(*row);
    const bool wantsWhole =
        asset.unmeasured + asset.fullMips != 0 && asset.wholeSerial <= finishedSerial_;
    const bool needsViewpoint = watch.world != Anywhere && !wantsWhole && FixedTarget(*row) == 0 &&
                                kept < AvailableMips(*row);
    if ((needsViewpoint && !HasViewpoint(cycleViewpoints_.View(), watch.world)) ||
        !HasReached(*row, watch.serial, watch.wantedMips)) {
        return false;
    }

    if (kept > watch.startMips) {
        asset.settledRevision = ++settledRevision_;
    }

    if (watch.nextSerial == 0) {
        return true;
    }

    watch.serial = watch.nextSerial;
    watch.nextSerial = 0;
    watch.startMips = kept;
    watch.wantedMips = 0;
    return false;
}

void TextureStreamer::SettleWatchedWorlds() noexcept {
    usize kept = 0;
    for (usize index = 0; index < watchedWorlds_.Size(); ++index) {
        const SlotHandle handle = watchedWorlds_[index];
        AssetWorldRow* watch = assetWorlds_.Find(handle);
        if (watch == nullptr) {
            continue;
        }

        if (StepWatch(*watch)) {
            watch->watched = false;
            continue;
        }

        watchedWorlds_[kept++] = handle;
    }

    (void)watchedWorlds_.TryResize(kept);
}

uint32 TextureStreamer::SettlingTextures() const noexcept {
    uint32 count = 0;
    for (usize index = 0; index < watchedWorlds_.Size() && !IsShort(); ++index) {
        const AssetWorldRow* watch = assetWorlds_.Find(watchedWorlds_[index]);
        count += watch != nullptr && (watch->world == Anywhere || viewpoints_.IsEmpty() ||
                                      HasViewpoint(viewpoints_.View(), watch->world))
                     ? 1u
                     : 0u;
    }

    return count + FixedSizeUsersLeft();
}

uint32 TextureStreamer::SettlingTextures(uint32 world) const noexcept {
    uint32 count = 0;
    for (usize index = 0; index < watchedWorlds_.Size() && !IsShort(); ++index) {
        const AssetWorldRow* watch = assetWorlds_.Find(watchedWorlds_[index]);
        count += watch != nullptr && (watch->world == Anywhere || watch->world == world) ? 1u : 0u;
    }

    return count + FixedSizeUsersLeft(world);
}

uint64 TextureStreamer::SettledRevisionOf(AssetId texture) const noexcept {
    const uint32* found = assetIndices_.Find(texture);
    return found != nullptr ? assets_.ElementAt(*found).settledRevision : 0;
}

} // namespace rocks
