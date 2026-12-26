#include "ActorExtensionState.h"

#include "ModularGameplayLog.h"

#include <Core/Algorithms.h>
#include <Core/Math/MathUtility.h>
#include <ModularGameplay/ActorExtensionTags.h>
#include <Object/TypeRegistry.h>
#include <World/World.h>

// 확장 event와 진단이다(Docs/Design/ModularGameplay 3.6·3.7절).
namespace rocks::detail {

namespace {

// 진단이 한 줄씩 보이는 수신 Actor의 상한이다.
constexpr usize MaxDescribedReceivers = 64;

} // namespace

Result<uint64> ActorExtensionState::AddHandler(TypeId receiverClass,
                                               ExtensionHandler&& handler) noexcept {
    if (!handler) {
        return Result<uint64>::Failure(ErrorCode::InvalidArgument);
    }

    if (auto checked = CheckReceiverClass(receiverClass); !checked) {
        return Result<uint64>::Failure(checked.Error());
    }

    Array<ReceiverKey> receivers(allocator_);
    if (auto collected = CollectReceivers(receiverClass, receivers); !collected) {
        return Result<uint64>::Failure(collected.Error());
    }

    auto entry = classes_.FindOrAdd(receiverClass, ReceiverClass(allocator_));
    if (!entry) {
        return Result<uint64>::Failure(entry.Error());
    }

    const uint64 serial = nextSerial_++;
    auto made = SharedPtr<ExtensionHandlerEntry>::TryMake(allocator_, serial, Move(handler));
    if (!made) {
        DropEmptyClass(receiverClass);
        return Result<uint64>::Failure(made.Error());
    }

    const SharedPtr<ExtensionHandlerEntry> added = made.Value();
    if (auto pushed = entry.Value().value->handlers.TryPushBack(added); !pushed) {
        DropEmptyClass(receiverClass);
        return Result<uint64>::Failure(pushed.Error());
    }

    for (const ReceiverKey& key : receivers) {
        if (IsReceiving(key) && !Invoke(*added, key.actor, ExtensionHandlerAdded.Id())) {
            break;
        }
    }

    return Result<uint64>::Success(serial);
}

void ActorExtensionState::ReleaseHandler(TypeId receiverClass, uint64 serial) noexcept {
    ReceiverClass* entry = classes_.Find(receiverClass);
    if (entry == nullptr) {
        return;
    }

    SharedPtr<ExtensionHandlerEntry> removed;
    for (usize index = 0; index < entry->handlers.Size(); ++index) {
        if (entry->handlers[index]->serial == serial) {
            removed = entry->handlers[index];
            (void)entry->handlers.TryRemoveAt(index);
            break;
        }
    }

    if (!removed) {
        return;
    }

    removed->removed = true;
    DropEmptyClass(receiverClass);
    if (world_ == nullptr) {
        return;
    }

    // 지금 떠나는 중이고 이 처리기 차례가 오지 않은 Actor는 이미 수신 목록에 없다.
    for (const EventRun* run = runs_; run != nullptr; run = run->outer) {
        if (run->kind == RunKind::Leaving && run->world == worldNumber_ &&
            run->IsStillToCall(receiverClass, serial) &&
            !IsYetToHearOf(run->key, receiverClass, serial) &&
            !Invoke(*removed, run->key.actor, ExtensionHandlerRemoved.Id())) {
            return;
        }
    }

    Array<ReceiverKey> receivers(allocator_);
    if (auto collected = CollectReceivers(receiverClass, receivers); !collected) {
        Log::Error(LogModularGameplay,
                   "A removed extension handler was not told about the remaining actors: {Error}",
                   ErrorCodeName(collected.Error()));
        return;
    }

    for (const ReceiverKey& key : receivers) {
        // 시작 알림을 아직 듣지 못한 Actor의 끝도 알리지 않는다.
        if (IsReceiving(key) && !IsYetToHearOf(key, receiverClass, serial) &&
            !Invoke(*removed, key.actor, ExtensionHandlerRemoved.Id())) {
            return;
        }
    }
}

Result<void> ActorExtensionState::SendEvent(World& world, ObjectHandle actor,
                                            tags::TagId event) noexcept {
    if (world_ != &world || !event.IsValid()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const ExtensionReceiver* receiver = receivers_.Find(actor);
    if (receiver == nullptr || !IsReceiving(actor, *receiver)) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    EventRun run(*this, RunKind::Sent, ReceiverKey{actor, receiver->serial}, receiver->group->chain,
                 nextSerial_);
    for (; run.level < run.chain->LevelCount(); ++run.level) {
        run.told = 0;
        if (auto sent = Deliver(run, event); !sent) {
            return sent;
        }
    }

    return Result<void>::Success();
}

ActorExtensionState::EventRun::EventRun(ActorExtensionState& owner, RunKind runKind,
                                        const ReceiverKey& receiver,
                                        SharedPtr<ActorClassChain> classChain,
                                        uint64 serialLimit) noexcept
    : state(owner), outer(owner.runs_), key(receiver), chain(Move(classChain)), before(serialLimit),
      world(owner.worldNumber_), kind(runKind) {
    owner.runs_ = this;
}

ActorExtensionState::EventRun::~EventRun() noexcept {
    state.runs_ = outer;
}

bool ActorExtensionState::EventRun::IsStillToCall(TypeId receiverClass,
                                                  uint64 serial) const noexcept {
    if (serial >= before) {
        return false;
    }

    for (usize index = level; index < chain->LevelCount(); ++index) {
        if (chain->Level(index) == receiverClass) {
            return index != level || serial > told;
        }
    }

    return false;
}

bool ActorExtensionState::IsYetToHearOf(const ReceiverKey& key, TypeId receiverClass,
                                        uint64 serial) const noexcept {
    for (const EventRun* run = runs_; run != nullptr; run = run->outer) {
        if (run->kind == RunKind::Arriving && run->key.actor == key.actor &&
            run->key.serial == key.serial) {
            return run->IsStillToCall(receiverClass, serial);
        }
    }

    return false;
}

Result<void> ActorExtensionState::Deliver(EventRun& run, tags::TagId event) noexcept {
    const TypeId receiverClass = run.chain->Level(run.level);
    const ReceiverClass* entry = classes_.Find(receiverClass);
    if (entry == nullptr || entry->handlers.IsEmpty()) {
        return Result<void>::Success();
    }

    Array<SharedPtr<ExtensionHandlerEntry>> handlers(allocator_);
    if (auto copied = handlers.TryAppend(entry->handlers.View()); !copied) {
        return copied;
    }

    const bool leaving = run.kind == RunKind::Leaving;
    for (const SharedPtr<ExtensionHandlerEntry>& handler : handlers) {
        // 앞의 처리기가 World를 닫았거나 수신을 그만두게 했다.
        if (worldNumber_ != run.world || (!leaving && !IsReceiving(run.key))) {
            return Result<void>::Success();
        }

        if (handler->removed || handler->serial >= run.before ||
            (leaving && IsYetToHearOf(run.key, receiverClass, handler->serial))) {
            continue;
        }

        run.told = handler->serial;
        if (!Invoke(*handler, run.key.actor, event)) {
            return Result<void>::Failure(ErrorCode::CapacityExceeded);
        }
    }

    return Result<void>::Success();
}

void ActorExtensionState::Announce(EventRun& run, tags::TagId event) noexcept {
    auto sent = Deliver(run, event);
    // 깊이 상한은 Invoke가 이미 남겼다. 알림을 못 보내도 수신은 그대로다.
    if (!sent && sent.Error() != ErrorCode::CapacityExceeded) {
        Log::Error(LogModularGameplay,
                   "Extension handlers were not told that actor #{Actor} started or stopped "
                   "receiving: {Error}",
                   run.key.actor.slot, ErrorCodeName(sent.Error()));
    }
}

bool ActorExtensionState::Invoke(ExtensionHandlerEntry& entry, ObjectHandle actor,
                                 tags::TagId event) noexcept {
    if (tooDeep_) {
        return false;
    }

    if (depth_ >= MaxExtensionEventDepth) {
        // 갈래마다 상한까지 다시 내려가면 끝나지 않는다. 바깥까지 모두 멈춘다.
        tooDeep_ = true;
        Log::Error(LogModularGameplay,
                   "Extension handlers of actor #{Actor} call each other more than {Limit} levels "
                   "deep; the pending events are dropped",
                   actor.slot, MaxExtensionEventDepth);
        return false;
    }

    ++depth_;
    entry.handler(*world_, actor, event);
    --depth_;
    const bool delivered = !tooDeep_;
    if (depth_ == 0) {
        tooDeep_ = false;
    }

    return delivered;
}

// --- 진단 ---

Result<void> ActorExtensionState::AppendTypeName(StringBuilderBase& text,
                                                 TypeId type) const noexcept {
    auto lease = types_.Acquire(type);
    if (!lease) {
        return text.TryAppendFormat("{} (not registered)", type);
    }

    const TypeSchema& schema = lease.Value().Schema();
    const Span<const char> name = schema.toolName.Size() != 0 ? schema.toolName : schema.name;
    return text.TryAppend(StringView(name.Data(), name.Size()));
}

Result<void> ActorExtensionState::Describe(StringBuilderBase& text) const noexcept {
    // 첫 실패를 쥐고 끝까지 부른다.
    Result<void> written = Result<void>::Success();
    const auto keep = [&written](Result<void>&& next) noexcept {
        if (written && !next) {
            written = Move(next);
        }
    };

    // 요청 번호마다 만든 컴포넌트를 한 번 훑어 센다.
    HashMap<uint64, usize> counts(allocator_);
    for (auto [actor, receiver] : receivers_) {
        for (const CreatedComponent& created : receiver.created) {
            const ComponentRequest* request =
                FindRequest(created.receiverClass, created.componentClass);
            if (request == nullptr) {
                continue;
            }

            auto count = counts.FindOrAdd(request->serial, usize{0});
            if (!count) {
                return Result<void>::Failure(count.Error());
            }

            ++*count.Value().value;
        }
    }

    // 해시 순서가 아니라 늘 같은 순서로 쓴다.
    Array<TypeId> classes(allocator_);
    for (auto [receiverClass, entry] : classes_) {
        keep(classes.TryPushBack(receiverClass));
    }

    algo::Sort(classes.View(), [](const TypeId& left, const TypeId& right) noexcept {
        return left.high != right.high ? left.high < right.high : left.low < right.low;
    });
    keep(text.TryAppendFormat("receiver classes: {}\n", classes.Size()));
    for (const TypeId receiverClass : classes) {
        const ReceiverClass& entry = *classes_.Find(receiverClass);
        keep(text.TryAppend("  "));
        keep(AppendTypeName(text, receiverClass));
        keep(text.TryAppendFormat(": {} handlers\n", entry.handlers.Size()));
        for (const ComponentRequest& request : entry.requests) {
            const usize* made = counts.Find(request.serial);
            keep(text.TryAppend("    "));
            keep(AppendTypeName(text, request.componentClass));
            keep(text.TryAppendFormat(
                " requested {} times, {} components{}{}\n", request.count,
                made != nullptr ? *made : 0,
                HasFlag(request.flags, ComponentRequestFlags::AddUnique) ? ", unique" : "",
                HasFlag(request.flags, ComponentRequestFlags::AddIfNotChild) ? ", if not child"
                                                                             : ""));
        }
    }

    Array<ReceiverKey> receivers(allocator_);
    keep(CollectReceivers(TypeId{}, receivers));
    keep(text.TryAppendFormat("receivers: {}\n", receivers.Size()));
    const usize shown = math::Min(receivers.Size(), MaxDescribedReceivers);
    for (usize index = 0; index < shown; ++index) {
        const ReceiverKey& key = receivers[index];
        const ExtensionReceiver& receiver = *receivers_.Find(key.actor);
        keep(text.TryAppendFormat("  #{} ", key.actor.slot));
        keep(AppendTypeName(text, receiver.group->chain->Level(0)));
        keep(text.TryAppend(":"));
        for (const CreatedComponent& created : receiver.created) {
            keep(text.TryAppendFormat(" #{} ", created.component.slot));
            keep(AppendTypeName(text, created.componentClass));
        }

        keep(text.TryAppend(IsReceiving(key) ? "\n" : " (gone)\n"));
    }

    if (shown < receivers.Size()) {
        keep(text.TryAppendFormat("  and {} more\n", receivers.Size() - shown));
    }

    return written;
}

} // namespace rocks::detail
