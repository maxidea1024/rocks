#include "ActorExtensionState.h"
#include "ActorInitStates.h"

#include <ModularGameplay/ComponentRequestHandle.h>
#include <ModularGameplay/ExtensionHandlerHandle.h>
#include <ModularGameplay/InitStateWatchHandle.h>

namespace rocks {

// --- ComponentRequestHandle ---

ComponentRequestHandle::~ComponentRequestHandle() {
    Reset();
}

ComponentRequestHandle::ComponentRequestHandle(ComponentRequestHandle&& other) noexcept
    : state_(Move(other.state_)), receiverClass_(other.receiverClass_),
      componentClass_(other.componentClass_) {
}

ComponentRequestHandle& ComponentRequestHandle::operator=(ComponentRequestHandle&& other) noexcept {
    if (this != &other) {
        // 놓는 동안 게임 코드가 이 handle을 볼 수 있으므로 새 요청을 먼저 옮긴다.
        ComponentRequestHandle previous(Move(*this));
        state_ = Move(other.state_);
        receiverClass_ = other.receiverClass_;
        componentClass_ = other.componentClass_;
    }

    return *this;
}

bool ComponentRequestHandle::IsValid() const noexcept {
    return !state_.IsExpired();
}

void ComponentRequestHandle::Reset() noexcept {
    const SharedPtr<detail::ActorExtensionState> state = state_.Lock();
    state_.Reset();
    if (state) {
        state->ReleaseRequest(receiverClass_, componentClass_);
    }
}

// --- ExtensionHandlerHandle ---

ExtensionHandlerHandle::~ExtensionHandlerHandle() {
    Reset();
}

ExtensionHandlerHandle::ExtensionHandlerHandle(ExtensionHandlerHandle&& other) noexcept
    : state_(Move(other.state_)), receiverClass_(other.receiverClass_), serial_(other.serial_) {
}

ExtensionHandlerHandle& ExtensionHandlerHandle::operator=(ExtensionHandlerHandle&& other) noexcept {
    if (this != &other) {
        ExtensionHandlerHandle previous(Move(*this));
        state_ = Move(other.state_);
        receiverClass_ = other.receiverClass_;
        serial_ = other.serial_;
    }

    return *this;
}

bool ExtensionHandlerHandle::IsValid() const noexcept {
    return !state_.IsExpired();
}

void ExtensionHandlerHandle::Reset() noexcept {
    // 처리기가 자기 handle을 다시 놓아도 두 번 풀리지 않게 먼저 비운다. 등록을 푸는 동안 처리기가
    // 이 handle을 지울 수 있으므로 값을 복사해 둔다.
    const SharedPtr<detail::ActorExtensionState> state = state_.Lock();
    const TypeId receiverClass = receiverClass_;
    const uint64 serial = serial_;
    state_.Reset();
    if (state) {
        state->ReleaseHandler(receiverClass, serial);
    }
}

// --- InitStateWatchHandle ---

InitStateWatchHandle::~InitStateWatchHandle() {
    Reset();
}

InitStateWatchHandle::InitStateWatchHandle(InitStateWatchHandle&& other) noexcept
    : states_(Move(other.states_)), watch_(Move(other.watch_)) {
}

InitStateWatchHandle& InitStateWatchHandle::operator=(InitStateWatchHandle&& other) noexcept {
    if (this != &other) {
        InitStateWatchHandle previous(Move(*this));
        states_ = Move(other.states_);
        watch_ = Move(other.watch_);
    }

    return *this;
}

bool InitStateWatchHandle::IsValid() const noexcept {
    const SharedPtr<detail::ActorInitStates> states = states_.Lock();
    const SharedPtr<detail::InitStateWatch> watch = watch_.Lock();
    return states && watch && states->IsWatching(*watch);
}

void InitStateWatchHandle::Reset() noexcept {
    const SharedPtr<detail::ActorInitStates> states = states_.Lock();
    const SharedPtr<detail::InitStateWatch> watch = watch_.Lock();
    states_.Reset();
    watch_.Reset();
    if (states && watch) {
        states->Release(watch);
    }
}

} // namespace rocks
