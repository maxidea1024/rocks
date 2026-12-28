#pragma once

#include "RetargetTestScene.h"

#include <AssetRuntime/Tests/AssetTestSupport.h>

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Text/StringBuilder.h>
#include <Core/Text/StringView.h>
#include <IkRig/IkRig.h>
#include <Object/ObjectAccessContext.h>
#include <Object/ObjectHandle.h>
#include <Object/ObjectRegistry.h>
#include <PoseRetarget/IkRetargetStepDefinition.h>
#include <PoseRetarget/PoseRetarget.h>
#include <PoseRetarget/PoseRetargetIssue.h>
#include <PoseRetarget/RetargetSide.h>
#include <PoseRetarget/RetargetTemplate.h>

namespace rocks::retarget_test {

// 크기가 다른 두 사람의 뼈대(body)와, 그 rig 에셋 둘과, step이 없는 리타깃 에셋 하나다. 대상
// rig에는 손과 발끝의 목표와 팔다리를 푸는 솔버가 있다. 실패는 ready가 거짓이 된다.
//
//   RetargetAssetScene scene;
//   auto* pelvis = scene.AddStep<PelvisRetargetStepDefinition>();
//   REQUIRE(scene.ready);
//   auto made = scene.Build();
class RetargetAssetScene {
public:
    static constexpr uint64 AssetNumber = 0x505200;
    static constexpr usize SubObjectNameBytes = 16;
    // 패키지의 차례다.
    static constexpr usize SourcePackage = 0;
    static constexpr usize TargetPackage = 1;
    static constexpr usize RetargetPackage = 2;
    static constexpr usize PackageCount = 3;

    explicit RetargetAssetScene(PackageKind kind = PackageKind::Editor) noexcept;

    Name Intern(StringView text) noexcept {
        return body.Intern(text);
    }

    PoseRetarget& Retarget() noexcept {
        return *asset_test::Pointer<PoseRetarget>(registry, assets[RetargetPackage]);
    }

    IkRig& Rig(RetargetSide side) noexcept {
        return *asset_test::Pointer<IkRig>(
            registry, assets[side == RetargetSide::Source ? SourcePackage : TargetPackage]);
    }

    // 정의를 만들어 step 목록 끝에 넣는다.
    template <class T>
    T* AddStep() noexcept {
        const ObjectHandle made = MakeObject<T>();
        AddStepHandle(made);
        return asset_test::Pointer<T>(registry, made);
    }

    // 정의를 만들어 step(IkRetargetStepDefinition)의 목표 step 목록 끝에 넣는다.
    template <class T>
    T* AddGoalStep(uint32 step) noexcept {
        const ObjectHandle made = MakeObject<T>();
        AddGoalStepHandle(step, made);
        return asset_test::Pointer<T>(registry, made);
    }

    // 빈 칸도 넣을 수 있다.
    void AddStepHandle(ObjectHandle handle) noexcept;
    void AddGoalStepHandle(uint32 step, ObjectHandle handle) noexcept;

    // owner의 참조 칸을 바꾼다. 빈 handle이면 비운다.
    template <class Owner, class T>
    void Link(ObjectHandle owner, ObjectRef<T>& field, ObjectHandle target) noexcept {
        ready = ready && asset_test::WithBorrow<Owner>(registry, owner, [&](Owner&) noexcept {
                    return registry.SetReference(access, owner, field, target).IsOk();
                });
    }

    void SetRig(RetargetSide side, ObjectHandle rig) noexcept;

    ObjectHandle StepHandle(uint32 step) noexcept {
        return Retarget().steps.View()[step];
    }

    // 이름과, 본 하나를 돌린 회전과, 골반의 이동이 있는 리타깃 pose를 더한다.
    void AddPose(RetargetSide side, StringView name, StringView bone, float pelvisHeight) noexcept;

    // ValidatePoseRetarget이 찾은 것이다.
    Array<PoseRetargetIssue> Issues() noexcept;

    // 실패하면 비어 있다.
    SharedPtr<const RetargetTemplate> Build() noexcept;

    // body의 두 뼈대에 연결한다. 실패하면 비어 있다.
    SharedPtr<const RetargetBinding> BindTo(const SharedPtr<const RetargetTemplate>& made) noexcept;

    RetargetScene body;
    asset_test::AssetEnv env;
    ObjectRegistry& registry;
    ObjectAccessContext access;
    RootRef<Object> packages[PackageCount];
    ObjectHandle assets[PackageCount];
    uint32 objectCount = 0;
    bool ready = false;

private:
    template <class T>
    ObjectHandle MakeObject() noexcept {
        StringBuilder<SubObjectNameBytes> name(env.allocator);
        name.AppendFormat("Step_{}", ++objectCount);
        return asset_test::Make<T>(registry, GeneratedType<T>::Id(), assets[RetargetPackage],
                                   name.View());
    }

    bool MakePackages(PackageKind kind) noexcept;
    void FillRig(RetargetSide side) noexcept;
    void AddLimbSolvers() noexcept;
};

} // namespace rocks::retarget_test
