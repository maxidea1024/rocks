#pragma once

#include "CueActorSet.h"
#include "QueuedAbilityCue.h"

#include <AbilityCues/AbilityCueList.h>
#include <AbilityCues/AbilityCueTemplate.h>
#include <AbilityCues/CuePlayContext.h>
#include <AbilityCues/CueReceiverAnswer.h>
#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/HashSet.h>
#include <Core/Math/RandomStream.h>
#include <Core/Memory/Allocator.h>
#include <Core/Optional.h>
#include <Object/ObjectHandle.h>
#include <Tags/TagId.h>
#include <World/WorldTypes.h>

namespace rocks {

class World;
struct AbilityCueNotice;

namespace detail {

class AbilityCueLibrary;

// 받은 신호를 모아 두었다가 차례로 내고, 켜 둔 연출을 끈다(Docs/Design/Abilities 8.6절). World의
// 게임 스레드 전용이다.
class AbilityCuePlayer {
public:
    AbilityCuePlayer(uint64 seed, Allocator& allocator) noexcept;

    AbilityCuePlayer(const AbilityCuePlayer&) = delete;
    AbilityCuePlayer& operator=(const AbilityCuePlayer&) = delete;

    // 신호를 베껴 줄에 넣는다. 게임 상태를 바꾸지 않는다. 자리를 잡지 못하면 Error를 남기고 버린다.
    // Removed를 버려도 켜 둔 것은 다음 Tick에 끈다.
    void Add(World& world, const AbilityCueNotice& notice) noexcept;

    // 대상이 사라진 것을 끄고, 줄에 있던 신호를 온 순서대로 낸다. 내는 동안 온 신호와 에셋을
    // 기다리는 신호는 남는다.
    void Tick(World& world, AbilityCueLibrary& library) noexcept;

    // 연출 Actor 하나를 다음에 거둘 때 끝낸다.
    void FinishActor(ObjectHandle actor) noexcept {
        actors_.RequestFinish(actor);
    }

    // 재생성으로 바뀐 객체를 다시 가리킨다. 바꾼 수를 돌려준다.
    uint32 RemapHandles(ActorRegenerationRemap remap, void* user) noexcept;

    // 켜 둔 것을 모두 끄고 줄을 비운다. 연출 Actor는 World가 없앤다.
    void Close(World& world) noexcept;

private:
    // 붙어 있는 신호 하나가 켠 것이다. 조상 태그의 에셋이 켠 것도 함께 있다.
    struct Loop {
        Loop(const QueuedAbilityCue& cue, Allocator& allocator) noexcept
            : component(cue.component), target(cue.target), tag(cue.tag), stops(allocator) {
        }

        ObjectHandle component;
        ObjectHandle target;
        tags::TagId tag;
        // 다음 Tick에 끈다.
        bool ended = false;
        Array<CuePlayContext::StopFunction> stops;
    };

    // 이미 로그를 남긴 항목의 잘못이다. 연출 Actor는 Started의 IndexNone번 항목으로 적는다.
    struct ReportedFault {
        usize cue = 0;
        AbilityCueList list = AbilityCueList::Started;
        usize element = 0;
        bool isSocket = false;

        friend bool operator==(const ReportedFault&, const ReportedFault&) = default;
    };

    void EndQueued(ObjectHandle component, tags::TagId tag, usize count) noexcept;
    bool IsBehind(usize index) const noexcept;
    bool EndsLater(usize index) const noexcept;
    bool PlayQueued(World& world, AbilityCueLibrary& library, usize index) noexcept;
    bool Begin(World& world, usize index) noexcept;
    bool CanPlay(World& world, usize index) const noexcept;
    bool IsTooLate(World& world, const AbilityCueLibrary& library,
                   const QueuedAbilityCue& cue) noexcept;
    void PlayChain(World& world, const AbilityCueLibrary& library, usize first,
                   const QueuedAbilityCue& cue) noexcept;
    void PlayList(World& world, const AbilityCueLibrary& library, usize entry, AbilityCueList list,
                  const QueuedAbilityCue& cue, Optional<bool>& meetsShared,
                  Array<CuePlayContext::StopFunction>* stops) noexcept;
    void PlayActor(World& world, const AbilityCueLibrary& library, usize entry,
                   const QueuedAbilityCue& cue, Optional<bool>& meetsShared) noexcept;
    bool MeetsShared(World& world, const AbilityCueTemplate& data, const QueuedAbilityCue& cue,
                     Optional<bool>& answer) noexcept;
    void FollowReplacements(const AbilityCueLibrary& library) noexcept;
    void PrepareActors(const AbilityCueLibrary& library) noexcept;

    Loop* FindLoop(ObjectHandle component, tags::TagId tag) noexcept;
    void StopLostLoops(World& world) noexcept;
    void StopLoop(World& world, usize index) noexcept;

    // 처음 보는 것이면 참이다.
    bool Report(const ReportedFault& fault) noexcept;

    Allocator* allocator_;
    RandomStream random_;
    // 온 순서다.
    Array<QueuedAbilityCue> queue_;
    // 이번 Tick에 다음 프레임으로 넘긴 신호가 있는지다.
    bool isAnyWaiting_ = false;
    Array<Loop> loops_;
    CueActorSet actors_;
    // 미리 만들 연출 Actor를 정했는지다.
    bool preparedActors_ = false;
    // 마지막으로 본 AbilityCueLibrary::Replacements()다.
    uint64 seenReplacements_ = 0;
    Array<ReportedFault> faults_;
    // 맞는 에셋이 없다고, 늦어서 버렸다고 이미 로그를 남긴 태그다.
    HashSet<uint32> missing_;
    HashSet<uint32> late_;
    bool reportedNoAssets_ = false;
};

} // namespace detail
} // namespace rocks
