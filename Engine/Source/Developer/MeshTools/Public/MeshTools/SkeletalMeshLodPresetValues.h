#pragma once

#include <Core/Containers/Array.h>
#include <Core/Result.h>
#include <Mesh/SkeletalMesh/SkeletalMesh.h>

namespace rocks {

// LOD 설정 에셋이 바꿀 수 있는 메시 값의 사본이다(Docs/Design/MeshAnimationAssets 6.9.3절):
// sourceLods, sectionInfo, minLod와 천마다의 lodMap·referenceBoneIndex.
// ApplySkeletalMeshLodPresets가 도중에 실패하면 메시에 일부만 쓴 값이 남으므로, 되돌릴 값을 미리 떠
// 둔다. 쿠킹은 반대로 사본을 메시에 넣어 고치고 원래 값을 여기에 둔다.
//
// 사용 예:
//   SkeletalMeshLodPresetValues before(allocator);
//   if (auto copied = before.Copy(mesh); !copied) { return ...; }
//   auto applied = ApplySkeletalMeshLodPresets(mesh, settings, groups, lost);
//   if (!applied) { before.Swap(mesh); }   // 메시는 부르기 전의 값이다
//
// 스레드: 메시를 빌린 스레드에서 쓴다.
class ROCKS_MESHTOOLS_API SkeletalMeshLodPresetValues {
public:
    explicit SkeletalMeshLodPresetValues(Allocator& allocator) noexcept
        : allocator_(allocator), sourceLods_(allocator), sectionInfo_(allocator),
          minLod_(allocator), cloths_(allocator) {
    }

    SkeletalMeshLodPresetValues(const SkeletalMeshLodPresetValues&) = delete;
    SkeletalMeshLodPresetValues& operator=(const SkeletalMeshLodPresetValues&) = delete;

    // mesh의 값을 떠 둔다. 새로 만든 객체에서 한 번만 부른다. 오류: OutOfMemory(mesh는 그대로다. 이
    // 객체는 버린다).
    Result<void> Copy(const SkeletalMesh& mesh) noexcept;

    // mesh의 값과 맞바꾼다. 할당하지 않는다. mesh는 Copy한 메시이고 천의 수가 그때와 같아야 한다.
    void Swap(SkeletalMesh& mesh) noexcept;

private:
    // 섹션을 다시 묶으면 바뀌는 천 하나의 값이다.
    struct ClothValues {
        explicit ClothValues(Allocator& allocator) noexcept : lodMap(allocator) {
        }

        Array<int32> lodMap;
        int32 referenceBoneIndex = 0;
    };

    Allocator& allocator_;
    Array<SkeletalMeshSourceLod> sourceLods_;
    Array<MeshSectionInfoEntry> sectionInfo_;
    PerPlatformInt32 minLod_;
    Array<ClothValues> cloths_;
};

} // namespace rocks
