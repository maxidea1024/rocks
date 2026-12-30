#include "EditorAssetSourceImpl.h"
#include "EditorSlotGeneration.h"

#include <Platform/Fatal.h>

// 원천 listener 표와 호출이다(Docs/Design/AssetSystem 22.4.1 AS5e1).
namespace rocks {

namespace {

// listener 호출 중 표지를 세우고 내린다(중첩 없음 — 표지가 서 있으면 원천이 다시 부르지 않는다).
class EditorListenerCallScope {
public:
    explicit EditorListenerCallScope(EditorAssetSource::Impl& impl) noexcept : impl_(impl) {
        impl_.inListener = true;
    }

    ~EditorListenerCallScope() {
        impl_.inListener = false;
    }

    EditorListenerCallScope(const EditorListenerCallScope&) = delete;
    EditorListenerCallScope& operator=(const EditorListenerCallScope&) = delete;

private:
    EditorAssetSource::Impl& impl_;
};

// 토큰이 가리키는 살아 있는 칸의 순서 번호다(모르는 토큰은 platform::Fatal).
usize RequireEditorListenerOrder(const EditorAssetSource::Impl& impl,
                                 EditorAssetSourceListenerToken token) noexcept {
    if (token.generation != 0 && token.slot < impl.listeners.Size()) {
        const EditorListenerSlot& slot = impl.listeners[token.slot];
        if (slot.listener != nullptr && slot.generation == token.generation) {
            for (usize at = 0; at < impl.listenerOrder.Size(); ++at) {
                if (impl.listenerOrder[at] == token.slot) {
                    return at;
                }
            }
        }
    }

    Log::Fatal(detail::LogEditorAssetSource, "EditorAssetSource got an unknown listener token");
}

} // namespace

namespace detail {

void RequireOutsideEditorListener(const EditorAssetSource::Impl& impl) noexcept {
    if (impl.inListener) {
        Log::Fatal(LogEditorAssetSource, "EditorAssetSource called from a listener");
    }
}

void NotifyEditorPrepared(EditorAssetSource::Impl& impl,
                          Span<EditorAssetSourceListener* const> listeners,
                          const CookArtifactRequest& request) noexcept {
    if (EditorPrepareThreaded(impl)) {
        // 준비 스레드에서 부른다 — Game 상태인 호출 중 표지를 만지지 않는다(안의 원천 호출은 스레드
        // 검사가 받는다, 22.4.2 6).
        for (EditorAssetSourceListener* const listener : listeners) {
            listener->OnPrepared(request);
        }

        return;
    }

    EditorListenerCallScope scope(impl);
    for (EditorAssetSourceListener* const listener : listeners) {
        listener->OnPrepared(request);
    }
}

void NotifyEditorEntriesChanged(EditorAssetSource::Impl& impl,
                                const EditorAssetSourceClient& client,
                                Span<const CookedManifestEntry* const> removed,
                                Span<const CookedManifestEntry* const> added) noexcept {
    EditorListenerCallScope scope(impl);
    for (const uint32 slot : impl.listenerOrder) {
        impl.listeners[slot].listener->OnEntriesChanged(client, removed, added);
    }
}

} // namespace detail

Result<EditorAssetSourceListenerToken>
EditorAssetSource::AddListener(EditorAssetSourceListener& listener) noexcept {
    using TokenResult = Result<EditorAssetSourceListenerToken>;
    if (impl_ == nullptr) {
        return TokenResult::Failure(ErrorCode::InvalidArgument);
    }

    Impl& impl = *impl_;
    if (!detail::OnEditorSourceThread(impl)) {
        return TokenResult::Failure(ErrorCode::WrongThread);
    }

    if (impl.inListener) {
        return TokenResult::Failure(ErrorCode::WrongContext);
    }

    if (impl.clientCreated) {
        Log::Error(detail::LogEditorAssetSource,
                   "EditorAssetSource listeners must be added before the first client");
        return TokenResult::Failure(ErrorCode::InvalidArgument);
    }

    uint32 free = static_cast<uint32>(impl.listeners.Size());
    for (usize at = 0; at < impl.listeners.Size(); ++at) {
        const EditorAssetSourceListener* held = impl.listeners[at].listener;
        if (held == &listener) {
            return TokenResult::Failure(ErrorCode::AlreadyExists);
        }

        if (held == nullptr && free == impl.listeners.Size()) {
            free = static_cast<uint32>(at);
        }
    }

    if (auto reserved = impl.listenerOrder.TryReserve(impl.listenerOrder.Size() + 1); !reserved) {
        return TokenResult::Failure(reserved.Error());
    }

    // 일의 listener 목록 복사가 할당하지 않게 용량을 같이 잡는다(22.4.2 9).
    if (auto reserved = impl.job.listeners.TryReserve(impl.listenerOrder.Size() + 1); !reserved) {
        return TokenResult::Failure(reserved.Error());
    }

    if (free == impl.listeners.Size()) {
        if (auto pushed = impl.listeners.TryPushBack(EditorListenerSlot{}); !pushed) {
            return TokenResult::Failure(pushed.Error());
        }
    }

    EditorListenerSlot& slot = impl.listeners[free];
    slot.generation = detail::NextEditorSlotGeneration(slot.generation);
    slot.listener = &listener;
    // 용량은 위에서 잡았다.
    (void)impl.listenerOrder.TryPushBack(free);
    return TokenResult::Success(EditorAssetSourceListenerToken{free, slot.generation});
}

void EditorAssetSource::RemoveListener(EditorAssetSourceListenerToken token) noexcept {
    if (impl_ == nullptr) {
        platform::Fatal("EditorAssetSource used before Initialize");
    }

    Impl& impl = *impl_;
    detail::RequireEditorSourceThread(impl);
    detail::RequireOutsideEditorListener(impl);
    const usize order = RequireEditorListenerOrder(impl, token);
    // 지금 일의 목록에 있으면 그 일의 끝을 기다려 거둔 뒤 뗀다(돌아온 뒤에는 부르지 않는다 —
    // 22.4.2 6). 거두기 실패는 고장 상태로 남아 다음 Tick이 그 오류다.
    EditorAssetSourceListener* const removed = impl.listeners[token.slot].listener;
    if (impl.job.active) {
        bool listed = false;
        for (const EditorAssetSourceListener* const listener : impl.job.listeners) {
            listed = listed || listener == removed;
        }

        if (listed) {
            (void)detail::FinishEditorJob(impl);
        }
    }

    impl.listeners[token.slot].listener = nullptr;
    // 줄이기라 할당하지 않는다.
    (void)impl.listenerOrder.TryRemoveAt(order);
}

} // namespace rocks
