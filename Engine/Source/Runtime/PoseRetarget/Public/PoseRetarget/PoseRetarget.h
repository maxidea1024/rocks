#pragma once

#include <Base/Compiler.h>
#include <AssetRuntime/Package.h>
#include <Core/Containers/Array.h>
#include <Core/Text/Name.h>
#include <IkRig/IkRig.h>
#include <Meta/Annotations.h>
#include <Object/ObjectRefArray.h>
#include <Object/ObjectRefs.h>
#if ROCKS_WITH_EDITOR_DATA
#include <PoseRetarget/PoseRetargetPreview.h>
#endif
#include <PoseRetarget/RetargetChainMap.h>
#include <PoseRetarget/RetargetCurveOutput.h>
#include <PoseRetarget/RetargetGameValueInfo.h>
#include <PoseRetarget/RetargetPose.h>
#include <PoseRetarget/RetargetProfile.h>
#include <PoseRetarget/RetargetSourceScale.h>
#include <PoseRetarget/RetargetStepDefinition.h>

namespace rocks {

// 한 뼈대의 애니메이션을 다른 뼈대로 옮기는 방법을 적은 에셋이다(Docs/Design/PoseRetarget 5.1절 —
// UE UIKRetargeter). 본은 이름으로만 적어 본 이름이 같은 여러 메시가 함께 쓴다. 실행에는
// BuildRetargetTemplate으로 만든 사본을 쓴다.
//
// 스레드: 에셋 객체 Registry의 소유 스레드 전용이다.
ROCKS_CLASS(ScriptType, DisplayName = "Pose Retarget")
class ROCKS_POSERETARGET_API PoseRetarget final : public Asset {
    ROCKS_GENERATED_BODY()

public:
    explicit PoseRetarget(Allocator& allocator) noexcept
        : sourcePoses(allocator), targetPoses(allocator), chainMap(allocator), steps(allocator),
          curves(allocator), profiles(allocator), gameValues(allocator)
#if ROCKS_WITH_EDITOR_DATA
          ,
          sourcePreviewMesh(allocator), targetPreviewMesh(allocator)
#endif
    {
    }

    // 움직임을 읽는 뼈대와 받는 뼈대다. 사슬, 골반, 루트를 여기서 읽는다.
    ROCKS_PROPERTY(Edit, Category = "Rigs") ObjectRef<IkRig> sourceRig;
    ROCKS_PROPERTY(Edit, Category = "Rigs") ObjectRef<IkRig> targetRig;

    // 두 뼈대를 같은 자세로 보이게 하는 pose다. 쓸 것의 이름은 아래에 적는다. 비우면 메시의 기준
    // pose다.
    ROCKS_PROPERTY(Edit, Category = "Retarget Poses") Array<RetargetPose> sourcePoses;
    ROCKS_PROPERTY(Edit, Category = "Retarget Poses") Array<RetargetPose> targetPoses;
    ROCKS_PROPERTY(Edit, Category = "Retarget Poses") Name sourcePose;
    ROCKS_PROPERTY(Edit, Category = "Retarget Poses") Name targetPose;

    // 대상 사슬마다 움직임을 받을 원본 사슬이다.
    ROCKS_PROPERTY(Edit, Category = "Chains") Array<RetargetChainMap> chainMap;
    // 적은 차례대로 돈다. 뒤의 step은 앞의 결과를 받아 고친다.
    ROCKS_PROPERTY(Edit, Category = "Steps") ObjectRefArray<RetargetStepDefinition> steps;

    ROCKS_PROPERTY(Edit, Category = "Source") RetargetSourceScale sourceScale;
    ROCKS_PROPERTY(Edit, Category = "Source") RetargetCurveOutput curves;

    // 상황에 따라 켜서 위의 pose와 step의 값을 바꾸는 묶음이다.
    ROCKS_PROPERTY(Edit, Category = "Profiles") Array<RetargetProfile> profiles;
    // 프로필이 칸을 이을 수 있는 게임 값이다. 게임이 매 프레임 RetargetInput으로 준다.
    ROCKS_PROPERTY(Edit, Category = "Profiles") Array<RetargetGameValueInfo> gameValues;

#if ROCKS_WITH_EDITOR_DATA
    // 편집기가 두 뼈대를 보일 SkeletalMesh다. 비우면 그쪽 rig의 메시를 쓴다. PoseRetarget은 Mesh
    // 모듈을 모르므로 타입을 좁히지 않는다.
    ROCKS_PROPERTY(EditorOnly) SoftObjectRef<Object> sourcePreviewMesh;
    ROCKS_PROPERTY(EditorOnly) SoftObjectRef<Object> targetPreviewMesh;
    // 편집기가 두 캐릭터를 놓고 보이는 방법이다.
    ROCKS_PROPERTY(EditorOnly, Edit, Category = "Preview") PoseRetargetPreview preview;
#endif
};

} // namespace rocks
