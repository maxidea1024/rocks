#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Base/Guid.h>
#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/IntVector.h>
#include <Core/Math/Transform.h>
#include <Core/Result.h>
#include <Object/ObjectHandle.h>
#include <Terrain/TerrainAllocator.h>
#include <TerrainTools/World/TerrainGroupFit.h>

namespace rocks {

class TerrainGroupNeighbors;
class TerrainInfo;
class TerrainWorldSubsystem;
class World;
struct TerrainNeighborEdges;

// 같은 LOD 그룹의 지형이 드나들거나 움직였을 때 경계 법선이 낡은 component의 높이 병합을
// 예약한다(Docs/Design/Terrain 9.3.1절). component에 저장된 이웃 줄(neighborEdges)을 지금 이웃과
// 견주므로 옮기기, 그룹 바꾸기, 더하기, 지우기, undo, 레벨 열기를 같은 방법으로 찾는다. 이웃의
// 높이 편집은 병합 처리가 스스로 예약하므로 여기서 보지 않는다.
//
// 사용 예(병합 처리기):
//   if (watch.Check()) { ... }          // 처리 지점마다, 예약이 있는지 보기 전
//   (void)watch.Check(true);            // 저장 전 — 앞서 실패한 지형도 다시 견준다
//   options.holdGroups = dragging && !watch.IsSettled();
//   if (options.holdGroups) { watch.RecheckAll(); }
//
// 지형의 목록(GUID, 색인 번호, 그룹 키, 주인, 그룹에 든 지형은 칸 번호와 위치도)이 앞의 것과
// 같으면 바로 돌아온다. 다르면 바뀐 지형과, 그 지형에 맞닿거나 그 줄을 저장한 지형만 견준다. 처음
// 부를 때는 모든 지형을 견준다. 그룹 키가 0인 지형도 목록에 든다. 이웃은 될 수 없지만, 줄의 소스
// 지형이 그룹을 떠난 채 열리거나 지워지는 것을 알아야 하기 때문이다.
//
// 수명: world를 빌린다. 게임 스레드 전용이다.
class ROCKS_TERRAINEDITOR_API TerrainEditorGroupWatch final {
public:
    explicit TerrainEditorGroupWatch(World& world) noexcept : world_(world) {
    }

    TerrainEditorGroupWatch(const TerrainEditorGroupWatch&) = delete;
    TerrainEditorGroupWatch& operator=(const TerrainEditorGroupWatch&) = delete;

    // 기억한 것을 모두 버린다. 다음 Check가 처음처럼 견준다.
    void Clear() noexcept;

    // 바뀐 관계를 찾아 예약한다. 하나라도 예약했으면 참이다. 예약한 component의 proxy는 재저장
    // 목록에 넣는다. 레벨이 내려간 이웃의 줄은 둔다. 지워진 이웃의 줄과, 옮긴 지형에 남은 로드되지
    // 않은 이웃의 줄은 예약한 뒤 비운다. 주인이 없는 지형은 병합할 수 없어 견주지 않는다.
    //
    // 같은 그룹인데 맞댈 수 없는 지형 짝은 그렇게 된 때에 한 번 Warning으로 알린다. 할당이나 예약의
    // 실패도 Warning이고, 그 지형은 다음에 관계가 바뀔 때나 retryFailed로 부를 때 다시 견준다.
    // 목록을 만들지 못하면 한 번만 알리고 다음 Check마다 다시 만든다.
    bool Check(bool retryFailed = false) noexcept;

    // 지형의 목록이 마지막 Check의 것과 같은지다. 그룹에 든 지형을 끄는 동안에는 거짓이다.
    bool IsSettled() const noexcept;

    // 다음 Check가 모든 지형을 견준다. 이웃을 보지 않고 병합한 뒤에
    // 부른다(TerrainWorldMergeOptions::holdGroups).
    void RecheckAll() noexcept {
        recheckAll_ = true;
    }

private:
    // 지형 하나다. 앞쪽은 견주는 상태이고 뒤쪽은 감시자가 기억하는 것이다.
    struct Member {
        // 견주는 상태가 같은지다. 칸 범위와 레벨은 칸 번호와 색인 번호가 대신한다.
        bool SameState(const Member& other) const noexcept;

        Guid terrainGuid;
        uint64 serial = 0;
        uint32 groupKey = 0;
        bool hasOwner = false;
        // 아래 셋은 그룹에 든 지형만 채운다.
        uint64 revision = 0;
        int32 componentSizeQuads = 0;
        // 거짓이면 위치를 읽을 수 없어 이웃이 될 수 없다. 그룹 키가 0이면 늘 거짓이다.
        bool hasFrame = false;
        Transform frame;

        // 칸 키의 최소·최대(양 끝 포함)다.
        bool hasBounds = false;
        IntVec2 minimum;
        IntVec2 maximum;
        ObjectHandle level;

        // 저장된 줄이 맞는 위치다. 허용 차이 안에서 움직이면 그대로 둔다.
        bool hasAnchor = false;
        Transform anchor;
        // 이 지형의 줄을 준 지형들이다.
        Array<Guid> rowSources{TerrainAllocator()};
        // 옮겼거나 그룹을 바꿔, 지금 이웃이 없는 줄을 모두 비워야 한다.
        bool dropMissing = false;
        // 앞의 견주기가 실패했다.
        bool failed = false;
        // 이번 Check에서 바뀌었거나 빠졌다.
        bool changed = false;
    };

    // 알린 어긋남이다.
    struct Mismatch {
        Guid first;
        Guid second;
        // Fits면 같은 칸을 둘 다 가진 것이다.
        TerrainGroupFit fit = TerrainGroupFit::Fits;

        bool operator==(const Mismatch& other) const noexcept = default;
    };

    // 지형의 견주는 상태를 읽는다.
    static Member ReadMember(TerrainWorldSubsystem& subsystem, const TerrainInfo& info) noexcept;

    static Member* FindMember(Span<Member> members, const Guid& terrainGuid) noexcept;

    // 두 지형이 같은 그룹이고 맞댈 수 있으며 칸이 맞닿거나 겹치는지다.
    static bool Touches(const Member& member, const Member& other) noexcept;

    // 지금의 지형 목록이다(GUID 순).
    Result<void> CollectMembers(TerrainWorldSubsystem& subsystem,
                                Array<Member>& out) const noexcept;

    // members에 앞 목록(members_)의 기억을 옮기고, 두 목록에서 바뀌거나 빠진 것을 표시한다.
    void FollowMembers(Span<Member> members) noexcept;

    // 앞 목록에서 빠진 지형 가운데 지운 것을 removed_에 적는다. 레벨이 내려간 지형은 지운 것이
    // 아니다. 부르기 전에 removed_의 자리를 members_의 수만큼 더 잡아 둔다.
    void NoteRemoved(const TerrainWorldSubsystem& subsystem) noexcept;

    // member를 견줘야 하는지다(이번에 바뀌었거나, 앞에 실패했거나, 바뀐 지형과 관계가 있다).
    bool IsAffected(const Member& member, Span<const Member> members) const noexcept;

    // 지형의 바깥 component를 모두 견준다. 예약했으면 requested를 참으로 한다(실패해도 앞의 예약은
    // 남는다).
    Result<void> CheckTerrain(TerrainWorldSubsystem& subsystem, const Guid& terrainGuid,
                              bool dropMissing, Array<Guid>& rowSources, bool& requested) noexcept;

    // component 하나를 견준다. 낡았으면 참이다. 감시자가 비울 줄은 dropped에 방향의 bit로 적고,
    // 남을 줄의 소스 지형은 rowSources에 더한다.
    Result<bool> CheckComponent(const TerrainInfo& info, const TerrainGroupNeighbors& group,
                                IntVec2 key, const TerrainNeighborEdges& edges, bool dropMissing,
                                uint8& dropped, Array<Guid>& rowSources) const noexcept;

    // 맞댈 수 없는 짝을 알린다. 앞의 것이 실패하지 않았으면 바뀐 지형이 든 짝만 다시 견준다.
    Result<void> ReportMismatches(const TerrainWorldSubsystem& subsystem,
                                  Span<const Member> members) noexcept;

    World& world_;
    Array<Member> members_{TerrainAllocator()};
    Array<Mismatch> mismatches_{TerrainAllocator()};
    // 레벨이 World에 남은 채 지워진 지형이다. 다시 등록되면 뺀다.
    Array<Guid> removed_{TerrainAllocator()};
    bool recheckAll_ = false;
    // 앞의 ReportMismatches가 실패해 mismatches_가 낡았다.
    bool mismatchesStale_ = false;
    // 목록을 만들지 못한 것을 알렸다.
    bool collectFailed_ = false;
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
