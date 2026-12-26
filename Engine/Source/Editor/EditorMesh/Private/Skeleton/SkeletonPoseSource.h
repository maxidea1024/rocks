#pragma once

#include <Core/Result.h>

namespace rocks::editor {

class SkeletonPose;

// viewport 도구가 그리는 메시의 자세를 읽는 길이다(Docs/Design/MeshEditor 17.5절 2). 창은
// 미리보기를 읽는 PreviewSkeletonReader를, 시험은 만든 자세를 쓴다. 소유 스레드 전용이다.
class SkeletonPoseSource {
public:
    virtual ~SkeletonPoseSource() noexcept = default;

    // 지금 자세를 pose에 읽는다. 메시와 LOD가 앞에 읽은 것과 같으면 변환만 바꾼다. 그리는 메시가
    // 없으면 pose를 비우고 성공이다. 프레임마다 부른다. 오류: 이름 읽기·할당의 오류(pose는 빈다).
    virtual Result<void> Read(SkeletonPose& pose) const noexcept = 0;
};

} // namespace rocks::editor
