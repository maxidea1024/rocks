#pragma once

#include "../Live/AnimationGraphLiveTaken.h"
#include "AnimationGraphPoseWatch.h"
#include "AnimationGraphWatchedPose.h"

#include <AnimationGraph/Trace/AnimationPoseCaptureKey.h>
#include <Base/Guid.h>
#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/HashMap.h>
#include <Core/Containers/Span.h>
#include <Core/Error.h>
#include <Core/Hash/ContentHash.h>
#include <Core/Memory/Allocator.h>
#include <Core/Optional.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>
#include <WorldIntegration/Components/SkeletalMeshGraphRole.h>

namespace rocks {

class NamePool;
class SkeletalMeshComponent;
struct AnimationCapturedPose;
struct AnimationGraphSourceMap;

} // namespace rocks

namespace rocks::editor {

class AnimationGraphMaps;

// 지켜보는 노드들의 자세를 도는 캐릭터에 부탁하고 옮겨 적는다(Docs/Design/AnimationGraph 28.3절).
// 캐릭터가 진행할 때마다 앞에서 부탁한 것을 옮겨 적고 다음 것을 부탁한다. UI 스레드 전용이다.
//
// 사용 예(실행 표시가 Take할 때마다):
//   const AnimationGraphLiveTaken taken = live.Take(mesh, role, place);
//   if (reader.Read(mesh, role, taken, live.Maps(), watches.Items())) { ... 다시 그리기를 부탁 ...
//   } const AnimationGraphWatchedPose* pose = reader.Find(node);
class AnimationGraphPoseReader final {
public:
    explicit AnimationGraphPoseReader(Allocator& allocator) noexcept
        : allocator_(allocator), poses_(allocator), keys_(allocator), names_(allocator) {
    }

    AnimationGraphPoseReader(const AnimationGraphPoseReader&) = delete;
    AnimationGraphPoseReader& operator=(const AnimationGraphPoseReader&) = delete;

    // 옮겨 적은 커브의 이름을 둘 pool이다. 문서의 것이고 이 객체보다 오래 산다.
    void SetNames(NamePool* names) noexcept {
        documentNames_ = names;
    }

    // 지켜보는 것이 바뀌었다. 새것은 기다리는 상태로 두고 없어진 것은 잊는다. 할당에 실패하면
    // Warning을 내고 그 노드의 자세가 없다.
    void Sync(Span<const AnimationGraphPoseWatch> watches) noexcept;

    // taken의 그래프에서 부탁해 둔 자세를 옮겨 적고 watches를 다시 부탁한다. 처음 부탁한 것이
    // 있으면 참이다. 멈춘 캐릭터는 한 번 더 그려야 그 자세가 생긴다. 하지 못한 까닭은 바뀔 때 한 번
    // 로그에 남긴다.
    bool Read(SkeletalMeshComponent& mesh, SkeletalMeshGraphRole role,
              const AnimationGraphLiveTaken& taken, const AnimationGraphMaps& maps,
              Span<const AnimationGraphPoseWatch> watches) noexcept;
    // 마지막 Read가 본 그래프에 watches를 바로 부탁한다. 켠 때 다음 진행이 자세를 내게 한다. 처음
    // 부탁한 것이 있으면 참이다.
    bool Ask(SkeletalMeshComponent& mesh, SkeletalMeshGraphRole role,
             const AnimationGraphMaps& maps, Span<const AnimationGraphPoseWatch> watches) noexcept;

    // 볼 대상을 바꿨다. 옮겨 적은 자세를 모두 버린다.
    void ChangeTarget(bool hasTarget) noexcept;

    // 지켜보지 않는 노드면 null이다. 다음 변경까지 유효하다.
    const AnimationGraphWatchedPose* Find(Guid node) const noexcept;

    // 어느 것의 state가 바뀔 때마다 커진다. 1부터다.
    uint64 StateRevision() const noexcept {
        return stateRevision_;
    }

    // 어느 자세나 커브의 값이 바뀌거나 사라질 때마다 커진다. 1부터다. 멈춘 캐릭터는 프레임마다 다시
    // 평가하지만 값이 같으면 그대로다.
    uint64 PoseRevision() const noexcept {
        return poseRevision_;
    }

private:
    AnimationGraphWatchedPose* FindPose(Guid node) noexcept;
    // 도는 프로그램에서 node의 열쇠다. 그 판에 없는 노드면 비었다.
    Optional<AnimationPoseCaptureKey> KeyOf(const AnimationGraphSourceMap& map,
                                            Guid node) const noexcept;
    bool Request(SkeletalMeshComponent& mesh, SkeletalMeshGraphRole role,
                 const AnimationGraphSourceMap& map,
                 Span<const AnimationGraphPoseWatch> watches) noexcept;
    Result<void> Copy(const SkeletalMeshComponent& mesh, const AnimationCapturedPose& captured,
                      NamePool& names, AnimationGraphWatchedPose& out) noexcept;
    // 옮겨 적으면 out이 그대로인지다.
    bool IsSame(const AnimationCapturedPose& captured, NamePool& names,
                const AnimationGraphWatchedPose& out) noexcept;
    Result<Name> NameInDocument(NamePool& names, Name name) noexcept;
    void SetState(AnimationGraphWatchedPose& pose, AnimationGraphPoseWatchState state) noexcept;
    void SetAllStates(AnimationGraphPoseWatchState state) noexcept;
    void Note(const Result<void>& result) noexcept;

    Allocator& allocator_;
    NamePool* documentNames_ = nullptr;
    Array<AnimationGraphWatchedPose> poses_;
    Array<AnimationPoseCaptureKey> keys_;
    // 캐릭터의 이름과 문서의 이름이다. 평가마다 같은 커브의 글을 다시 읽지 않으려고 둔다.
    HashMap<Name, Name> names_;
    const NamePool* namesFrom_ = nullptr;
    // 마지막 Read가 본 그래프다.
    Name path_{};
    ContentHash program_{};
    bool isRunning_ = false;
    bool hasTarget_ = true;
    uint64 stateRevision_ = 1;
    uint64 poseRevision_ = 1;
    ErrorCode error_ = ErrorCode::None;
};

} // namespace rocks::editor
