#include <EnginePlume/PlumeChannelSubsystem.h>

#include "EnginePlumeLog.h"
#include "EnginePlumeVariables.h"
#include "PlumeChannelHandler.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Core/Move.h>
#include <Core/Text/NamePool.h>
#include <EngineAssets/ComponentAssetLoader.h>
#include <Object/ObjectAccessContext.h>
#include <Object/ObjectRegistry.h>
#include <Plume/PlumeChannel.generated.h>
#include <Plume/PlumeChannel.h>

ROCKS_DEFINE_NATIVE_TYPE_KEY(rocks::PlumeChannelSubsystem)

namespace rocks {

// 마지막 쓰기 단계 enum은 World tick 단계와 값이 같다(12.14.4절 — Plume 모듈은 World에 기대지
// 않는다).
static_assert(static_cast<uint32>(PlumeChannelWritePhase::PrePhysics) ==
              static_cast<uint32>(TickPhase::PrePhysics));
static_assert(static_cast<uint32>(PlumeChannelWritePhase::Physics) ==
              static_cast<uint32>(TickPhase::Physics));
static_assert(static_cast<uint32>(PlumeChannelWritePhase::PostPhysics) ==
              static_cast<uint32>(TickPhase::PostPhysics));
static_assert(static_cast<uint32>(PlumeChannelWritePhase::LateUpdate) ==
              static_cast<uint32>(TickPhase::LateUpdate));
static_assert(static_cast<uint32>(PlumeChannelWritePhase::PreRender) ==
              static_cast<uint32>(TickPhase::PreRender));
static_assert(static_cast<uint32>(TickPhase::Count) < PlumeChannelSourceCount - 1,
              "tick phases and the outside-frame tag must fit the channel source tags");

namespace {

// 프레임 밖(단계 사이·pause 프레임 처음) 쓰기의 표지다. 늦은 쓰기가 아니다.
constexpr uint32 OutsideFrame = PlumeChannelSourceCount - 1;

const char* PhaseName(uint32 phase) noexcept {
    switch (phase) {
    case 0:
        return "PrePhysics";
    case 1:
        return "Physics";
    case 2:
        return "PostPhysics";
    case 3:
        return "LateUpdate";
    case 4:
        return "PreRender";
    default:
        return "outside the tick phases";
    }
}

const char* HandlerName(PlumeChannelHandlerKind kind) noexcept {
    switch (kind) {
    case PlumeChannelHandlerKind::Global:
        return "Global";
    case PlumeChannelHandlerKind::Islands:
        return "Islands";
    case PlumeChannelHandlerKind::GameplayBurst:
        return "GameplayBurst";
    }

    return "unknown";
}

bool Contains(const Array<AssetId>& list, AssetId asset) noexcept {
    for (const AssetId item : list) {
        if (item == asset) {
            return true;
        }
    }

    return false;
}

} // namespace

PlumeChannelSubsystem::Entry::Entry(Allocator& allocator) noexcept : subscribers(allocator) {
}

PlumeChannelSubsystem::Entry::~Entry() noexcept = default;

PlumeChannelSubsystem::PlumeChannelSubsystem(Allocator& allocator) noexcept
    : allocator_(allocator), entries_(allocator), notReadyWarned_(allocator) {
}

PlumeChannelSubsystem::~PlumeChannelSubsystem() {
    // Initialize가 실패했거나 Deinitialize 없이 파괴되어도 창을 닫는다.
    if (life_) {
        life_->owner = nullptr;
    }

    if (inbox_) {
        inbox_->owner = nullptr;
    }
}

WorldSubsystemType PlumeChannelSubsystem::Type() noexcept {
    WorldSubsystemType type;
    type.key = SubsystemKeyOf<PlumeChannelSubsystem>();
    type.name = "PlumeChannels";
    type.create = [](Allocator& allocator) noexcept -> Result<UniquePtr<WorldSubsystem>> {
        auto created = UniquePtr<PlumeChannelSubsystem>::TryMake(allocator, allocator);
        if (!created) {
            return Result<UniquePtr<WorldSubsystem>>::Failure(created.Error());
        }

        return Result<UniquePtr<WorldSubsystem>>::Success(
            UniquePtr<WorldSubsystem>(Move(created.Value())));
    };
    // 전용 서버 World에도 둔다(PUD574 — 공용 게임 코드가 서버에서도 부른다).
    type.shouldCreate = &WorldSubsystemWithPreview;
    return type;
}

Result<void> PlumeChannelSubsystem::Initialize(World& world) noexcept {
    auto life = SharedPtr<PlumeChannelLife>::TryMake(allocator_);
    if (!life) {
        return Result<void>::Failure(life.Error());
    }

    auto inbox = SharedPtr<Inbox>::TryMake(allocator_);
    if (!inbox) {
        return Result<void>::Failure(inbox.Error());
    }

    life_ = Move(life.Value());
    life_->owner = this;
    inbox_ = Move(inbox.Value());
    inbox_->owner = this;
    world_ = &world;
    return Result<void>::Success();
}

void PlumeChannelSubsystem::Deinitialize(World&) noexcept {
    if (life_) {
        life_->owner = nullptr;
        life_ = SharedPtr<PlumeChannelLife>();
    }

    // 늦게 온 새 판 callback은 lease를 놓기만 한다.
    if (inbox_) {
        inbox_->owner = nullptr;
        inbox_ = SharedPtr<Inbox>();
    }

    entries_.Clear();
    notReadyWarned_.Clear();
    world_ = nullptr;
}

bool PlumeChannelSubsystem::Serving() const noexcept {
    return world_ != nullptr && !world_->IsDedicatedServer();
}

AssetManager* PlumeChannelSubsystem::Manager() const noexcept {
    if (world_ == nullptr) {
        return nullptr;
    }

    const ComponentAssetLoader* loader = world_->GetSubsystem<ComponentAssetLoader>();
    return loader != nullptr ? loader->Manager() : nullptr;
}

void PlumeChannelSubsystem::OnFrameBegin(World&, const TickContext&) noexcept {
    if (!Serving()) {
        return;
    }

    if (AssetManager* manager = Manager()) {
        RequestChangedAssets(*manager);
    }

    ApplyAssetChanges();
    for (const UniquePtr<Entry>& entry : entries_) {
        if (!entry->handler) {
            continue;
        }

        for (uint32 data = 0; data < entry->handler->DataCount(); ++data) {
            entry->handler->DataAt(data).BeginFrame(entry->keepPrevious);
        }
    }

    source_ = OutsideFrame;
}

void PlumeChannelSubsystem::OnPhaseBegin(World&, const TickContext& context) noexcept {
    if (!Serving()) {
        return;
    }

    // pause 중에는 단계 소비를 하지 않는다(UE tick 그룹 함수가 돌지 않는다 — 마지막 소비에 모인다).
    if (!context.paused) {
        ConsumeAll();
    }

    source_ = static_cast<uint32>(context.phase);
}

void PlumeChannelSubsystem::OnPhaseEnd(World&, const TickContext& context) noexcept {
    if (!Serving() || context.phase != TickPhase::PreRender) {
        return;
    }

    // UE EndFrame의 마지막 소비(TG_LastDemotable)다. pause 중에도 한다.
    ConsumeAll();
    source_ = OutsideFrame;
}

Result<PlumeChannelSubsystem::Entry*> PlumeChannelSubsystem::FindEntry(AssetId channel) noexcept {
    using Found = Result<Entry*>;
    if (world_ == nullptr) {
        return Found::Failure(ErrorCode::WrongContext);
    }

    // 서버는 처리기를 만들지 않고 알리지 않는다(PUD574).
    if (world_->IsDedicatedServer()) {
        return Found::Failure(ErrorCode::Unsupported);
    }

    if (channel.IsNull()) {
        Log::Warning(LogEnginePlume, "Plume channel access got an empty channel id");
        return Found::Failure(ErrorCode::InvalidArgument);
    }

    for (const UniquePtr<Entry>& entry : entries_) {
        if (entry->asset == channel) {
            if (!entry->ok) {
                return Found::Failure(entry->error);
            }

            return Found::Success(entry.Get());
        }
    }

    AssetManager* manager = Manager();
    auto lease = manager != nullptr ? manager->AcquireResidentLease(channel)
                                    : Result<AssetLease>::Failure(ErrorCode::NotReady);
    if (!lease) {
        // 게임이 실어 두어야 한다(PUD585). 다음 접근에 다시 본다. 로그는 채널마다 한 번이다.
        if (!Contains(notReadyWarned_, channel)) {
            (void)notReadyWarned_.TryPushBack(channel);
            Log::Warning(LogEnginePlume,
                         "Plume channel {Channel} is not loaded in the World ({Error}); writes and "
                         "reads fail until it is",
                         channel, ErrorCodeName(lease.Error()));
        }

        return Found::Failure(ErrorCode::NotReady);
    }

    auto made = UniquePtr<Entry>::TryMake(allocator_, allocator_);
    if (!made) {
        return Found::Failure(made.Error());
    }

    Entry& entry = *made.Value();
    entry.asset = channel;
    entry.watch.Note(*manager, channel);
    entry.lease = Move(lease.Value());
    Build(entry, false);
    if (auto pushed = entries_.TryPushBack(Move(made.Value())); !pushed) {
        return Found::Failure(pushed.Error());
    }

    Entry* const stored = entries_[entries_.Size() - 1].Get();
    if (!stored->ok) {
        return Found::Failure(stored->error);
    }

    return Found::Success(stored);
}

void PlumeChannelSubsystem::Build(Entry& entry, bool reuse) noexcept {
    AssetManager* manager = Manager();
    if (manager == nullptr) {
        entry.ok = false;
        entry.error = ErrorCode::NotReady;
        return;
    }

    ObjectRegistry& registry = manager->Registry();
    NamePool* names = registry.Names();
    const ObjectAccessContext access = registry.OwnerAccess();
    const ObjectAccessScope scope(access);
    auto fail = [&](ErrorCode error) noexcept {
        Log::Error(LogEnginePlume, "Plume channel {Channel} could not be opened ({Error})",
                   entry.asset, ErrorCodeName(error));
        entry.ok = false;
        entry.error = error;
        entry.handler = UniquePtr<PlumeChannelHandler>();
    };
    if (names == nullptr) {
        fail(ErrorCode::NotReady);
        return;
    }

    auto borrowed = registry.Resolve<PlumeChannel>(access, entry.lease.Object());
    if (!borrowed) {
        fail(borrowed.Error());
        return;
    }

    auto value = borrowed.Value().Get();
    if (!value) {
        fail(value.Error());
        return;
    }

    const PlumeChannel& asset = *value.Value();
    // PlumeChannelLayout::Make는 잘못된 채널마다 Error 한 줄을 낸다.
    auto layout = PlumeChannelLayout::Make(allocator_, asset, entry.asset, *names);
    if (!layout) {
        entry.ok = false;
        entry.error = layout.Error();
        entry.handler = UniquePtr<PlumeChannelHandler>();
        return;
    }

    const PlumeChannelHandlerKind kind = asset.handler;
    entry.keepPrevious = asset.keepPreviousFrameData;
    entry.enforce = asset.enforceTickGroupReadWriteOrder;
    entry.finalPhase = asset.finalWritePhase;
    if (kind != PlumeChannelHandlerKind::Global) {
        // Islands·GameplayBurst는 PU11b2·b3가 만든다.
        Log::Error(LogEnginePlume,
                   "Plume channel {Channel} uses the {Handler} handler, which is not available "
                   "yet; writes and reads fail",
                   entry.asset, HandlerName(kind));
        entry.ok = false;
        entry.error = ErrorCode::Unsupported;
        entry.kind = kind;
        entry.handler = UniquePtr<PlumeChannelHandler>();
        entry.layout = layout.Value();
        return;
    }

    const bool keep = reuse && entry.ok && entry.handler && entry.kind == kind && entry.layout &&
                      entry.layout->SameShape(*layout.Value());
    entry.kind = kind;
    if (keep) {
        entry.layout = layout.Value();
        return;
    }

    // 다시 만들면 소비하지 않은 쓰기는 옛 layout이라 버린다(12.14.8절).
    if (entry.handler) {
        usize dropped = 0;
        for (uint32 data = 0; data < entry.handler->DataCount(); ++data) {
            dropped += entry.handler->DataAt(data).PendingElementCount();
        }

        stats_.droppedElements += dropped;
        if (dropped != 0 && !entry.droppedWarned) {
            entry.droppedWarned = true;
            Log::Warning(LogEnginePlume,
                         "Plume channel {Channel} changed its variables; {Count} written elements "
                         "that were not consumed yet were dropped",
                         entry.asset, dropped);
        }
    }

    auto handler =
        UniquePtr<PlumeChannelGlobalHandler>::TryMake(allocator_, allocator_, layout.Value());
    if (!handler) {
        entry.ok = false;
        entry.error = handler.Error();
        entry.handler = UniquePtr<PlumeChannelHandler>();
        return;
    }

    entry.layout = layout.Value();
    entry.handler = UniquePtr<PlumeChannelHandler>(Move(handler.Value()));
    entry.serial = nextHandler_++;
    entry.ok = true;
}

Result<uint32> PlumeChannelSubsystem::DataFor(Entry& entry,
                                              const PlumeChannelAccessContext& context,
                                              bool create) noexcept {
    return entry.handler->FindData(*world_, context, create);
}

Result<PlumeChannelWriter>
PlumeChannelSubsystem::BeginWrite(AssetId channel, const PlumeChannelAccessContext& context,
                                  int32 count, PlumeChannelVisibility visibility,
                                  StringView debugSource) noexcept {
    using Out = Result<PlumeChannelWriter>;
    // 쓰기 기록(PU22)이 쓴다.
    (void)debugSource;
    auto entry = FindEntry(channel);
    if (!entry) {
        return Out::Failure(entry.Error());
    }

    if (count <= 0) {
        Log::Warning(LogEnginePlume,
                     "Plume channel {Channel}: a write needs a positive element count, got {Count}",
                     channel, count);
        return Out::Failure(ErrorCode::InvalidArgument);
    }

    if (visibility == PlumeChannelVisibility::None || !PlumeChannelVisibilityValid(visibility)) {
        // 아무 데도 보이지 않는 쓰기는 실수로 본다(PUD578 — UE는 받고 버린다).
        Log::Warning(LogEnginePlume,
                     "Plume channel {Channel}: a write must be visible to the game, the CPU or the "
                     "GPU (visibility {Visibility})",
                     channel, static_cast<uint32>(visibility));
        return Out::Failure(ErrorCode::InvalidArgument);
    }

    Entry& found = *entry.Value();
    auto data = DataFor(found, context, true);
    if (!data) {
        return Out::Failure(data.Error());
    }

    auto span = found.handler->DataAt(data.Value())
                    .TryBeginWrite(static_cast<usize>(count), visibility, source_);
    if (!span) {
        return Out::Failure(span.Error());
    }

    PlumeChannelAccessTarget target;
    target.life = life_;
    target.handler = found.serial;
    target.data = data.Value();
    return Out::Success(PlumeChannelWriter(allocator_, Move(target), span.Value()));
}

Result<PlumeChannelReader>
PlumeChannelSubsystem::BeginRead(AssetId channel, const PlumeChannelAccessContext& context,
                                 bool previousFrame) noexcept {
    using Out = Result<PlumeChannelReader>;
    auto entry = FindEntry(channel);
    if (!entry) {
        return Out::Failure(entry.Error());
    }

    Entry& found = *entry.Value();
    if (previousFrame && !found.keepPrevious) {
        // UE는 조용히 0개다(PUD579).
        if (!found.previousWarned) {
            found.previousWarned = true;
            Log::Warning(LogEnginePlume,
                         "Plume channel {Channel} does not keep the previous frame "
                         "(keepPreviousFrameData is off); previous-frame reads fail",
                         channel);
        }

        return Out::Failure(ErrorCode::Unsupported);
    }

    auto data = DataFor(found, context, true);
    if (!data) {
        return Out::Failure(data.Error());
    }

    PlumeChannelAccessTarget target;
    target.life = life_;
    target.handler = found.serial;
    target.data = data.Value();
    return Out::Success(PlumeChannelReader(allocator_, Move(target), previousFrame));
}

Result<PlumeChannelPortTarget>
PlumeChannelSubsystem::FindForPort(AssetId channel,
                                   const PlumeChannelAccessContext& context) noexcept {
    using Out = Result<PlumeChannelPortTarget>;
    auto entry = FindEntry(channel);
    if (!entry) {
        return Out::Failure(entry.Error());
    }

    Entry& found = *entry.Value();
    auto data = DataFor(found, context, true);
    if (!data) {
        return Out::Failure(data.Error());
    }

    PlumeChannelPortTarget target;
    target.handler = found.serial;
    target.data = data.Value();
    target.layout = found.layout;
    target.keepPrevious = found.keepPrevious;
    target.enforce = found.enforce;
    target.finalPhase = found.finalPhase;
    return Out::Success(Move(target));
}

Result<void> PlumeChannelSubsystem::AppendForPort(const PlumeChannelPortTarget& target,
                                                  const PlumeChannelStore& store, usize count,
                                                  PlumeChannelVisibility visibility) noexcept {
    if (world_ == nullptr) {
        return Result<void>::Failure(ErrorCode::WrongContext);
    }

    if (count == 0) {
        return Result<void>::Success();
    }

    auto data = ResolveData(target.handler, target.data);
    if (!data) {
        return Result<void>::Failure(data.Error());
    }

    return data.Value()->TryAppendStore(store, count, visibility, source_);
}

Result<int32> PlumeChannelSubsystem::ElementCount(AssetId channel,
                                                  const PlumeChannelAccessContext& context,
                                                  bool previousFrame) noexcept {
    auto reader = BeginRead(channel, context, previousFrame);
    if (!reader) {
        return Result<int32>::Failure(reader.Error());
    }

    return Result<int32>::Success(reader.Value().Num());
}

Result<PlumeChannelSubscription>
PlumeChannelSubsystem::Subscribe(AssetId channel, const PlumeChannelAccessContext& context,
                                 Function<void(const PlumeChannelUpdate&)> callback) noexcept {
    using Out = Result<PlumeChannelSubscription>;
    auto entry = FindEntry(channel);
    if (!entry) {
        return Out::Failure(entry.Error());
    }

    if (!callback) {
        Log::Warning(LogEnginePlume, "Plume channel {Channel}: Subscribe got an empty callback",
                     channel);
        return Out::Failure(ErrorCode::InvalidArgument);
    }

    auto made = UniquePtr<Subscriber>::TryMake(allocator_);
    if (!made) {
        return Out::Failure(made.Error());
    }

    made.Value()->token = nextToken_++;
    made.Value()->context = context;
    made.Value()->callback = Move(callback);
    PlumeChannelSubscription subscription;
    subscription.token = made.Value()->token;
    // 알림 중에 더한 구독은 그 알림의 끝 개수 밖이라 다음 소비부터 불린다.
    if (auto pushed = entry.Value()->subscribers.TryPushBack(Move(made.Value())); !pushed) {
        return Out::Failure(pushed.Error());
    }

    return Out::Success(subscription);
}

Result<void> PlumeChannelSubsystem::Unsubscribe(PlumeChannelSubscription subscription) noexcept {
    if (world_ == nullptr) {
        return Result<void>::Failure(ErrorCode::WrongContext);
    }

    if (subscription.token != 0) {
        for (const UniquePtr<Entry>& entry : entries_) {
            for (const UniquePtr<Subscriber>& subscriber : entry->subscribers) {
                if (subscriber->token == subscription.token && !subscriber->removed) {
                    subscriber->removed = true;
                    removedPending_ = true;
                    Compact();
                    return Result<void>::Success();
                }
            }
        }
    }

    return Result<void>::Failure(ErrorCode::NotFound);
}

void PlumeChannelSubsystem::Compact() noexcept {
    // 알림 중에는 차례를 지키려고 표시만 둔다(알림이 끝난 뒤 지운다).
    if (notifying_ != 0 || !removedPending_) {
        return;
    }

    removedPending_ = false;
    for (const UniquePtr<Entry>& entry : entries_) {
        for (usize index = entry->subscribers.Size(); index > 0; --index) {
            if (entry->subscribers[index - 1]->removed) {
                (void)entry->subscribers.TryRemoveAt(index - 1);
            }
        }
    }
}

PlumeChannelSubsystem::Stats PlumeChannelSubsystem::GetStats() const noexcept {
    Stats stats = stats_;
    stats.handlers = 0;
    for (const UniquePtr<Entry>& entry : entries_) {
        stats.handlers += entry->handler ? 1u : 0u;
    }

    return stats;
}

Result<PlumeChannelData*> PlumeChannelSubsystem::ResolveData(uint64 handler, uint32 data) noexcept {
    for (const UniquePtr<Entry>& entry : entries_) {
        if (entry->serial == handler && entry->handler && data < entry->handler->DataCount()) {
            return Result<PlumeChannelData*>::Success(&entry->handler->DataAt(data));
        }
    }

    return Result<PlumeChannelData*>::Failure(ErrorCode::StaleHandle);
}

void PlumeChannelSubsystem::ConsumeAll() noexcept {
    const bool warnLate = engine_plume_variables::ChannelsWarnOnLateWritesVar.GetOrDefault();
    // 콜백 안에서 새로 생긴 처리기는 다음 소비부터 돈다(12.14.6절).
    const usize count = entries_.Size();
    for (usize index = 0; index < count; ++index) {
        Entry& entry = *entries_[index];
        if (!entry.handler) {
            continue;
        }

        const uint32 datas = entry.handler->DataCount();
        for (uint32 data = 0; data < datas; ++data) {
            PlumeChannelData& target = entry.handler->DataAt(data);
            if (!target.HasPending()) {
                continue;
            }

            const PlumeChannelConsumed consumed = target.Consume();
            // 늦은 쓰기는 쓴 단계 표지로 판정한다(PUD584). 자료는 그대로 받는다.
            if (entry.enforce && warnLate) {
                for (uint32 phase = static_cast<uint32>(entry.finalPhase) + 1;
                     phase < static_cast<uint32>(TickPhase::Count); ++phase) {
                    const usize late = consumed.sourceElements[phase];
                    if (late == 0) {
                        continue;
                    }

                    stats_.lateWrites[phase] += late;
                    const uint32 bit = 1u << phase;
                    if ((entry.lateWarned & bit) == 0) {
                        entry.lateWarned |= bit;
                        Log::Warning(LogEnginePlume,
                                     "Plume channel {Channel}: {Count} elements were written in "
                                     "{Phase}, after its final write phase {Final}; readers "
                                     "earlier in the frame miss them",
                                     entry.asset, late, PhaseName(phase),
                                     PhaseName(static_cast<uint32>(entry.finalPhase)));
                    }
                }
            }

            if (consumed.outOfMemory) {
                stats_.stuckElements += consumed.pendingElements;
                if (!entry.stuckWarned) {
                    entry.stuckWarned = true;
                    Log::Warning(LogEnginePlume,
                                 "Plume channel {Channel}: out of memory while consuming writes; "
                                 "{Count} elements wait for the next consume",
                                 entry.asset, consumed.pendingElements);
                }
            }

            if (consumed.gameCount != 0) {
                Notify(entry, data, consumed);
            }
        }
    }

    Compact();
}

void PlumeChannelSubsystem::Notify(Entry& entry, uint32 data,
                                   const PlumeChannelConsumed& consumed) noexcept {
    if (entry.subscribers.IsEmpty()) {
        return;
    }

    ++notifying_;
    const uint64 serial = entry.serial;
    // 알림 중에 더한 구독은 이 개수 밖이다(다음 소비부터). UniquePtr라 표가 자라도 콜백 객체는
    // 그대로다.
    const usize count = entry.subscribers.Size();
    for (usize index = 0; index < count; ++index) {
        Subscriber& subscriber = *entry.subscribers[index];
        if (subscriber.removed) {
            continue;
        }

        // 구독 문맥으로 찾은 자료가 이 소비의 자료일 때만 부른다(UE와 같다).
        auto found = DataFor(entry, subscriber.context, false);
        if (!found || found.Value() != data) {
            continue;
        }

        PlumeChannelAccessTarget target;
        target.life = life_;
        target.handler = serial;
        target.data = data;
        PlumeChannelReader reader(allocator_, Move(target), false);
        PlumeChannelUpdate update;
        update.reader = &reader;
        update.first = static_cast<int32>(consumed.gameFirst);
        update.count = static_cast<int32>(consumed.gameCount);
        update.last = update.first + update.count - 1;
        subscriber.callback(update);
    }

    --notifying_;
}

void PlumeChannelSubsystem::RequestChangedAssets(AssetManager& manager) noexcept {
    // 한 번도 바꾸지 않은 관리자(게임)면 프레임마다 훑지 않는다.
    const uint64 completed = manager.CompletedRefreshes();
    if (completed == 0 || (completed == seenRefreshes_ && !recheck_) || !inbox_) {
        return;
    }

    seenRefreshes_ = completed;
    recheck_ = false;
    for (const UniquePtr<Entry>& held : entries_) {
        if (held->nextLease.IsValid() ||
            !held->watch.NeedsRequest(manager, held->asset, held->failed)) {
            continue;
        }

        held->watch.Note(manager, held->asset);
        held->failed = false;
        AssetRequest request;
        request.id = held->asset;
        auto ticket = manager.RequestAsset(request);
        if (!ticket) {
            Log::Warning(LogEnginePlume,
                         "Plume channel {Channel} changed but its new version could not be "
                         "requested ({Error}); the channel keeps the old version",
                         held->asset, ErrorCodeName(ticket.Error()));
            held->failed = true;
            continue;
        }

        const uint64 serial = nextSerial_++;
        const AssetId asset = held->asset;
        auto callback = AssetReadyCallback::TryCreate(
            allocator_, [inbox = inbox_, asset, serial](Result<AssetLease> lease,
                                                        const AssetDiagnostic&) noexcept {
                // subsystem이 사라진 뒤(World 종료)면 받은 lease를 놓기만 한다.
                if (inbox->owner != nullptr) {
                    inbox->owner->OnAssetReady(asset, serial, Move(lease));
                }
            });
        if (!callback) {
            held->failed = true;
            continue;
        }

        if (auto registered =
                manager.OnReady(ticket.Value(), TaskLane::Game, Move(callback.Value()));
            !registered) {
            Log::Warning(LogEnginePlume,
                         "Plume channel {Channel} changed but its new version could not be "
                         "watched ({Error}); the channel keeps the old version",
                         asset, ErrorCodeName(registered.Error()));
            held->failed = true;
            continue;
        }

        held->nextSerial = serial;
        held->nextTicket = Move(ticket.Value());
    }
}

void PlumeChannelSubsystem::OnAssetReady(AssetId asset, uint64 serial,
                                         Result<AssetLease> lease) noexcept {
    for (const UniquePtr<Entry>& held : entries_) {
        if (held->asset != asset || held->nextSerial != serial) {
            continue;
        }

        held->nextSerial = 0;
        held->nextTicket = LoadTicket();
        // 로드하는 동안 또 바뀌었을 수 있어 다음 프레임에 다시 본다.
        recheck_ = true;
        if (!lease) {
            Log::Warning(LogEnginePlume,
                         "Plume channel {Channel}: its new version could not be loaded ({Error}); "
                         "the channel keeps the old version",
                         asset, ErrorCodeName(lease.Error()));
            held->failed = true;
            return;
        }

        held->nextLease = Move(lease.Value());
        assetsReady_ = true;
        return;
    }
}

void PlumeChannelSubsystem::ApplyAssetChanges() noexcept {
    if (!assetsReady_) {
        return;
    }

    assetsReady_ = false;
    recheck_ = true;
    for (const UniquePtr<Entry>& held : entries_) {
        if (!held->nextLease.IsValid()) {
            continue;
        }

        held->lease = Move(held->nextLease);
        held->nextLease = AssetLease();
        // 잘못된 새 판이면 처리기를 정리한다(writer·reader는 StaleHandle, 구독은 남아 고친 판을
        // 기다린다). 바로잡힌 새 판은 새 처리기를 만든다.
        const bool wasOk = held->ok;
        Build(*held, true);
        if (!held->ok && wasOk) {
            held->serial = 0;
        }
    }
}

} // namespace rocks
