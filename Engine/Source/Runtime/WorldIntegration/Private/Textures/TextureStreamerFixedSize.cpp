#include <WorldIntegration/Textures/TextureStreamer.h>

#include <Core/Math/MathUtility.h>

// 정해진 크기로 그리는 사용자(TextureUseKind::FixedSize)의 일이다. 가상 텍스처의 페이지처럼 한 번
// 그려 두고 오래 쓰는 그림이라, 텍스처가 더 올라온 뒤 언제 다시 그릴지를 정한다
// (Docs/Design/TextureStreaming 5.10.6절).
namespace rocks {

uint32 TextureStreamer::UsefulMips(const TextureRow& row, const UseRow& use, uint32 mips) noexcept {
    return math::Min(mips, row.desc.plan.MipsForSize(use.texelFactor));
}

void TextureStreamer::StartFixedSizes(uint32 user) noexcept {
    UserRow& row = users_.ElementAt(user);
    // 전에 기다린 결과는 쓰임이 이어받았다(InheritUses). 새로 생긴 것만 기다리게 된다.
    row.settling = false;
    row.sharper = false;
    for (uint32 index = row.firstUse; index != NoIndex; index = uses_.ElementAt(index).nextOfUser) {
        row.settling = row.settling || uses_.ElementAt(index).kind == TextureUseKind::FixedSize;
    }

    if (row.settling) {
        WatchUser(user);
    }
}

void TextureStreamer::WaitForFixedSizes(uint32 user) noexcept {
    UserRow& row = users_.ElementAt(user);
    // 기다리는 중에 또 바뀐 것까지 처음부터 다시 기다리면, 텍스처 여럿이 번갈아 바뀌는 동안 끝나지
    // 않는다.
    if (row.settling) {
        return;
    }

    row.settling = true;
    row.sharper = false;
    for (uint32 index = row.firstUse; index != NoIndex; index = uses_.ElementAt(index).nextOfUser) {
        UseRow& use = uses_.ElementAt(index);
        use.settled = false;
        use.wantedMips = 0;
    }

    WatchUser(user);
}

void TextureStreamer::NoteFixedSizeMips(const TextureRow& row, uint32 previousMips) noexcept {
    const AssetRow& asset = assets_.ElementAt(row.asset);
    if (asset.fixedSizes == 0 || row.residentMips == previousMips ||
        textures_.Find(asset.primary.slot) != &row) {
        return;
    }

    for (uint32 index = asset.firstUse; index != NoIndex;
         index = uses_.ElementAt(index).nextOfAsset) {
        UseRow& use = uses_.ElementAt(index);
        if (use.kind != TextureUseKind::FixedSize) {
            continue;
        }

        use.lowestMips = math::Min(use.lowestMips, row.residentMips);
        if (UsefulMips(row, use, row.residentMips) != UsefulMips(row, use, previousMips)) {
            WaitForFixedSizes(use.user);
        }
    }
}

void TextureStreamer::ForgetDrawnMips(uint32 asset) noexcept {
    const AssetRow& row = assets_.ElementAt(asset);
    if (row.fixedSizes == 0) {
        return;
    }

    for (uint32 index = row.firstUse; index != NoIndex;
         index = uses_.ElementAt(index).nextOfAsset) {
        UseRow& use = uses_.ElementAt(index);
        if (use.kind == TextureUseKind::FixedSize) {
            use.drawnMips = 0;
            use.lowestMips = 0;
            WaitForFixedSizes(use.user);
        }
    }
}

bool TextureStreamer::HasSharperTextures(const UserRow& user) const noexcept {
    for (uint32 index = user.firstUse; index != NoIndex;
         index = uses_.ElementAt(index).nextOfUser) {
        const UseRow& use = uses_.ElementAt(index);
        const TextureRow* row = textures_.Find(assets_.ElementAt(use.asset).primary.slot);
        if (row == nullptr || use.kind != TextureUseKind::FixedSize) {
            continue;
        }

        const uint32 current = UsefulMips(*row, use, KeptMipsOf(*row));
        const uint32 drawn = UsefulMips(*row, use, use.drawnMips);
        const uint32 lowest = UsefulMips(*row, use, use.lowestMips);
        if (current > drawn || (current == drawn && lowest < drawn)) {
            return true;
        }
    }

    return false;
}

bool TextureStreamer::TakeSharperTextures(TextureUserId user) noexcept {
    UserRow* row = users_.Find(user.slot);
    if (row == nullptr || !row->sharper) {
        return false;
    }

    row->sharper = false;
    for (uint32 index = row->firstUse; index != NoIndex;) {
        UseRow& use = uses_.ElementAt(index);
        const TextureRow* texture = textures_.Find(assets_.ElementAt(use.asset).primary.slot);
        use.drawnMips = texture != nullptr ? KeptMipsOf(*texture) : 0;
        use.lowestMips = use.drawnMips;
        index = use.nextOfUser;
    }

    return true;
}

uint32 TextureStreamer::FixedSizeUsersLeft() const noexcept {
    uint32 count = 0;
    for (usize index = 0; index < watchedUsers_.Size() && !IsShort(); ++index) {
        const UserRow* user = users_.Find(watchedUsers_[index].slot);
        count += user != nullptr && (user->settling || user->sharper) &&
                         (viewpoints_.IsEmpty() || HasViewpoint(viewpoints_.View(), user->world))
                     ? 1u
                     : 0u;
    }

    return count;
}

uint32 TextureStreamer::FixedSizeUsersLeft(uint32 world) const noexcept {
    uint32 count = 0;
    for (usize index = 0; index < watchedUsers_.Size() && !IsShort(); ++index) {
        const UserRow* user = users_.Find(watchedUsers_[index].slot);
        count +=
            user != nullptr && (user->settling || user->sharper) && user->world == world ? 1u : 0u;
    }

    return count;
}

} // namespace rocks
