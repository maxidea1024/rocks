#pragma once

#include "ClipFields.h"

#include <Animation/ClipSource.h>
#include <AnimationRuntime/ClipBinding.h>
#include <Base/Types.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <PoseRetargetTools/RetargetedClip.h>

namespace rocks {
class EditorPackageSet;
struct ClipRetargetItem;
struct RetargetCurveOutput;
} // namespace rocks

namespace rocks::clip_retarget {

struct OpenedRetarget;

// 읽어 둔 클립 하나와 그 결과다. 작업 스레드는 made와 error만 쓴다.
struct LoadedClip {
    // objects는 fields의 할당기다(ObjectRegistry::ObjectAllocator).
    LoadedClip(Allocator& allocator, Allocator& objects) noexcept
        : playback(allocator), binding(allocator), fields(objects), made(allocator) {
    }

    // 계획의 몇 번째 줄인지다.
    usize item = 0;
    ClipPlayback playback;
    ClipBinding binding;
    ClipFields fields;
    // 옮기지 않은 변환 커브 가운데 켜져 있던 것의 수다.
    uint32 droppedTransformCurves = 0;

    RetargetedClip made;
    ErrorCode error = ErrorCode::None;
};

// item의 원본을 열어 out에 읽는다. bones는 원본 메시의 것이다. 계획한 뒤에 원본이 바뀌었으면
// item.issue에 적고 성공한다. 오류(item.diagnostic): 여는 오류, 트랙을 읽는 오류, OutOfMemory.
Result<void> LoadClip(EditorPackageSet& set, const OpenedRetarget& assets,
                      const PoseSkeleton& bones, const RetargetCurveOutput& curves,
                      ClipRetargetItem& item, LoadedClip& out) noexcept;

// 클립이 쓰는 기준 클립의 id다. 쓰지 않으면 null이다. 쓰는데 비어 있으면 isMissing이 참이 된다.
// clip을 빌린 채 부르지 않는다. 오류: 빌리는 오류.
Result<AssetId> ReadBaseClip(EditorPackageSet& set, ObjectHandle clip, bool& isMissing) noexcept;

} // namespace rocks::clip_retarget
