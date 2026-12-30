#include "LocalizationInternal.h"
#include <Core/Algorithms.h>
#include <Localization/CodeTextRegistry.h>
#include <Localization/Loc.h>
#include <Localization/TextMemory.h>

namespace rocks::detail {

namespace {

struct RegisteredCodeText {
    explicit RegisteredCodeText(Allocator& allocator) noexcept : key(allocator), source(allocator) {
    }

    RegisteredCodeText(RegisteredCodeText&&) noexcept = default;
    RegisteredCodeText& operator=(RegisteredCodeText&&) noexcept = default;
    String key;
    String source;
};

// 등록부다. 항목은 키 byte 순으로 정렬되어 있다(이진 탐색). 기본 문구 allocator에 둔다. 소멸자를
// 부르지 않는 정적 저장소다(문구 allocator와 같은 이유 — 4.8절).
// 못 찾았다고 알린 키 수의 상한이다(신뢰할 수 없는 데이터가 이 기록을 키우지 못하게 — 넘으면 한 번
// 알리고 더 기록하지 않는다).
constexpr usize MaxReportedMissingCodeTexts = 1024;

struct RegistryState {
    platform::Mutex gate;
    Array<RegisteredCodeText>* entries = nullptr;
    // 못 찾았다고 이미 알린 키다(등록부를 바꾸면 비운다).
    Array<String>* reported = nullptr;
    bool loaded = false;
    bool reportedFull = false;
};

constinit RegistryState registryState;

RegistryState& Registry() noexcept {
    return registryState;
}

template <typename T>
T* NewRegistryArray() noexcept {
    Allocator& allocator = DefaultTextAllocator();
    auto memory = allocator.Allocate(sizeof(T), alignof(T));
    if (!memory || !memory.Value()) {
        platform::Fatal("Out of memory in the code text registry");
    }

    return InitializeAt<T>(memory.Value(), allocator);
}

Array<String>& ReportedLocked(RegistryState& state) noexcept {
    if (!state.reported) {
        state.reported = NewRegistryArray<Array<String>>();
    }

    return *state.reported;
}

Array<RegisteredCodeText>& EntriesLocked(RegistryState& state) noexcept {
    if (!state.entries) {
        state.entries = NewRegistryArray<Array<RegisteredCodeText>>();
    }

    return *state.entries;
}

bool KeyBefore(const RegisteredCodeText& entry, StringView key) noexcept {
    return StringView::CompareBytes(entry.key.View(), key) < 0;
}

} // namespace

CodeTextLookup FindRegisteredCodeText(StringView key, String& out, bool recordMiss) noexcept {
    RegistryState& state = Registry();
    platform::LockGuard lock(state.gate);
    CodeTextLookup lookup;
    lookup.loaded = state.loaded;
    Array<RegisteredCodeText>& entries = EntriesLocked(state);
    const usize index = algo::LowerBound(entries.View(), key, KeyBefore);
    if (index < entries.Size() && entries[index].key.View() == key) {
        if (!out.TryAssign(entries[index].source.View())) {
            platform::Fatal("Out of memory in the code text registry");
        }

        lookup.found = true;
        return lookup;
    }

    if (!recordMiss) {
        return lookup;
    }

    // 같은 키는 한 번만 알린다.
    Array<String>& reported = ReportedLocked(state);
    for (const String& seen : reported) {
        if (seen.View() == key) {
            return lookup;
        }
    }

    if (reported.Size() == MaxReportedMissingCodeTexts) {
        lookup.firstMiss = !state.reportedFull;
        state.reportedFull = true;
        return lookup;
    }

    auto added = reported.TryEmplaceBack(DefaultTextAllocator());
    if (!added || !added.Value()->TryAssign(key)) {
        platform::Fatal("Out of memory in the code text registry");
    }

    lookup.firstMiss = true;
    return lookup;
}

} // namespace rocks::detail

namespace rocks {

Result<void> SetCodeTextRegistry(Span<const CodeTextSource> entries) noexcept {
    // 먼저 모두 검사한다(전부 받거나 아무것도 바꾸지 않는다).
    for (usize index = 0; index < entries.Size(); ++index) {
        const CodeTextSource& entry = entries[index];
        // Loc 원문과 같은 규칙이다(비어 있지 않음·NUL 없음·MaxTextLiteralBytes 이하·UTF-8).
        if (!IsValidTextKey(entry.key) || entry.source.IsEmpty() ||
            entry.source.ByteCount() > MaxTextLiteralBytes ||
            platform::FindByte(entry.source.Data(), '\0', entry.source.ByteCount())) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        if (auto valid = entry.source.ValidateUtf8(); !valid) {
            return valid;
        }
    }

    Allocator& allocator = detail::DefaultTextAllocator();
    Array<detail::RegisteredCodeText> built(allocator);
    if (!built.TryReserve(entries.Size())) {
        platform::Fatal("Out of memory in the code text registry");
    }

    for (usize index = 0; index < entries.Size(); ++index) {
        auto added = built.TryEmplaceBack(allocator);
        if (!added || !added.Value()->key.TryAssign(entries[index].key) ||
            !added.Value()->source.TryAssign(entries[index].source)) {
            platform::Fatal("Out of memory in the code text registry");
        }
    }

    algo::Sort(built.View(), [](const detail::RegisteredCodeText& left,
                                const detail::RegisteredCodeText& right) noexcept {
        return StringView::CompareBytes(left.key.View(), right.key.View()) < 0;
    });
    for (usize index = 1; index < built.Size(); ++index) {
        if (built[index - 1].key.View() == built[index].key.View()) {
            return Result<void>::Failure(ErrorCode::AlreadyExists);
        }
    }

    detail::RegistryState& state = detail::Registry();
    // 옛 항목은 잠금 아래에서 바꿔 끼우고 잠금 밖(이 범위 끝)에서 푼다.
    Array<detail::RegisteredCodeText> previous(allocator);
    Array<String> previousReported(allocator);
    {
        platform::LockGuard lock(state.gate);
        Array<detail::RegisteredCodeText>& current = detail::EntriesLocked(state);
        previous = Move(current);
        current = Move(built);
        previousReported = Move(detail::ReportedLocked(state));
        state.loaded = true;
        state.reportedFull = false;
    }

    return Result<void>::Success();
}

void ClearCodeTextRegistry() noexcept {
    detail::RegistryState& state = detail::Registry();
    Array<detail::RegisteredCodeText> previous(detail::DefaultTextAllocator());
    Array<String> previousReported(detail::DefaultTextAllocator());
    {
        platform::LockGuard lock(state.gate);
        previous = Move(detail::EntriesLocked(state));
        previousReported = Move(detail::ReportedLocked(state));
        state.loaded = false;
        state.reportedFull = false;
    }
}

usize CodeTextRegistrySize() noexcept {
    detail::RegistryState& state = detail::Registry();
    platform::LockGuard lock(state.gate);
    return detail::EntriesLocked(state).Size();
}

CodeTextEntry::CodeTextEntry() noexcept : key(TextAllocator()), source(TextAllocator()) {
}

Result<void> CopyCodeTextRegistry(Array<CodeTextEntry>& out) noexcept {
    out.Clear();
    detail::RegistryState& state = detail::Registry();
    platform::LockGuard lock(state.gate);
    const Array<detail::RegisteredCodeText>& entries = detail::EntriesLocked(state);
    if (auto reserved = out.TryReserve(entries.Size()); !reserved) {
        return reserved;
    }

    // 등록부는 이미 키 byte 순이다.
    for (const detail::RegisteredCodeText& entry : entries) {
        auto added = out.TryEmplaceBack();
        if (!added) {
            out.Clear();
            return Result<void>::Failure(added.Error());
        }

        if (auto key = added.Value()->key.TryAssign(entry.key.View()); !key) {
            out.Clear();
            return key;
        }

        if (auto source = added.Value()->source.TryAssign(entry.source.View()); !source) {
            out.Clear();
            return source;
        }
    }

    return Result<void>::Success();
}

} // namespace rocks
