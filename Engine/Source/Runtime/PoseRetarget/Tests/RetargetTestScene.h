#pragma once

#include "RetargetTestSkeleton.h"

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/RandomStream.h>
#include <Core/Math/Transform.h>
#include <Core/Math/Vector3.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Text/NamePool.h>
#include <Core/Text/StringView.h>
#include <PoseRetarget/PelvisRetargetSettings.h>
#include <PoseRetarget/RetargetBinding.h>
#include <PoseRetarget/RetargetChainSettings.h>
#include <PoseRetarget/RetargetInput.h>
#include <PoseRetarget/RetargetResult.h>
#include <PoseRetarget/RetargetRunner.h>
#include <PoseRetarget/RetargetSide.h>
#include <PoseRetarget/RetargetTemplate.h>

namespace rocks::retarget_test {

// 뼈대 짝 하나를 옮기는 장면이다. 뼈대와 사슬을 채우고 step을 넣은 뒤 연결하고 돌린다. 실패는
// ready가 거짓이 된다.
//
//   RetargetScene scene;
//   FillBody(scene.source, {});
//   FillBody(scene.target, {.size = 0.5f});
//   scene.AddBodyChains({}, {});
//   scene.AddPelvis();
//   scene.AddChains();
//   REQUIRE(scene.Bind());
//   scene.source.Turn(...);
//   scene.Run();
//   CHECK(scene.result[bone] ...);
class RetargetScene {
public:
    RetargetScene() noexcept;

    Name Intern(StringView text) noexcept;

    RetargetRig& Rig(RetargetSide side) noexcept {
        return side == RetargetSide::Source ? retarget->source : retarget->target;
    }

    void AddChain(RetargetSide side, StringView name, StringView start, StringView end) noexcept;
    void Map(StringView target, StringView source) noexcept;

    void AddStep(UniquePtr<RetargetStep> step,
                 int32 lodLimit = RetargetTemplate::Step::EveryLod) noexcept;
    void AddPelvis(const PelvisRetargetSettings& settings = {}) noexcept;
    void AddChains(Span<const RetargetChainSettings> settings = {}) noexcept;

    // 지금까지 짝지은 모든 사슬을 같은 설정으로 옮기는 step을 넣는다.
    void AddChainsWith(const RetargetChainSettings& settings) noexcept;

    // 채운 것을 넘겨 연결하고 runner를 준비한다. 한 번만 부른다.
    bool Bind() noexcept;

    // 연결의 까닭 가운데 kind이고 이름이 name인 것의 수다.
    uint32 CountIssues(RetargetBindIssue::Kind kind, StringView name) noexcept;

    // 원본의 pose를 옮겨 result에 담는다.
    RetargetResult Run() noexcept;
    RetargetResult Run(const RetargetInput& input) noexcept;

    SystemAllocator allocator;
    NamePool names;
    TestSkeleton source;
    TestSkeleton target;
    SharedPtr<RetargetTemplate> retarget;
    SharedPtr<const RetargetBinding> binding;
    RetargetRunner runner;
    // 대상의 local 변환과 component 변환이다.
    Array<Transform3f> local;
    Array<Transform3d> result;
    bool ready = false;
};

// 시험용 사람의 모양이다.
struct BodyShape {
    float size = 1.0f;
    uint32 spineBones = 3;
    // 척추와 머리 사이의 본의 수다. 사슬에 넣지 않는다.
    uint32 neckBones = 1;
    // 팔꿈치 자리에 길이가 0인 비틀림 본을 넣는다.
    bool hasTwist = false;
    // 본의 축을 무작위로 돌린다. 모양은 그대로다.
    RandomStream* axes = nullptr;
    // 뼈의 길이를 본마다 0.7–1.3배로 바꾼다.
    RandomStream* lengths = nullptr;
    // 팔을 이만큼 내린다(라디안). 0이면 T자다.
    double armDrop = 0.0;
    // 원점에서 골반까지의 거리다. size를 곱한다.
    Vec3d pelvis = Vec3d(0, 0, 100);
};

// root, pelvis, spine_N, neck_N, head, 좌우 clavicle·upperarm·lowerarm·hand·finger와
// thigh·calf·foot·toe를 만든다. 앞은 +X, 위는 +Z다.
void FillBody(TestSkeleton& skeleton, const BodyShape& shape) noexcept;

// 몸의 사슬(spine, head, arm_l, arm_r, leg_l, leg_r)과 골반을 양쪽에 적고 이름끼리 짝짓는다.
void AddBodyChains(RetargetScene& scene, const BodyShape& source, const BodyShape& target) noexcept;

// 사람의 모든 본을 angle(라디안)까지 무작위로 돌리고 골반을 distance(cm)까지 옮긴다.
void PoseBody(TestSkeleton& skeleton, RandomStream& random, double angle, double distance) noexcept;

// 두 pose의 모든 본이 가까운지 본다. positionScale은 left의 자리에 곱한다.
bool NearPose(Span<const Transform3d> left, Span<const Transform3d> right, double position,
              double angle, double positionScale = 1.0) noexcept;

} // namespace rocks::retarget_test
