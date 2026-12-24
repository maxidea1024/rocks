#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>

// 스킨 메시 원본의 morph target을 읽는 함수다(Docs/Design/MeshEditor 17.10절). 스킨 메시 편집기가
// 쓴다. 원본은 morph 하나를 정점 속성 "Morph-<이름>"과 코너 속성 "MorphNormal-<이름>"으로 갖는다.
namespace rocks {

class NamePool;
class SkeletalMesh;

// morph target 하나의 이름과 그것이 든 원본 LOD다.
struct MorphTargetEntry {
    Name name{};
    // LOD 번호의 비트다(SkeletalMeshMaxLods개).
    uint32 lods = 0;

    bool HasLod(uint32 lod) const noexcept {
        return ((lods >> lod) & 1u) != 0;
    }

    bool operator==(const MorphTargetEntry&) const noexcept = default;
};

// 쿠킹이 읽는 원본(생성 LOD는 baked)마다의 morph target을 이름으로 묶어 out 끝에 더한다. LOD 0의
// 차례이고, LOD 0에 없는 것은 그 뒤에 LOD 차례로 온다. 대소문자만 다른 이름은 하나다. bulk는 읽지
// 않는다. 오류: 할당 실패, 이름을 읽지 못함.
//
// 사용 예:
//   Array<MorphTargetEntry> targets(allocator);
//   if (auto read = CollectMorphTargets(mesh, *registry.Names(), targets); !read) { return read; }
ROCKS_MESHTOOLS_API Result<void> CollectMorphTargets(const SkeletalMesh& mesh, NamePool& names,
                                                     Array<MorphTargetEntry>& out) noexcept;

} // namespace rocks
