#pragma once

#include <Base/NumericLimits.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/OrderedMap.h>
#include <Core/Text/Name.h>
#include <Core/Text/String.h>
#include <Object/ObjectRegistry.h>
#include <PoseRetarget/AdditivePoseSettings.h>
#include <PoseRetarget/AlignPoleStepSettings.h>
#include <PoseRetarget/BlendToSourceGoalStepSettings.h>
#include <PoseRetarget/ChainGoalStepSettings.h>
#include <PoseRetarget/ChainRetargetSettings.h>
#include <PoseRetarget/CopySourcePoseSettings.h>
#include <PoseRetarget/FilterBoneSettings.h>
#include <PoseRetarget/FloorGoalStepSettings.h>
#include <PoseRetarget/IkRetargetSettings.h>
#include <PoseRetarget/OffsetGoalStepSettings.h>
#include <PoseRetarget/PelvisRetargetSettings.h>
#include <PoseRetarget/PinBoneSettings.h>
#include <PoseRetarget/PoseRetargetPreview.h>
#include <PoseRetarget/RetargetChainMap.h>
#include <PoseRetarget/RetargetCurveOutput.h>
#include <PoseRetarget/RetargetGameValueInfo.h>
#include <PoseRetarget/RetargetPose.h>
#include <PoseRetarget/RetargetProfile.h>
#include <PoseRetarget/RetargetSourceScale.h>
#include <PoseRetarget/RootMotionStepSettings.h>
#include <PoseRetarget/ScaleGoalStepSettings.h>
#include <PoseRetarget/SpeedPlantGoalStepSettings.h>
#include <PoseRetarget/StretchChainStepSettings.h>
#include <PoseRetarget/StrideWarpGoalStepSettings.h>
#include <PoseRetarget/WeaponGoalStepSettings.h>
#include <UnrealExchange/ExchangeMeshSource.h>
#include <UnrealExchange/ExchangeSettings.h>

// 교환 리타기터(UE UIKRetargeter) → PoseRetarget 변환이다(Docs/Design/UnrealExchange 26.4절).
// 임포터 unreal_ik_retargeter가 문서를 검사한 뒤 값을 모두 읽고(Build), 성공하면 출력에
// 쓴다(Write).
//
//   ExchangePoseRetargetInput input{&asset, &options->references, &registry, access};
//   ExchangePoseRetarget retarget(allocator);
//   ExchangeMeshFailure failure;
//   if (auto built = retarget.Build(input, failure); !built) { ... }
//   Array<ExchangeRetargetRig> rigs(allocator);          // retarget.CollectRigs(rigs)의 rig를 연다
//   return retarget.Write(registry, access, output, rigs.View());
namespace rocks {

// 경고와 오류의 detail이다(26.6절 표의 행 번호). 모르는 settings 키는
// ExchangeUnknownSettingDetail을 쓴다.
enum class ExchangePoseRetargetRow : uint32 {
    Rigs = 0,
    PreviewMeshes = 1,
    EditorValues = 2,
    Poses = 3,
    Ops = 4,
    ChainMap = 5,
    Profiles = 6,
    OverrideSets = 7,
    Variables = 8,
    // sourcePose, targetPose, currentProfile과 모르는 data 키다.
    Choices = 9
};

struct ExchangePoseRetargetInput {
    // IKRetargeter 교환 에셋(Ready)이다.
    const ExchangeAsset* asset = nullptr;
    // 참조로 걸 대상이다(rig, 미리 보기 메시). null이면 비운다.
    const OrderedMap<String, AssetId>* references = nullptr;
    // Name pool과 PoseRetarget 모듈의 타입이 있어야 한다.
    ObjectRegistry* registry = nullptr;
    ObjectAccessContext access{};
};

enum class ExchangeRetargetStepKind : uint8 {
    // RetargetStepDefinition이다.
    Pelvis,
    Chain,
    Ik,
    StretchChain,
    AlignPole,
    PinBone,
    CopySourcePose,
    FilterBone,
    AdditivePose,
    RootMotion,
    // RetargetGoalStepDefinition이다.
    ChainGoal,
    BlendToSourceGoal,
    OffsetGoal,
    ScaleGoal,
    WeaponGoal,
    StrideWarpGoal,
    SpeedPlantGoal,
    FloorGoal
};

inline constexpr usize ExchangeRetargetStepKindCount = 18;

constexpr bool IsExchangeRetargetGoalStep(ExchangeRetargetStepKind kind) noexcept {
    return kind >= ExchangeRetargetStepKind::ChainGoal;
}

// step이나 목표 step 하나다. kind에 맞는 설정만 뜻이 있다.
struct ExchangeRetargetStep {
    static constexpr usize NoParent = NumericLimits<usize>::Max();

    explicit ExchangeRetargetStep(Allocator& allocator) noexcept
        : chain(allocator), ik(allocator), stretchChain(allocator), alignPole(allocator),
          pinBone(allocator), copySourcePose(allocator), filterBone(allocator),
          chainGoal(allocator), blendToSourceGoal(allocator), offsetGoal(allocator),
          scaleGoal(allocator), strideWarpGoal(allocator), speedPlantGoal(allocator),
          floorGoal(allocator) {
    }

    ExchangeRetargetStepKind kind = ExchangeRetargetStepKind::Pelvis;
    Name name;
    bool isEnabled = true;
    int32 lodLimit = -1;
    // 목표 step이면 그것을 가진 IK step의 번호다(Steps()에서).
    usize parent = NoParent;
    // IK step의 rig다. 대상 rig와 같으면 비어 있다.
    AssetId rig;

    PelvisRetargetSettings pelvis;
    ChainRetargetSettings chain;
    IkRetargetSettings ik;
    StretchChainStepSettings stretchChain;
    AlignPoleStepSettings alignPole;
    PinBoneSettings pinBone;
    CopySourcePoseSettings copySourcePose;
    FilterBoneSettings filterBone;
    AdditivePoseSettings additivePose;
    RootMotionStepSettings rootMotion;
    ChainGoalStepSettings chainGoal;
    BlendToSourceGoalStepSettings blendToSourceGoal;
    OffsetGoalStepSettings offsetGoal;
    ScaleGoalStepSettings scaleGoal;
    WeaponGoalStepSettings weaponGoal;
    StrideWarpGoalStepSettings strideWarpGoal;
    SpeedPlantGoalStepSettings speedPlantGoal;
    FloorGoalStepSettings floorGoal;
};

// 참조로 걸 rig와 연 객체다.
struct ExchangeRetargetRig {
    AssetId id;
    ObjectHandle object;
};

// 스레드: Registry의 소유 스레드 전용이다. 복사하지 않는다.
class ROCKS_UNREALEXCHANGE_API ExchangePoseRetarget {
public:
    explicit ExchangePoseRetarget(Allocator& allocator) noexcept;
    ExchangePoseRetarget(const ExchangePoseRetarget&) = delete;
    ExchangePoseRetarget& operator=(const ExchangePoseRetarget&) = delete;

    // 덤프를 읽는다. 한 객체에 한 번만 부른다.
    //
    // 경고(detail은 ExchangePoseRetargetRow, 무엇인지는 로그에 남는다): 모르는 종류의 op, IK op이
    // 없는 목표 op, op마다 다른 사슬의 짝, Rocks에 둘 곳이 없는 프로필의 값, 범위 밖이라 자른 값,
    // 모르는 키 — UnsupportedSetting. references에 없는 참조를 비움 — MissingUnrealDependency.
    //
    // 오류(failure의 코드 / 오류): 호출 계약(asset이나 registry가 없음, 리타기터가 아님, 두 번
    // 부름) InvalidSource / InvalidArgument, 덤프의 형식 CorruptBundle / CorruptData. 할당 실패는
    // 코드 없이 OutOfMemory다.
    Result<void> Build(const ExchangePoseRetargetInput& input,
                       ExchangeMeshFailure& failure) noexcept;

    // output(PoseRetarget)의 모든 값을 바꾼다. step은 같은 자리에 같은 종류의 객체가 있으면 그
    // 객체에 쓰고, 아니면 새로 만든다. 남은 옛 객체는 지운다. 읽은 값을 옮기므로 Build 뒤 한 번만
    // 부른다. rigs에 없는 rig의 참조는 비운다. 오류: output이 PoseRetarget이 아니거나 쓸 수 없음,
    // Registry 오류, OutOfMemory. 실패하면 일부만 쓴 상태로 남을 수 있다.
    Result<void> Write(ObjectRegistry& registry, const ObjectAccessContext& access,
                       ObjectHandle output, Span<const ExchangeRetargetRig> rigs) noexcept;

    // 참조로 걸 rig를 한 번씩 out 뒤에 더한다. object는 비어 있다. 오류: OutOfMemory.
    Result<void> CollectRigs(Array<ExchangeRetargetRig>& out) const noexcept;

    AssetId SourceRig() const noexcept {
        return sourceRig_;
    }

    AssetId TargetRig() const noexcept {
        return targetRig_;
    }

    AssetId SourcePreviewMesh() const noexcept {
        return sourcePreviewMesh_;
    }

    AssetId TargetPreviewMesh() const noexcept {
        return targetPreviewMesh_;
    }

    Span<const RetargetPose> SourcePoses() const noexcept {
        return sourcePoses_.View();
    }

    Span<const RetargetPose> TargetPoses() const noexcept {
        return targetPoses_.View();
    }

    Name SourcePose() const noexcept {
        return sourcePose_;
    }

    Name TargetPose() const noexcept {
        return targetPose_;
    }

    Span<const RetargetChainMap> ChainMap() const noexcept {
        return chainMap_.View();
    }

    // UE의 차례다. 목표 step은 자신을 가진 IK step보다 앞에 올 수 있고, parent로 IK step을
    // 가리킨다.
    Span<const ExchangeRetargetStep> Steps() const noexcept {
        return steps_.View();
    }

    // 편집기의 화면에서 두 메시를 놓고 보이는 방법이다.
    const PoseRetargetPreview& Preview() const noexcept {
        return preview_;
    }

    const RetargetSourceScale& SourceScale() const noexcept {
        return sourceScale_;
    }

    const RetargetCurveOutput& Curves() const noexcept {
        return curves_;
    }

    Span<const RetargetProfile> Profiles() const noexcept {
        return profiles_.View();
    }

    Span<const RetargetGameValueInfo> GameValues() const noexcept {
        return gameValues_.View();
    }

    // key는 input.asset의 문서를 가리킨다.
    Span<const ExchangeSettingWarning> Warnings() const noexcept {
        return warnings_.View();
    }

private:
    friend struct ExchangePoseRetargetBuilder;

    Allocator* allocator_;
    bool started_ = false;
    AssetId sourceRig_;
    AssetId targetRig_;
    AssetId sourcePreviewMesh_;
    AssetId targetPreviewMesh_;
    PoseRetargetPreview preview_;
    Array<RetargetPose> sourcePoses_;
    Array<RetargetPose> targetPoses_;
    Name sourcePose_;
    Name targetPose_;
    Array<RetargetChainMap> chainMap_;
    Array<ExchangeRetargetStep> steps_;
    RetargetSourceScale sourceScale_;
    RetargetCurveOutput curves_;
    Array<RetargetProfile> profiles_;
    Array<RetargetGameValueInfo> gameValues_;
    Array<ExchangeSettingWarning> warnings_;
};

} // namespace rocks
