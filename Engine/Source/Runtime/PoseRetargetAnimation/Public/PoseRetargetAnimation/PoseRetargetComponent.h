#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Quaternion.h>
#include <Core/Math/Vector3.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>
#include <Meta/Annotations.h>
#include <Object/AssetId.h>
#include <Object/ObjectHandle.h>
#include <Object/ObjectRefs.h>
#include <Object/SoftObjectRef.h>
#include <PoseRetarget/PoseRetarget.h>
#include <PoseRetarget/RetargetGameValue.h>
#include <PoseRetarget/RetargetTemplate.h>
#include <PoseRetargetAnimation/PoseRetargetInput.h>
#include <World/Component.h>
#include <World/SceneComponent.h>
#include <WorldIntegration/Components/IAnimationInputSource.h>
#include <WorldIntegration/Components/SkeletalMeshComponent.h>

namespace rocks {

struct ComponentAssetReady;

namespace detail {
struct RetargetVariantsShared;
} // namespace detail

// 소유 Actor의 스켈레탈 메시에 있는 Pose Retarget 노드에 값을 준다(Docs/Design/PoseRetarget 5.3절,
// UE 노드의 핀 SourceMeshComponent·IKRetargeterAsset·CustomRetargetProfile). 옮기는 일은 노드가
// 한다. 붙은 부모 메시에서 옮기기만 하는 캐릭터에는 필요 없다.
//
// 사용 예:
//   retarget.SetSourceMesh(bodyMesh);                        // 다른 Actor의 메시여도 된다
//   if (auto set = retarget.SetRetarget(heroToGoblin); !set) { ... }
//   (void)retarget.SetProfiles(crouchedProfiles);            // 몸을 낮추면
//   (void)retarget.SetGameValue(RetargetGameValue::Number(names.aim, 0.5));
//   retarget.SetGround(elevator);                            // 타고 있는 동안
//
// 원본 메시는 sourceMode가 GivenMesh인 노드만 쓴다. 에셋, 프로필, 게임 값, 발판은 어느 노드나 쓴다.
// 컴포넌트를 꺼도(SetEnabled(false)) 값은 계속 준다. 메시 하나는 이 컴포넌트 하나만 듣는다. 둘이
// 주면 먼저 더한 것을 쓴다.
//
// 스레드: World의 게임 스레드 전용이다.
ROCKS_CLASS(DisplayName = "Pose Retarget", Category = "Animation")
class ROCKS_POSERETARGETANIMATION_API PoseRetargetComponent : public Component,
                                                              public IAnimationInputSource {
    ROCKS_GENERATED_BODY()

public:
    explicit PoseRetargetComponent(Allocator& allocator) noexcept;
    ~PoseRetargetComponent() noexcept override;

    // --- 메시 ---

    // 자세를 읽을 메시다. 그 Tick 뒤에 옮기므로 이번 프레임의 자세를 받는다. 노드가 이 메시를 쓰지
    // 않는 sourceMode여도 순서는 지킨다. 비우거나 메시가 없어지면 옮기지 않는다. 원본인 메시에는 이
    // 컴포넌트가 아무것도 주지 않는다.
    ROCKS_FUNCTION(ScriptCallable)
    void SetSourceMesh(WeakObjectRef<SkeletalMeshComponent> mesh) noexcept;

    // 이 메시에만 준다. 비우면 소유 Actor의 모든 스켈레탈 메시에 준다. 정한 메시가 없어지면 아무
    // 메시에도 주지 않는다. 다른 Actor의 메시에는 주지 않는다.
    ROCKS_FUNCTION(ScriptCallable)
    void SetTargetMesh(WeakObjectRef<SkeletalMeshComponent> mesh) noexcept;

    // --- 에셋과 프로필 ---

    // 노드의 에셋 대신 쓴다. 비우면 노드의 것이다. 이미 올라와 있는 에셋이면 다음 평가부터 쓰고,
    // 아니면 읽는 동안 쓰던 것을 그대로 쓴다. 읽지 못하면 경고하고 노드의 것을 쓴다. 다른 에셋으로
    // 바꾸면 SetProfiles로 켠 것을 잊는다. 오류: 할당 실패(앞의 에셋이 남는다).
    ROCKS_FUNCTION(ScriptCallable)
    Result<void> SetRetarget(const SoftObjectRef<PoseRetarget>& retarget) noexcept;

    const SoftObjectRef<PoseRetarget>& GetRetarget() const noexcept {
        return retarget_;
    }

    // 준 에셋을 읽는 중인지다.
    ROCKS_FUNCTION(Pure, ScriptCallable) bool IsRetargetLoadPending() const noexcept;

    // SetRetarget으로 준 에셋에서 profiles만 켠다. 뒤의 것이 앞의 것을 덮고, 비우면 아무것도 켜지
    // 않는다. 고정한 발과 필터는 이어진다. 에셋을 읽는 중이면 읽은 뒤에 켠다. 처음 켜는 조합은
    // 실행 사본을 만드느라 시간이 들고, 같은 에셋을 준 컴포넌트들이 나눠 쓴다. 저장하지 않는다.
    // 오류: 준 에셋이 없으면 NotReady. 사본을 만드는 오류(앞의 것이 남는다). 없는 이름은 경고하고
    // 건너뛴다.
    Result<void> SetProfiles(Span<const Name> profiles) noexcept;

    // 에셋에서 isActiveByDefault인 프로필만 켠다. 오류는 SetProfiles와 같다.
    ROCKS_FUNCTION(ScriptCallable) Result<void> ResetProfiles() noexcept;

    // --- 게임 값 ---

    // 이름이 같은 값을 바꾸거나 더한다. 지울 때까지 남고 저장하지 않는다. 노드가 핀으로 받은 같은
    // 이름의 값을 이긴다. 에셋에 없는 이름이나 종류가 다른 값은 쓰이지 않는다. 오류: 이름이
    // 비었거나 쓸 수 없는 값이면 InvalidArgument, OutOfMemory(둘 다 앞의 값이 남는다).
    Result<void> SetGameValue(const RetargetGameValue& value) noexcept;

    // 핀의 값이나 에셋의 값으로 돌아간다. 없었으면 거짓이다.
    bool ClearGameValue(Name name) noexcept;

    // 자리는 남기므로 매 프레임 지우고 다시 주어도 할당하지 않는다.
    ROCKS_FUNCTION(ScriptCallable) void ClearGameValues() noexcept;

    // 준 값이다. 순서는 뜻이 없다. 값을 바꾸기 전까지 유효하다.
    Span<const RetargetGameValue> GameValues() const noexcept {
        return gameValues_.View();
    }

    // --- 발판 ---

    // 캐릭터가 타고 있는 컴포넌트다. 고정한 발이 이것과 함께 움직인다. 비우거나 없어지면 땅이다.
    ROCKS_FUNCTION(ScriptCallable)
    void SetGround(WeakObjectRef<SceneComponent> ground) noexcept;

    // --- 디버그 표시 ---

    // 이 컴포넌트가 값을 주는 메시의 두 뼈대, IK 목표, 쉬는 step을 그린다. 모든 캐릭터를 보려면
    // 콘솔 변수 animation.pose_retarget.draw를 켠다. 디버그 그리기가 빠지는 빌드에서는 그리지
    // 않는다.
    ROCKS_FUNCTION(ScriptCallable) void SetDrawsRetarget(bool draws) noexcept;

    // mesh가 targetMesh로 고른 메시인지다. mesh는 같은 Actor의 것이어야 한다. 먼저 준 다른
    // 컴포넌트가 있으면 참이어도 쓰이지 않는다.
    bool GivesTo(const SkeletalMeshComponent& mesh) const noexcept;

    void ProvideAnimationInputs(const SkeletalMeshComponent& mesh,
                                AnimationNodeInputs& out) noexcept override;
    void ProvideTickPrerequisites(const SkeletalMeshComponent& mesh,
                                  AnimationTickPrerequisites& out) noexcept override;

    // --- Sparks ---

    // Sparks에는 Name이 없어 문자열로 받는다. 이름을 넣을 수 없으면 이름 pool의 오류이고, World에
    // 없거나 World에 이름 pool이 없으면 Unsupported다. 나머지 오류는 위의 함수와 같다.
    ROCKS_FUNCTION(ScriptCallable, ScriptName = "SetProfiles")
    Result<void> ScriptSetProfiles(const Array<String>& profiles) noexcept;
    ROCKS_FUNCTION(ScriptCallable, ScriptName = "SetGameNumber")
    Result<void> ScriptSetGameNumber(StringView name, double value) noexcept;
    ROCKS_FUNCTION(ScriptCallable, ScriptName = "SetGameBool")
    Result<void> ScriptSetGameBool(StringView name, bool value) noexcept;
    ROCKS_FUNCTION(ScriptCallable, ScriptName = "SetGameVector")
    Result<void> ScriptSetGameVector(StringView name, const Vec3d& value) noexcept;
    ROCKS_FUNCTION(ScriptCallable, ScriptName = "SetGameRotation")
    Result<void> ScriptSetGameRotation(StringView name, const Quatd& value) noexcept;
    ROCKS_FUNCTION(ScriptCallable, ScriptName = "ClearGameValue")
    bool ScriptClearGameValue(StringView name) noexcept;

    ROCKS_PROPERTY(Edit, Category = "Pose Retarget",
                   Help = "Skeletal mesh whose pose is moved by nodes with the source Given Mesh.")
    WeakObjectRef<SkeletalMeshComponent> sourceMesh;
    ROCKS_PROPERTY(Edit, Category = "Pose Retarget",
                   Help = "Skeletal mesh that uses these values; empty gives them to every "
                          "skeletal mesh of the actor.")
    WeakObjectRef<SkeletalMeshComponent> targetMesh;
    ROCKS_PROPERTY(Edit, Category = "Debug",
                   Help = "Draws both skeletons, the IK goals and the resting steps of the meshes "
                          "that use these values.")
    bool drawsRetarget = false;

protected:
    Result<void> OnRegister() noexcept override;
    void OnUnregister() noexcept override;
    void ApplyEditEffects(uint16 effects) noexcept override;

private:
    // 읽은 에셋이다.
    struct Loaded {
        SharedPtr<const detail::RetargetVariantsShared> variants;
        SharedPtr<const RetargetTemplate> made;
        ObjectHandle asset;
    };

    static void OnRetargetReady(const ComponentAssetReady& ready) noexcept;
    // profiles가 nullptr이면 isActiveByDefault인 것을 켠다.
    static Result<Loaded> ReadRetarget(const ComponentAssetReady& ready,
                                       const Span<const Name>* profiles) noexcept;

    void OnRetargetAssigned() noexcept;
    // retarget_을 읽기 시작하거나 놓는다. 이미 읽었으면 그대로다.
    void ReloadRetarget() noexcept;
    void RequestRetarget() noexcept;
    void ReleaseRetarget() noexcept;
    void ApplyLoadedRetarget(const AssetId& asset, Loaded loaded) noexcept;
    // 켤 프로필을 profiles로 바꾼다. nullptr이면 isActiveByDefault인 것이다.
    Result<void> ChangeProfiles(const Span<const Name>* profiles) noexcept;

    RetargetGameValue* FindGameValue(Name name) noexcept;
    Result<Name> InternName(StringView name) const noexcept;
    void WarnUnused(const SkeletalMeshComponent& mesh, const char* reason) noexcept;

    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "OnRetargetAssigned", Name = "retarget", Edit,
                   Category = "Pose Retarget",
                   Help = "Retarget asset used instead of the one of the node; empty uses the one "
                          "of the node.")
    SoftObjectRef<PoseRetarget> retarget_;
    ROCKS_SETTER(AssignRetarget, retarget_)

    ROCKS_NATIVE() WeakObjectRef<SceneComponent> ground_;
    ROCKS_NATIVE() Array<RetargetGameValue> gameValues_;
    // SetProfiles로 켠 것이다. choosesProfiles_가 거짓이면 쓰지 않는다.
    ROCKS_NATIVE() Array<Name> profiles_;
    // profiles_를 준 에셋이다. 에셋을 바꾸면 버린다.
    ROCKS_NATIVE() AssetId profilesFor_;
    // 읽기를 요청했거나 읽은 에셋이다.
    ROCKS_NATIVE() AssetId held_;
    // held_를 읽은 것이다. 읽는 중이면 비어 있다.
    ROCKS_NATIVE() SharedPtr<const detail::RetargetVariantsShared> variants_;
    // 노드가 평가하는 동안 가리킨다. 읽은 에셋도 여기 있다.
    ROCKS_NATIVE() PoseRetargetInput input_;
    ROCKS_NATIVE() bool choosesProfiles_ = false;
    ROCKS_NATIVE() bool isActive_ = false;
    // 마지막 ProvideAnimationInputs에서 메시가 input_을 받았다.
    ROCKS_NATIVE() bool isGiven_ = false;
    // 다른 컴포넌트가 먼저 주었다고 알렸다.
    ROCKS_NATIVE() bool warnedUnused_ = false;
};

} // namespace rocks
