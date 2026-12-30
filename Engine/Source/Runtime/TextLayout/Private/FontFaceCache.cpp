// face cache다(Docs/Design/Font 13.3절 — UE FCompositeFontCache::GetFontFace,
// FontCacheCompositeFont.cpp 682–826행).
#include "TextLayoutLog.h"

#include <Platform/Clock.h>
#include <Platform/Fatal.h>
#include <TextLayout/FontFaceCache.h>

namespace rocks::text {

FontFaceCache::FontFaceCache(Allocator& allocator, UniquePtr<TextBackend>&& backend) noexcept
    : allocator_(allocator), backend_(Move(backend)), entries_(allocator),
      ownerThread_(platform::CurrentThreadId()) {
}

FontFaceCache::~FontFaceCache() noexcept {
    for (const Entry& entry : entries_) {
        if (entry.references != 0) {
            platform::Fatal("A composite font outlived its font face cache");
        }
    }
}

Result<UniquePtr<FontFaceCache>> FontFaceCache::TryCreate(Allocator& allocator,
                                                          UniquePtr<TextBackend> backend) noexcept {
    if (backend.Get() == nullptr) {
        return Result<UniquePtr<FontFaceCache>>::Failure(ErrorCode::InvalidArgument);
    }

    return UniquePtr<FontFaceCache>::TryMake(allocator, allocator, Move(backend));
}

bool FontFaceCache::IsOwnerThread() const noexcept {
    return platform::CurrentThreadId() == ownerThread_;
}

void FontFaceCache::RememberFailure(Entry& entry, ErrorCode error) noexcept {
    entry.error = error;
    Log::Error(LogTextLayout,
               "A font face could not be read ({Error}, sub-face {SubFace}, {Bytes} bytes); "
               "its characters use another face of the font",
               ErrorCodeName(error), entry.desc.subFaceIndex, entry.desc.data->ByteCount());
}

bool FontFaceCache::CollectLost(Entry& entry) noexcept {
    if (entry.face.Get() == nullptr || entry.error != ErrorCode::None ||
        entry.face->Failure() == ErrorCode::None) {
        return false;
    }

    RememberFailure(entry, entry.face->Failure());
    ++lostFaces_;
    return true;
}

uint32 FontFaceCache::CollectLostFaces() noexcept {
    if (!IsOwnerThread()) {
        return 0;
    }

    uint32 found = 0;
    for (Entry& entry : entries_) {
        found += CollectLost(entry) ? 1 : 0;
    }

    return found;
}

Result<FontFaceId> FontFaceCache::Acquire(const FontFaceDesc& desc) noexcept {
    if (!IsOwnerThread()) {
        return Result<FontFaceId>::Failure(ErrorCode::WrongThread);
    }

    if (desc.data.Get() == nullptr || !IsValidFontDistanceFieldSettings(desc.distanceField)) {
        return Result<FontFaceId>::Failure(ErrorCode::InvalidArgument);
    }

    // 칸은 글꼴 몇 개뿐이라 차례로 본다(조합 글꼴을 만들 때만 부른다).
    for (usize index = 0; index < entries_.SlotCount(); ++index) {
        Entry* const entry = entries_.FindAt(index);
        if (entry != nullptr && entry->desc == desc) {
            ++entry->references;
            return Result<FontFaceId>::Success(entries_.HandleAt(index));
        }
    }

    auto added = entries_.TryEmplace(allocator_, desc);
    if (added) {
        entries_[added.Value()].references = 1;
    }

    return added;
}

void FontFaceCache::Release(FontFaceId id) noexcept {
    Entry* const entry = entries_.Find(id);
    if (entry == nullptr || entry->references == 0) {
        platform::Fatal("A font face was released more often than it was acquired");
    }

    --entry->references;
}

Result<BackendFace*> FontFaceCache::Open(FontFaceId id) noexcept {
    return OpenEntry(id, !asyncLoading_);
}

Result<BackendFace*> FontFaceCache::OpenBlocking(FontFaceId id) noexcept {
    return OpenEntry(id, true);
}

Result<BackendFace*> FontFaceCache::OpenEntry(FontFaceId id, bool wait) noexcept {
    using Opened = Result<BackendFace*>;
    if (!IsOwnerThread()) {
        return Opened::Failure(ErrorCode::WrongThread);
    }

    Entry* const entry = entries_.Find(id);
    if (entry == nullptr) {
        return Opened::Failure(ErrorCode::NotFound);
    }

    // 잃은 face는 객체가 남아 있어도 실패다.
    (void)CollectLost(*entry);
    if (entry->error != ErrorCode::None) {
        return Opened::Failure(entry->error);
    }

    if (entry->face.Get() != nullptr) {
        entry->used = true;
        return Opened::Success(entry->face.Get());
    }

    if (!wait) {
        auto ready = entry->desc.data->BeginLoad(loadWake_);
        if (!ready) {
            return Opened::Failure(ready.Error());
        }

        if (!ready.Value()) {
            entry->loading = true;
            return Opened::Failure(ErrorCode::NotReady);
        }
    }

    auto opened = backend_->OpenFace(entry->desc);
    ErrorCode error = opened ? ErrorCode::None : opened.Error();
    if (opened) {
        FontFaceInfo info(allocator_);
        if (auto described = opened.Value()->Info(info); described) {
            entry->family = Move(info.family);
            entry->style = Move(info.style);
            entry->face = Move(opened.Value());
            entry->used = true;
            return Opened::Success(entry->face.Get());
        } else {
            error = described.Error();
        }
    }

    // UE는 읽지 못한 파일을 글자마다 다시 읽는다(FontCacheCompositeFont.cpp 694–826행). 결과가
    // 바뀌지 않는 실패는 한 번만 읽고 한 번만 알린다(13.9절 FD21).
    if (!IsRetryable(error)) {
        RememberFailure(*entry, error);
    }

    return Opened::Failure(error);
}

bool FontFaceCache::IsLoading() const noexcept {
    for (const Entry& entry : entries_) {
        if (entry.loading) {
            return true;
        }
    }

    return false;
}

uint32 FontFaceCache::CollectLoadedFaces() noexcept {
    if (!IsOwnerThread()) {
        return 0;
    }

    uint32 found = 0;
    for (Entry& entry : entries_) {
        if (entry.loading && !entry.desc.data->IsLoading()) {
            entry.loading = false;
            ++found;
        }
    }

    return found;
}

void FontFaceCache::WaitForLoads() noexcept {
    if (!IsOwnerThread()) {
        return;
    }

    for (const Entry& entry : entries_) {
        if (entry.loading) {
            entry.desc.data->WaitForLoad();
        }
    }
}

Result<StringView> FontFaceCache::StyleName(FontFaceId id) noexcept {
    if (auto opened = Open(id); !opened) {
        return Result<StringView>::Failure(opened.Error());
    }

    return Result<StringView>::Success(entries_[id].style.View());
}

FontFaceName FontFaceCache::Name(FontFaceId id) const noexcept {
    const Entry* const entry = entries_.Find(id);
    return entry != nullptr ? FontFaceName{entry->family.View(), entry->style.View()}
                            : FontFaceName{};
}

FontDistanceFieldSettings FontFaceCache::DistanceFieldSettings(FontFaceId id) const noexcept {
    const Entry* const entry = entries_.Find(id);
    return entry != nullptr ? entry->desc.distanceField : FontDistanceFieldSettings{};
}

void FontFaceCache::ReleaseUnused(bool closeFaces) noexcept {
    for (usize index = 0; index < entries_.SlotCount(); ++index) {
        Entry* const entry = entries_.FindAt(index);
        if (entry == nullptr) {
            continue;
        }

        if (entry->references == 0) {
            (void)entries_.TryRemove(entries_.HandleAt(index));
            continue;
        }

        if ((closeFaces && !entry->used) || entry->error != ErrorCode::None) {
            entry->face.Reset();
        }

        entry->used = false;
    }
}

usize FontFaceCache::OpenFaceCount() const noexcept {
    usize count = 0;
    for (const Entry& entry : entries_) {
        count += entry.face.Get() != nullptr && entry.error == ErrorCode::None ? 1 : 0;
    }

    return count;
}

} // namespace rocks::text
