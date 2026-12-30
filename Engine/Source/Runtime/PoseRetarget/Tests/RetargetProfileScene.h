#pragma once

#include "RetargetAllSteps.h"

#include <Base/InitializerList.h>
#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Transform.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Text/StringView.h>
#include <PoseRetarget/RetargetBinding.h>
#include <PoseRetarget/RetargetBuildOptions.h>
#include <PoseRetarget/RetargetCurve.h>
#include <PoseRetarget/RetargetGameValue.h>
#include <PoseRetarget/RetargetGameValueKind.h>
#include <PoseRetarget/RetargetProfile.h>
#include <PoseRetarget/RetargetTemplate.h>

namespace rocks::retarget_test {

// 프로필을 적는 에셋이다. profile은 만든 차례의 번호다.
//
//   RetargetProfileScene scene;
//   const uint32 armed = scene.AddProfile("Armed");
//   scene.Override(armed, "IK", "arm_l", "positionAlpha", "0.5");
//   auto made = scene.BuildWith({"Armed"});
class RetargetProfileScene : public RetargetAssetScene {
public:
    static constexpr usize MaxActiveProfiles = 8;

    explicit RetargetProfileScene(PackageKind kind = PackageKind::Editor) noexcept
        : RetargetAssetScene(kind) {
    }

    ObjectHandle Asset() const noexcept {
        return assets[RetargetPackage];
    }

    RetargetProfile& Profile(uint32 profile) noexcept {
        return Retarget().profiles[profile];
    }

    uint32 AddProfile(StringView name, StringView parent = {}) noexcept;

    // chain을 비우면 field는 step에서 시작한다.
    void Override(uint32 profile, StringView step, StringView chain, StringView field,
                  StringView value) noexcept;

    // names의 프로필만 켠다. 실패하면 비어 있다.
    SharedPtr<const RetargetTemplate> BuildWith(std::initializer_list<StringView> names,
                                                bool warnsIssues = true) noexcept;

    // steps의 모든 step에 종류를 딴 이름을 붙인다. 예: Pelvis, IK, Floor.
    void NameSteps(const AllRetargetSteps& steps) noexcept;

    // field를 커브나 게임 값에 잇는다. value를 비우면 이은 것만 적는다.
    void Drive(uint32 profile, StringView step, StringView chain, StringView field,
               StringView curve, StringView gameValue, StringView value = {}) noexcept;

    // 에셋의 게임 값의 목록에 더한다.
    Name AddGameValue(StringView name, RetargetGameValueKind kind) noexcept;

    // 여러 프레임을 돌려 모든 프레임의 결과를 이어 담는다. 같은 made면 결과가 같다.
    // curves(넷까지)와 gameValues는 모든 프레임에 준다. 실패하면 비어 있다.
    Array<Transform3f> Play(const SharedPtr<const RetargetTemplate>& made,
                            Span<const RetargetCurve> curves = {},
                            Span<const RetargetGameValue> gameValues = {}) noexcept;

    // 한 프레임에 쓸 연결과 값이다.
    struct Frame {
        SharedPtr<const RetargetBinding> binding;
        Span<const RetargetCurve> curves = {};
        Span<const RetargetGameValue> gameValues = {};
        uint32 lod = 0;
    };

    // Play와 같은 pose로 listed의 프레임을 차례로 돌린다. 연결은 SwitchProfiles로 바꾼다.
    Array<Transform3f> PlayFrames(Span<const Frame> listed) noexcept;
};

// 모든 본의 값이 bit까지 같은지다. 비어 있으면 거짓이다.
bool SamePoses(const Array<Transform3f>& left, const Array<Transform3f>& right) noexcept;

} // namespace rocks::retarget_test
