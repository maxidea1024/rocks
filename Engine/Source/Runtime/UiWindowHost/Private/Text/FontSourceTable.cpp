#include "FontSourceTable.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Guid.h>
#include <Core/Move.h>
#include <UiWindowHost/WindowHostLog.h>

namespace rocks::ui {

Result<UniquePtr<FontSourceTable>> FontSourceTable::TryCreate(Allocator& allocator,
                                                              text::FontFaceCache& faces) noexcept {
    using Created = Result<UniquePtr<FontSourceTable>>;
    auto made = UniquePtr<FontSourceTable>::TryMake(allocator, allocator, faces);
    if (!made) {
        return Created::Failure(made.Error());
    }

    // UiFontSourceId::None의 칸이다.
    if (auto added = made.Value()->slots_.TryEmplaceBack(allocator); !added) {
        return Created::Failure(added.Error());
    }

    return Created::Success(Move(made.Value()));
}

FontSourceTable::FontSourceTable(Allocator& allocator, text::FontFaceCache& faces) noexcept
    : allocator_(allocator), faces_(faces), slots_(allocator) {
}

FontSourceTable::~FontSourceTable() noexcept {
    for (Slot& slot : slots_) {
        (void)Detach(slot);
    }
}

Result<UiFontSourceId> FontSourceTable::Add(UiFontSource& source) noexcept {
    const usize index = slots_.Size();
    auto added = slots_.TryEmplaceBack(allocator_);
    if (!added) {
        return Result<UiFontSourceId>::Failure(added.Error());
    }

    added.Value()->source = &source;
    added.Value()->revision = source.Revision();
    ++source.attachedTexts_;
    return Result<UiFontSourceId>::Success(static_cast<UiFontSourceId>(index));
}

bool FontSourceTable::Remove(UiFontSourceId id) noexcept {
    Slot* const slot = Find(id);
    if (slot == nullptr || slot->source == nullptr) {
        return false;
    }

    slot->removed = true;
    return Detach(*slot);
}

bool FontSourceTable::Detach(Slot& slot) noexcept {
    bool released = false;
    for (Record& record : slot.records) {
        released |= record.composite.Get() != nullptr;
        // 조합 글꼴이 소스의 자료를 빌릴 수 있으므로 먼저 놓는다.
        record.composite = {};
        if (slot.source != nullptr) {
            slot.source->Release(record.key);
        }
    }

    slot.records.Clear();
    if (slot.source != nullptr) {
        --slot.source->attachedTexts_;
        slot.source = nullptr;
    }

    return released;
}

FontSourceTable::Slot* FontSourceTable::Find(UiFontSourceId id) noexcept {
    const usize index = static_cast<usize>(id);
    return index < slots_.Size() ? &slots_[index] : nullptr;
}

const FontSourceTable::Slot* FontSourceTable::Find(UiFontSourceId id) const noexcept {
    const usize index = static_cast<usize>(id);
    return index < slots_.Size() ? &slots_[index] : nullptr;
}

Result<FontSourceTable::Font> FontSourceTable::Use(UiFontSourceId id, UiAssetKey key,
                                                   StringView culture) noexcept {
    Slot* const slot = Find(id);
    if (slot == nullptr) {
        return Result<Font>::Failure(ErrorCode::InvalidArgument);
    }

    if (slot->removed) {
        return Result<Font>::Failure(ErrorCode::Destroyed);
    }

    Record* record = nullptr;
    for (Record& candidate : slot->records) {
        if (candidate.key == key) {
            record = &candidate;
            break;
        }
    }

    if (record == nullptr) {
        // 자리를 먼저 잡는다(소스에 알린 뒤 적을 곳이 없는 일이 없게).
        if (auto reserved = slot->records.TryEnsureCapacity(slot->records.Size() + 1); !reserved) {
            return Result<Font>::Failure(reserved.Error());
        }

        if (slot->source != nullptr) {
            if (auto acquired = slot->source->Acquire(key); !acquired) {
                return Result<Font>::Failure(acquired.Error());
            }
        }

        record = slot->records.TryEmplaceBack().Value();
        record->key = key;
        // 아직 이 글꼴로 만든 글자가 없으므로 바뀐 것을 알리지 않는다.
        Changes first;
        Refresh(*slot, *record, culture, first);
    }

    Font font{.composite = record->composite.Get(),
              .pending = record->state == State::Pending,
              .use = record->use.Lock()};
    if (!font.use) {
        auto made = SharedPtr<FontUse>::TryMake(allocator_);
        if (!made) {
            return Result<Font>::Failure(made.Error());
        }

        font.use = Move(made.Value());
        record->use = font.use;
    }

    return Result<Font>::Success(Move(font));
}

void FontSourceTable::WarnHostFont(Record& record, const char* reason) noexcept {
    if (!record.warned) {
        record.warned = true;
        Log::Warning(LogUiWindowHost, "Font asset {Key} is drawn with the host font: {Reason}",
                     record.key.id, StringView(reason));
    }
}

void FontSourceTable::Refresh(Slot& slot, Record& record, StringView culture,
                              Changes& changes) noexcept {
    if (slot.source == nullptr) {
        record.state = State::Host;
        record.stale = false;
        WarnHostFont(record, "this text has no font source");
        return;
    }

    const UiFontState found = slot.source->Find(record.key);
    if (!record.stale && found.version == record.version) {
        return;
    }

    State state = State::Host;
    UniquePtr<text::ResolvedCompositeFont> composite;
    if (found.status == UiAssetStatus::Loading) {
        state = State::Pending;
    } else if (found.status == UiAssetStatus::Failed) {
        WarnHostFont(record, "it could not be loaded");
    } else if (found.spec != nullptr) {
        auto made = text::ResolvedCompositeFont::TryCreate(allocator_, faces_, *found.spec);
        auto ready = made ? made.Value()->SetCulture(culture) : Result<void>::Failure(made.Error());
        if (ready) {
            state = State::Composite;
            composite = Move(made.Value());
        } else if (text::FontFaceCache::IsRetryable(ready.Error())) {
            // 지금 상태(준비 중이나 앞 판)를 두고 다음 Update가 다시 한다.
            record.stale = true;
            slot.stale = true;
            return;
        } else {
            WarnHostFont(record, ErrorCodeName(ready.Error()));
        }
    }

    if (found.status == UiAssetStatus::Ready && (state == State::Composite || !found.spec)) {
        // 다시 실패하면 또 알린다.
        record.warned = false;
    }

    changes.flush |= record.composite.Get() != nullptr;
    changes.generation |= state != record.state || state == State::Composite;
    record.composite = Move(composite);
    record.state = state;
    record.version = found.version;
    record.stale = false;
}

FontSourceTable::Changes FontSourceTable::Update(StringView culture) noexcept {
    Changes all;
    for (Slot& slot : slots_) {
        Changes changes;
        const uint64 revision = slot.source != nullptr ? slot.source->Revision() : slot.revision;
        if (revision != slot.revision || slot.stale) {
            slot.revision = revision;
            slot.stale = false;
            for (Record& record : slot.records) {
                Refresh(slot, record, culture, changes);
            }
        }

        if (changes.generation || slot.reshape) {
            slot.reshape = false;
            ++slot.generation;
            all.generation = true;
        }

        all.flush |= changes.flush;
    }

    return all;
}

void FontSourceTable::RequestReshape(UiFontSourceId id) noexcept {
    if (Slot* const slot = Find(id); slot != nullptr && !slot->removed) {
        slot->reshape = true;
    }
}

bool FontSourceTable::HasPendingRetry() const noexcept {
    for (const Slot& slot : slots_) {
        if (slot.reshape || slot.stale) {
            return true;
        }
    }

    return false;
}

uint64 FontSourceTable::Generation(UiFontSourceId id) const noexcept {
    const Slot* const slot = Find(id);
    return slot != nullptr ? slot->generation : 0;
}

bool FontSourceTable::ReleaseUnused() noexcept {
    bool released = false;
    for (Slot& slot : slots_) {
        usize kept = 0;
        for (usize i = 0; i < slot.records.Size(); ++i) {
            Record& record = slot.records[i];
            if (!record.use.IsExpired()) {
                if (kept != i) {
                    slot.records[kept] = Move(record);
                }

                ++kept;
                continue;
            }

            released |= record.composite.Get() != nullptr;
            record.composite = {};
            if (slot.source != nullptr) {
                slot.source->Release(record.key);
            }
        }

        while (slot.records.Size() > kept) {
            (void)slot.records.TryPopBack();
        }
    }

    return released;
}

usize FontSourceTable::FontCount() const noexcept {
    usize count = 0;
    for (const Slot& slot : slots_) {
        count += slot.records.Size();
    }

    return count;
}

Result<void> FontSourceTable::BuildCulture(StringView culture,
                                           Array<text::CompositeFontCulture>& out) const noexcept {
    for (const Slot& slot : slots_) {
        for (const Record& record : slot.records) {
            if (record.composite.Get() == nullptr) {
                continue;
            }

            auto built = record.composite->BuildCulture(culture);
            if (!built) {
                return Result<void>::Failure(built.Error());
            }

            if (auto added = out.TryPushBack(Move(built.Value())); !added) {
                return added;
            }
        }
    }

    return Result<void>::Success();
}

void FontSourceTable::ApplyCulture(Array<text::CompositeFontCulture>& prepared) noexcept {
    usize next = 0;
    for (Slot& slot : slots_) {
        for (Record& record : slot.records) {
            if (record.composite.Get() != nullptr) {
                record.composite->ApplyCulture(Move(prepared[next++]));
            }
        }
    }
}

} // namespace rocks::ui
