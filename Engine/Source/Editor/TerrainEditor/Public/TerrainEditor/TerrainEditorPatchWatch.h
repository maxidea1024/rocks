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
#include <Object/AssetId.h>
#include <Object/ObjectHandle.h>
#include <Terrain/TerrainAllocator.h>
#include <Terrain/World/TerrainMergeKind.h>

namespace rocks {

class TerrainInfo;
class TerrainPatchSet;
class TerrainWorldSubsystem;
class World;

// 지형 패치가 바뀐 component의 병합을 예약한다(Docs/Design/Terrain 15.7절). component에 적힌 패치
// 행을 지금의 패치와 견주므로 옮기기, 값 바꾸기, 끄기, 지우기, undo, 지형 옮기기, 레벨 열기와
// 내리기를 같은 방법으로 찾는다. 다른 종류만 예약한다.
//
// 사용 예(병합 처리기):
//   if (watch.Check()) { ... }  // 처리 지점마다, 예약이 있는지 보기 전
//   (void)watch.Check(true);    // 저장 전 — 앞서 실패한 지형도 다시 견준다
//
// 패치의 번호(TerrainWorldSubsystem::PatchSerial), 텍스처의 번호(TerrainPatchImageSource::Serial),
// 로드된 레벨, 지형의 목록과 위치와 칠 layer가 앞의 것과 같으면 바로 돌아온다. edit layer 목록의
// 변화는 보지 않는다: 그 조작과 undo가 병합을 예약한다.
//
// 수명: world를 빌린다. 게임 스레드 전용이다.
class ROCKS_TERRAINEDITOR_API TerrainEditorPatchWatch final {
public:
    explicit TerrainEditorPatchWatch(World& world) noexcept : world_(world) {
    }

    TerrainEditorPatchWatch(const TerrainEditorPatchWatch&) = delete;
    TerrainEditorPatchWatch& operator=(const TerrainEditorPatchWatch&) = delete;

    // 기억한 것을 모두 버린다. 다음 Check가 모든 지형을 견준다.
    void Clear() noexcept;

    // 바뀐 것이 있으면 견주고 예약한다. 하나라도 예약했거나, 읽지 못하던 패치가 읽혀 남아 있던
    // 예약을 할 수 있게 됐으면 참이다. 예약한 component의 proxy는 재저장 목록에 넣는다. 주인이 없는
    // 지형은 병합할 수 없어 견주지 않는다.
    //
    // 달라진 component에 닿는 패치의 텍스처는 여기서 먼저 푼다. 풀지 못하면 그 패치는 앞의 결과를
    // 그대로 두고 예약하지 않는다: 병합하지 못할 예약으로 레벨을 더럽히지 않는다.
    //
    // 패치나 그 텍스처를 읽지 못하거나 예약이 실패하면 Warning이고, 그 지형은 다음에 무엇이 바뀔
    // 때나 retryFailed로 부를 때 다시 견준다.
    bool Check(bool retryFailed = false) noexcept;

private:
    // 지형 하나의 견주는 상태다.
    struct Member {
        bool operator==(const Member& other) const noexcept;

        Guid terrainGuid;
        uint64 serial = 0;
        uint64 revision = 0;
        uint64 layersRevision = 0;
        ObjectHandle owner{};
        bool hasFrame = false;
        Transform frame;
    };

    // 로드된 레벨 하나다. 다른 이름으로 저장하면 asset만 바뀐다.
    struct Level {
        bool operator==(const Level& other) const noexcept = default;

        ObjectHandle object{};
        AssetId asset;
    };

    // 패치 행이 지금의 패치와 다른 component 하나다.
    struct Changed {
        ObjectHandle component{};
        ObjectHandle proxy{};
        IntVec2 key;
        TerrainMergeKind kinds = TerrainMergeKind::None;
    };

    // 상태를 모르는 패치의 컴포넌트다.
    struct Unanswered {
        // 텍스처를 읽지 못했다.
        Array<ObjectHandle> unknown{TerrainAllocator()};
        // 위의 것과, 아직 읽는 중인 것이다.
        Array<ObjectHandle> waiting{TerrainAllocator()};
    };

    // 로드된 레벨을 차례로 준다. 없애는 중인 레벨은 뺀다.
    template <class Visit>
    void ForEachLoadedLevel(Visit&& visit) const noexcept;

    static Member ReadMember(TerrainWorldSubsystem& subsystem, const TerrainInfo& info) noexcept;

    static uint64 ImageSerial(const TerrainWorldSubsystem& subsystem) noexcept;

    // 마지막 Check 뒤로 바뀐 것이 없는지다.
    bool IsSettled(TerrainWorldSubsystem& subsystem) const noexcept;

    // 지금의 상태를 기억한다. 실패는 할당 오류다.
    Result<void> Remember(TerrainWorldSubsystem& subsystem) noexcept;

    // 상태를 모르는 패치의 컴포넌트를 unanswered에 더한다. reports면 처음 보는 패치를 알린다.
    // 실패는 할당 오류다.
    Result<void> NoteUnknown(const Guid& terrainGuid, const TerrainPatchSet& patches, bool reports,
                             Unanswered& unanswered) const noexcept;

    // 앞의 견주기에서 기다리던 패치가 now에는 없는지다.
    bool HasAnswered(const Unanswered& now) const noexcept;

    // 병합이 예약된 지형이 있는지다.
    static bool HasRequests(const TerrainWorldSubsystem& subsystem) noexcept;

    // 행이 patches와 다른 component를 out에 모은다(먼저 비운다).
    Result<void> CollectChanged(const TerrainInfo& info, const TerrainPatchSet& patches,
                                Array<Changed>& out) const noexcept;

    // changed에 닿는 패치의 텍스처를 푼다. 풀지 못한 것은 patches가 알린다. 실패는 할당 오류다.
    static Result<void> LoadChanged(TerrainPatchSet& patches, Span<const Changed> changed) noexcept;

    // 지형의 component를 모두 견준다. 예약했으면 requested를 참으로 한다(실패해도 앞의 예약은
    // 남는다).
    Result<void> CheckTerrain(TerrainWorldSubsystem& subsystem, const Guid& terrainGuid,
                              Unanswered& unanswered, bool& requested) noexcept;

    World& world_;
    Array<Member> members_{TerrainAllocator()};
    Array<Level> levels_{TerrainAllocator()};
    // 텍스처를 읽지 못한 패치의 컴포넌트다.
    Array<ObjectHandle> unknownPatches_{TerrainAllocator()};
    // 위의 것과, 읽는 중이던 패치의 컴포넌트다.
    Array<ObjectHandle> waitingPatches_{TerrainAllocator()};
    uint64 patchSerial_ = 0;
    uint64 imageSerial_ = 0;
    bool hasChecked_ = false;
    // 앞의 견주기에서 실패한 지형이 있다.
    bool hasFailed_ = false;
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
