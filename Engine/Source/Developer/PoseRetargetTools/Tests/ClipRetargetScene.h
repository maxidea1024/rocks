#pragma once

#include <PoseRetarget/Tests/RetargetTestScene.h>

#include <Animation/AnimationClip.h>
#include <Animation/ClipSource.h>
#include <Animation/Skeleton.h>
#include <AnimationRuntime/ClipBinding.h>
#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Transform.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Text/StringView.h>
#include <Core/Time/FrameRate.h>
#include <Mesh/SkeletalMesh/SkeletalMesh.h>
#include <PoseRetarget/RetargetTemplate.h>
#include <PoseRetargetTools/ClipRetarget.h>
#include <PoseRetargetTools/ClipRetargetRig.h>

namespace rocks::clip_retarget_test {

// from의 본을 메시와 뼈대에 넣는다. 둘의 기준 pose가 같다. 뒤의 본 meshOnly개는 메시에만 넣는다.
bool FillMesh(const retarget_test::TestSkeleton& from, uint32 meshOnly, SkeletalMesh& mesh,
              Skeleton& skeleton) noexcept;

// 시험용 뼈대 하나로 만든 메시와 뼈대 에셋이다.
struct TestMesh {
    explicit TestMesh(Allocator& allocator) noexcept : mesh(allocator), skeleton(allocator) {
    }

    bool Fill(const retarget_test::TestSkeleton& from, uint32 meshOnly = 0) noexcept {
        return FillMesh(from, meshOnly, mesh, skeleton);
    }

    ClipRetargetMesh Input() const noexcept {
        return {&mesh, &skeleton};
    }

    SkeletalMesh mesh;
    Skeleton skeleton;
};

// body의 두 뼈대로 메시를 만들고, body.source의 pose를 키마다 담은 클립을 옮긴다. 실패는 ready가
// 거짓이 된다.
//
//   RetargetScene body;                      // 뼈대, 사슬, step을 채운다
//   ClipRetargetScene scene(body);
//   scene.Build(body.retarget);
//   PoseBody(body.source, random, 0.5, 10.0);
//   scene.AddKey();                          // 키마다
//   RetargetedClip clip = scene.Retarget();
class ClipRetargetScene {
public:
    explicit ClipRetargetScene(retarget_test::RetargetScene& body,
                               FrameRate rate = FrameRate::TryCreate(30, 1).Value()) noexcept;

    // 두 뼈대로 메시와 뼈대 에셋을 채운다. 그 뒤에 고친 것을 Build가 쓴다.
    void FillMeshes() noexcept;
    // FillMeshes를 부르지 않았으면 부른다.
    void Build(SharedPtr<const RetargetTemplate> retarget) noexcept;

    // body.source의 지금 pose를 다음 키로 더한다.
    void AddKey() noexcept;

    // 두 키로 된 커브를 더한다.
    void AddCurve(StringView name, float first, float last) noexcept;

    // 더한 키로 재생 데이터와 연결을 만든다.
    bool Prepare() noexcept;

    ClipRetargetInput Input() const noexcept;

    // Prepare하고 옮긴다. 실패하면 트랙이 없고 ready가 거짓이다.
    RetargetedClip Retarget(bool keepsOnlyMovedBones = false) noexcept;

    // 키 key의 원본의 component pose다.
    Array<Transform3f> SourceComponent(uint32 key) noexcept;

    // 옮긴 클립의 키 key를 대상 메시의 모든 본의 local로 편다. 트랙이 없는 본은 reference이고,
    // 비우면 메시의 기준 pose다.
    Array<Transform3f> TargetLocal(const RetargetedClip& clip, uint32 key,
                                   Span<const Transform3f> reference = {}) noexcept;

    retarget_test::RetargetScene& body;
    TestMesh sourceMesh;
    TestMesh targetMesh;
    SharedPtr<const ClipRetargetRig> rig;
    // 키마다의 원본 local pose를 이은 것이다.
    Array<Transform3f> poses;
    ClipSource source;
    Array<ClipCurve> curves;
    ClipPlayback playback;
    ClipBinding binding;
    AdditiveType additiveType = AdditiveType::None;
    AdditiveBasePose additiveBasePose = AdditiveBasePose::None;
    bool ready = false;

private:
    bool isFilled_ = false;
};

// 이름이 name인 본의 트랙이다. 없으면 nullptr이다.
const ClipTrack* FindTrack(const ClipSource& source, Name name) noexcept;

} // namespace rocks::clip_retarget_test
