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
struct TerrainComponentEditData;

// 같은 LOD 그룹의 지형이 드나들거나 움직였을 때 경계 법선이 낡은 component의 높이 병합을
// 예약한다(Docs/Design/Terrain 9.3.1절). component에 저장된 이웃 줄(neighborEdges)을 지금 이웃과
// 견주므로 옮기기, 그룹 바꾸기, 더하기, 지우기, undo, 레벨 열기를 같은 방법으로 찾는다. 이웃의
// 높이 편집은 병합 처리가 스스로 예약하므로 여기서 보지 않는다.
//
// 사용 예(병합 처리기):
//   if (watch.Check()) { ... }      // 처리 지점마다, 예약이 있는지 보기 전
//
// 그룹 지형의 목록(GUID, 색인 번호, 칸 번호, 그룹 키, 위치)이 앞의 것과 같으면 바로 돌아온다.
// 처음 부를 때는 모든 그룹 지형을 견준다.
//
// 수명: world를 빌린다. 게임 스레드 전용이다.
class ROCKS_TERRAINEDITOR_API TerrainEditorGroupWatch final {
public:
    explicit TerrainEditorGroupWatch(World& world) noexcept : world_(world) {
    }

    TerrainEditorGroupWatch(const TerrainEditorGroupWatch&) = delete;
    TerrainEditorGroupWatch& operator=(const TerrainEditorGroupWatch&) = delete;

    // 기억한 목록과 이웃 관계를 버린다. 다음 Check가 처음처럼 견준다.
    void Clear() noexcept;

    // 바뀐 관계를 찾아 예약한다. 하나라도 예약했으면 참이다. 예약한 component의 proxy는 재저장
    // 목록에 넣는다. 지워지거나 떠난 이웃의 줄은 비우고, 레벨이 내려간 이웃의 줄은 둔다. 같은
    // 그룹인데 맞댈 수 없는 지형 짝은 그렇게 된 때에 한 번 Warning으로 알린다. 할당이나 예약의
    // 실패도 Warning이다.
    bool Check() noexcept;

private:
    // 그룹 지형 하나의 마지막 상태다.
    struct Member {
        Guid terrainGuid;
        uint64 serial = 0;
        uint64 revision = 0;
        uint32 groupKey = 0;
        int32 componentSizeQuads = 0;
        Transform frame;

        bool operator==(const Member& other) const noexcept;
    };

    // 마지막에 본 이웃 하나다.
    struct Relation {
        ObjectHandle component;
        usize direction = 0;
        Guid neighborTerrain;
        ObjectHandle neighborComponent;
        ObjectHandle neighborLevel;
    };

    // 알린 어긋남이다.
    struct Mismatch {
        Guid first;
        Guid second;
        // Fits면 같은 칸을 둘 다 가진 것이다.
        TerrainGroupFit fit = TerrainGroupFit::Fits;

        bool operator==(const Mismatch& other) const noexcept = default;
    };

    // 지금의 그룹 지형 목록이다(GUID 순).
    Result<void> CollectMembers(TerrainWorldSubsystem& subsystem,
                                Array<Member>& out) const noexcept;

    static const Member* FindMember(Span<const Member> members, const Guid& terrainGuid) noexcept;

    // member 지형의 바깥 component를 모두 견준다. 찾은 이웃은 relations에 더한다.
    Result<bool> CheckTerrain(TerrainWorldSubsystem& subsystem, const Member& member,
                              Array<Relation>& relations) noexcept;

    // component 하나를 견준다. 낡았으면 참이고, 없어진 이웃의 줄은 비운다. dropMissing이면 지금
    // 이웃이 없는 줄을 까닭과 상관없이 비운다.
    Result<bool> CheckComponent(const TerrainInfo& info, const TerrainGroupNeighbors& group,
                                IntVec2 key, TerrainComponentEditData& data, bool dropMissing,
                                Array<Relation>& relations) const noexcept;

    // 앞서 본 이웃이 레벨과 함께 내려간 것이 아니라 없어지거나 떠났는지다. 앞서 본 적이 없으면
    // 거짓이다.
    bool IsNeighborRemoved(ObjectHandle component, usize direction) const noexcept;

    // 그룹을 떠난 지형에서 이웃 줄을 가진 component를 모두 예약한다(병합이 줄을 비운다).
    bool RequestLeft(TerrainWorldSubsystem& subsystem, const TerrainInfo& info) noexcept;

    // component의 Heightmap 병합과 그 proxy의 재저장을 예약한다.
    static bool Request(TerrainWorldSubsystem& subsystem, const Guid& terrainGuid,
                        ObjectHandle component, ObjectHandle proxy) noexcept;

    // 맞댈 수 없는 짝을 알린다.
    Result<void> ReportMismatches(const TerrainWorldSubsystem& subsystem,
                                  Span<const Member> members) noexcept;

    World& world_;
    Array<Member> members_{TerrainAllocator()};
    Array<Relation> relations_{TerrainAllocator()};
    Array<Mismatch> mismatches_{TerrainAllocator()};
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
