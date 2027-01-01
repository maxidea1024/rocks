#pragma once

#include <Base/NumericLimits.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Vector3.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <NetBase/NetWatchedTime.h>
#include <NetReplication/NetInterestGrid.h>
#include <NetReplication/NetSparsePages.h>

namespace rocks::net {

// 떠나기 시작한 때와 거리의 표에서 page 하나에 드는 객체의 수다.
inline constexpr uint32 NetInterestPageSlots = 8;
// 연결 하나의 시점 수의 상한이다. 엔진이 정하는 셋과 게임이 더하는 넷이 든다(7.16절).
inline constexpr uint32 NetMaxInterestViews = 8;
// 거리와 무관하게 받는 객체의 수의 상한이다. 조종하는 것, 시점 대상 둘, 딛고 선 것이다.
inline constexpr uint32 NetMaxInterestPins = 4;
// 객체 하나가 끌어들이는 객체의 수의 상한이다.
inline constexpr uint32 NetMaxInterestTargets = 16;

// since부터 지난 시간이다. 때는 아래 16 bit만 적는다. 떠남 지연과 묻는 간격을 더해도 한 바퀴를 넘지
// 않는다.
constexpr uint32 NetElapsedMs(uint64 nowMs, uint16 since) noexcept {
    return static_cast<uint16>(static_cast<uint16>(nowMs) - since);
}

struct NetInterestSettings {
    double cellSize = NetInterestGrid::DefaultCellSize;
    // 연결 하나를 처음부터 다시 판정하는 사이의 시간이다. 1,000까지다.
    uint32 refineMs = 66;
    // 원하지 않게 된 것을 이만큼 더 보낸다. 30,000까지다.
    uint32 leaveDelayMs = 200;
    // 서버가 새로 올린 셀을 받는 쪽이 올릴 때까지 이만큼 기다려 준다. 600,000까지다(7.20절).
    uint32 cellWaitMs = 10'000;
};

// 판정하는 동안 물어보는 것이다. 읽기만 한다. NW9에서는 여러 worker가 함께 부른다.
class NetInterestGates {
public:
    // 이 연결에 이 객체를 보내도 되는가. 그룹, 소유, 레벨의 번호를 본다. 거리는 보지 않는다.
    virtual bool IsOpen(uint32 connection, uint32 object) const noexcept = 0;

    // SetRequiresCell을 켠 뿌리의 자리에 있는 셀을 이 연결이 갖고 있는가. isKept면 이미 가까운
    // 것이다. 기다려 주는 셀은 갖고 있는 것으로 친다(7.20절).
    virtual bool HasCells(uint32 connection, uint32 root, bool isKept) const noexcept = 0;

protected:
    ~NetInterestGates() = default;
};

struct NetInterestPass {
    uint64 nowMs = 0;
    // 서버를 열 때 정한 tick 간격이다. 잰 시간이 아니다.
    double tickMs = 0.0;
    // 같은 때의 NetEndpoint::Watched다. 클라이언트의 보고를 기다리는 시한(cellWaitMs)은 이것으로
    // 잰다. 나머지는 nowMs로 잰다.
    NetWatchedTime watched{};
};

// 마지막 Judge가 한 일이다.
struct NetInterestCounts {
    uint32 cellMoves = 0;       // 앞의 Judge 뒤로 칸을 옮긴 묶음
    uint32 candidates = 0;      // 둘레의 칸에서 본 (연결, 묶음, 시점)
    uint32 instant = 0;         // 모든 연결과 바로 견준 묶음
    uint32 instantDeferred = 0; // 많아서 다음 전체 판정에 맡긴 묶음
    uint32 full = 0;            // 전체 판정을 한 연결
    uint32 fullForced = 0;      // 그 가운데 바로 판정할 것이 많아서 한 것
};

// 연결 하나와 객체 하나를 지금 판정하면 어떻게 되는지다(NetInterest::Explain).
struct NetInterestWhy {
    // 마지막 판정의 결과다. 묶음이 없는 것도 앞의 것이 남아 뜻이 있다.
    bool isNear = false;
    bool isLeaving = false;
    uint32 leavingMs = 0; // 떠나기 시작한 뒤의 시간이다
    // 묶음이나 반경이 바뀌어 다음 판정이 정한다. 아래는 비어 있다.
    bool isPending = false;
    uint32 root = 0;           // 0이면 묶음이 없다. 아래는 비어 있다
    bool isEverywhere = false; // 자리를 몰라 어디서나 가깝다
    double reach = 0.0;        // 묶음의 반경이다(cm)
    uint32 widest = 0;         // 그것을 정한 구성원이다
    bool isKept = false;       // 이미 가까워 반경의 NetInterestKeepScale배까지 남는다
    // 시점마다의 거리다(cm). 수는 ViewsOf의 것이다.
    double distances[NetMaxInterestViews] = {};
    bool isInRange = false;
    uint32 owned = 0;  // 이 연결이 소유한 구성원이다
    uint32 pinned = 0; // 이 연결에 고정한 구성원이다
    // 받는 중인 source가 구성원 target을 끌어온다.
    uint32 source = 0;
    uint32 target = 0;
    // 끌어오는 것이 없을 때, 받는 중인 shutSource가 끌어오려 하지만 shutTarget의 문이 닫혀 있다.
    uint32 shutSource = 0;
    uint32 shutTarget = 0;
    bool isBlocked = false; // 뿌리의 자리에 있는 셀을 이 연결이 갖고 있지 않다
    // 고정했거나 소유했거나, 막지 않았고 거리 안이거나 끌어온다.
    bool isWanted = false;
};

// 어느 연결에 어느 Spatial 객체가 가까운지를 정한다(Docs/Design/GameNetworking 7.12–7.17절).
// 객체를 번호와 자리로만 알고, 복제의 상태와 World를 모른다. NetServerReplication이 갖고 있다.
//
// 붙어 이어진 객체는 한 묶음이고 함께 들고 난다. 뿌리의 자리에서 재고 반경은 구성원 가운데 가장
// 멀리 보이는 것에 맞춘다. 가깝게 하고 멀게 하는 것은 Judge이고, 그 앞을 Inherit가 잇는다. 둘이
// 바꾼 것은 VisitMarked가 준다. Fill과 SetSpatial(거짓)은 표시 없이 지우므로 부르는 쪽이 그
// 자리에서 범위를 다시 정한다.
//
// TryCover, TryAddConnection, TryAddDependency는 실패하면 돌아온다. 가깝게 하거나 떠나는 중으로
// 두는 함수(Judge, Inherit, SetLeaving, CopyLeaving)도 그 연결의 자리를 잡을 수 있고, 잡지 못하면
// 그 연결에 적는다(HasFailed). 나머지는 할당하지 않는다. 객체 번호와 연결 번호는 1부터다. 객체의
// 설정을 바꾸는 함수는 Fill과 Drop 사이에만 부른다.
//
// 사용 예(한 패스):
//   interest.VisitUngrouped([&](uint32 object) noexcept { /* 뿌리를 다시 구할 것에 넣는다 */ });
//   interest.SetRoot(car, car);
//   interest.SetRoot(rider, car);
//   interest.SetPlace(car, position, false); // 움직인 것이다
//   interest.VisitNewRoots([&](uint32 root) noexcept { /* 지금 자리로 SetPlace */ });
//   interest.VisitStale([&](uint32 member, uint32 root) noexcept {
//       interest.SetPlace(member, PositionOf(member), false);
//       interest.SetOffset(member, DistanceBetween(member, root));
//   });
//   interest.SetViews(connection, views);
//   interest.Judge({.nowMs = now, .tickMs = 16.7}, gates);
//   interest.VisitMarked(connection, [&](uint32 object) noexcept { /* 들이거나 뺀다 */ });
//   interest.EndPass();
class NetInterest {
public:
    // 한 패스에 묶음이 이보다 많으면 모든 연결을 전체 판정하거나(꼭 해야 하는 것) 넘은 것을
    // 미룬다(서두르는 것).
    static constexpr uint32 MaxInstant = 256;
    // 반경의 이만큼보다 멀리 움직이면 바로 판정한다.
    static constexpr double HurryShare = 0.05;
    // 시점이 이보다 멀리 움직이면 그 연결을 전체 판정한다(cm).
    static constexpr double ViewJump = 1'000.0;

    ROCKS_NETREPLICATION_API NetInterest() noexcept;
    ROCKS_NETREPLICATION_API ~NetInterest();
    NetInterest(const NetInterest&) = delete;
    NetInterest& operator=(const NetInterest&) = delete;

    // cellSize가 바뀌면 모두 다시 넣는다.
    ROCKS_NETREPLICATION_API void SetSettings(const NetInterestSettings& settings) noexcept;

    // 1부터 count 앞까지의 객체를 다룰 수 있게 한다. 줄이지 않는다. 실패하면 앞의 수 그대로다.
    // 오류: OutOfMemory.
    ROCKS_NETREPLICATION_API Result<void> TryCover(uint32 count) noexcept;

    // 이 번호의 연결이 없어야 한다. 실패하면 그대로다. 오류: OutOfMemory.
    ROCKS_NETREPLICATION_API Result<void> TryAddConnection(uint32 number) noexcept;
    // 이 연결의 자리를 잡지 못한 적이 있는가. 참이면 그 뒤의 가까움은 맞지 않고, Judge도 이 연결을
    // 건너뛴다. 연결을 끝내야 한다. 없는 연결이면 거짓이다.
    ROCKS_NETREPLICATION_API bool HasFailed(uint32 number) const noexcept;
    // 그 까닭이 메모리가 아니라 연결 하나가 가질 수 있는 자리의 한계인가.
    ROCKS_NETREPLICATION_API bool IsTableFull(uint32 number) const noexcept;
    // 지금과 앞으로의 연결이 가질 자리의 한계를 줄인다(NetServerReplication::LimitPages).
    ROCKS_NETREPLICATION_API void LimitPages(uint32 chunks) noexcept;
    // 가깝지도 떠나는 중이지도 않은 객체의 자리를 놓는다. 부르지 않아도 결과는 같다.
    ROCKS_NETREPLICATION_API void ReleasePages() noexcept;
    // 가깝거나 떠나는 중인 객체에는 자리가 있고, 놓아도 되는 자리는 다음 ReleasePages가 볼 것인가.
    // 자리를 잡지 못한 연결이면 참이다. 모두 훑으므로 시험이 부른다. 연결이 있어야 한다.
    ROCKS_NETREPLICATION_API bool ArePagesRight(uint32 number) const noexcept;
    // 연결이 객체마다 갖는 표의 byte 수다. 없는 연결이면 0이다.
    ROCKS_NETREPLICATION_API usize ConnectionBytes(uint32 number) const noexcept;
    // 연결과 무관하게 객체마다 갖는 표와 격자의 byte 수다.
    ROCKS_NETREPLICATION_API usize ObjectBytes() const noexcept;
    ROCKS_NETREPLICATION_API void RemoveConnection(uint32 number) noexcept;

    // 이 번호를 새 객체가 쓴다. 앞의 객체가 남긴 것을 모두 지운다. 묶음은 아직 없다.
    ROCKS_NETREPLICATION_API void Fill(uint32 index, bool isSpatial) noexcept;

    // 더 판정하지 않는다. 묶음, 격자, 의존에서 뺀다. 가까움은 Fill까지 남는다. 뿌리였으면
    // 구성원의 묶음이 없어진다.
    ROCKS_NETREPLICATION_API void Drop(uint32 index) noexcept;

    // 필터가 바뀌었다. 묶음이 없어지므로 SetRoot를 다시 부른다. 뿌리였으면 구성원의 묶음도
    // 없어진다. Spatial이 아니게 되면 가까움을 표시 없이 지운다.
    ROCKS_NETREPLICATION_API void SetSpatial(uint32 index, bool isSpatial) noexcept;

    // 필터를 Spatial로 바꾼 객체를 이 연결이 받고 있었다. 가깝고 떠나는 중으로 둔다. 자리 잡지
    // 않은 객체와 한 번도 판정하지 않은 연결이면 아무것도 하지 않는다.
    ROCKS_NETREPLICATION_API void Inherit(uint32 connection, uint32 index) noexcept;

    // index의 묶음의 뿌리를 정한다. root가 index면 스스로가 뿌리이고, 0이면 묶음이 없다. root가
    // 다른 묶음에 있었으면 먼저 나온다. index가 뿌리였으면 구성원이 함께 간다. 다만 0을 주면
    // 구성원의 묶음도 없어진다. Spatial만이다.
    ROCKS_NETREPLICATION_API void SetRoot(uint32 index, uint32 root) noexcept;

    // 뿌리가 없어져 묶음을 잃은 것을 준다. 모두 Spatial이고 살아 있다. 뿌리를 다시 정할 때까지
    // 판정하지 않고 가까움을 그대로 둔다. 한 번씩만 주므로, 뿌리를 구하지 못하면 부르는 쪽이
    // 기억한다. fn은 적어 두기만 하고 NetInterest의 함수를 부르지 않는다.
    template <typename Fn>
    void VisitUngrouped(Fn&& fn) noexcept {
        visiting_ = InUngrouped;
        for (const uint32 index : ungrouped_) {
            Object& object = objects_[index];
            object.flags = static_cast<uint16>(object.flags & ~uint32{InUngrouped});
            if ((object.flags & (Live | Spatial)) == (Live | Spatial) && object.root == 0) {
                fn(index);
            }
        }

        ungrouped_.Clear();
        visiting_ = 0;
    }

    // 새로 뿌리가 된 것을 한 번씩 준다. 구성원이던 동안의 자리는 낡았으므로 SetPlace로 다시 준다.
    // 다른 객체의 SetRoot가 뿌리로 만들기도 하므로, 부르는 쪽이 스스로 가려내지 않는다. fn은
    // SetPlace만 부른다. 묶음을 모두 정한 뒤, VisitStale 앞에 부른다.
    template <typename Fn>
    void VisitNewRoots(Fn&& fn) noexcept {
        visiting_ = InNewRoots;
        for (const uint32 index : newRoots_) {
            Object& object = objects_[index];
            object.flags = static_cast<uint16>(object.flags & ~uint32{InNewRoots});
            if ((object.flags & Live) != 0 && object.root == index) {
                fn(index);
            }
        }

        newRoots_.Clear();
        visiting_ = 0;
    }

    // 뿌리의 월드 자리다. 유한하지 않으면 앞의 자리를 두고 거짓이다. 한 번도 정하지 않은 뿌리는
    // 어디서나 가깝다. 뿌리가 아닌 것에는 적어 두기만 한다.
    ROCKS_NETREPLICATION_API bool SetPlace(uint32 index, const Vec3d& place,
                                           bool isTeleport) noexcept;

    // 이보다 멀면 보내지 않는다(cm). 유한하고 0 이상이다. counts가 거짓이면 다른 뿌리의
    // 묶음에서 반경에 넣지 않는다(딸린 Actor).
    ROCKS_NETREPLICATION_API void SetRange(uint32 index, double range, bool counts) noexcept;

    // 자리를 잃었다. Spatial이 아닌 것만이다.
    ROCKS_NETREPLICATION_API void ClearPlace(uint32 index) noexcept;

    // 켜면 뿌리일 때 거리와 의존만으로는 가까워지지 않는다. NetInterestGates::HasCells도 참이어야
    // 한다. 자리를 모르는 뿌리에는 뜻이 없다.
    ROCKS_NETREPLICATION_API void SetRequiresCell(uint32 index, bool isRequired) noexcept;

    // SetRequiresCell을 켠 뿌리의 셀을 아직 모른다. 그동안 묶음의 새것은 자리 잡지 않고, 풀리면
    // 바로 판정한다. Judge 앞에 부른다.
    ROCKS_NETREPLICATION_API void SetAwaitsCells(uint32 root, bool isAwaiting) noexcept;

    // SetRequiresCell을 켠 뿌리를 번호 순으로 준다. fn은 SetAwaitsCells만 부른다.
    template <typename Fn>
    void VisitCellRoots(Fn&& fn) const noexcept {
        for (usize word = 0; cellObjectCount_ != 0 && word < cellObjects_.Size(); ++word) {
            for (uint64 bits = cellObjects_[word]; bits != 0; bits &= bits - 1) {
                const uint32 index = static_cast<uint32>(word * WordBits) +
                                     platform::PlatformMath::CountTrailingZeros64(bits);
                if (objects_[index].root == index) {
                    fn(index);
                }
            }
        }
    }

    bool IsCellRequired(uint32 index) const noexcept {
        return (objects_[index].flags & RequiresCell) != 0;
    }

    // SetRequiresCell을 켠 객체가 있는지다.
    bool HasCellObjects() const noexcept {
        return cellObjectCount_ != 0;
    }

    // 뿌리의 월드 크기다. 앞에 준 것과 다르면 NoteMemberMoved와 같다. 거리를 정하는 VisitStale의
    // fn에서도 부른다. 그래야 그 거리가 어느 크기에서 잰 것인지 남는다.
    ROCKS_NETREPLICATION_API void NoteScale(uint32 root, const Vec3d& scale) noexcept;

    // 구성원이 뿌리에 대해 움직였다. 묶음의 모든 구성원의 거리를 다시 정해야 한다.
    ROCKS_NETREPLICATION_API void NoteMemberMoved(uint32 index) noexcept;

    // 뿌리까지의 거리다(cm). 유한하지 않으면 0으로 친다.
    ROCKS_NETREPLICATION_API void SetOffset(uint32 index, double offset) noexcept;

    // 거리를 다시 정해야 하는 구성원을 준다. fn(구성원, 뿌리). 뿌리 자신은 주지 않는다. fn은
    // SetOffset과 NoteScale(그 뿌리), 구성원의 SetPlace만 부른다. Judge가 반경을 다시 구하면
    // 비워진다.
    template <typename Fn>
    void VisitStale(Fn&& fn) const noexcept {
        for (const uint32 root : stale_) {
            if (objects_[root].root == root) {
                for (uint32 at = objects_[root].next; at != root; at = objects_[at].next) {
                    fn(at, root);
                }
            }
        }
    }

    // 소유한 것은 거리와 무관하게 가깝다. 0이거나 지금 없는 연결이면 소유자가 없다.
    ROCKS_NETREPLICATION_API void SetOwner(uint32 index, uint32 connection) noexcept;

    // 이 연결이 보는 자리다. 유한하지 않은 것은 버린다. NetMaxInterestViews개까지다.
    ROCKS_NETREPLICATION_API void SetViews(uint32 connection, Span<const Vec3d> views) noexcept;

    // 이 연결이 거리와 무관하게 받는 객체다. 0은 무시한다. NetMaxInterestPins개까지다.
    ROCKS_NETREPLICATION_API void SetPins(uint32 connection, Span<const uint32> objects) noexcept;

    // source를 받는 연결에는 target도 가깝다. 이미 있으면 그대로 성공이다. 둘 다 살아 있어야 한다.
    // 어느 쪽이든 Drop하면 없어진다. 오류: source의 것이 NetMaxInterestTargets개를 넘으면
    // CapacityExceeded, OutOfMemory.
    ROCKS_NETREPLICATION_API Result<void> TryAddDependency(uint32 source, uint32 target) noexcept;
    ROCKS_NETREPLICATION_API void RemoveDependency(uint32 source, uint32 target) noexcept;

    // 이 연결에 이 객체의 문이 열렸을 수 있다. 의존이 있는 객체만 다시 판정한다.
    ROCKS_NETREPLICATION_API void NoteOpened(uint32 connection, uint32 index) const noexcept;

    // 다음 Judge가 이 연결을 처음부터 판정한다. 가진 셀이 바뀐 때다.
    ROCKS_NETREPLICATION_API void ForceFull(uint32 connection) noexcept;

    // Spatial이 아닌 객체를 부르는 쪽이 스스로 판정할 때 쓴다(사용자 필터 —
    // Docs/Design/GameNetworking 7.26절). Judge 앞에 부른다.

    // 받을 연결을 다시 정해야 한다. 다음 EndPass까지 IsJudged가 거짓이다.
    ROCKS_NETREPLICATION_API void Rejudge(uint32 index) noexcept;
    // 참이면 이 객체는 EndPass가 자리 잡게 하지 않는다.
    ROCKS_NETREPLICATION_API void SetHeld(uint32 index, bool isHeld) noexcept;
    // 이 연결에서 결과가 바뀌었다. VisitMarked가 준다.
    ROCKS_NETREPLICATION_API void Mark(uint32 connection, uint32 index) const noexcept;
    // 떠나는 중으로 두거나 그만둔다. 소유하지 않은 연결에서 떠나는 중인 원본은 의존한 것을 끌어오지
    // 않는다. since는 떠나기 시작한 때다(NetInterestPass::nowMs).
    ROCKS_NETREPLICATION_API void SetLeaving(uint32 connection, uint32 index, bool isLeaving,
                                             uint64 sinceMs = 0) const noexcept;
    // 떠나는 중이고, 그때부터 떠남 지연이 지났는가.
    ROCKS_NETREPLICATION_API bool HasLeft(uint32 connection, uint32 index,
                                          uint64 nowMs) const noexcept;
    // 다른 객체의 떠나는 중과 때를 그대로 옮긴다.
    ROCKS_NETREPLICATION_API void CopyLeaving(uint32 connection, uint32 from,
                                              uint32 to) const noexcept;

    bool IsHeld(uint32 index) const noexcept {
        return (objects_[index].flags & Held) != 0;
    }

    uint32 LeaveDelayMs() const noexcept {
        return settings_.leaveDelayMs;
    }

    uint32 CellWaitMs() const noexcept {
        return settings_.cellWaitMs;
    }

    // 마지막 전체 판정 뒤로 시점이 뛰었는가. ForceFull은 들지 않는다.
    bool HasJumped(uint32 connection) const noexcept {
        return connections_[connection - 1]->hasJumped;
    }

    Span<const Vec3d> ViewsOf(uint32 connection) const noexcept {
        const Connection& receiver = *connections_[connection - 1];
        return Span<const Vec3d>(receiver.views, receiver.viewCount);
    }

    // 연결마다 무엇이 가까운지 정한다. 아래의 셋을 혼자 차례로 부르는 것과 같다.
    ROCKS_NETREPLICATION_API void Judge(const NetInterestPass& pass,
                                        const NetInterestGates& gates) noexcept;

    // Judge를 나눈 것이다. 가운데의 것은 연결끼리 얽히지 않으므로 여러 스레드가 나눠 부른다.
    //
    //   auto reserved = interest.TryReserveJudges(jobs.WorkerCount());
    //   interest.StartJudge(pass);
    //   jobs.Run(count, [&](usize index, uint32 worker) noexcept {
    //       interest.JudgeOne(static_cast<uint32>(index) + 1, worker, gates);
    //   });
    //   interest.FinishJudge();
    //
    // StartJudge와 FinishJudge 사이에는 연결 하나를 고치는 const 함수(Mark, SetLeaving,
    // CopyLeaving, NoteOpened)만 부른다. 그 연결의 JudgeOne 앞에, 같은 스레드에서다.
    ROCKS_NETREPLICATION_API void StartJudge(const NetInterestPass& pass) noexcept;
    // 연결마다 한 번 부른다. 없는 연결이면 아무것도 하지 않는다. 같은 worker로 둘을 함께 부르지
    // 않는다. gates도 여러 스레드가 함께 부른다. worker가 이 본문이 받은 번호가 아니거나
    // TryReserveJudges로 늘린 수를 넘으면 Fatal이다.
    ROCKS_NETREPLICATION_API void JudgeOne(uint32 number, uint32 worker,
                                           const NetInterestGates& gates) const noexcept;
    ROCKS_NETREPLICATION_API void FinishJudge() noexcept;
    // JudgeOne이 받을 worker 번호의 수를 늘린다. 하나는 언제나 있다. 실패해도 앞의 것은 그대로다.
    ROCKS_NETREPLICATION_API Result<void> TryReserveJudges(uint32 workers) noexcept;

    // 이 연결에서 이 객체가 왜 가깝거나 먼지다. 판정이 쓰는 함수로 구하고 아무것도 바꾸지 않는다.
    // 자리와 시점은 마지막에 받은 것이다. 연결이 있어야 한다.
    //
    // isWanted와 isNear는 다를 수 있다. 들어오는 것은 늦어도 다음 전체 판정에서, 나가는 것은 떠남
    // 지연이 지난 뒤의 전체 판정에서 바뀐다.
    ROCKS_NETREPLICATION_API NetInterestWhy Explain(uint32 connection, uint32 index,
                                                    const NetInterestGates& gates) const noexcept;

    // 가까움이 바뀌었거나 물려받은 객체를 번호 순으로 하나씩 주고 표시를 지운다. fn은 표시를 새로
    // 켜지 않는다.
    template <typename Fn>
    void VisitMarked(uint32 connection, Fn&& fn) noexcept {
        Array<uint64>& marked = connections_[connection - 1]->marked;
        for (usize word = 0; word < marked.Size(); ++word) {
            uint64 bits = marked[word];
            marked[word] = 0;
            for (; bits != 0; bits &= bits - 1) {
                fn(static_cast<uint32>(word * WordBits) +
                   platform::PlatformMath::CountTrailingZeros64(bits));
            }
        }
    }

    // 표시를 모두 반영했다. 마지막 Judge가 본 객체와 Spatial이 아닌 객체가 자리 잡는다. Judge 뒤에
    // 묶음이 바뀐 것은 다음 패스로 미룬다.
    ROCKS_NETREPLICATION_API void EndPass() noexcept;

    bool IsNear(uint32 connection, uint32 index) const noexcept {
        return Has(connections_[connection - 1]->close, index);
    }

    bool IsLeaving(uint32 connection, uint32 index) const noexcept {
        return Has(connections_[connection - 1]->leaving, index);
    }

    // 등록된 뒤 한 패스를 지났는가. Spatial은 판정도 받았어야 한다.
    bool IsSettled(uint32 index) const noexcept {
        return (objects_[index].flags & Settled) != 0;
    }

    // 지금의 필터로 받을 연결이 정해졌는가. 자리 잡은 것도 Spatial로 바꾸거나 Rejudge를 부르면
    // 다음 판정까지 아니다.
    bool IsJudged(uint32 index) const noexcept {
        return (objects_[index].flags & (Settled | Rejudged)) == Settled;
    }

    // 전체 판정을 한 번이라도 했는가.
    bool HasJudged(uint32 connection) const noexcept {
        return connections_[connection - 1]->isJudged;
    }

    // 가장 가까운 시점까지의 거리 ÷ 반경을 0–255로 줄인 것이다. Spatial이 아니면 0이고, 거리로
    // 원하지 않는 것과 가깝지 않은 것은 255다. 마지막에 판정한 때의 값이다.
    uint8 DistanceOf(uint32 connection, uint32 index) const noexcept {
        if ((objects_[index].flags & Spatial) == 0) {
            return 0;
        }

        const Connection& receiver = *connections_[connection - 1];
        return Has(receiver.close, index)
                   ? receiver.marks.Read(index).distance[index % NetInterestPageSlots]
                   : FarDistance;
    }

    // 없으면 0이다. Spatial이 아닌 것은 언제나 없다.
    uint32 RootOf(uint32 index) const noexcept {
        return objects_[index].root;
    }

    // 이것이 뿌리이고 함께 다니는 것이 있는지다.
    bool HasMembers(uint32 index) const noexcept {
        return objects_[index].root == index && objects_[index].next != index;
    }

    // 마지막으로 정한 자리다. 뿌리의 것만 지금의 자리다.
    const Vec3d& PlaceOf(uint32 root) const noexcept {
        return objects_[root].place;
    }

    // SetPlace가 자리를 한 번이라도 받았는지다. 아니면 뿌리일 때 어디서나 가깝다.
    bool HasPlace(uint32 index) const noexcept {
        return (objects_[index].flags & Placed) != 0;
    }

    // 묶음의 반경이다. 어디서나 가까우면 0이다.
    ROCKS_NETREPLICATION_API double ReachOf(uint32 root) const noexcept;

    bool IsEverywhere(uint32 root) const noexcept {
        return grid_.IsEverywhere(root);
    }

    // 묶음과 반경이 정해졌고 격자에 있는가. 격자의 빈 자리에는 앞에 그 번호를 쓰던 것의 값이 남아
    // 있으므로 아니면 격자를 읽지 않는다.
    ROCKS_NETREPLICATION_API bool IsReachKnown(uint32 root) const noexcept;

    // 묶음의 반경을 정하는 구성원이다.
    uint32 WidestOf(uint32 root) const noexcept {
        uint32 widest = 0;
        (void)WantedReach(root, widest);
        return widest;
    }

    // 가장 큰 칸에 맞게 반경을 줄인 묶음인가. 다음 판정이 정할 묶음이면 거짓이다.
    ROCKS_NETREPLICATION_API bool IsReachCut(uint32 root) const noexcept;

    const NetInterestGrid& Grid() const noexcept {
        return grid_;
    }

    const NetInterestCounts& Counts() const noexcept {
        return counts_;
    }

    // 자리를 몰라 어디서나 가까운 묶음의 수다.
    uint32 EverywhereCount() const noexcept {
        return grid_.EverywhereCount();
    }

private:
    static constexpr usize WordBits = 64;
    static constexpr uint8 FarDistance = 255;
    static constexpr uint32 MaxOwnInstant = 32;

    enum Flags : uint16 {
        Live = 1 << 0,
        Spatial = 1 << 1,
        Settled = 1 << 2,
        Placed = 1 << 3,
        RequiresCell = 1 << 4,
        CountsRange = 1 << 5,
        // 아래는 목록에 들었다는 표시다. 목록마다 한 번만 들어 자리가 모자라지 않는다.
        InStale = 1 << 6,
        InChanged = 1 << 7,
        InMust = 1 << 8,
        InHurry = 1 << 9,
        InUngrouped = 1 << 10,
        InInherited = 1 << 11,
        InNewRoots = 1 << 12,
        // 자리 잡은 뒤 Spatial로 바뀌어 다시 판정받아야 한다.
        Rejudged = 1 << 13,
        Held = 1 << 14,
        AwaitsCells = 1 << 15,
        ListFlags = InStale | InChanged | InMust | InHurry | InUngrouped | InInherited | InNewRoots,
    };

    struct Object {
        Vec3d place;
        // 구성원의 거리를 잰 때의 뿌리의 크기다.
        Vec3d scale;
        double range = 0.0;
        double offset = 0.0; // 100 cm로 올림한 것
        // 묶음은 고리로 이어진다. 혼자면 자기를 가리킨다.
        uint32 root = 0;
        uint32 prev = 0;
        uint32 next = 0;
        uint32 owner = 0;
        // 의존의 첫 자리다. 0이면 없다.
        uint32 firstOut = 0;
        uint32 firstIn = 0;
        uint16 flags = 0;
    };

    struct Dependency {
        uint32 source = 0;
        uint32 target = 0;
        uint32 nextOut = 0; // 빈 자리면 다음 빈 자리다
        uint32 nextIn = 0;
        uint32 prevIn = 0; // 0이면 target의 첫 자리다
    };

    // 이웃한 객체 여덟의 것이다. close나 leaving이 켜진 객체에는 언제나 있다.
    struct Marks {
        // 떠나기 시작한 때(ms)의 아래 16 bit다. leaving일 때만 뜻이 있다.
        uint16 leftAt[NetInterestPageSlots]{};
        // DistanceOf다. close일 때만 뜻이 있다.
        uint8 distance[NetInterestPageSlots]{};
    };

    struct Connection {
        Connection() noexcept;

        // 객체마다 bit 하나다.
        Array<uint64> close;
        Array<uint64> leaving;
        Array<uint64> marked;
        Array<uint64> owned;
        NetSparsePages<Marks, NetInterestPageSlots> marks;
        Vec3d views[NetMaxInterestViews];
        uint32 viewCount = 0;
        uint32 pins[NetMaxInterestPins] = {};
        // 이 연결만 바로 판정할 객체다. 수가 자리보다 하나 많으면 넘친 것이고 전체 판정을 한다.
        uint32 instant[MaxOwnInstant] = {};
        uint32 instantCount = 0;
        uint64 lastFull = 0;
        bool isJudged = false;
        bool isForced = false;
        bool hasJumped = false;
        bool hasFailed = false;
        bool isTableFull = false; // hasFailed인 까닭이다
    };

    // 이만큼은 미리 잡아 둔다. 더 원하면 그때 늘린다.
    static constexpr uint32 StartRoots = 8'192;

    // JudgeOne을 부르는 worker 하나의 것이다. 이웃한 것과 캐시 줄을 나누지 않는다.
    struct alignas(64) Judging {
        Judging() noexcept;

        // 판정하는 연결이 원하는 뿌리다. bit와 목록이 같은 것을 담고, 부르지 않는 동안 비어 있다.
        Array<uint64> wanted;
        Array<uint32> roots;
        // roots를 늘리지 못했다. 그 연결은 끝낸다.
        bool hasFailed = false;
        // 이번 패스에 판정한 것이다.
        uint32 candidates = 0;
        uint32 full = 0;
        uint32 fullForced = 0;
    };

    static bool Has(const Array<uint64>& bits, uint32 index) noexcept {
        return (bits[index / WordBits] >> (index % WordBits) & 1) != 0;
    }

    static void Put(Array<uint64>& bits, uint32 index, bool value) noexcept {
        const uint64 bit = uint64{1} << (index % WordBits);
        uint64& word = bits[index / WordBits];
        word = value ? word | bit : word & ~bit;
    }

    // 이 객체의 자리다. close나 leaving이 켜져 있거나 막 잡았어야 한다.
    static uint16& LeftAt(Connection& connection, uint32 index) noexcept {
        return connection.marks.Find(index)->leftAt[index % NetInterestPageSlots];
    }

    static uint8& DistanceAt(Connection& connection, uint32 index) noexcept {
        return connection.marks.Find(index)->distance[index % NetInterestPageSlots];
    }

    // close나 leaving을 켜기 앞에 부른다. 거짓이면 연결에 적었고, 아무것도 켜지 않는다.
    static bool TryTake(Connection& connection, uint32 index) noexcept;
    // 묶음의 모두에게 자리를 잡는다. 묶음의 bit는 함께 바뀌어야 하므로 켜기 앞에 모두 잡는다.
    bool TryTakeGroup(Connection& connection, uint32 root) const noexcept;
    // 이 자리의 여덟 객체가 모두 멀다. first는 첫 객체다.
    static bool IsPageIdle(const Connection& connection, uint32 first) noexcept;
    // 둘을 모두 끈다.
    static void PutFar(Connection& connection, uint32 index) noexcept;

    void PutRequiresCell(uint32 index, bool isRequired) noexcept;
    static Result<void> TryCoverConnection(Connection& connection, uint32 count) noexcept;
    Connection* ConnectionOf(uint32 number) noexcept;
    const Connection* ConnectionOf(uint32 number) const noexcept;

    bool IsLive(uint32 index) const noexcept {
        return (objects_[index].flags & Live) != 0;
    }

    // 자리 잡은 객체만이다. 이미 그러면 아무것도 하지 않는다.
    void PutRejudged(uint32 index, bool isRejudged) noexcept;
    void AddTo(Array<uint32>& list, Flags flag, uint32 index) noexcept;
    static void AddInstant(Connection& connection, uint32 index) noexcept;

    // 구성원이 들고 났다. 반경을 다시 구하고, bit를 맞추고, 바로 판정한다.
    void NoteGroup(uint32 root) noexcept;
    // 고리에서 나와 묶음이 없는 것이 된다. 뿌리였으면 남은 것도 묶음이 없어진다.
    void LeaveGroup(uint32 index) noexcept;
    void MakeRoot(uint32 index) noexcept;

    uint32 FindDependency(uint32 source, uint32 target) const noexcept;
    void RemoveDependencyAt(uint32 dependency) noexcept;

    // 여기부터는 판정이다(NetInterestJudge.cpp).
    void RefreshReach() noexcept;
    // 묶음의 반경과 그것을 정한 구성원이다. 가장 큰 칸에 맞게 줄이기 앞의 값이다.
    double WantedReach(uint32 root, uint32& widest) const noexcept;
    void PlaceRoot(uint32 root, double reach) noexcept;
    bool GatherInstant() noexcept;
    void StartInherited(Connection& connection) const noexcept;
    static Result<void> TryCoverJudging(Judging& judging, uint32 count) noexcept;
    bool IsFullDue(uint32 number, const Connection& connection, uint64 period) const noexcept;
    void JudgeConnection(uint32 number, Connection& connection, bool isFull,
                         const NetInterestGates& gates, Judging& judging) const noexcept;
    void WantAll(uint32 number, const Connection& connection, const NetInterestGates& gates,
                 Judging& judging) const noexcept;
    void WantInstant(uint32 number, const Connection& connection, const NetInterestGates& gates,
                     Judging& judging) const noexcept;
    void WantOne(uint32 number, const Connection& connection, uint32 index,
                 const NetInterestGates& gates, Judging& judging) const noexcept;
    void WantTargets(uint32 number, const Connection& connection, const NetInterestGates& gates,
                     Judging& judging) const noexcept;
    static void Want(Judging& judging, uint32 root) noexcept;
    static void ForgetWanted(Judging& judging) noexcept;
    // Spatial이 아닌 원본이 의존한 것을 끌어오는가. 떠나는 중이면 아니다. 다만 소유한 것은 필터의
    // 답과 무관하게 남는다.
    static bool IsStaying(uint32 number, const Connection& connection, uint32 source,
                          const NetInterestGates& gates) noexcept;
    void BringTargets(uint32 number, const Connection& connection, uint32 source,
                      const NetInterestGates& gates, Judging& judging) const noexcept;
    void BringTarget(uint32 number, const Connection& connection, uint32 target,
                     const NetInterestGates& gates, Judging& judging) const noexcept;
    bool IsKept(const Connection& connection, uint32 root) const noexcept;
    bool IsInRange(const Connection& connection, Span<const Vec3d> views,
                   uint32 root) const noexcept;
    // 이 묶음에서 이 연결에 고정했거나 이 연결이 소유한 구성원이다. 없으면 0이다.
    uint32 FindPinned(const Connection& connection, uint32 root) const noexcept;
    uint32 FindOwned(const Connection& connection, uint32 root) const noexcept;
    // first의 묶음을 끌어오는 의존이다. first부터 찾는다. 없으면 0이다. shut을 주면, 대상의 문이
    // 닫혀 끌어오지 못한 첫 의존을 적는다. 진단이 쓴다.
    uint32 FindBringer(uint32 number, const Connection& connection, uint32 first,
                       const NetInterestGates& gates, uint32* shut = nullptr) const noexcept;
    bool IsBlocked(uint32 number, const Connection& connection, uint32 root,
                   const NetInterestGates& gates) const noexcept;
    uint8 Measure(const Connection& connection, uint32 root) const noexcept;
    void AgreeGroup(uint32 number, Connection& connection, uint32 root,
                    const NetInterestGates& gates) const noexcept;
    void AdmitWanted(Connection& connection, const Judging& judging) const noexcept;
    void ReleaseUnwanted(uint32 number, Connection& connection, const NetInterestGates& gates,
                         const Judging& judging) const noexcept;
    void ReleaseGroup(uint32 number, Connection& connection, uint32 root,
                      const NetInterestGates& gates) const noexcept;

    NetInterestSettings settings_;
    NetInterestGrid grid_;
    uint32 count_ = 0;
    uint32 pageChunks_ = NumericLimits<uint32>::Max();
    Array<Object> objects_;
    // 0번은 쓰지 않는다. source가 0이면 빈 자리다.
    Array<Dependency> dependencies_;
    uint32 freeDependency_ = 0;
    // RequiresCell을 켠 살아 있는 객체의 bit와 그 수다.
    Array<uint64> cellObjects_;
    uint32 cellObjectCount_ = 0;
    Array<UniquePtr<Connection>> connections_;

    // 반경을 다시 구할 뿌리, bit를 맞출 뿌리, 꼭 판정할 것, 서두르는 것, 묶음을 잃은 것, 떠나기
    // 시작한 때를 적을 것, 새로 뿌리가 된 것이다. 객체의 flags에 표시가 있다.
    Array<uint32> stale_;
    Array<uint32> changed_;
    Array<uint32> must_;
    Array<uint32> hurry_;
    Array<uint32> ungrouped_;
    Array<uint32> inherited_;
    Array<uint32> newRoots_;
    uint16 visiting_ = 0; // 지금 도는 목록의 표시다
    // 이번에 모든 연결과 견줄 뿌리와, Spatial이 아닌 원본이다. 겹치지 않는다.
    Array<uint32> instant_;

    // worker 번호로 찾는다. 객체나 연결이 있으면 하나는 있다. 게임 스레드도 0번을 잠시 빌린다.
    Array<UniquePtr<Judging>> judging_;
    // StartJudge가 정한다.
    uint64 fullPeriod_ = 1;
    bool isInstantOverflow_ = false;

    uint64 pass_ = 0;
    uint64 nowMs_ = 0;
    uint32 unjudged_ = 0;  // 살아 있고 IsJudged가 아닌 것
    uint32 cellMoves_ = 0; // 마지막 Judge 뒤의 것
    NetInterestCounts counts_;
};

} // namespace rocks::net
