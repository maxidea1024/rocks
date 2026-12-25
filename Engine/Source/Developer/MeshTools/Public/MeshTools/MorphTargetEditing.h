#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>
#include <Core/Text/StringView.h>

// 스킨 메시 원본의 morph target을 읽고 고치는 함수다(Docs/Design/MeshEditor 17.10절). 스킨 메시
// 편집기가 쓴다. 원본은 morph 하나를 정점 속성 "Morph-<이름>"과 코너 속성 "MorphNormal-<이름>"으로
// 갖는다.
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

// target이 어느 원본에든 있는지다. 쿠킹이 읽지 않는 원본(baked가 있는 생성 LOD의 원본)도 본다.
// 오류: 이름을 읽지 못함.
ROCKS_MESHTOOLS_API Result<bool> HasMorphTarget(const SkeletalMesh& mesh, NamePool& names,
                                                Name target) noexcept;

// name을 mesh의 morph target 이름으로 저장할 수 있는지 본다. 다른 morph가 쓰는지는 보지 않는다.
// 원본의 속성 이름은 앞에 "MorphNormal-"이 붙으므로 Name 필드의 상한보다 그만큼 짧아야 한다. 오류:
// 빈 이름·None, NFC가 아님, 너무 긺 InvalidArgument, 할당 실패.
ROCKS_MESHTOOLS_API Result<void> ValidateMorphTargetName(const SkeletalMesh& mesh,
                                                         StringView name) noexcept;

// target의 이름을 to로 바꾼다. 모든 원본과 baked의 정점·코너 속성 이름을 바꾸고 속성 차례(요소,
// 이름)를 다시 맞춘다. 파일 기록의 이름도 바꾼다. 속성 값(bulk)은 그대로다. 대소문자만 바꿔도 된다.
// 스켈레톤의 커브 이름은 고치지 않는다(UE와 같다). 오류: ValidateMorphTargetName의 오류, 다른
// morph가 to를 씀 AlreadyExists, target이 없음 NotFound(여기까지는 아무것도 고치지 않는다), 이름과
// 할당의 오류 (일부만 고쳤을 수 있다 — EditRecorded가 되돌린다).
ROCKS_MESHTOOLS_API Result<void> RenameMorphTarget(SkeletalMesh& mesh, NamePool& names, Name target,
                                                   StringView to) noexcept;

// targets의 속성을 모든 원본과 baked에서, 파일 기록을 모든 LOD에서 뺀다. 없는 이름은 건너뛴다.
// 오류: 이름을 읽지 못함(일부만 뺐을 수 있다).
ROCKS_MESHTOOLS_API Result<void> RemoveMorphTargets(SkeletalMesh& mesh, NamePool& names,
                                                    Span<const Name> targets) noexcept;

} // namespace rocks
