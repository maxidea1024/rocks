#pragma once

#include <Base/Compiler.h>
#include <Core/Result.h>

#if ROCKS_WITH_EDITOR_DATA

namespace rocks {

class NamePool;
class SkeletalMeshComponent;

} // namespace rocks

namespace rocks::editor {

class SkeletonPose;

// component의 지금 자세를 pose에 읽는다. 관절의 이름은 names의 것이다. 메시와 LOD가 앞에 읽은 것과
// 같으면 변환만 바꾼다. 로드한 메시가 있는 컴포넌트에만 부른다. 프레임마다 불러도 된다.
//
// 사용 예:
//   if (component.LoadedSkinnedMesh() != nullptr) {
//       ROCKS_RETURN_IF_ERROR(ReadSkeletonPose(component, names, pose));
//   }
//
// 오류: 자세를 아직 구하지 않음 NotReady, 이름 읽기·할당의 오류. 실패하면 pose의 값은 정해지지
// 않으므로 부르는 쪽이 비운다.
ROCKS_SKELETONVIEW_API Result<void> ReadSkeletonPose(const SkeletalMeshComponent& component,
                                                     NamePool& names, SkeletonPose& pose) noexcept;

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
