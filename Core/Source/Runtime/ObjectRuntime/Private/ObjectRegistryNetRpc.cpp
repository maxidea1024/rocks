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

RpcRoute ObjectRegistry::RouteRpc(ObjectHandle object, uint32 rpc, RpcTarget target, Guid function,
                                  StringView name) noexcept {
    if (NetRpcSink* const sink = netRpcSink_) {
        const RpcRoute route = sink->Route(object, rpc);
        // 갈래를 정하다가 접속이 끝나 sink가 떨어졌으면 인자를 받을 쪽이 없다.
        if (route != RpcRoute::Remote || netRpcSink_ == sink) {
            return route;
        }

        ReportDroppedRpc(function, name);
        return RpcRoute::Dropped;
    }

    const RpcRoute route = RouteUnsentRpc(target);
    if (route == RpcRoute::Dropped) {
        ReportDroppedRpc(function, name);
    }

    return route;
}

RpcRoute ObjectRegistry::RouteUnsentRpc(RpcTarget target) const noexcept {
    const bool local = rpcWorldKind_ == RpcWorldKind::Standalone ||
                       (rpcWorldKind_ == RpcWorldKind::Server && target == RpcTarget::Server);
    return local ? RpcRoute::Local : RpcRoute::Dropped;
}

uint64 ObjectRegistry::RpcServerTick() const noexcept {
    return netRpcSink_ != nullptr ? netRpcSink_->ServerTick() : 0;
}

// 접속하기 전이나 끝나는 동안의 호출은 흔하므로 RPC마다 간격을 두고 알린다.
void ObjectRegistry::ReportDroppedRpc(Guid function, StringView name) noexcept {
    ++droppedRpcs_;
    const uint64 now = platform::MonotonicNanoseconds();
    const auto isRecent = [now](const RpcDropReport& report) noexcept {
        return report.reportedNs != 0 && now - report.reportedNs < DropReportIntervalNs;
    };
    RpcDropReport* place = nullptr;
    for (RpcDropReport& report : rpcDropReports_) {
        if (isRecent(report)) {
            if (report.function == function) {
                return;
            }
        } else if (place == nullptr) {
            place = &report;
        }
    }

    // 간격 안에 알린 것이 이미 많으면 수만 센다.
    if (place == nullptr) {
        return;
    }

    *place = {function, now};
    Log::Warning(LogRpcSend,
                 "{Rpc} was dropped: this world is not replicating ({Count} RPC calls dropped so "
                 "far)",
                 name, droppedRpcs_);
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
    route_ = registry_->RouteRpc(object_, rpc_, call_.target, function, name);
    if (route_ == RpcRoute::Local) {
        call_.registry = registry_;
        call_.object = object_;
        call_.serverTick = registry_->RpcServerTick();
        call_.time = RpcTime::At(call_.serverTick);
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
