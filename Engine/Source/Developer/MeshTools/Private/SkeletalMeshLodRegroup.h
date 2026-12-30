#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <Mesh/Common/MeshSectionInfoEntry.h>
#include <MeshTools/SkeletalMeshLodEditing.h>

// LOD 설정을 고칠 때 섹션 번호로 적은 값을 지킨다(Docs/Design/MeshEditor 19.2절). 차례: Read → 메시
// 고치기(원본이나 LOD가 옮겨지면 MoveSource·RemoveLods) → Write.
namespace rocks {

// 고치기 전 LOD마다의 섹션 값과 원본이다.
//
// 사용 예:
//   SkeletalMeshLodRegroup regroup(allocator);
//   (void)regroup.Read(mesh, groups);
//   mesh.sourceLods[1].reduction = edited;
//   return regroup.Write(mesh, false, lost);
//
// 수명: Read가 받은 묶음 이름은 Write가 끝날 때까지 살아 있어야 한다.
class SkeletalMeshLodRegroup {
public:
    explicit SkeletalMeshLodRegroup(Allocator& allocator) noexcept
        : lods_(allocator), stored_(allocator) {
    }

    Result<void> Read(const SkeletalMesh& mesh, Span<const SkeletalLodGroupNames> groups) noexcept;

    // LOD from의 원본이 LOD to로 옮겨졌다.
    void MoveSource(uint32 from, uint32 to) noexcept;

    // LOD lod부터 count개가 없어졌다. 뒤 LOD는 당겨진다.
    void RemoveLods(uint32 lod, usize count) noexcept;

    // 고친 메시의 섹션 정보·머티리얼 맵·우선 섹션·천 바인딩을 맞춘다. 이어받던 LOD는 계속
    // 이어받지만, 제 원본으로 돌아온 LOD와 keepAll일 때의 모든 LOD는 전의 값을 적고, 전에 빠졌던
    // 섹션이 다시 생기면 disabled로 둔다. 오류: 할당 실패.
    Result<void> Write(SkeletalMesh& mesh, bool keepAll,
                       Array<LostClothBinding>& lost) const noexcept;

    // 새로 더한 LOD lod에 앞 LOD의 섹션 번호로 적은 값(머티리얼 맵, 우선 섹션)을 준다. 두 LOD가
    // 쓰는 원본이 다르면 묶음 이름으로 짝짓는다. Write 뒤에 부른다. 오류: 할당 실패.
    Result<void> CopySectionValues(SkeletalMesh& mesh, uint32 lod) const noexcept;

private:
    // LOD에 든 원본 둘이다. 번호는 옮겨져도 같은 원본이면 같다.
    struct StoredSources {
        uint32 sourceId = 0;
        uint32 bakedId = 0;
        SkeletalLodGroupNames names;
    };

    struct LodState {
        explicit LodState(Allocator& allocator) noexcept : values(allocator), dropped(allocator) {
        }

        // 쿠킹에 들어가던 LOD인지다.
        bool cooked = false;
        // 자기 번호에서 섹션 값을 읽었는지와, 그때 자기 항목이 있었는지다.
        bool readsItself = false;
        bool ownsEntries = false;
        uint32 dataId = 0;
        Span<const StringView> names;
        // 섹션마다의 유효 값과, 앞 단계들에서 빠졌는지다.
        Array<MeshSectionInfo> values;
        Array<uint8> dropped;
    };

    // 이 LOD가 쓰는 원본의 번호와 이름이다.
    uint32 DataOf(uint32 dataLod, bool baked, Span<const StringView>& names) const noexcept;
    Result<void> WriteLod(SkeletalMesh& mesh, uint32 lod, bool keepAll,
                          Array<LostClothBinding>& lost) const noexcept;

    Array<LodState> lods_;
    Array<StoredSources> stored_;
};

} // namespace rocks
