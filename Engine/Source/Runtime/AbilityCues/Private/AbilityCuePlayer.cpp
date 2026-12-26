#include "AbilityCuePlayer.h"

#include "AbilityCueLibrary.h"
#include "AbilityCueSettings.h"
#include "CueConditionCheck.h"
#include "CueTime.h"
#include "FindCuePlace.h"
#include "LiveCueObject.h"

#include <Abilities/AbilitiesLog.h>
#include <Abilities/AbilityCueNotice.h>
#include <AbilityCues/AbilityCueIssue.h>
#include <AbilityCues/IAbilityCueReceiver.generated.h>
#include <AbilityCues/IAbilityCueReceiver.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <Core/Optional.h>
#include <Object/Interface.h>
#include <Object/Object.h>
#include <Tags/TagDictionary.h>
#include <World/World.h>

namespace rocks::detail {

namespace {

// World의 다른 난수와 겹치지 않는 stream이다("ROCKSCUE").
constexpr uint64 CueRandomStream = 0x524f434b53435545ull;

AbilityCueList ListOf(AbilityCueEvent event) noexcept {
    switch (event) {
    case AbilityCueEvent::Started:
        return AbilityCueList::Started;
    case AbilityCueEvent::Active:
        return AbilityCueList::Loop;
    case AbilityCueEvent::Executed:
        return AbilityCueList::Executed;
    case AbilityCueEvent::Removed:
        break;
    }

    return AbilityCueList::Removed;
}

// 대상이 IAbilityCueReceiver면 묻는다.
CueReceiverAnswer AskCueReceiver(World& world, const QueuedAbilityCue& cue) noexcept {
    if (!IsLiveCueObject(world, cue.target)) {
        return CueReceiverAnswer::PassOn;
    }

    auto borrow = world.Resolve<Object>(cue.target);
    if (!borrow) {
        return CueReceiverAnswer::PassOn;
    }

    const auto receiver = ObjectCast<IAbilityCueReceiver>(borrow.Value());
    if (!receiver || receiver.Value() == nullptr) {
        return CueReceiverAnswer::PassOn;
    }

    const AbilityCueNotice notice{.event = cue.event,
                                  .tag = cue.tag,
                                  .component = cue.component,
                                  .target = cue.target,
                                  .parameters = cue.parameters};
    return receiver.Value()->ReceiveAbilityCue(notice);
}

uint32 RemapParameters(AbilityCueParameters& parameters, ActorRegenerationRemap remap,
                       void* user) noexcept {
    return RemapRegenerationHandle(parameters.instigator, remap, user) +
           RemapRegenerationHandle(parameters.causer, remap, user) +
           RemapRegenerationHandle(parameters.sourceObject, remap, user) +
           RemapRegenerationHandle(parameters.attachComponent, remap, user);
}

} // namespace

AbilityCuePlayer::AbilityCuePlayer(uint64 seed, Allocator& allocator) noexcept
    : allocator_(&allocator), random_(seed, CueRandomStream), queue_(allocator), loops_(allocator),
      actors_(allocator), faults_(allocator), missing_(allocator), late_(allocator) {
}

// --- 받기 ---

void AbilityCuePlayer::Add(World& world, const AbilityCueNotice& notice) noexcept {
    QueuedAbilityCue cue;
    cue.event = notice.event;
    cue.tag = notice.tag;
    cue.component = notice.component;
    cue.target = notice.target;
    cue.parameters = notice.parameters;
    cue.time = world.Clock().GameTimeSeconds();
    // 켜 두는 것은 대상이 살아 있을 때만 내므로 자리를 기억하지 않는다.
    if (notice.event != AbilityCueEvent::Active && !cue.parameters.location.HasValue()) {
        cue.targetPlace = FindCueTargetPlace(world, cue.parameters.attachComponent, cue.target);
    }

    auto added = queue_.TryEnsureCapacity(queue_.Size() + 1);
    if (added) {
        added = queue_.TryPushBack(cue);
    }

    if (added) {
        return;
    }

    Log::Error(LogAbilities, "An ability cue was dropped: {Error}", ErrorCodeName(added.Error()));
    if (notice.event == AbilityCueEvent::Removed) {
        // 끄는 신호를 잃으면 켜 둔 것이 남는다. 자리를 잡지 않고 표시만 한다.
        EndQueued(notice.component, notice.tag, queue_.Size());
        if (Loop* const loop = FindLoop(notice.component, notice.tag)) {
            loop->ended = true;
        }

        actors_.Lose(notice.component, notice.tag);
    }
}

// 줄의 앞 count개에서 같은 신호의 Active를 버리고, Started는 연출 Actor를 켜지 않게 한다.
void AbilityCuePlayer::EndQueued(ObjectHandle component, tags::TagId tag, usize count) noexcept {
    for (usize index = 0; index < count; ++index) {
        QueuedAbilityCue& cue = queue_[index];
        if (cue.component == component && cue.tag == tag) {
            cue.done = cue.done || cue.event == AbilityCueEvent::Active;
            cue.ended = cue.ended || cue.event == AbilityCueEvent::Started;
        }
    }
}

// 같은 신호의 앞선 것이 아직 에셋을 기다리는지다. 앞지르면 Active가 Started보다 먼저 온다.
bool AbilityCuePlayer::IsBehind(usize index) const noexcept {
    if (!isAnyWaiting_) {
        return false;
    }

    for (usize earlier = 0; earlier < index; ++earlier) {
        const QueuedAbilityCue& cue = queue_[earlier];
        if (!cue.done && cue.component == queue_[index].component && cue.tag == queue_[index].tag) {
            return true;
        }
    }

    return false;
}

// 줄의 index 뒤에 그 신호를 끄는 Removed가 있는지다.
bool AbilityCuePlayer::EndsLater(usize index) const noexcept {
    for (usize later = index + 1; later < queue_.Size(); ++later) {
        const QueuedAbilityCue& cue = queue_[later];
        if (cue.event == AbilityCueEvent::Removed && cue.component == queue_[index].component &&
            cue.tag == queue_[index].tag) {
            return true;
        }
    }

    return false;
}

// --- 내기 ---

void AbilityCuePlayer::Tick(World& world, AbilityCueLibrary& library) noexcept {
    StopLostLoops(world);
    actors_.Sweep(world);
    FollowReplacements(library);
    PrepareActors(library);

    isAnyWaiting_ = false;
    const usize count = queue_.Size();
    for (usize index = 0; index < count; ++index) {
        if (queue_[index].done) {
            continue;
        }

        if (PlayQueued(world, library, index)) {
            queue_[index].done = true;
        } else {
            queue_[index].waited = true;
            isAnyWaiting_ = true;
        }
    }

    usize kept = 0;
    for (usize index = 0; index < queue_.Size(); ++index) {
        if (queue_[index].done) {
            continue;
        }

        if (kept != index) {
            queue_[kept] = queue_[index];
        }

        ++kept;
    }

    (void)queue_.TryRemoveAt(kept, queue_.Size() - kept);
    // 내는 동안 끝난 것을 거둔다. 미리 만들기는 프레임마다 하나다.
    actors_.Sweep(world);
    actors_.MakeSpare(world);
}

// 연출 에셋이 새 판으로 바뀌었으면 미리 만들 Actor를 다시 정하고, 남은 잘못을 다시 알린다.
void AbilityCuePlayer::FollowReplacements(const AbilityCueLibrary& library) noexcept {
    if (library.Replacements() == seenReplacements_) {
        return;
    }

    seenReplacements_ = library.Replacements();
    preparedActors_ = false;
    faults_.Clear();
    missing_.Clear();
}

// 연출 에셋을 모두 읽은 뒤 한 번, 미리 만들 연출 Actor를 정한다.
void AbilityCuePlayer::PrepareActors(const AbilityCueLibrary& library) noexcept {
    if (preparedActors_ || !library.IsReady()) {
        return;
    }

    preparedActors_ = true;
    for (usize entry = 0; entry < library.Count(); ++entry) {
        const AbilityCueTemplate* const cue = library.Cue(entry).Get();
        if (cue == nullptr || cue->actor.type.IsNull() || cue->actor.preallocated == 0) {
            continue;
        }

        if (auto asked = actors_.Preallocate(cue->actor.type.Id(), cue->actor.preallocated);
            !asked) {
            Log::Error(LogAbilities,
                       "The actors of ability cue {Asset} could not be made ahead: {Error}",
                       cue->asset, ErrorCodeName(asked.Error()));
        }
    }
}

// 다 다뤘으면 참이다. 거짓이면 다음 프레임에 다시 본다.
bool AbilityCuePlayer::PlayQueued(World& world, AbilityCueLibrary& library, usize index) noexcept {
    if (!queue_[index].begun && !Begin(world, index)) {
        return true;
    }

    if (!CanPlay(world, index)) {
        return true;
    }

    // 내는 동안 신호가 더 와서 줄이 옮겨질 수 있다.
    const QueuedAbilityCue cue = queue_[index];
    if (cue.waited && cue.event != AbilityCueEvent::Active && IsTooLate(world, library, cue)) {
        return true;
    }

    if (!library.IsReady()) {
        if (!library.IsOpen() && !reportedNoAssets_) {
            reportedNoAssets_ = true;
            Log::Warning(LogAbilities, "Ability cues cannot be played: this world has no assets");
        }

        return false;
    }

    const usize first = library.Find(cue.tag);
    if (first == IndexNone) {
        if (!missing_.Contains(cue.tag.value)) {
            (void)missing_.Add(cue.tag.value);
            Log::Debug(LogAbilities, "No ability cue answers to {Tag}",
                       world.Tags()->Name(cue.tag));
        }

        return true;
    }

    // 함께 읽도록 하나가 늦어도 나머지를 묻는다.
    bool isReady = true;
    bool hasWork = false;
    for (usize entry = first; entry != IndexNone; entry = library.ParentOf(entry)) {
        const AbilityCueTemplate& data = *library.Cue(entry);
        if (!data.List(ListOf(cue.event)).IsEmpty()) {
            hasWork = true;
            isReady = library.PrepareAssets(entry) && isReady;
        }

        // Removed는 Begin이 건넸다.
        hasWork = hasWork || (!data.actor.type.IsNull() && cue.event != AbilityCueEvent::Removed);
    }

    if (!hasWork) {
        return true;
    }

    if (!isReady || IsBehind(index)) {
        return false;
    }

    PlayChain(world, library, first, cue);
    return true;
}

// 줄의 신호를 처음 볼 때 할 일이다. 연출 에셋이 낼 것이 없으면 거짓이다.
bool AbilityCuePlayer::Begin(World& world, usize index) noexcept {
    queue_[index].begun = true;
    const QueuedAbilityCue cue = queue_[index];
    if (cue.event == AbilityCueEvent::Removed) {
        // 끄는 것은 에셋을 기다리지 않는다.
        if (const Loop* const loop = FindLoop(cue.component, cue.tag)) {
            StopLoop(world, static_cast<usize>(loop - loops_.Data()));
        }

        EndQueued(cue.component, cue.tag, index);
        actors_.Remove(world, cue);
    }

    return !cue.stopsOnly && AskCueReceiver(world, cue) == CueReceiverAnswer::PassOn;
}

// 아직 낼 신호인지다. 붙어 있는 신호는 컴포넌트와 몸 Actor가 살아 있어야 하고, 곧 꺼질 것은 켜지
// 않는다. 켰다 바로 끄면 이펙트가 한 번 번쩍인다.
bool AbilityCuePlayer::CanPlay(World& world, usize index) const noexcept {
    const QueuedAbilityCue& cue = queue_[index];
    const bool isActive = cue.event == AbilityCueEvent::Active;
    if (cue.done || (isActive && EndsLater(index))) {
        return false;
    }

    return (!isActive && cue.event != AbilityCueEvent::Removed) ||
           (IsLiveCueObject(world, cue.component) && IsLiveCueObject(world, cue.target));
}

bool AbilityCuePlayer::IsTooLate(World& world, const AbilityCueLibrary& library,
                                 const QueuedAbilityCue& cue) noexcept {
    const double limit = AbilityCueMaxDelayMilliseconds() * CueSecondsPerMillisecond;
    const double waited = world.Clock().GameTimeSeconds() - cue.time;
    if (waited <= limit) {
        return false;
    }

    // 읽을 곳이 없는 것은 따로 알렸다.
    if (library.IsOpen() && !late_.Contains(cue.tag.value)) {
        (void)late_.Add(cue.tag.value);
        Log::Warning(LogAbilities,
                     "The ability cue {Tag} was dropped because its assets were not loaded within "
                     "{Limit} ms",
                     world.Tags()->Name(cue.tag), AbilityCueMaxDelayMilliseconds());
    }

    return true;
}

// first와 그것이 부르는 조상 에셋을 차례로 낸다.
void AbilityCuePlayer::PlayChain(World& world, const AbilityCueLibrary& library, usize first,
                                 const QueuedAbilityCue& cue) noexcept {
    Array<CuePlayContext::StopFunction>* stops = nullptr;
    // 이미 켜진 loop는 다시 켜지 않는다. Actor는 다시 받는다.
    const bool isOn =
        cue.event == AbilityCueEvent::Active && FindLoop(cue.component, cue.tag) != nullptr;
    if (cue.event == AbilityCueEvent::Active && !isOn) {
        auto grown = loops_.TryEnsureCapacity(loops_.Size() + 1);
        if (grown) {
            grown = loops_.TryPushBack(Loop(cue, *allocator_));
        }

        if (!grown) {
            Log::Error(LogAbilities, "The ability cue {Tag} was not started: {Error}",
                       world.Tags()->Name(cue.tag), ErrorCodeName(grown.Error()));
            return;
        }

        // 내는 동안에는 loops_가 바뀌지 않는다.
        stops = &loops_.Last().stops;
    }

    for (usize entry = first; entry != IndexNone; entry = library.ParentOf(entry)) {
        Optional<bool> meetsShared;
        if (!isOn) {
            PlayList(world, library, entry, ListOf(cue.event), cue, meetsShared, stops);
        }

        if (cue.event != AbilityCueEvent::Removed) {
            PlayActor(world, library, entry, cue, meetsShared);
        }
    }
}

// 에셋의 조건을 쓰는 항목과 Actor는 한 번 정한 답을 나눠 쓴다.
bool AbilityCuePlayer::MeetsShared(World& world, const AbilityCueTemplate& data,
                                   const QueuedAbilityCue& cue, Optional<bool>& answer) noexcept {
    if (!answer.HasValue()) {
        answer.Emplace(MeetsCueCondition(world, data.condition, cue, random_));
    }

    return answer.Value();
}

void AbilityCuePlayer::PlayList(World& world, const AbilityCueLibrary& library, usize entry,
                                AbilityCueList list, const QueuedAbilityCue& cue,
                                Optional<bool>& meetsShared,
                                Array<CuePlayContext::StopFunction>* stops) noexcept {
    const AbilityCueTemplate& data = *library.Cue(entry);
    const Array<CueElementTemplate>& elements = data.List(list);
    for (usize index = 0; index < elements.Size(); ++index) {
        const CueElementTemplate& element = elements[index];
        const bool isMet = element.condition.HasValue()
                               ? MeetsCueCondition(world, element.condition.Value(), cue, random_)
                               : MeetsShared(world, data, cue, meetsShared);
        if (!isMet) {
            continue;
        }

        const CuePlacementTemplate& placement =
            element.placement.HasValue() ? element.placement.Value() : data.placement;
        const FoundCuePlace found = FindCuePlace(world, cue, placement);
        const bool needsPlace = element.runtime->NeedsPlace();
        if (needsPlace && found.missesSocket && Report({entry, list, index, true})) {
            Log::Warning(LogAbilities,
                         "The target of ability cue {Asset} has no socket {Socket} ({List} "
                         "{Element}). Its root component is used",
                         data.asset, placement.socket.View(), DescribeAbilityCueList(list), index);
        }

        if (needsPlace && !found.place.HasValue()) {
            continue;
        }

        const CuePlace place = found.place.HasValue() ? found.place.Value() : CuePlace{};
        CuePlayContext context(world, library, entry, cue, place, stops);
        const Result<void> played = element.runtime->Play(context);
        if (!played && Report({entry, list, index, false})) {
            Log::Warning(
                LogAbilities, "Ability cue {Asset} could not play {List} {Element}: {Error}",
                data.asset, DescribeAbilityCueList(list), index,
                context.refusal_ != nullptr ? context.refusal_ : ErrorCodeName(played.Error()));
        }
    }
}

// 연출 Actor에 건넨다. 켜 두거나 새로 만들 까닭이 없으면 아무 일도 없다.
void AbilityCuePlayer::PlayActor(World& world, const AbilityCueLibrary& library, usize entry,
                                 const QueuedAbilityCue& cue,
                                 Optional<bool>& meetsShared) noexcept {
    const AbilityCueTemplate& data = *library.Cue(entry);
    if (data.actor.type.IsNull() || cue.ended || !IsLiveCueObject(world, cue.component) ||
        !IsLiveCueObject(world, cue.target) || !MeetsShared(world, data, cue, meetsShared) ||
        actors_.Deliver(world, entry, data.actor, cue) ||
        (cue.event == AbilityCueEvent::Executed && !data.actor.createsOnExecuted)) {
        return;
    }

    const FoundCuePlace found = FindCuePlace(world, cue, data.placement);
    if (found.missesSocket && Report({entry, AbilityCueList::Started, IndexNone, true})) {
        Log::Warning(LogAbilities,
                     "The target of ability cue {Asset} has no socket {Socket} for the cue actor. "
                     "Its root component is used",
                     data.asset, data.placement.socket.View());
    }

    if (!found.place.HasValue()) {
        return;
    }

    const auto made = actors_.Make(world, entry, data.actor, cue, found.place.Value());
    if (!made && Report({entry, AbilityCueList::Started, IndexNone, false})) {
        Log::Warning(LogAbilities, "Ability cue {Asset} could not make its actor: {Error}",
                     data.asset, ErrorCodeName(made.Error()));
    }
}

bool AbilityCuePlayer::Report(const ReportedFault& fault) noexcept {
    if (faults_.Contains(fault)) {
        return false;
    }

    // 적지 못하면 다음에 다시 알린다.
    if (faults_.TryEnsureCapacity(faults_.Size() + 1)) {
        (void)faults_.TryPushBack(fault);
    }

    return true;
}

// --- 켜 둔 것 ---

AbilityCuePlayer::Loop* AbilityCuePlayer::FindLoop(ObjectHandle component,
                                                   tags::TagId tag) noexcept {
    for (Loop& loop : loops_) {
        if (loop.component == component && loop.tag == tag) {
            return &loop;
        }
    }

    return nullptr;
}

void AbilityCuePlayer::StopLostLoops(World& world) noexcept {
    usize index = 0;
    while (index < loops_.Size()) {
        const Loop& loop = loops_[index];
        const bool isLost =
            !IsLiveCueObject(world, loop.component) || !IsLiveCueObject(world, loop.target);
        if (loop.ended || isLost) {
            StopLoop(world, index);
        } else {
            ++index;
        }
    }
}

void AbilityCuePlayer::StopLoop(World& world, usize index) noexcept {
    Loop loop = Move(loops_[index]);
    (void)loops_.TryRemoveAt(index);
    for (CuePlayContext::StopFunction& stop : loop.stops) {
        stop(world);
    }
}

// --- 수명 ---

uint32 AbilityCuePlayer::RemapHandles(ActorRegenerationRemap remap, void* user) noexcept {
    uint32 changed = 0;
    for (QueuedAbilityCue& cue : queue_) {
        const uint32 components = RemapRegenerationHandle(cue.component, remap, user);
        // 옛 컴포넌트는 World를 떠나며 켜 둔 신호마다 Removed를 보낸다. 게임이 끝낸 것이 아니다.
        cue.stopsOnly = cue.stopsOnly || (components != 0 && cue.event == AbilityCueEvent::Removed);
        changed += components + RemapRegenerationHandle(cue.target, remap, user) +
                   RemapParameters(cue.parameters, remap, user);
    }

    changed += actors_.RemapHandles(remap, user);
    for (Loop& loop : loops_) {
        changed += RemapRegenerationHandle(loop.component, remap, user) +
                   RemapRegenerationHandle(loop.target, remap, user);
    }

    return changed;
}

void AbilityCuePlayer::Close(World& world) noexcept {
    while (!loops_.IsEmpty()) {
        StopLoop(world, loops_.Size() - 1);
    }

    actors_.Clear();
    queue_.Clear();
}

} // namespace rocks::detail
