#pragma once

#include <AnimationRuntime/PoseChannels.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/RandomStream.h>
#include <Core/Math/Transform.h>
#include <Core/Result.h>
#include <Object/AssetId.h>
#include <WorldIntegration/Components/SkeletalMeshClipEventChannel.h>

#include "SkeletalMeshGraphPlayback.h"

namespace rocks {

// SkeletalMeshComponent의 후처리 그래프 상태다(Docs/Design/AnimationGraph 19.9절). 컴포넌트가 처음
// 쓸 때 만들고 컴포넌트와 함께 없앤다. 이벤트 처리기가 후처리를 끄거나 바꾸는 동안에도 남는다.
//
// 스레드: 게임 스레드에서만 쓴다.
struct SkeletalMeshPostProcess {
    explicit SkeletalMeshPostProcess(Allocator& allocator) noexcept;

    // pose와 함께 나르는 값을 고치기 전의 것으로 적는다. 오류: 할당 실패. 그때 적은 것은 쓸 수
    // 없다.
    Result<void> KeepInput(Span<const Transform3f> local, const PoseChannels& channels) noexcept;

    SkeletalMeshGraphPlayback playback;
    // 로드 자리를 쥔 그래프다. 쥐지 않았으면 null이다.
    AssetId held;
    // held를 정할 때 참조에 하위 객체 경로가 있어 로드하지 않았는지다.
    bool heldIsPart = false;
    // playback에 적은 값이 어느 그래프의 것인지다. 아직 모르면 null이다.
    AssetId valuesFor;
    // 마지막 갱신이 성공했는지다. 거짓이면 pose를 고치지 않는다.
    bool isUpdated = false;
    // 그래프마다 한 번만 알린다.
    bool slotReported = false;
    bool inertiaReported = false;

    // 컴포넌트에 보이는 pose가 고친 것인지와, 고치기 전의 것이다. 컴포넌트의 관성 블렌드가 여기에서
    // 잇는다.
    bool isShown = false;
    Array<Transform3f> inputLocal;
    PoseChannels inputChannels;

    SkeletalMeshClipEventChannel events;
    // 주 재생의 이벤트 확률이 후처리의 유무에 따라 바뀌지 않게 따로 둔다.
    RandomStream eventRandom;
};

} // namespace rocks
