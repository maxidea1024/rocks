#pragma once

#include "ExchangeImportTestSupport.h"
#include "ExchangeRetargetGoldenPoses.h"

#include <AnimationRuntime/PoseSkeleton.h>
#include <AssetCommandlets/AssetCommandletSupport.h>
#include <Core/Commandlet/Commandlet.h>
#include <Core/Memory/SharedPtr.h>
#include <IkRig/IkRig.h>
#include <PoseRetarget/PoseRetarget.h>
#include <PoseRetarget/RetargetBinding.h>
#include <PoseRetarget/RetargetBuildOptions.h>
#include <PoseRetarget/RetargetSide.h>

namespace rocks::exchange_retarget_test {

// GoldenRetarget.rxbundle을 들인 프로젝트를 다시 열어 리타깃과 두 메시의 뼈대를 읽는다
// (Docs/Design/UnrealExchange 26.7절). 쿠킹하지 않은 에셋이라 값을 고쳐 볼 수 있다. 고친 값은
// 저장하지 않는다.
//
//   ExchangeRetargetGoldenProject project(allocator, scene, tool);
//   REQUIRE(project.Open());
//   auto binding = project.Bind({.usesDefaultProfiles = false});
class ExchangeRetargetGoldenProject {
public:
    ExchangeRetargetGoldenProject(Allocator& allocator, const exchange_test::Scene& scene,
                                  exchange_test::Tool& tool) noexcept;

    static constexpr StringView Bundle = "GoldenRetarget.rxbundle";

    // 묶음을 scene의 프로젝트에 들인다. 실패하면 출력을 보이고 거짓이다.
    static bool Import(exchange_test::Scene& scene, exchange_test::Tool& tool) noexcept;

    bool Open() noexcept;

    NamePool& Names() noexcept {
        return session_.types.Names();
    }

    ObjectRegistry& Registry() noexcept {
        return session_.service->Packages().Registry();
    }

    const PoseRetarget& Retarget() const noexcept {
        return *retarget_;
    }

    // 리타깃의 rig다.
    const IkRig& Rig(RetargetSide side) noexcept;

    const PoseSkeleton& Bones(RetargetSide side) const noexcept {
        return side == RetargetSide::Source ? source_ : target_;
    }

    // run의 step, 목표 step, 대상 rig의 솔버만 켠다. UE의 재생처럼 팔의 IK도 켜고, 이름이 정해진
    // run은 솔버의 설정도 바꾼다(RocksExportGoldenRetargetPoses.cpp와 같은 값이다). 바꾼 설정은
    // 되돌리지 않으므로 그 run들은 묶음의 끝에 있다. 고치지 못하면 거짓이다.
    bool Enable(const ExchangeRetargetGoldenPoses::Run& run) noexcept;

    void SetSourceScale(const RetargetSourceScale& scale) noexcept;

    // 실행 사본을 만들어 두 뼈대에 연결한다. 실패하면 비어 있다.
    SharedPtr<const RetargetBinding> Bind(const RetargetBuildOptions& options) noexcept;

private:
    ObjectHandle OpenAsset(StringView path) noexcept;
    bool EnableStep(ObjectHandle handle, const ExchangeRetargetGoldenPoses::Run& run) noexcept;
    bool EditSolver(StringView run, ObjectHandle handle) noexcept;
    bool BuildBones(StringView mesh, PoseSkeleton& out) noexcept;

    Allocator& allocator_;
    StringView root_;
    CommandletOutput output_;
    commandlet_host::EditSession session_;
    PoseRetarget* retarget_ = nullptr;
    ObjectHandle retargetHandle_;
    PoseSkeleton source_;
    PoseSkeleton target_;
};

} // namespace rocks::exchange_retarget_test
