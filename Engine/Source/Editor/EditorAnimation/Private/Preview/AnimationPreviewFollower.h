#pragma once

#include <EditorViewport/EditorPreviewMesh.h>

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Transform.h>
#include <Core/Memory/Allocator.h>
#include <Core/Optional.h>
#include <Core/Result.h>
#include <Object/AssetId.h>

namespace rocks {

class SkeletalMeshComponent;
class World;

} // namespace rocks

namespace rocks::editor {

// 다른 캐릭터의 모습을 미리 보기 World에서 보이는 캐릭터다(Docs/Design/AnimationGraph 26.6절):
// 메시, LOD, 자세, morph. 스스로 재생하지 않고, Place를 부르지 않으면 원점에 있다. 다른 World의
// 캐릭터를 따라 할 때와 재생한 자세를 고쳐 보일 때(Docs/Design/IkRig 6.8절) 쓴다. 두 World를 함께
// 열 수 없으므로 모습을 복사해 두었다가 보인다. UI 스레드 전용이다.
//
// 사용 예:
//   (void)follower.Start(scene.GetWorld());
//   ... 프레임마다: (void)follower.Take(hero);            // hero의 World 안에서
//                   (void)follower.Show(Optional<int32>());   // 미리 보기의 프레임에서
//   follower.Stop();
class AnimationPreviewFollower final {
public:
    explicit AnimationPreviewFollower(Allocator& allocator) noexcept
        : mesh_(allocator), pose_(allocator), morphs_(allocator) {
    }

    AnimationPreviewFollower(const AnimationPreviewFollower&) = delete;
    AnimationPreviewFollower& operator=(const AnimationPreviewFollower&) = delete;

    // world에 캐릭터를 둔다. 모습을 받을 때까지 보이지 않는다. world는 Forget까지 산다. 다시 부르면
    // 앞의 캐릭터를 쓴다. 오류: 액터 만들기의 오류.
    Result<void> Start(World& world) noexcept;
    // 캐릭터를 감추고 받은 모습과 메시를 놓는다.
    void Stop() noexcept;
    // World를 부수기 전에 부른다. 캐릭터는 World와 함께 사라진다.
    void Forget() noexcept;

    // from의 지금 모습을 복사한다. 메시를 로드하지 않은 캐릭터면 보일 것이 없다. 오류: 할당 실패.
    // 그때는 앞의 모습이 남는다.
    Result<void> Take(const SkeletalMeshComponent& from) noexcept;
    // 위와 같고, 자세만 pose다. pose는 component 공간의 모든 본이고 모두 맞는 값이라 from보다
    // 자세한 LOD도 그린다. from의 메시가 로드되어 있어야 한다.
    Result<void> Take(const SkeletalMeshComponent& from, Span<const Transform3f> pose) noexcept;

    // 캐릭터를 place의 자리와 방향에 둔다. 배율은 쓰지 않는다. isContinuous가 거짓이면 앞의
    // 자리에서 이어진 것이 아니라서 잔상을 남기지 않는다. 오류: Start 전 NotReady, 캐릭터를 옮기는
    // 오류.
    Result<void> Place(const Transform& place, bool isContinuous) noexcept;

    // 받은 모습을 보인다. 미리 보기의 프레임마다 부른다. lod가 비면 따라 하는 캐릭터가 그리는
    // LOD다. 그보다 자세한 LOD를 주어도 그 LOD다. 자세에 나머지 본이 없다. 모든 본을 받았으면 lod가
    // 비었을 때 화면 크기로 고르고, 주면 그대로 쓴다. 메시를 로드할 때까지 보이지 않는다. 로드한
    // 메시의 본이나 morph의 수가 다르면(다른 판) 앞의 자세가 남는다. 오류: Start 전 NotReady,
    // 메시를 바꾸거나 자세를 보내는 오류.
    Result<void> Show(const Optional<int32>& lod) noexcept;

    // 보이는 캐릭터다. Start 전에는 비어 있다.
    const EditorPreviewMesh& Mesh() const noexcept {
        return mesh_;
    }

private:
    Result<void> ShowPose(SkeletalMeshComponent& mesh, const Optional<int32>& lod) noexcept;

    World* world_ = nullptr;
    EditorPreviewMesh mesh_;
    // 받은 모습이다. taken_이 비었으면 보일 것이 없다.
    AssetId taken_{};
    int32 lod_ = 0;
    bool hasAllBones_ = false;
    Array<Transform3f> pose_;
    Array<float> morphs_;
    // mesh_에 넣은 메시다.
    AssetId shown_{};
};

} // namespace rocks::editor
