#pragma once

#include <AssetRuntime/Package.h>
#include <Base/Compiler.h>
#include <Core/Containers/Array.h>
#include <Core/Text/Name.h>
#include <IkRig/IkRigChain.h>
#include <IkRig/IkRigGoal.h>
#include <IkRig/IkRigPreviewSettings.h>
#include <IkRig/IkSolverDefinition.h>
#include <Meta/Annotations.h>
#include <Object/ObjectRefArray.h>
#include <Object/SoftObjectRef.h>

namespace rocks {

// 손발 같은 목표와, 그 목표에 맞게 pose를 고칠 솔버를 적은 에셋이다(Docs/Design/IkRig 5.1절 —
// UE UIKRigDefinition). 본은 이름으로만 적어 본 이름이 같은 여러 메시가 함께 쓴다. 실행에는
// BuildIkRigTemplate으로 만든 사본을 쓴다.
//
// 스레드: 에셋 객체 Registry의 소유 스레드 전용이다.
ROCKS_CLASS(DisplayName = "IK Rig")
class ROCKS_IKRIG_API IkRig final : public Asset {
    ROCKS_GENERATED_BODY()

public:
    explicit IkRig(Allocator& allocator) noexcept
        : goals(allocator), solvers(allocator), excludedBones(allocator), chains(allocator)
#if ROCKS_WITH_EDITOR_DATA
          ,
          previewMesh(allocator)
#endif
    {
    }

    ROCKS_PROPERTY(Edit, Category = "IK Rig") Array<IkRigGoal> goals;
    // 적은 차례대로 돈다. 뒤의 솔버는 앞의 결과를 받아 고친다.
    ROCKS_PROPERTY(Edit, Category = "IK Rig") ObjectRefArray<IkSolverDefinition> solvers;
    // 전신 솔버가 풀지 않고 부모를 따라가게 할 본이다. 예: 비틀림 본, 옷 본. 메시에 없는 이름은
    // 쓰지 않는다.
    ROCKS_PROPERTY(Edit, Category = "IK Rig") Array<Name> excludedBones;
    // 포즈 리타깃이 골반과 루트로 볼 본이다. 비워도 된다.
    ROCKS_PROPERTY(Edit, Category = "Retarget") Name pelvisBone;
    ROCKS_PROPERTY(Edit, Category = "Retarget") Name rootBone;
    // 팔다리와 척추처럼 다른 뼈대의 것과 짝지을 본의 묶음이다. 솔버는 쓰지 않는다.
    ROCKS_PROPERTY(Edit, Category = "Retarget") Array<IkRigChain> chains;

#if ROCKS_WITH_EDITOR_DATA
    // 편집기가 rig를 보일 SkeletalMesh다. 비워도 된다. IkRig는 Mesh 모듈을 모르므로 타입을 좁히지
    // 않는다.
    ROCKS_PROPERTY(EditorOnly) SoftObjectRef<Object> previewMesh;
    ROCKS_PROPERTY(EditorOnly, Edit, Category = "Preview") IkRigPreviewSettings previewSettings;
#endif
};

} // namespace rocks
