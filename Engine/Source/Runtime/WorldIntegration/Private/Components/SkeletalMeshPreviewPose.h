#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Transform.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>
#include <WorldIntegration/Components/PreviewBoneOffset.h>

namespace rocks {

class PoseSkeleton;

// SkeletalMeshComponent의 편집 미리 보기 값 목록이다(Docs/Design/EngineRuntime 38.16절). 본
// 이름으로 기억하므로 메시를 다시 읽어도 남는다. 에디터 데이터가 있는 빌드에서만 만든다.
struct SkeletalMeshPreviewPose {
    explicit SkeletalMeshPreviewPose(Allocator& allocator) noexcept;

    // 본의 값을 넣거나 바꾼다. 오류: 할당 실패. 실패하면 그대로다.
    Result<void> Set(const PreviewBoneOffset& value) noexcept;
    // 본의 값이다. 없으면 null이다. 목록을 바꾸면 무효다.
    const PreviewBoneOffset* Find(Name bone) const noexcept;
    // 본의 값을 뺀다. 있었으면 참이다.
    bool Remove(Name bone) noexcept;

    // local에 값을 곱하고 component 공간을 채운 뒤 local을 부르기 전 값으로 돌려놓는다. required는
    // 채울 본 목록이다. 메시에 없는 본은 건너뛴다. 할당하지 않는다.
    void Fill(const PoseSkeleton& bones, Span<const uint16> required, Span<Transform3f> local,
              Span<Transform3f> component) noexcept;

    Array<PreviewBoneOffset> offsets;
    // Fill이 돌려놓을 local 값이다(offsets와 길이가 같다).
    Array<Transform3f> kept;
    // 목록을 바꾼 뒤 아직 자세를 채우지 않았다. 다음 채우기는 지금 LOD에서 계산하지 않는 본까지
    // 채워, 뺀 값이 그 본에 남지 않게 한다.
    bool changed = false;
};

} // namespace rocks
