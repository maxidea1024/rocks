#pragma once

#include "AnimationSyncGroup.h"
#include "AnimationSyncMarkerTable.h"
#include "AnimationSyncPlayer.h"
#include "AnimationSyncUpdate.h"

#include <AnimationGraph/AnimationSyncPoint.h>
#include <AnimationGraph/AnimationSyncRole.h>
#include <Animation/AnimationClip.h>
#include <AnimationRuntime/Composition/AnimationCompositionSyncSource.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Optional.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>

namespace rocks {

// 그래프 인스턴스 하나의 동기 그룹이다(Docs/Design/AnimationGraph 7장과 18장). 이번 갱신에서 적어
// 둔 재생의 시간을 모두 옮긴다. 그룹에 든 재생은 이끄는 재생에 맞추고, 나머지는 각자 간다.
//
// 사용 예(갱신 하나):
//   AnimationSyncUpdate update;
//   update.playbacks = playbacks.View();
//   ...
//   if (auto advanced = groups.Advance(update); !advanced) { return advanced; }
class AnimationSyncGroups {
public:
    explicit AnimationSyncGroups(Allocator& allocator) noexcept
        : allocator_(allocator), groups_(allocator), players_(allocator), members_(allocator),
          order_(allocator), sources_(allocator), markers_(allocator) {
    }

    // 한 갱신의 재생이 count개까지면 그룹을 쓰지 않는 한 진행이 할당하지 않게 한다. 오류: 할당
    // 실패.
    Result<void> Reserve(usize count) noexcept {
        return players_.TryReserve(count);
    }

    // 모든 재생을 한 번씩 진행한다. 오류: 할당 실패. 그때는 하나도 진행하지 않았거나, 모두
    // 진행했지만 일부가 그룹에 맞지 않는다.
    Result<void> Advance(const AnimationSyncUpdate& update) noexcept;

    // 이름이 name인 그룹의 지점이다. succeeded(AnimationSyncUpdate) 뒤의 갱신에서 재생이 하나도
    // 없었으면 비어 있다. passed는 다음 Advance나 Reset까지 유효하다.
    Optional<AnimationSyncPoint> Find(Name name, uint64 succeeded) const noexcept;

    // 갱신 succeeded에 컴포지션이 이끈 그룹인지다.
    bool FollowsComposition(Name name, uint64 succeeded) const noexcept;

    // 이어 갈 수 없게 된 그룹이 쥔 클립을 놓는다. 다시 쓰이지 않는 이름이 물러난 레이어의 클립을
    // 계속 쥐지 않게 한다.
    void ReleaseOldClips(uint64 succeeded) noexcept;

    // 기억을 지운다. 할당한 자리는 남긴다.
    void Reset() noexcept;

private:
    // 이번 갱신에 그룹에 든 재생이다.
    struct Member {
        // players_와 groups_의 번호다.
        uint32 player = 0;
        uint32 group = 0;
        AnimationSyncRole role = AnimationSyncRole::CanLead;
        float score = 0.0f;
        // 앞 갱신에도 이 그룹에 있었고 처음으로 돌아가지 않았다.
        bool continues = false;
        // 마커로 맞추는 그룹에서만 뜻이 있다.
        AnimationSyncMarkerTable::Track track;
    };

    // 이끄는 것이 끝난 지점과 거기까지 간 거리다. 마커 좌표에 위상을 더한 값이다.
    struct CompositionLead {
        double endPhase = 0.0;
        double distance = 0.0;
    };

    Result<void> JoinAndAdvance(const AnimationSyncUpdate& update) noexcept;
    // 갱신 update에 맞추지 못한 그룹의 지난 마커를 비운다. 앞 갱신이 이미 센 것이다.
    void ForgetPassed(uint64 update) noexcept;
    Result<void> Join(const AnimationSyncUpdate& update, uint32 player) noexcept;
    Result<uint32> FindOrAddGroup(Name name) noexcept;
    Result<void> AdvanceGroup(const AnimationSyncUpdate& update, uint32 group) noexcept;
    // 이 그룹의 재생을 점수 순서로 세우고, 이끌 때만 있을 수 있는 나머지를 뺀다. follows면 모두
    // 컴포지션을 따르므로 맨 앞의 것도 뺀다.
    void SortMembers(uint32 group, bool follows) noexcept;
    // group을 이끌 컴포지션이다. 여럿이면 가중이 가장 크고 먼저 시작한 것이다. 없으면 nullptr이다.
    const AnimationCompositionSyncSource* FindSource(Name group) const noexcept;
    // 컴포지션이 이끌 수 있으면 At(0)을 마커로 맞출 수 있는 재생으로 바꾸고 lead에 이번에 갈 거리를
    // 적는다. 이끌 수 없으면 lead가 비어 있다. 아직 아무것도 진행하지 않는다.
    Result<void> PlanComposition(const AnimationSyncUpdate& update, uint32 group,
                                 const AnimationCompositionSyncSource& source,
                                 Optional<CompositionLead>& lead) noexcept;
    // 마커가 있는 재생 가운데 점수가 가장 큰 것을 맨 앞으로 옮긴다. 없으면 거짓이다.
    bool PutMarkersFirst() noexcept;
    // 마커로 맞출 수 있으면 재생마다 목록을 만들고 usesMarkers를 켠다. remembered가 있으면 그
    // 목록을 memory에 만든다. composition의 이름도 공통이어야 한다. 비어 있으면 보지 않는다.
    Result<void> BuildTracks(const AnimationClipData* remembered,
                             Span<const ClipSyncMarker> composition,
                             AnimationSyncMarkerTable::Track& memory, bool& usesMarkers) noexcept;
    // 순서가 맞지 않아 길이 비율로 따르는 재생이 있으면 그룹마다 한 번 알린다.
    Result<void> WarnMismatch(const AnimationSyncUpdate& update,
                              AnimationSyncGroup& group) noexcept;
    void Lead(const AnimationSyncGroup& group, bool usesMemory,
              const AnimationSyncMarkerTable::Track& memory, bool usesMarkers) noexcept;
    // 새로 이끄는 재생이 이어 갈 지점이다. 마커로 구할 수 없으면 비어 있다.
    Optional<double> FindMemoryPhase(const AnimationSyncGroup& group,
                                     const AnimationSyncMarkerTable::Track& memory) const noexcept;
    // endPhase는 이끄는 재생이 끝난 지점이고 distance는 거기까지 간 거리다.
    void FollowMarkers(const Member& member, double endPhase, double distance) noexcept;
    void FollowRatio(const Member& member, const AnimationBlendPositionMove& move) noexcept;

    Member& At(usize order) noexcept {
        return members_[order_[order]];
    }

    const Member& At(usize order) const noexcept {
        return members_[order_[order]];
    }

    // 출발할 자리의 마커 좌표다. 반복하지 않는 재생이 끝을 넘은 만큼을 더한다.
    double StartCoordinate(const Member& member) const noexcept;

    Allocator& allocator_;
    // 이름마다 하나다. 한 번 만든 자리는 남긴다.
    Array<AnimationSyncGroup> groups_;
    // 아래는 진행하는 동안만 쓴다.
    Array<AnimationSyncPlayer> players_;
    Array<Member> members_;
    // 지금 진행하는 그룹의 members_ 번호다. 맨 앞이 이끈다.
    Array<uint32> order_;
    // 이번 갱신에 그룹을 이끌 수 있는 컴포지션이다.
    Array<AnimationCompositionSyncSource> sources_;
    AnimationSyncMarkerTable markers_;
};

} // namespace rocks
