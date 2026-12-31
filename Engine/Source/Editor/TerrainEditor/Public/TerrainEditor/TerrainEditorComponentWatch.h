#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Base/Guid.h>
#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Math/IntVector.h>
#include <Core/Result.h>
#include <Terrain/TerrainAllocator.h>

namespace rocks {

class TerrainHeightChanges;
class TerrainInfo;
class TerrainWorldSubsystem;
class World;

// 지형에서 없어진 component를 찾아 남은 이웃의 높이 병합을 예약한다(Docs/Design/Terrain 7.9.3절).
// component의 경계 법선은 이웃의 높이로 계산하므로 이웃이 없어지면 다시 계산해야 한다. 도구로 지운
// 것뿐 아니라 더하기의 undo, 지우기의 redo, Details에서 지운 것까지 칸 목록을 견줘 찾는다.
//
// 사용 예(병합 처리기):
//   watch.Rebase();                 // 달 때
//   if (watch.Check()) { ... }      // 레벨을 연 뒤와 처리 지점마다, 예약이 있는지 보기 전
//
// 견주는 기준은 지형마다 마지막에 본 칸 목록이다. 처음 보는 지형과 색인 번호(TerrainInfo::Serial)가
// 달라진 지형은 새 지형이라 기준만 적는다. 색인에서 사라진 지형의 기준은 버린다.
//
// 수명: world를 빌린다. 게임 스레드 전용이다.
class ROCKS_TERRAINEDITOR_API TerrainEditorComponentWatch final {
public:
    explicit TerrainEditorComponentWatch(World& world) noexcept : world_(world) {
    }

    TerrainEditorComponentWatch(const TerrainEditorComponentWatch&) = delete;
    TerrainEditorComponentWatch& operator=(const TerrainEditorComponentWatch&) = delete;

    // 지금 있는 모든 지형을 새 기준으로 적는다. 예약하지 않는다.
    void Rebase() noexcept;

    // 기준을 모두 버린다.
    void Clear() noexcept;

    // 기준과 견줘 없어진 칸마다 남은 이웃의 높이 병합을 예약하고 기준을 새로 적는다. 하나라도
    // 예약했으면 참이다. 칸이 늘거나 준 지형에는 spline layer 갱신도 요청한다(8.12.3절 — 결과에는
    // 넣지 않는다). 칸 목록이 그대로면(TerrainInfo::ComponentsRevision) 바로 돌아온다. 칸
    // 목록을 만들지 못하면 Warning과 함께 그 지형 전체의 높이 병합을 예약한다. 예약하지 못한 것은
    // Warning이다.
    //
    // changes가 있으면 기준 뒤에 생기거나 없어진 칸을 바뀐 바닥으로 더한다(6.7절). 처음 보는 지형은
    // 더하지 않는다. 편집이 칸을 바꿀 수 있는 때, 곧 Transaction이 열려 있을 때만 넘긴다.
    bool Check(TerrainHeightChanges* changes = nullptr) noexcept;

private:
    struct Entry {
        Guid terrainGuid;
        uint64 serial = 0;
        uint64 revision = 0;
        Array<IntVec2> keys{TerrainAllocator()};
    };

    // info의 칸 목록과 번호를 entry에 적는다.
    static Result<void> Record(const TerrainInfo& info, Entry& entry) noexcept;

    // info를 새 기준으로 더한다. 자리를 못 잡으면 Warning이다(다음 Check가 다시 한다).
    void AddBaseline(const TerrainInfo& info) noexcept;

    usize FindEntry(const Guid& terrainGuid) const noexcept;

    // 없어진 칸의 이웃을 예약한다.
    static bool RequestNeighbors(TerrainWorldSubsystem& subsystem, const TerrainInfo& info,
                                 const Entry& entry) noexcept;

    // 기준과 견줘 생기거나 없어진 칸을 changes에 더한다.
    static void NoteCells(const TerrainInfo& info, const Entry& entry,
                          TerrainHeightChanges& changes) noexcept;

    // 색인에 없는 지형의 기준을 버린다.
    void DropGone(const TerrainWorldSubsystem& subsystem) noexcept;

    World& world_;
    Array<Entry> entries_{TerrainAllocator()};
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
