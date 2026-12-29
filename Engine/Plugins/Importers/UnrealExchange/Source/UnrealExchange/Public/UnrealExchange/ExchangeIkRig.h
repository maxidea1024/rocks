#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/OrderedMap.h>
#include <Core/Text/Name.h>
#include <Core/Text/String.h>
#include <IkRig/BodyMoverIkSettings.h>
#include <IkRig/FullBodyIkSettings.h>
#include <IkRig/IkRigChain.h>
#include <IkRig/IkRigGoal.h>
#include <IkRig/LimbIkSettings.h>
#include <IkRig/PoleIkSettings.h>
#include <IkRig/SetTransformIkSettings.h>
#include <IkRig/StretchLimbIkSettings.h>
#include <Object/ObjectRegistry.h>
#include <UnrealExchange/ExchangeMeshSource.h>
#include <UnrealExchange/ExchangeSettings.h>

// 교환 IK rig(UE UIKRigDefinition) → IkRig 변환이다(Docs/Design/UnrealExchange 25.5절). 임포터
// unreal_ik_rig가 문서를 검사한 뒤 값을 모두 읽고(Build), 성공하면 출력에 쓴다(Write).
//
//   ExchangeIkRigInput input{&asset, &options->references, &context.Registry(), context.Access()};
//   ExchangeIkRig rig(allocator);
//   ExchangeMeshFailure failure;
//   if (auto built = rig.Build(input, failure); !built) { ... }
//   return rig.Write(context.Registry(), context.Access(), output);
namespace rocks {

// 경고와 오류의 detail이다(25.6절 표의 행 번호). 모르는 settings 키는
// ExchangeUnknownSettingDetail을 쓴다.
enum class ExchangeIkRigRow : uint32 {
    PreviewMesh = 0,
    EditorValues = 1,
    Goals = 2,
    Solvers = 3,
    Chains = 4,
    // excludedBones, pelvisBone, rootBone과 모르는 data 키다.
    Bones = 5
};

struct ExchangeIkRigInput {
    // IKRigDefinition 교환 에셋(Ready)이다.
    const ExchangeAsset* asset = nullptr;
    // 참조로 걸 대상이다(미리 보기 메시). null이면 비운다.
    const OrderedMap<String, AssetId>* references = nullptr;
    // Name pool이 있어야 한다.
    ObjectRegistry* registry = nullptr;
    ObjectAccessContext access{};
};

enum class ExchangeIkSolverKind : uint8 {
    Limb,
    StretchLimb,
    Pole,
    BodyMover,
    SetTransform,
    FullBody
};

inline constexpr usize ExchangeIkSolverKindCount = 6;

// 솔버 하나다. kind에 맞는 설정만 뜻이 있다.
struct ExchangeIkSolver {
    explicit ExchangeIkSolver(Allocator& allocator) noexcept
        : stretchLimb(allocator), bodyMover(allocator), fullBody(allocator) {
    }

    ExchangeIkSolverKind kind = ExchangeIkSolverKind::Limb;
    bool isEnabled = true;
    LimbIkSettings limb;
    StretchLimbIkSettings stretchLimb;
    PoleIkSettings pole;
    BodyMoverIkSettings bodyMover;
    SetTransformIkSettings setTransform;
    FullBodyIkSettings fullBody;
};

// 스레드: Registry의 소유 스레드 전용이다. 복사하지 않는다.
class ROCKS_UNREALEXCHANGE_API ExchangeIkRig {
public:
    explicit ExchangeIkRig(Allocator& allocator) noexcept;
    ExchangeIkRig(const ExchangeIkRig&) = delete;
    ExchangeIkRig& operator=(const ExchangeIkRig&) = delete;

    // 덤프를 읽는다. 한 객체에 한 번만 부른다.
    //
    // 경고(detail은 ExchangeIkRigRow, 무엇인지는 로그에 남는다): 모르는 종류의 솔버를 뺌, 목표의
    // 본이 rig의 목표와 다름, 범위 밖이라 자른 값, 모르는 키 — UnsupportedSetting. references에
    // 없는 미리 보기 메시를 비움 — MissingUnrealDependency.
    //
    // 오류(failure의 코드 / 오류): 호출 계약(asset이나 registry가 없음, IK rig가 아님, 두 번 부름)
    // InvalidSource / InvalidArgument, 덤프의 형식 CorruptBundle / CorruptData. 할당 실패는 코드
    // 없이 OutOfMemory다.
    Result<void> Build(const ExchangeIkRigInput& input, ExchangeMeshFailure& failure) noexcept;

    // output(IkRig)의 모든 값을 바꾼다. 솔버는 같은 자리에 같은 종류의 객체가 있으면 그 객체에
    // 쓰고, 아니면 새로 만든다. 남은 옛 객체는 지운다. 읽은 값을 옮기므로 Build 뒤 한 번만 부른다.
    // 오류: output이 IkRig가 아니거나 쓸 수 없음, Registry 오류, OutOfMemory. 실패하면 일부만 쓴
    // 상태로 남을 수 있다.
    Result<void> Write(ObjectRegistry& registry, const ObjectAccessContext& access,
                       ObjectHandle output) noexcept;

    Span<const IkRigGoal> Goals() const noexcept {
        return goals_.View();
    }

    Span<const ExchangeIkSolver> Solvers() const noexcept {
        return solvers_.View();
    }

    Span<const Name> ExcludedBones() const noexcept {
        return excludedBones_.View();
    }

    Span<const IkRigChain> Chains() const noexcept {
        return chains_.View();
    }

    Name PelvisBone() const noexcept {
        return pelvisBone_;
    }

    Name RootBone() const noexcept {
        return rootBone_;
    }

    AssetId PreviewMesh() const noexcept {
        return previewMesh_;
    }

    // key는 input.asset의 문서를 가리킨다.
    Span<const ExchangeSettingWarning> Warnings() const noexcept {
        return warnings_.View();
    }

private:
    friend struct ExchangeIkRigBuilder;

    Allocator* allocator_;
    bool started_ = false;
    Array<IkRigGoal> goals_;
    Array<ExchangeIkSolver> solvers_;
    Array<Name> excludedBones_;
    Array<IkRigChain> chains_;
    Name pelvisBone_;
    Name rootBone_;
    AssetId previewMesh_;
    Array<ExchangeSettingWarning> warnings_;
};

} // namespace rocks
