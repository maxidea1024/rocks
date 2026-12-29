#include "MaterialNodeTextures.h"

#include "../EditorMaterialLog.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>

namespace rocks::editor {

MaterialNodeTextures::MaterialNodeTextures(Allocator& allocator,
                                           SharedPtr<MaterialNodeTextureAccess> access) noexcept
    : access_(Move(access)), entries_(allocator), retired_(allocator) {
}

MaterialNodeTextures::~MaterialNodeTextures() noexcept {
    for (Entry& entry : entries_) {
        entry.users = 0;
    }

    ReleaseRetired();
}

Result<void> MaterialNodeTextures::Hold(AssetId texture) noexcept {
    if (Entry* entry = FindEntry(texture)) {
        ++entry->users;
        return Result<void>::Success();
    }

    if (auto acquired = access_->Acquire(texture); !acquired) {
        return acquired;
    }

    auto added = entries_.TryPushBack(Entry{.asset = texture, .users = 1});
    if (!added) {
        access_->Release(texture);
    }

    return added;
}

void MaterialNodeTextures::Drop(AssetId texture) noexcept {
    Entry* entry = FindEntry(texture);
    if (entry != nullptr && entry->users != 0) {
        --entry->users;
    }
}

bool MaterialNodeTextures::IsStale(const Entry& entry,
                                   const MaterialNodeTextureReading& reading) noexcept {
    // 새 판을 읽는 동안에는 앞 판을 그대로 쓴다.
    if (reading.state == MaterialNodeTextureState::Waiting) {
        return false;
    }

    if (entry.state == MaterialNodeTextureState::Waiting) {
        return true;
    }

    if (reading.state == MaterialNodeTextureState::Failed) {
        // 보이던 텍스처가 없어졌다(CPU 전용으로 다시 저장했다). 이은 handle은 이미 놓였다.
        return entry.texture != ui::NoUiTexture;
    }

    return !(entry.handle == reading.handle && entry.baseMip == reading.baseMip);
}

bool MaterialNodeTextures::NeedsUpdate() const noexcept {
    for (const Entry& entry : entries_) {
        if (entry.users != 0 && IsStale(entry, access_->Read(entry.asset))) {
            return true;
        }
    }

    return false;
}

bool MaterialNodeTextures::Update() noexcept {
    bool changed = false;
    for (Entry& entry : entries_) {
        const MaterialNodeTextureReading reading = access_->Read(entry.asset);
        if (entry.users == 0 || !IsStale(entry, reading)) {
            continue;
        }

        // 실패해도 같은 판을 프레임마다 다시 잇지 않는다.
        entry.handle = reading.handle;
        entry.baseMip = reading.baseMip;
        if (entry.texture != ui::NoUiTexture) {
            if (auto kept = retired_.TryPushBack(entry.texture); !kept) {
                // 놓을 자리를 기억하지 못하면 앞 판을 계속 보인다.
                Log::Warning(LogEditorMaterial,
                             "The new version of the texture {Asset} could not be shown on the "
                             "nodes ({Error})",
                             entry.asset, ErrorCodeName(kept.Error()));
                continue;
            }

            changed = true;
            entry.texture = ui::NoUiTexture;
        }

        if (reading.state == MaterialNodeTextureState::Failed) {
            entry.state = MaterialNodeTextureState::Failed;
            continue;
        }

        auto shared = access_->Share(entry.asset);
        if (!shared) {
            Log::Warning(LogEditorMaterial,
                         "The texture {Asset} could not be shown on a node ({Error})", entry.asset,
                         ErrorCodeName(shared.Error()));
        }

        entry.state = shared ? MaterialNodeTextureState::Ready : MaterialNodeTextureState::Failed;
        entry.texture = shared ? shared.Value() : ui::NoUiTexture;
    }

    return changed;
}

void MaterialNodeTextures::ReleaseRetired() noexcept {
    for (const ui::UiTextureId texture : retired_) {
        access_->Unshare(texture);
    }

    retired_.Clear();
    for (usize index = entries_.Size(); index > 0; --index) {
        const Entry entry = entries_[index - 1];
        if (entry.users != 0) {
            continue;
        }

        if (entry.texture != ui::NoUiTexture) {
            access_->Unshare(entry.texture);
        }

        access_->Release(entry.asset);
        (void)entries_.TryRemoveAtSwap(index - 1);
    }
}

MaterialNodeTextureState MaterialNodeTextures::StateOf(AssetId texture) const noexcept {
    const Entry* entry = FindEntry(texture);
    return entry != nullptr ? entry->state : MaterialNodeTextureState::Failed;
}

ui::UiTextureId MaterialNodeTextures::Find(AssetId texture) const noexcept {
    const Entry* entry = FindEntry(texture);
    return entry != nullptr ? entry->texture : ui::NoUiTexture;
}

const MaterialNodeTextures::Entry* MaterialNodeTextures::FindEntry(AssetId texture) const noexcept {
    for (const Entry& entry : entries_) {
        if (entry.asset == texture) {
            return &entry;
        }
    }

    return nullptr;
}

MaterialNodeTextures::Entry* MaterialNodeTextures::FindEntry(AssetId texture) noexcept {
    return const_cast<Entry*>(static_cast<const MaterialNodeTextures*>(this)->FindEntry(texture));
}

} // namespace rocks::editor
