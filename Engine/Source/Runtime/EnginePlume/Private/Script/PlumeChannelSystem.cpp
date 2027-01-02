#include <EnginePlume/Script/PlumeChannelSystem.h>

#include "../EnginePlumeAllocator.h"
#include "../EnginePlumeLog.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Core/Move.h>
#include <EnginePlume/PlumeChannelAccessContext.generated.h>
#include <EnginePlume/PlumeChannelSubsystem.h>
#include <EnginePlume/Script/PlumeChannelListener.generated.h>
#include <EnginePlume/Script/PlumeChannelScriptReader.generated.h>
#include <EnginePlume/Script/PlumeChannelScriptUpdate.generated.h>
#include <EnginePlume/Script/PlumeChannelScriptWriter.generated.h>
#include <Object/Event.h>
#include <World/World.h>

// Sparks 효과 채널 World 객체다(Docs/Design/Plume/12-GameplayIntegration/
// 12.14-Pu11b1ChannelCore.ko.md 12.14.9절).
namespace rocks {

namespace {

PlumeChannelVisibility VisibilityOf(bool game, bool cpu, bool gpu) noexcept {
    uint8 bits = 0;
    bits |= game ? static_cast<uint8>(PlumeChannelVisibility::Game) : 0;
    bits |= cpu ? static_cast<uint8>(PlumeChannelVisibility::Cpu) : 0;
    bits |= gpu ? static_cast<uint8>(PlumeChannelVisibility::Gpu) : 0;
    return static_cast<PlumeChannelVisibility>(bits);
}

// 참조 검사와 subsystem 찾기다. 안 되면 Warning 뒤 null이다(서버 World는 Warning 없이 null).
PlumeChannelSubsystem* ChannelsFor(const PlumeChannelSystem& system,
                                   const SoftObjectRef<PlumeChannel>& channel,
                                   StringView function) noexcept {
    World* const world = system.BoundWorld();
    if (world == nullptr || world->IsDedicatedServer()) {
        return nullptr;
    }

    if (channel.asset.IsNull()) {
        Log::Warning(LogEnginePlume, "Sparks '{Function}' got an empty channel reference",
                     function);
        return nullptr;
    }

    if (!channel.objectPath.View().IsEmpty()) {
        Log::Warning(LogEnginePlume,
                     "Sparks '{Function}' takes the channel asset itself; {Asset} names object "
                     "{Path}",
                     function, channel.asset, channel.objectPath.View());
        return nullptr;
    }

    PlumeChannelSubsystem* const channels = world->GetSubsystem<PlumeChannelSubsystem>();
    if (channels == nullptr) {
        Log::Warning(LogEnginePlume,
                     "Sparks '{Function}': the World has no PlumeChannels subsystem", function);
    }

    return channels;
}

} // namespace

PlumeChannelSystem::PlumeChannelSystem(Allocator& allocator) noexcept
    : ScriptWorldSystem(allocator), allocator_(&allocator), made_(allocator), older_(allocator),
      listeners_(allocator) {
}

PlumeChannelSystem::~PlumeChannelSystem() noexcept = default;

WeakObjectRef<PlumeChannelScriptWriter>
PlumeChannelSystem::Write(const SoftObjectRef<PlumeChannel>& channel,
                          const PlumeChannelAccessContext& context, int32 count, bool game,
                          bool cpu, bool gpu) const noexcept {
    World* const world = BoundWorld();
    if (world == nullptr) {
        return WeakObjectRef<PlumeChannelScriptWriter>();
    }

    PlumeChannelWriter writer;
    if (PlumeChannelSubsystem* channels = ChannelsFor(*this, channel, "PlumeChannelSystem.Write")) {
        // 실패는 subsystem이 Warning으로 알렸다. 빈 writer를 준다.
        auto begun =
            channels->BeginWrite(channel.asset, context, count, VisibilityOf(game, cpu, gpu));
        if (begun) {
            writer = Move(begun.Value());
        }
    }

    auto object =
        world->Objects().NewObject<Object>(world->Access(), TypeIdOf<PlumeChannelScriptWriter>());
    if (!object) {
        Log::Error(LogEnginePlume,
                   "Sparks 'PlumeChannelSystem.Write' could not make a writer ({Error})",
                   ErrorCodeName(object.Error()));
        return WeakObjectRef<PlumeChannelScriptWriter>();
    }

    const ObjectHandle handle = object.Value().Handle();
    (void)world->With<PlumeChannelScriptWriter>(
        handle, [&](PlumeChannelScriptWriter& made) noexcept { made.Adopt(Move(writer)); });
    if (auto kept = made_.TryPushBack(Move(object.Value())); !kept) {
        return WeakObjectRef<PlumeChannelScriptWriter>();
    }

    return WeakObjectRef<PlumeChannelScriptWriter>(handle);
}

WeakObjectRef<PlumeChannelScriptReader>
PlumeChannelSystem::Read(const SoftObjectRef<PlumeChannel>& channel,
                         const PlumeChannelAccessContext& context,
                         bool previousFrame) const noexcept {
    PlumeChannelReader reader;
    if (PlumeChannelSubsystem* channels = ChannelsFor(*this, channel, "PlumeChannelSystem.Read")) {
        auto begun = channels->BeginRead(channel.asset, context, previousFrame);
        if (begun) {
            reader = Move(begun.Value());
        }
    }

    auto kept = Keep(Move(reader));
    return kept ? kept.Value() : WeakObjectRef<PlumeChannelScriptReader>();
}

int32 PlumeChannelSystem::ElementCount(const SoftObjectRef<PlumeChannel>& channel,
                                       const PlumeChannelAccessContext& context,
                                       bool previousFrame) const noexcept {
    PlumeChannelSubsystem* const channels =
        ChannelsFor(*this, channel, "PlumeChannelSystem.ElementCount");
    if (channels == nullptr) {
        return 0;
    }

    auto count = channels->ElementCount(channel.asset, context, previousFrame);
    return count ? count.Value() : 0;
}

WeakObjectRef<PlumeChannelListener>
PlumeChannelSystem::Subscribe(const SoftObjectRef<PlumeChannel>& channel,
                              const PlumeChannelAccessContext& context) const noexcept {
    using Out = WeakObjectRef<PlumeChannelListener>;
    World* const world = BoundWorld();
    PlumeChannelSubsystem* const channels =
        ChannelsFor(*this, channel, "PlumeChannelSystem.Subscribe");
    if (world == nullptr || channels == nullptr) {
        return Out();
    }

    auto object =
        world->Objects().NewObject<Object>(world->Access(), TypeIdOf<PlumeChannelListener>());
    if (!object) {
        Log::Error(LogEnginePlume,
                   "Sparks 'PlumeChannelSystem.Subscribe' could not make a listener ({Error})",
                   ErrorCodeName(object.Error()));
        return Out();
    }

    const ObjectHandle handle = object.Value().Handle();
    // 알림마다 새 원소를 사본 reader로 만들어 listener의 received로 발행한다. 사본이라 스크립트가
    // 언제 받든 값이 같다(12.14.9절).
    const PlumeChannelSystem* const self = this;
    auto callback = Function<void(const PlumeChannelUpdate&)>::TryCreate(
        *allocator_, [self, world, handle](const PlumeChannelUpdate& update) noexcept {
            auto copy = update.reader->Snapshot(update.first, update.count);
            if (!copy) {
                Log::Warning(LogEnginePlume,
                             "Plume channel script listener could not copy {Count} new elements "
                             "({Error})",
                             update.count, ErrorCodeName(copy.Error()));
                return;
            }

            auto reader = self->Keep(Move(copy.Value()));
            if (!reader) {
                return;
            }

            PlumeChannelScriptUpdate value;
            value.reader = reader.Value();
            value.first = update.first;
            value.last = update.last;
            value.count = update.count;
            (void)world->With<PlumeChannelListener>(
                handle, [&](PlumeChannelListener& listener) noexcept {
                    if (!listener.received.IsBound()) {
                        return;
                    }

                    const ObjectAccessContext access = world->Access();
                    listener.received.Broadcast(EventContext{world->Objects(), access, handle},
                                                value);
                });
        });
    if (!callback) {
        return Out();
    }

    auto subscribed = channels->Subscribe(channel.asset, context, Move(callback.Value()));
    if (!subscribed) {
        // subsystem이 Warning으로 알렸다(서버는 Usable에서 걸렀다).
        return Out();
    }

    (void)world->With<PlumeChannelListener>(handle, [&](PlumeChannelListener& listener) noexcept {
        listener.subscription = subscribed.Value();
    });
    if (auto kept = listeners_.TryPushBack(Move(object.Value())); !kept) {
        (void)channels->Unsubscribe(subscribed.Value());
        return Out();
    }

    return Out(handle);
}

bool PlumeChannelSystem::Unsubscribe(WeakObjectRef<PlumeChannelListener> listener) const noexcept {
    World* const world = BoundWorld();
    if (world == nullptr) {
        return false;
    }

    for (usize index = 0; index < listeners_.Size(); ++index) {
        if (listeners_[index].Handle() != listener.Handle()) {
            continue;
        }

        PlumeChannelSubscription subscription;
        (void)world->With<PlumeChannelListener>(listener.Handle(),
                                                [&](PlumeChannelListener& value) noexcept {
                                                    subscription = value.subscription;
                                                    value.subscription = {};
                                                });
        if (PlumeChannelSubsystem* channels = world->GetSubsystem<PlumeChannelSubsystem>()) {
            (void)channels->Unsubscribe(subscription);
        }

        (void)listeners_.TryRemoveAtSwap(index);
        return true;
    }

    return false;
}

Result<WeakObjectRef<PlumeChannelScriptReader>>
PlumeChannelSystem::Keep(PlumeChannelReader reader) const noexcept {
    using Out = Result<WeakObjectRef<PlumeChannelScriptReader>>;
    World* const world = BoundWorld();
    if (world == nullptr) {
        return Out::Failure(ErrorCode::NotReady);
    }

    auto object =
        world->Objects().NewObject<Object>(world->Access(), TypeIdOf<PlumeChannelScriptReader>());
    if (!object) {
        Log::Error(LogEnginePlume, "Sparks Plume channel reader could not be made ({Error})",
                   ErrorCodeName(object.Error()));
        return Out::Failure(object.Error());
    }

    const ObjectHandle handle = object.Value().Handle();
    (void)world->With<PlumeChannelScriptReader>(
        handle, [&](PlumeChannelScriptReader& made) noexcept { made.Adopt(Move(reader)); });
    if (auto kept = made_.TryPushBack(Move(object.Value())); !kept) {
        return Out::Failure(kept.Error());
    }

    return Out::Success(WeakObjectRef<PlumeChannelScriptReader>(handle));
}

void PlumeChannelSystem::OnReleased() noexcept {
    if (World* world = BoundWorld()) {
        if (PlumeChannelSubsystem* channels = world->GetSubsystem<PlumeChannelSubsystem>()) {
            for (const RootRef<Object>& listener : listeners_) {
                (void)world->With<PlumeChannelListener>(
                    listener.Handle(), [&](PlumeChannelListener& value) noexcept {
                        (void)channels->Unsubscribe(value.subscription);
                        value.subscription = {};
                    });
            }
        }
    }

    listeners_.Clear();
    made_.Clear();
    older_.Clear();
}

void PlumeChannelSystem::OnFrame() const noexcept {
    // 지난 재개 전에 만든 것을 놓고 이번 것을 한 단계 늦춘다(만든 뒤 두 번째 재개에서 놓인다).
    older_.Clear();
    Array<RootRef<Object>> spare = Move(older_);
    older_ = Move(made_);
    made_ = Move(spare);
}

} // namespace rocks
