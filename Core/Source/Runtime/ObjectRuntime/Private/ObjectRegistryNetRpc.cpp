#include "ObjectRegistryInternal.h"

#include <Core/Diagnostics/Log.h>
#include <Object/ObjectRegistry.h>
#include <Object/RpcSend.h>
#include <Platform/Clock.h>
#include <Platform/Fatal.h>

// 보내는 함수의 갈래와 실행 문맥이다(Docs/Design/GameNetworking 8.11·8.12절).
namespace rocks {

using namespace registry_detail;

namespace {

inline constexpr LogCategory LogRpcSend{"Object.Rpc"};

// 받는 쪽이 없어 버린 호출을 알리는 간격이다.
constexpr uint64 DropReportIntervalNs = 10'000'000'000;

constinit thread_local const detail::RpcCall* currentCall = nullptr;

} // namespace

NetRpcSink::~NetRpcSink() {
    if (registry_ != nullptr) {
        platform::Fatal("NetRpcSink destroyed while attached to an ObjectRegistry");
    }
}

Result<void> ObjectRegistry::SetNetRpcSink(const ObjectAccessContext& access,
                                           NetRpcSink* sink) noexcept {
    if (auto valid = CheckAccess(access); !valid) {
        return valid;
    }

    if (sink == netRpcSink_) {
        return Result<void>::Success();
    }

    if (sink != nullptr && sink->registry_ != nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (sink != nullptr && netRpcSink_ != nullptr) {
        return Result<void>::Failure(ErrorCode::Busy);
    }

    DetachNetRpcSink();
    netRpcSink_ = sink;
    if (sink != nullptr) {
        sink->registry_ = this;
    }

    return Result<void>::Success();
}

void ObjectRegistry::DetachNetRpcSink() noexcept {
    if (netRpcSink_ != nullptr) {
        netRpcSink_->registry_ = nullptr;
        netRpcSink_ = nullptr;
    }
}

Result<void> ObjectRegistry::SetRpcWorld(const ObjectAccessContext& access, RpcWorldKind kind,
                                         void* world) noexcept {
    if (auto valid = CheckAccess(access); !valid) {
        return valid;
    }

    rpcWorldKind_ = kind;
    rpcWorld_ = world;
    return Result<void>::Success();
}

RpcRoute ObjectRegistry::RouteRpc(ObjectHandle object, uint32 rpc, RpcTarget target,
                                  StringView name) noexcept {
    if (netRpcSink_ != nullptr) {
        return netRpcSink_->Route(object, rpc);
    }

    if (rpcWorldKind_ == RpcWorldKind::Standalone ||
        (rpcWorldKind_ == RpcWorldKind::Server && target == RpcTarget::Server)) {
        return RpcRoute::Local;
    }

    // 접속하기 전이나 끝나는 동안의 호출은 흔하므로 모아서 알린다.
    ++droppedRpcs_;
    const uint64 now = platform::MonotonicNanoseconds();
    if (rpcDropReportedNs_ == 0 || now - rpcDropReportedNs_ >= DropReportIntervalNs) {
        Log::Warning(LogRpcSend,
                     "{Rpc} was dropped: this world is not replicating ({Count} RPC calls dropped "
                     "so far)",
                     name, droppedRpcs_);
        rpcDropReportedNs_ = now;
    }

    return RpcRoute::Dropped;
}

namespace detail {

RpcScope::RpcScope(const RpcCall& call) noexcept : call_(call), outer_(currentCall) {
    currentCall = &call_;
}

RpcScope::~RpcScope() {
    currentCall = outer_;
}

const RpcCall* RpcScope::Current() noexcept {
    return currentCall;
}

RpcSend::RpcSend(Object& object, Guid function, StringView name) noexcept
    : registry_(object.registry_), object_(object.handle_) {
    if (registry_ == nullptr) {
        Log::Warning(LogRpcSend, "{Rpc} was dropped: the object is still being constructed", name);
        return;
    }

    if (platform::CurrentThreadId() != registry_->ownerThread_) {
        platform::Fatal("An RPC was sent outside its registry owner thread");
    }

    const ObjectRegistry::Slot* slot = registry_->FindSlot(object_);
    const uint32 number = slot != nullptr && slot->type.IsValid() ? slot->type.NetRpcIndex(function)
                                                                  : NetRpcIndexNone;
    if (number == NetRpcIndexNone) {
        // 회수되는 객체이거나, 핫 리로드가 이 함수를 없앴다.
        Log::Warning(LogRpcSend, "{Rpc} was dropped: the object no longer has this RPC", name);
        return;
    }

    rpc_ = number;
    call_.target = slot->type.NetRpcAt(number).net->target;
    route_ = registry_->RouteRpc(object_, rpc_, call_.target, name);
    if (route_ == RpcRoute::Local) {
        call_.registry = registry_;
        call_.object = object_;
        if (const NetRpcSink* sink = registry_->netRpcSink_) {
            call_.serverTick = sink->ServerTick();
        }

        outer_ = currentCall;
        currentCall = &call_;
    }
}

RpcSend::~RpcSend() {
    if (route_ == RpcRoute::Local) {
        currentCall = outer_;
    }
}

Allocator& RpcSend::TextAllocator() const noexcept {
    return registry_->ObjectAllocator();
}

bool RpcSend::CopyText(String& to, StringView from) noexcept {
    if (auto copied = to.TryAssign(from); !copied) {
        registry_->netRpcSink_->Fail(object_, rpc_, copied.Error());
        return false;
    }

    return true;
}

void RpcSend::Submit(Span<const void* const> arguments) noexcept {
    registry_->netRpcSink_->Submit(object_, rpc_, arguments);
}

} // namespace detail

} // namespace rocks
