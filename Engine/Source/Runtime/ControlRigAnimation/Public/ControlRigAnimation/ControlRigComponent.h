#pragma once

#include <Base/Types.h>
#include <ControlRig/ControlRig.h>
#include <ControlRig/RigControlType.h>
#include <ControlRig/RigControlValue.h>
#include <ControlRig/RigElementKey.h>
#include <ControlRig/RigElementKind.h>
#include <ControlRig/RigExecuteResult.h>
#include <ControlRig/RigPoseKind.h>
#include <ControlRig/RigValueView.h>
#include <ControlRigAnimation/ControlRigLink.h>
#include <ControlRigAnimation/ControlRigLinkDirection.h>
#include <ControlRigAnimation/ControlRigLinkState.h>
#include <ControlRigAnimation/ControlRigMeshLink.h>
#include <ControlRigAnimation/ControlRigScriptLink.h>
#include <ControlRigAnimation/ControlRigScriptMeshLink.h>
#include <ControlRigAnimation/ControlRigSetOptions.h>
#include <ControlRigAnimation/ControlRigSpace.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Color.h>
#include <Core/Math/Rotator.h>
#include <Core/Math/Transform.h>
#include <Core/Math/Vector2.h>
#include <Core/Math/Vector3.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Optional.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>
#include <Meta/Annotations.h>
#include <Object/AssetId.h>
#include <Object/Event.h>
#include <Object/ObjectRefs.h>
#include <Object/SoftObjectRef.h>
#include <World/Physics/TeleportMode.h>
#include <World/SceneComponent.h>

namespace rocks {

class CollisionQuery;
class ControlRigDebugRecorder;
class ControlRigDebugSubsystem;
class ControlRigInstance;
class StringBuilderBase;
struct ComponentAssetReady;
struct ControlRigData;
struct RigExecuteInput;

namespace detail {
struct ControlRigComponentState;
struct ControlRigComponentTestAccess;
class ControlRigGameValues;
enum class ControlRigRunPhase : uint8;
} // namespace detail

// 애니메이션 그래프 없이 rig 하나를 돌려 다른 컴포넌트를 움직인다(Docs/Design/ControlRig 12장, UE
// UControlRigComponent). rig의 원점은 이 컴포넌트의 자리다. 자기 애니메이션 위에 rig를 얹는
// 캐릭터에는 애니메이션 그래프의 Control Rig 노드를 쓴다.
//
// 사용 예(크레인: 짐을 놓은 자리가 갈고리 컨트롤을 정하고, 풀린 팔 본이 팔 메시를 움직인다):
//   (void)crane.SetRig(craneRig);
//   ControlRigLink load;
//   load.componentName = names.loadPoint;
//   load.elementKind = RigElementKind::Control;
//   load.element = names.hook;
//   load.direction = ControlRigLinkDirection::Input;
//   (void)crane.AddLink(load);
//   ControlRigLink arm;                         // 기본은 출력이다
//   arm.componentName = names.armMesh;
//   arm.element = names.arm;
//   (void)crane.AddLink(arm);
//
// - 게임을 돌리는 World에서만 돈다. 편집기에서 돌면 저장되는 자리를 덮어쓴다.
// - 이 컴포넌트를 rig가 움직이는 것에 붙이지 않는다. 둘을 나란히 붙인다.
// - 끄거나 rig를 비우면 출력은 마지막 자리에 남는다. 자세를 주던 스켈레탈 메시는 자기 재생으로
//   돌아간다.
// - 이벤트의 처리기나, 출력이 옮겨지며 난 알림에서 이 컴포넌트를 부를 때 되는 일은 12.3절의 표를
//   따른다. 되지 않는 일은 Busy나 NotReady다.
//
// 스레드: World의 게임 스레드 전용이다.
ROCKS_CLASS(DisplayName = "Control Rig", Category = "Animation")
class ROCKS_CONTROLRIGANIMATION_API ControlRigComponent : public SceneComponent {
    ROCKS_GENERATED_BODY()

public:
    explicit ControlRigComponent(Allocator& allocator) noexcept;
    ~ControlRigComponent() noexcept override;

    // --- rig ---

    // 이미 올라와 있는 에셋이면 바로 쓰고, 아니면 읽는 동안 쓰던 것이 돈다. 읽지 못하면 경고하고
    // 멈춘다. 비우면 바로 멈춘다. 오류: Busy, 할당 실패(앞의 에셋이 남는다).
    Result<void> SetRig(const SoftObjectRef<ControlRig>& rig) noexcept;

    const SoftObjectRef<ControlRig>& GetRig() const noexcept {
        return rig_;
    }

    ROCKS_FUNCTION(Pure, ScriptCallable) bool IsRigLoadPending() const noexcept;

    // 연결한 rig다. 연결하기 전이면 nullptr이다. 다음에 rig를 바꾸거나 등록을 풀기 전까지
    // 유효하다.
    const ControlRigInstance* Instance() const noexcept;

    // --- 잇기 ---

    Span<const ControlRigLink> Links() const noexcept {
        return links_.View();
    }

    // 끝에 더하고 그 번호를 돌려준다. 오류: Busy, OutOfMemory.
    Result<uint32> AddLink(const ControlRigLink& link) noexcept;
    // 뒤의 번호가 하나씩 당겨진다. 오류: Busy, 없는 번호면 InvalidArgument.
    ROCKS_FUNCTION(ScriptCallable) Result<void> RemoveLink(uint32 index) noexcept;
    // 가중만 바꾼다. 매 프레임 불러도 된다. 오류: Busy, 없는 번호거나 유한하지 않으면
    // InvalidArgument.
    ROCKS_FUNCTION(ScriptCallable)
    Result<void> SetLinkWeight(uint32 index, float weight) noexcept;
    // 모두 바꾼다. 요소와 대상이 같은 줄은 이어진다: 가중이나 offset만 바꿔도 된다. 오류: Busy,
    // OutOfMemory(앞의 것이 남는다).
    Result<void> SetLinks(Span<const ControlRigLink> links) noexcept;
    // 마지막으로 찾았을 때의 상태다. 재생하는 동안 더한 것은 바로 찾고, 그 밖에는 돌 때마다
    // 찾는다. 없는 번호거나 rig를 연결하기 전이면 NotReady다.
    ROCKS_FUNCTION(ScriptCallable, Pure)
    ControlRigLinkState LinkState(uint32 index) const noexcept;

    // 스켈레탈 메시의 본과 커브를 이름으로 한꺼번에 잇는다. 출력이면 메시는 재생하던 것 대신
    // rig의 자세를 쓰고, 잇기를 지우거나 rig가 멈추면 처음부터 다시 재생한다. 메시에 붙일 때는
    // 본이나 소켓이 아니라 메시 자신에 붙인다. 오류는 위의 같은 함수와 같다.
    //
    // 사용 예:
    //   ControlRigMeshLink body;
    //   body.componentName = names.body;
    //   (void)rig.AddMeshLink(body);
    Span<const ControlRigMeshLink> MeshLinks() const noexcept {
        return meshLinks_.View();
    }

    Result<uint32> AddMeshLink(const ControlRigMeshLink& link) noexcept;
    ROCKS_FUNCTION(ScriptCallable) Result<void> RemoveMeshLink(uint32 index) noexcept;
    Result<void> SetMeshLinks(Span<const ControlRigMeshLink> links) noexcept;
    ROCKS_FUNCTION(ScriptCallable, Pure)
    ControlRigLinkState MeshLinkState(uint32 index) const noexcept;

    // --- 값 ---

    // 다음 실행부터 쓴다. type은 value를 만든 종류다. Float는 ScaleFloat 컨트롤에도 쓴다. 이름마다
    // 마지막 값을 기억해, 에셋이 바뀌거나 기준 메시가 늦게 와서 rig를 다시 연결해도 다시 넣는다.
    // SetRig로 다른 rig를 고르면 잊는다. rig를 읽거나 만들기를 기다리는 동안에는 기억만 하므로
    // 없는 컨트롤이어도 성공하고, 만든 뒤에 경고하고 버린다.
    //
    // 오류: 고른 rig가 없거나 읽지 못했으면 NotReady, NotFound, TypeMismatch,
    // InvalidArgument(유한하지 않음), OutOfMemory. 메모리가 모자라면 이번 연결에만 쓰일 수 있다.
    //
    // 사용 예:
    //   (void)rig.SetControlValue(names.hook, RigControlType::Position,
    //                             RigControlValue::FromVec3(target));
    Result<void> SetControlValue(Name control, RigControlType type,
                                 const RigControlValue& value) noexcept;
    // 값을 기억하는 것과 오류는 SetControlValue와 같고, 밖에 내놓지 않았거나 다른 변수에서
    // 값을 받는 변수면 Unsupported다. 조립 rig의 모듈의 변수는 `모듈/변수`다. 예: arm_l/reach.
    // 만들기가 읽는 변수를 바꿨으면 RequestConstruction을 부른다.
    //
    // 사용 예:
    //   const double reach = 250.0;
    //   (void)rig.SetVariable(names.reach, RigValueView(RigValueType::Float, &reach));
    Result<void> SetVariable(Name variable, const RigValueView& value) noexcept;

    // 요소의 자리다. 오류: 한 번도 만들지 않았으면 NotReady, NotFound, 자리가 없는 요소(커브,
    // 채널)면 TypeMismatch.
    Result<Transform> ElementTransform(const RigElementKey& element, ControlRigSpace space,
                                       RigPoseKind pose = RigPoseKind::Current) const noexcept;
    // 본의 지금 자리는 resetsToInitial이 켜져 있으면 다음 프레임에 처음 자세로 돌아가므로
    // beforeSolve나 solveFinished에서 바꾼다. 컨트롤은 자기 제한을 지킨다. 오류: 위와 같고,
    // 유한하지 않거나 회전의 길이가 0이면 InvalidArgument, 만들기를 기다리는 동안 컨트롤의 지금
    // 자리가 아닌 것을 쓰면 NotReady다. 만들기가 그것을 지운다.
    Result<void> SetElementTransform(const RigElementKey& element, const Transform& transform,
                                     ControlRigSpace space,
                                     const ControlRigSetOptions& options = {}) noexcept;

    // --- 실행 ---

    // 한 프레임을 지금 돌린다. updatesOnTick을 껐을 때 부른다. 정적 메시와 인스턴스는 바로
    // 움직인다. 오류: Busy, seconds가 음수거나 유한하지 않으면 InvalidArgument, 돌 수
    // 없으면(12.3절) NotReady.
    // Sparks에서는 UpdateRig다. Update는 스크립트의 생명주기 함수다.
    ROCKS_FUNCTION(ScriptCallable, ScriptName = "UpdateRig")
    Result<void> Update(double seconds) noexcept;
    // Named 이벤트 하나를 돌린다. 입력을 넣지 않고 출력도 쓰지 않는다. beforeSolve에서 부르면
    // 결과가 Forward로 이어진다. 오류: Update와 같고, 없는 이벤트면 NotFound.
    // 조립 rig면 그 이벤트를 가진 모듈이 모두 돌고, `모듈/이벤트`면 그 모듈만 돈다.
    Result<RigExecuteResult> Execute(Name event, double seconds) noexcept;
    // 다음 프레임에 다시 만든다. 변수와, 바꾼 컨트롤의 값은 남는다.
    ROCKS_FUNCTION(ScriptCallable) void RequestConstruction() noexcept;
    // 스프링과 난수의 차례까지 노드의 상태를 처음부터 하게 한다.
    ROCKS_FUNCTION(ScriptCallable) void ResetSimulation() noexcept;

    // --- Sparks ---

    // 이름을 글로 받는 것 말고는 위의 함수와 같다. 이름은 대소문자를 가리지 않는다. 읽는 함수는
    // 만들기를 기다리는 동안이거나, 없거나 종류가 다르면 값이 없다. Transform 컨트롤의 회전은
    // 한 바퀴를 넘지 않는다.
    ROCKS_FUNCTION(ScriptCallable, ScriptName = "SetControlBool")
    Result<void> ScriptSetControlBool(StringView name, bool value) noexcept;
    ROCKS_FUNCTION(ScriptCallable, ScriptName = "SetControlInt")
    Result<void> ScriptSetControlInt(StringView name, int32 value) noexcept;
    ROCKS_FUNCTION(ScriptCallable, ScriptName = "SetControlFloat")
    Result<void> ScriptSetControlFloat(StringView name, double value) noexcept;
    ROCKS_FUNCTION(ScriptCallable, ScriptName = "SetControlVec2")
    Result<void> ScriptSetControlVec2(StringView name, Vec2d value) noexcept;
    ROCKS_FUNCTION(ScriptCallable, ScriptName = "SetControlPosition")
    Result<void> ScriptSetControlPosition(StringView name, Vec3d value) noexcept;
    ROCKS_FUNCTION(ScriptCallable, ScriptName = "SetControlScale")
    Result<void> ScriptSetControlScale(StringView name, Vec3d value) noexcept;
    ROCKS_FUNCTION(ScriptCallable, ScriptName = "SetControlRotator")
    Result<void> ScriptSetControlRotator(StringView name, Rotator<double> value) noexcept;
    ROCKS_FUNCTION(ScriptCallable, ScriptName = "SetControlTransform")
    Result<void> ScriptSetControlTransform(StringView name, const Transform& value) noexcept;
    ROCKS_FUNCTION(ScriptCallable, Pure, ScriptName = "ControlBool")
    Optional<bool> ScriptControlBool(StringView name) const noexcept;
    ROCKS_FUNCTION(ScriptCallable, Pure, ScriptName = "ControlInt")
    Optional<int32> ScriptControlInt(StringView name) const noexcept;
    ROCKS_FUNCTION(ScriptCallable, Pure, ScriptName = "ControlFloat")
    Optional<double> ScriptControlFloat(StringView name) const noexcept;
    ROCKS_FUNCTION(ScriptCallable, Pure, ScriptName = "ControlVec2")
    Optional<Vec2d> ScriptControlVec2(StringView name) const noexcept;
    ROCKS_FUNCTION(ScriptCallable, Pure, ScriptName = "ControlPosition")
    Optional<Vec3d> ScriptControlPosition(StringView name) const noexcept;
    ROCKS_FUNCTION(ScriptCallable, Pure, ScriptName = "ControlScale")
    Optional<Vec3d> ScriptControlScale(StringView name) const noexcept;
    ROCKS_FUNCTION(ScriptCallable, Pure, ScriptName = "ControlRotator")
    Optional<Rotator<double>> ScriptControlRotator(StringView name) const noexcept;
    ROCKS_FUNCTION(ScriptCallable, Pure, ScriptName = "ControlTransform")
    Optional<Transform> ScriptControlTransform(StringView name) const noexcept;
    ROCKS_FUNCTION(ScriptCallable, ScriptName = "SetVariableBool")
    Result<void> ScriptSetVariableBool(StringView name, bool value) noexcept;
    ROCKS_FUNCTION(ScriptCallable, ScriptName = "SetVariableInt")
    Result<void> ScriptSetVariableInt(StringView name, int32 value) noexcept;
    ROCKS_FUNCTION(ScriptCallable, ScriptName = "SetVariableFloat")
    Result<void> ScriptSetVariableFloat(StringView name, double value) noexcept;
    ROCKS_FUNCTION(ScriptCallable, ScriptName = "SetVariableName")
    Result<void> ScriptSetVariableName(StringView name, StringView value) noexcept;
    ROCKS_FUNCTION(ScriptCallable, ScriptName = "SetVariableVec2")
    Result<void> ScriptSetVariableVec2(StringView name, Vec2d value) noexcept;
    ROCKS_FUNCTION(ScriptCallable, ScriptName = "SetVariableVec3")
    Result<void> ScriptSetVariableVec3(StringView name, Vec3d value) noexcept;
    ROCKS_FUNCTION(ScriptCallable, ScriptName = "SetVariableRotator")
    Result<void> ScriptSetVariableRotator(StringView name, Rotator<double> value) noexcept;
    ROCKS_FUNCTION(ScriptCallable, ScriptName = "SetVariableTransform")
    Result<void> ScriptSetVariableTransform(StringView name, const Transform& value) noexcept;
    ROCKS_FUNCTION(ScriptCallable, ScriptName = "SetVariableColor")
    Result<void> ScriptSetVariableColor(StringView name, const LinearColor& value) noexcept;
    ROCKS_FUNCTION(ScriptCallable, Pure, ScriptName = "VariableBool")
    Optional<bool> ScriptVariableBool(StringView name) const noexcept;
    ROCKS_FUNCTION(ScriptCallable, Pure, ScriptName = "VariableInt")
    Optional<int32> ScriptVariableInt(StringView name) const noexcept;
    ROCKS_FUNCTION(ScriptCallable, Pure, ScriptName = "VariableFloat")
    Optional<double> ScriptVariableFloat(StringView name) const noexcept;
    ROCKS_FUNCTION(ScriptCallable, Pure, ScriptName = "VariableName")
    Optional<String> ScriptVariableName(StringView name) const noexcept;
    ROCKS_FUNCTION(ScriptCallable, Pure, ScriptName = "VariableVec2")
    Optional<Vec2d> ScriptVariableVec2(StringView name) const noexcept;
    ROCKS_FUNCTION(ScriptCallable, Pure, ScriptName = "VariableVec3")
    Optional<Vec3d> ScriptVariableVec3(StringView name) const noexcept;
    ROCKS_FUNCTION(ScriptCallable, Pure, ScriptName = "VariableRotator")
    Optional<Rotator<double>> ScriptVariableRotator(StringView name) const noexcept;
    ROCKS_FUNCTION(ScriptCallable, Pure, ScriptName = "VariableTransform")
    Optional<Transform> ScriptVariableTransform(StringView name) const noexcept;
    ROCKS_FUNCTION(ScriptCallable, Pure, ScriptName = "VariableColor")
    Optional<LinearColor> ScriptVariableColor(StringView name) const noexcept;
    ROCKS_FUNCTION(ScriptCallable, Pure, ScriptName = "ElementTransform")
    Optional<Transform> ScriptElementTransform(RigElementKind kind, StringView name,
                                               ControlRigSpace space) const noexcept;
    ROCKS_FUNCTION(ScriptCallable, ScriptName = "SetElementTransform")
    Result<void> ScriptSetElementTransform(RigElementKind kind, StringView name,
                                           const Transform& transform, ControlRigSpace space,
                                           float weight) noexcept;
    // 명령의 한도에 걸려 끝내지 못했으면 CapacityExceeded다.
    ROCKS_FUNCTION(ScriptCallable, ScriptName = "ExecuteRigEvent")
    Result<void> ScriptExecute(StringView name, double seconds) noexcept;
    ROCKS_FUNCTION(ScriptCallable, ScriptName = "AddLink")
    Result<uint32> ScriptAddLink(const ControlRigScriptLink& link) noexcept;
    ROCKS_FUNCTION(ScriptCallable, ScriptName = "AddMeshLink")
    Result<uint32> ScriptAddMeshLink(const ControlRigScriptMeshLink& link) noexcept;

    // --- 알림 ---

    // 만들기 바로 앞이다(UE OnPreConstruction). 여기서 바꾼 변수를 만들기가 읽는다.
    ROCKS_PROPERTY(Category = "Control Rig", Params = "component")
    Event<WeakObjectRef<ControlRigComponent>> beforeConstruction;
    // 만든 뒤다(UE OnPostConstruction). 처음 자세를 바꿀 수 있다. Sparks의 처리기는 다음 스크립트
    // 단계에 돈다.
    ROCKS_PROPERTY(ScriptAssignable, Category = "Control Rig", Params = "component")
    Event<WeakObjectRef<ControlRigComponent>> constructionFinished;
    // 입력을 넣은 뒤 풀기 바로 앞이다(UE OnPreForwardsSolve).
    //
    // 사용 예(갈고리를 땅보다 높게 둔다):
    //   (void)crane.beforeSolve.TryAddLambda([&](WeakObjectRef<ControlRigComponent>) noexcept {
    //       auto hook = crane.ElementTransform(hookKey, ControlRigSpace::World);
    //       if (hook && hook.Value().translation.z < ground) {
    //           Transform raised = hook.Value();
    //           raised.translation.z = ground;
    //           (void)crane.SetElementTransform(hookKey, raised, ControlRigSpace::World);
    //       }
    //   });
    ROCKS_PROPERTY(Category = "Control Rig", Params = "component")
    Event<WeakObjectRef<ControlRigComponent>> beforeSolve;
    // 푼 뒤 출력하기 앞이다(UE OnPostForwardsSolve). 여기서 바꾼 자리도 출력된다. 한도에 걸려 풀지
    // 못했으면 내지 않는다. Sparks의 처리기는 다음 스크립트 단계에 돌아 이번 출력을 바꾸지 못한다.
    ROCKS_PROPERTY(ScriptAssignable, Category = "Control Rig", Params = "component")
    Event<WeakObjectRef<ControlRigComponent>> solveFinished;

    // 끄면 Update를 부를 때만 돈다.
    ROCKS_PROPERTY(Edit, Category = "Control Rig", DisplayName = "Update on Tick",
                   Help = "Runs the rig every frame; otherwise only when Update is called.")
    bool updatesOnTick = true;
    // 풀기 전에 본을 처음 자세로 되돌린다. 끄면 앞 프레임의 결과에서 이어진다.
    ROCKS_PROPERTY(Edit, Category = "Control Rig", DisplayName = "Reset Bones to Initial",
                   Help = "Puts the bones back to the initial pose before each solve.")
    bool resetsToInitial = true;

    // 이 Actor에 있는 스켈레탈 메시의 이름이다. rig를 만들 때 그 메시의 기준 자세를 이름이 같은
    // 본의 처음 자세로 쓰고, Import Bones 노드가 그 메시의 본을 읽는다. 비우면 처음 자세는 rig의
    // 것이고, Import Bones는 첫 메시 잇기의 메시를 읽는다.
    ROCKS_PROPERTY(Edit, Category = "Control Rig",
                   Help = "Skeletal mesh of this actor whose reference pose becomes the initial "
                          "pose of the bones.")
    Name referenceMesh;

    // 켜면 입력이나 이 컴포넌트의 자리가 마지막으로 풀 때보다 문턱을 넘게 바뀌었거나, 함수로 값을
    // 바꾼 프레임에만 푼다(UE lazy evaluation). 풀지 않는 프레임에는 beforeSolve와 solveFinished를
    // 내지 않고, 앞의 결과를 출력에 쓴다. 시간이나 상태에 따라 달라지는 rig와, resetsToInitial을
    // 끈 rig는 경고하고 매 프레임 푼다. 컨트롤이나 피벗에 프레임마다 쌓는 rig는 알아내지 못한다.
    ROCKS_PROPERTY(Edit, Category = "Control Rig|Evaluation", DisplayName = "Only When Moved",
                   Help = "Solves the rig only when an input, this component or a value changed.")
    bool evaluatesOnlyWhenMoved = false;
    // 셋 모두 0이면 조금만 달라도 풀고, 음수면 그 성분은 보지 않는다. 자리는 rig 기준이다.
    ROCKS_PROPERTY(Edit, Category = "Control Rig|Evaluation", EnableIf = "evaluatesOnlyWhenMoved",
                   Units = "Centimeters",
                   Help = "Movement that solves the rig again; negative ignores movement.")
    float positionThreshold = 0.1f;
    ROCKS_PROPERTY(Edit, Category = "Control Rig|Evaluation", EnableIf = "evaluatesOnlyWhenMoved",
                   Units = "Degrees",
                   Help = "Rotation that solves the rig again; negative ignores rotation.")
    float rotationThreshold = 0.5f;
    ROCKS_PROPERTY(Edit, Category = "Control Rig|Evaluation", EnableIf = "evaluatesOnlyWhenMoved",
                   Help = "Scale change that solves the rig again; negative ignores scale.")
    float scaleThreshold = 0.01f;

    // 이 rig의 디버그 노드가 그린 것과 rig의 상태를 보인다. 콘솔 변수 animation.control_rig.draw를
    // 켜면 모든 rig를 보인다. 디버그 그리기가 없는 빌드에서는 아무 일도 하지 않는다.
    ROCKS_PROPERTY(Edit, Category = "Control Rig|Debug", DisplayName = "Draw Debug",
                   Help = "Shows what the debug nodes of this rig draw, and its state.")
    bool drawsDebug = false;

protected:
    Result<void> OnRegister() noexcept override;
    void OnEnable() noexcept override;
    void OnStart() noexcept override;
    void OnTick(const TickContext& context) noexcept override;
    void OnDisable() noexcept override;
    void OnUnregister() noexcept override;
    void OnTransformUpdated() noexcept override;
    void ApplyEditEffects(uint16 effects) noexcept override;
    uint32 RemapRegenerationHandles(ActorRegenerationRemap remap, void* user) noexcept override;

private:
    friend class ControlRigDebugSubsystem;
    friend struct detail::ControlRigComponentTestAccess;

    using Phase = detail::ControlRigRunPhase;

    // --- 에셋(ControlRigComponentAsset.cpp) ---

    static void OnRigReady(const ComponentAssetReady& ready) noexcept;
    static Result<SharedPtr<const ControlRigData>>
    ReadRig(const ComponentAssetReady& ready) noexcept;
    void OnRigAssigned() noexcept;
    // rig_을 읽기 시작하거나 놓는다. 이미 읽었으면 그대로다.
    void ReloadRig() noexcept;
    void RequestRig() noexcept;
    // 읽기를 그만두거나 에셋을 놓는다. 돌던 자료는 남는다.
    void ReleaseRig() noexcept;
    // data가 비었으면 멈춘다.
    void ApplyLoadedRig(const AssetId& asset, SharedPtr<const ControlRigData> data) noexcept;
    // 기준 메시가 바뀌었으면 다시 연결하게 한다.
    void RefreshReference() noexcept;
    // data_를 연결한다. 도는 중이거나 메모리가 모자라면 다음 프레임에 한다.
    void BindRig() noexcept;
    // 자료와 실행 상태를 버린다. 도는 중이면 남은 일을 하지 않게 한다.
    void StopRig() noexcept;

    // --- 잇기 ---

    void OnLinksAssigned() noexcept;
    // 잇기를 다시 찾고 메시를 잡거나 놓고 Tick 순서를 맞춘다. 오류: OutOfMemory.
    Result<void> RefreshLinks() noexcept;
    // 잇기의 표만 다시 만든다. 메시는 그대로다. 오류: OutOfMemory.
    Result<void> RefreshLinkTable() noexcept;
    // 도는 동안 더한 잇기도 다음 프레임부터 맞는 차례로 돌게 한다. 게임의 코드는 돌지 않는다.
    void OrderChangedLinks() noexcept;
    void OnMeshLinksChanged() noexcept;
    // 자세를 주던 메시를 놓는다. 다시 돌면 잡는다. 게임의 코드가 돌아 state_가 없어질 수 있다.
    void ReleasePoses() noexcept;
    Result<void> UpdateTickOrder() noexcept;
    // 이 rig가 움직이는 것을 읽는 다른 rig들이 순서를 다시 정하게 한다.
    void RefreshReaders() noexcept;

    // --- 한 프레임(ControlRigComponentUpdate.cpp) ---

    bool IsRunning() const noexcept;
    // 돌 수 있는 상태인지다(12.3절).
    bool CanRun() const noexcept;
    // 도는 중에 게임의 코드를 부른 뒤, 남은 일을 해도 되는지다.
    bool CanContinue() const noexcept;
    // 거짓이면 돌 수 없었다.
    bool RunFrame(double seconds) noexcept;
    // 거짓이면 돌 수 없다. 참이면 EndRun을 부른다.
    bool BeginRun() noexcept;
    void EndRun() noexcept;
    // 거짓이면 끝까지 가지 못했다.
    bool RunSteps(double seconds) noexcept;
    // 메모리가 모자란 것을 한 번 알리고, 성공했는지 돌려준다.
    bool CheckMemory(const Result<void>& result) noexcept;
    // 디버그 노드가 그린 것을 적을지다.
    bool RecordsDebug() const noexcept;
    // 돌려준 것이 collision을 가리키므로, 부르는 쪽이 실행이 끝날 때까지 갖고 있는다.
    RigExecuteInput MakeInput(double seconds, const CollisionQuery& collision) noexcept;
    // 알린 뒤 남은 일을 해도 되면 참이다.
    bool Notify(Event<WeakObjectRef<ControlRigComponent>>& event, Phase phase) noexcept;
    // 예약된 만들기를 한다. 거짓이면 이번에는 더 하지 않는다.
    bool Construct(double seconds) noexcept;
    Result<void> ReadInputs() noexcept;
    // 읽은 입력으로 풀지다(12.5절).
    bool NeedsSolve() noexcept;
    // 입력이 그대로면 쉬어도 되는 rig인지다. 아니면 한 번 알린다.
    bool CanRest() noexcept;
    // 지금의 입력을 다음에 견줄 것으로 적는다.
    void RememberInputs() noexcept;
    // 거짓이면 남은 일을 하지 않는다.
    bool Solve(double seconds) noexcept;
    void WriteInputs() noexcept;
    // 출력할 요소의 자리를 적어 둔다.
    void KeepOutputs(bool isSolvedNow) noexcept;
    Result<void> SortOutputs() noexcept;
    void WriteOutputs(TeleportMode teleport) noexcept;
    // 스켈레탈 메시의 자세를 준다. 거짓이면 남은 일을 하지 않는다.
    bool WritePoses() noexcept;
    // 메시 잇기의 상태를 이번 프레임에 쓴 결과로 적는다.
    void ClearRefusedMeshes(ControlRigLinkDirection direction) noexcept;
    void NoteMeshes(ControlRigLinkDirection direction) noexcept;
    // 거짓이면 쓸 수 없는 자리다.
    bool WriteComponent(uint32 index, TeleportMode teleport) noexcept;
    bool WriteInstance(uint32 index, TeleportMode teleport) noexcept;

    // SetRig로 고른 다른 rig를 읽는 동안 앞의 rig가 도는지다.
    bool IsLoadingAnotherRig() const noexcept;
    // 준 값을 쓸 rig가 있거나 올 것인지다.
    bool CanKeepValues() const noexcept;
    // 요소가 있고 만들기를 기다리지 않는지다.
    bool IsConstructed() const noexcept;
    // 오류: OutOfMemory.
    Result<detail::ControlRigGameValues*> GameValues() noexcept;
    // 지금의 rig에 바로 넣는다.
    Result<void> WriteControlValue(Name control, RigControlType type,
                                   const RigControlValue& value) noexcept;
    Result<void> WriteVariable(Name variable, const RigValueView& value) noexcept;
    // Execute와 같다. name이 비었으면 이벤트는 text다.
    Result<RigExecuteResult> ExecuteEvent(Name name, StringView text, double seconds) noexcept;
    // --- 디버그 표시(ControlRigComponentDebug.cpp) ---

    // 돌지 않는 까닭이다(영어). 돌고 있으면 nullptr이다.
    const char* RestReason() const noexcept;
    // 지금 보일 그림이다. 보이지 않거나 돌지 않으면 nullptr이다.
    const ControlRigDebugRecorder* ShownDebug() const noexcept;
    // 보일 글자를 붙인다. 보이지 않으면 아무것도 하지 않는다.
    void DescribeDebug(StringBuilderBase& out) const noexcept;

    // --- Sparks(ControlRigComponentScript.cpp) ---

    // 비었으면 빈 이름이다. 오류: Unsupported, OutOfMemory.
    Result<Name> ScriptNameOf(StringView text) const noexcept;
    // 컨트롤, 변수, 요소의 이름이다. 오류: NotReady, NotFound와 위의 것.
    Result<Name> ScriptItemName(StringView text) const noexcept;
    Result<void> SetScriptControl(StringView name, RigControlType type,
                                  const RigControlValue& value) noexcept;
    Optional<RigControlValue> ScriptControl(StringView name, RigControlType type) const noexcept;
    template <class T>
    Result<void> SetScriptVariable(StringView name, const T& value) noexcept;
    template <class T>
    Optional<T> ScriptVariable(StringView name) const noexcept;

    // 요소의 번호다. 오류: ElementTransform과 같다.
    Result<uint32> FindPlacedElement(const RigElementKey& key) const noexcept;
    // space의 원점이 World의 어디인지다.
    Transform3d OriginOf(ControlRigSpace space) const noexcept;

    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "OnRigAssigned", Name = "rig", Edit,
                   Category = "Control Rig", Help = "Control rig to run.")
    SoftObjectRef<ControlRig> rig_;
    ROCKS_SETTER(AssignRig, rig_)

    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "OnLinksAssigned", Name = "links", Edit,
                   Category = "Control Rig",
                   Help = "Components that move rig elements or are moved by them. When two "
                          "links use the same target, the later one is used.")
    Array<ControlRigLink> links_;
    ROCKS_SETTER(AssignLinks, links_)

    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "OnLinksAssigned", Name = "meshLinks", Edit,
                   Category = "Control Rig",
                   Help = "Skeletal meshes whose bones and curves are linked to the rig elements "
                          "with the same names.")
    Array<ControlRigMeshLink> meshLinks_;
    ROCKS_SETTER(AssignMeshLinks, meshLinks_)

    ROCKS_NATIVE() Allocator* allocator_ = nullptr;
    // 읽기를 요청했거나 읽은 에셋이다.
    ROCKS_NATIVE() AssetId held_;
    // 돌릴 자료다. 새 것을 읽는 동안에는 앞의 것이다.
    ROCKS_NATIVE() SharedPtr<const ControlRigData> data_;
    // rig를 처음 연결할 때 만든다.
    ROCKS_NATIVE() UniquePtr<detail::ControlRigComponentState> state_;
    // 게임이 준 값이다. rig를 놓아도 남는다. 처음 줄 때 만든다.
    ROCKS_NATIVE() UniquePtr<detail::ControlRigGameValues> values_;
    ROCKS_NATIVE() bool isActive_ = false;
    // 컴포넌트와 Actor가 모두 켜져 있다. IsEnabled는 이 컴포넌트의 것만 본다.
    ROCKS_NATIVE() bool isSwitchedOn_ = false;
    // 마지막으로 돈 뒤에 순간 이동했다.
    ROCKS_NATIVE() bool wasTeleported_ = false;
};

} // namespace rocks
