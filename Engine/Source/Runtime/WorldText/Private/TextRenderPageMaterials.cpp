#include "TextRenderPageMaterials.h"

#include <WorldIntegration/Materials/RuntimeMaterialStore.h>

namespace rocks::detail {

Result<RuntimeMaterialId> TextRenderPageMaterials::Acquire(RuntimeMaterialStore& store,
                                                           const TextRenderPageKey& key) noexcept {
    using Acquired = Result<RuntimeMaterialId>;
    if (Entry* const found = entries_.Find(key)) {
        ++found->users;
        return Acquired::Success(found->material);
    }

    AssetId parent = key.parent.asset;
    if (key.parent.IsRuntime()) {
        const RuntimeMaterialStore::Record* const record = store.Find(key.parent.runtime);
        if (record == nullptr) {
            return Acquired::Failure(ErrorCode::NotFound);
        }

        parent = record->parent;
    }

    auto made = store.Create(parent);
    if (!made) {
        return made;
    }

    Entry entry;
    entry.material = made.Value();
    entry.users = 1;
    Result<void> ready = Fill(store, key, entry);
    if (ready) {
        if (auto inserted = entries_.Insert(key, entry); !inserted) {
            ready = Result<void>::Failure(inserted.Error());
        }
    }

    if (!ready) {
        (void)store.Release(entry.material);
        return Acquired::Failure(ready.Error());
    }

    return Acquired::Success(entry.material);
}

void TextRenderPageMaterials::Release(const TextRenderPageKey& key) noexcept {
    if (Entry* const found = entries_.Find(key); found != nullptr && found->users != 0) {
        --found->users;
    }
}

bool TextRenderPageMaterials::NeedsUpdate(const RuntimeMaterialStore& store) const noexcept {
    bool needed = false;
    entries_.ForEach([&](const TextRenderPageKey& key, const Entry& entry) noexcept {
        needed = needed || entry.users == 0 || IsBehind(store, key, entry);
    });
    return needed;
}

void TextRenderPageMaterials::Update(RuntimeMaterialStore& store) noexcept {
    // 순회 중이 아니므로 실패하지 않는다. 장면은 그리던 사본을 스스로 놓을 때까지 쓴다.
    (void)entries_.EraseIf([&](const TextRenderPageKey&, const Entry& entry) noexcept {
        if (entry.users != 0) {
            return false;
        }

        (void)store.Release(entry.material);
        return true;
    });
    entries_.ForEach([&](const TextRenderPageKey& key, Entry& entry) noexcept {
        if (IsBehind(store, key, entry)) {
            (void)Fill(store, key, entry);
        }
    });
}

bool TextRenderPageMaterials::IsBehind(const RuntimeMaterialStore& store,
                                       const TextRenderPageKey& key, const Entry& entry) noexcept {
    const RuntimeMaterialStore::Record* const record =
        key.parent.IsRuntime() ? store.Find(key.parent.runtime) : nullptr;
    return record != nullptr && record->version != entry.parentVersion;
}

Result<void> TextRenderPageMaterials::Fill(RuntimeMaterialStore& store,
                                           const TextRenderPageKey& key, Entry& entry) noexcept {
    if (key.parent.IsRuntime()) {
        const RuntimeMaterialStore::Record* const record = store.Find(key.parent.runtime);
        const uint64 version = record != nullptr ? record->version : 0;
        // 복사는 대상의 값을 통째로 바꾸므로 페이지를 그 뒤에 넣는다.
        if (auto copied = store.CaptureValues(key.parent.runtime, entry.material); !copied) {
            return copied;
        }

        entry.parentVersion = version;
    }

    return store.SetFontPage(entry.material, RuntimeMaterialTexture(key.page));
}

} // namespace rocks::detail
