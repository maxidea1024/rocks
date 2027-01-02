#pragma once

#include <Base/Compiler.h>
#include <Core/Containers/Array.h>
#include <Core/Math/BoxSphereBounds.h>
#include <Core/Math/Color.h>
#include <Core/Math/Rotator.h>
#include <Core/Math/Transform.h>
#include <Core/Optional.h>
#include <Core/Text/String.h>
#include <Object/AssetId.h>
#include <Object/EditChange.h>
#include <Object/Event.h>
#include <Object/ObjectRefs.h>
#include <Meta/Annotations.h>
#include <World/ActorPlacement.h>
#include <World/Component.h>
#include <World/ComponentSocket.h>
#include <World/Physics/TeleportMode.h>
#include <World/Primitives/RenderVisualizerSlot.h>
#include <World/ScopedMovementRecord.h>

namespace rocks {

namespace detail {
struct LevelGraphTestAccess;
struct LevelStripAccess;
class VanishedComponentRelocation;
} // namespace detail

class ScopedMovementUpdate;

// 부착할 때 Transform 성분 하나를 다루는 규칙이다(UE EAttachmentRule — Docs/Design/EngineRuntime
// 23.3절).
enum class AttachmentRule : uint8 {
    // 지금 상대 값을 새 부모 기준 상대 값으로 그대로 둔다.
    KeepRelative,
    // 붙이기 전 월드 값이 유지되도록 상대 값을 다시 계산한다.
    KeepWorld,
    // 부착점에 맞춘다(위치 0·회전 단위·scale 1).
    SnapToTarget
};

// 위치·회전·scale 성분마다의 부착 규칙이다(UE FAttachmentTransformRules). weldSimulatedBodies면
// 붙인 뒤 물리 body를 부모 body에 합친다(UE bWeldSimulatedBodies — 기본 거짓, Docs/Design/
// PhysicsModule 7.1.23절).
struct AttachmentRules {
    AttachmentRule location = AttachmentRule::KeepRelative;
    AttachmentRule rotation = AttachmentRule::KeepRelative;
    AttachmentRule scale = AttachmentRule::KeepRelative;
    bool weldSimulatedBodies = false;

    static constexpr AttachmentRules KeepRelativeTransform() noexcept {
        return {};
    }

    static constexpr AttachmentRules KeepWorldTransform() noexcept {
        return {AttachmentRule::KeepWorld, AttachmentRule::KeepWorld, AttachmentRule::KeepWorld};
    }

    // 위치·회전은 맞추고 scale은 월드 값을 유지한다(UE SnapToTargetNotIncludingScale).
    static constexpr AttachmentRules SnapToTargetNotIncludingScale() noexcept {
        return {AttachmentRule::SnapToTarget, AttachmentRule::SnapToTarget,
                AttachmentRule::KeepWorld};
    }

    static constexpr AttachmentRules SnapToTargetIncludingScale() noexcept {
        return {AttachmentRule::SnapToTarget, AttachmentRule::SnapToTarget,
                AttachmentRule::SnapToTarget};
    }
};

// SceneComponent가 움직일 수 있는지다(UE EComponentMobility). Static·Stationary는 게임 World에서
// 초기화 뒤 옮길 수 없다(23.3절).
ROCKS_ENUM(ScriptType)
enum class ComponentMobility : uint8 {
    Static,
    Stationary,
    Movable
};

// GetSocketTransform이 돌려줄 좌표계다.
enum class TransformSpace : uint8 {
    World,
    // socket을 가진 Component 기준이다.
    Component
};

class ComponentAssetBoundsSource;

// Component의 경계다(UE FBoxSphereBounds — 위치 cm). 상자는 origin ± boxExtent이고 구는 origin
// 중심 반지름 sphereRadius다. 식과 구 반지름 규칙(BoundsSphereRule)은 Core BoxSphereBounds다.
using ComponentBounds = BoxSphereBounds<double>;

// 지역 bounds를 affine 행렬(행 벡터 규약)로 옮긴다(Core TransformBoxSphereBounds — UE
// FBoxSphereBounds::TransformBy(FMatrix), Docs/Design/EngineRuntime 24.3.6절). CalcBounds
// 재정의(Shape·스플라인·메시 계열)가 쓴다.
inline ComponentBounds
TransformComponentBounds(const ComponentBounds& local, const Mat4d& localToWorld,
                         BoundsSphereRule rule = BoundsSphereRule::TransformedSphere) noexcept {
    return TransformBoxSphereBounds(local, localToWorld, rule);
}

// Transform 계층을 가진 Component다. 부모 기준 상대 Transform을 저장하고 월드 행렬은 필요할 때
// 계산한다(dirty 플래그). 렌더·물리·카메라 Component의 기반이다.
//
// 사용 예:
//   world.With<SceneComponent>(child, [&](SceneComponent& scene) {
//       scene.AttachTo(parent);                          // 순환이면 InvalidArgument
//       scene.SetRelativeLocation(Vec3d(0.0, 0.0, 100.0)); // 부모 기준 위(+Z)로 100 cm(1 m)
//       // UE SetRelativeRotation(FRotator(P, Y, R))에 해당: 도 단위 Rotator를 바꿔 넘긴다.
//       scene.SetRelativeRotation(Rotator<double>(0.0, 90.0, 0.0).ToQuaternion()); // yaw +90
//   });
//   auto matrix = world.With<SceneComponent>(
//       child, [](SceneComponent& s) { return s.WorldMatrix(); });
//
// 리플렉션(Docs/Design/ReflectionFoundations.ko.md 9.1절): Component의 WorldOnly를 물려받는
// 리플렉션 클래스다. 영속 필드는 relativeTransform(Core 값 타입 Transform — CoreTypeBindings 미러
// 경유)이고 ReadOnly 통지 필드다: 경로·리플렉션·편집 쓰기는 생성 setter(AssignRelativeTransform)를
// 지나 전파를 World 대기열로 미룬다(Docs/Design/WorldEditing.ko.md 3.1절 — UE EditAnywhere와 같은
// 편집 가능). 월드 행렬 캐시·부모·자식은 ROCKS_NATIVE다. 부착 부모는 영속
// attachParent(WeakObjectRef — 같은 그래프 안 대상만 보존)·attachSocket으로 저장하고, 레벨 편입
// (World::AdoptLevel — Docs/Design/EngineRuntime 29절)이 부모·자식 목록을 다시 만든다(children은
// parent에서 유도되는 값이다).
//
// 규약:
// - 좌표·단위는 UE 5.8과 같다(Docs/Implementation/Math.ko.md 2절): 왼손 +X 전방·+Y 오른쪽·+Z 위,
//   위치·이동은 cm(UE WorldSettings.h:593-595 WorldToMeters 100), 회전은 단위 quaternion(UE
//   FQuat 의미 — 양의 각은 왼손 회전, 도 단위 각은 Rotator<double>::ToQuaternion으로 바꾼다),
//   scale은 무차원 배율이다. 물리 엔진 등 m 단위 계층과는 Core/Math/UnitConversion.h의 함수로
//   경계에서 바꾼다.
// - 월드 변환은 affine 행렬(Mat4d) = 상대 TRS 행렬 × 부모 월드 행렬이다(행 벡터 규약, UE
//   NewRelativeTransform * ParentToWorld — Engine/Private/Components/SceneComponent.cpp:732).
//   비균일 scale 부모 아래 회전한 자식도 정확히 표현한다(TRS로 분해할 수 없는 shear 포함 — UE
//   FTransform 곱은 shear를 버린다). TRS가 필요하면 TryWorldTransform을 쓴다.
// - 앵커(World::SetComponentAnchor — 추적 프리팹 인스턴스의 최상위 root 원점, Docs/Design/
//   Prefab 14.6절)가 있으면 월드 행렬 = 상대 TRS × 앵커 TRS × 부모 frame이다.
// - 상대 Transform이 바뀌거나 부모가 바뀌면 자신과 모든 자손의 월드 행렬을 dirty로 표시한다.
// - 같은 World의 SceneComponent끼리만 붙일 수 있다. 자기 자신이나 자손을 부모로 지정하면 순환으로
//   거부한다. 부모가 파괴되면 자식은 루트가 된다(상대 Transform 유지).
// - 메서드는 부모·자식에 접근하기 위해 World Borrow를 새로 얻는다. 다른 SceneComponent의 With 콜백
//   안에서 호출해도 된다.
// - World 장부 밖 객체(HasWorld()가 거짓 — 그래프 로드 등)의 계층 API(AttachTo·Detach)는
//   InvalidArgument다. 상대 Transform 설정·월드 행렬 계산은 부모가 없으므로 된다.
// - 선언 subobject(Actor 주석)의 부착 부모는 attachParent에 쓰인다(SubobjectAttach — Docs/Design/
//   Prefab 10.2절). SpawnActor가 그 값으로 계층을 만든다.
ROCKS_CLASS(SubobjectAttach = "attachParent", DisplayName = "Scene", Category = "Utility")
class ROCKS_WORLD_API SceneComponent : public Component {
    ROCKS_GENERATED_BODY()

public:
    // 부모 사슬 탐색 상한이다. 정상 계층은 이보다 훨씬 얕다(순환 검사의 안전장치 — 부착·편입).
    static constexpr uint32 MaxHierarchyDepth = 4096;

    explicit SceneComponent(Allocator& allocator) noexcept
        : Component(allocator), physicsVolumeChanged(allocator), transformUpdated(allocator),
          children_(allocator), attachSocket_(allocator), scopedMovements_(allocator) {
    }

    const Transform& RelativeTransform() const noexcept {
        return relative_;
    }

    // 상대 Transform을 바꾼다. 유한하지 않거나 회전이 단위 quaternion이 아니면 InvalidArgument이며
    // 바꾸지 않는다. 아래 세 함수는 해당 성분만 바꾸며 실패 조건이 같다.
    Result<void> SetRelativeTransform(const Transform& transform) noexcept;
    // teleport가 None이 아니면 순간 이동이다: 물리 body가 속도를 받지 않는다. 나머지는 위와 같다.
    Result<void> SetRelativeTransform(const Transform& transform, TeleportMode teleport) noexcept;
    // 부모 기준 위치(cm)다. UE SetRelativeLocation과 같은 단위다. Sparks에는 둘이 쓰기 가능한 계산
    // 속성 RelativeLocation으로 보인다(Docs/Design/SparksBinding.ko.md B37 — setter 함수는 따로
    // 보이지 않고, setter 실패는 host가 원인을 로그로 남기고 값을 그대로 둔다).
    ROCKS_FUNCTION(Pure, ScriptGetter = "RelativeLocation")
    Vec3d RelativeLocation() const noexcept {
        return relative_.translation;
    }

    ROCKS_FUNCTION(ScriptSetter = "RelativeLocation")
    Result<void> SetRelativeLocation(const Vec3d& location) noexcept;
    // 부모 기준 회전(단위 quaternion, 왼손 양의 각)이다. 도 단위 Rotator는 ToQuaternion으로 바꾼다.
    Result<void> SetRelativeRotation(const Quatd& rotation) noexcept;

    // 부모 기준 회전을 도 단위로 읽고 쓴다(UE GetRelativeRotation·SetRelativeRotation). 저장 값은
    // quaternion이라 Pitch는 −90–90, Yaw·Roll은 −180–180으로 정규화된 값이 나온다. Sparks에는 쓰기
    // 가능한 계산 속성 RelativeRotation으로 보인다(Docs/Design/ScriptRuntime 53장 b-D4).
    //
    // 사용 예:
    //   (void)door.SetRelativeRotator(Rotator<double>(0.0, 90.0, 0.0));   // yaw 90도
    ROCKS_FUNCTION(Pure, ScriptGetter = "RelativeRotation")
    Rotator<double> RelativeRotator() const noexcept;
    ROCKS_FUNCTION(ScriptSetter = "RelativeRotation")
    Result<void> SetRelativeRotator(const Rotator<double>& rotation) noexcept;

    // 부모 기준 scale(무차원 배율, 1 = 원래 크기)이다. Sparks 계산 속성 RelativeScale이다.
    ROCKS_FUNCTION(Pure, ScriptGetter = "RelativeScale")
    Vec3d RelativeScale() const noexcept {
        return relative_.scale;
    }

    ROCKS_FUNCTION(ScriptSetter = "RelativeScale")
    Result<void> SetRelativeScale(const Vec3d& scale) noexcept;

    // 월드 행렬이다. dirty면 부모 사슬을 따라 다시 계산한다. 부모에 접근할 수 없으면(파괴 중 등)
    // 그 지점을 루트로 본다.
    Mat4d WorldMatrix() const noexcept;

    // 월드 변환을 TRS로 분해한다. shear가 있으면 Unsupported, 0 scale이면 InvalidArgument다.
    // Sparks에는 WorldTransform으로 보인다(Result 함수의 TryX → X — SparksBinding B13).
    ROCKS_FUNCTION(Pure, ScriptCallable) Result<Transform> TryWorldTransform() const noexcept;

    // 월드 위치(cm, 월드 행렬의 이동 성분 — 마지막 행)다.
    ROCKS_FUNCTION(Pure, ScriptCallable) Vec3d WorldLocation() const noexcept;

    // 월드 위치·회전을 정한다(UE SetWorldLocationAndRotation — 부모 frame 기준 상대 값으로 바꿔
    // 쓴다, 절대 성분은 그대로, scale은 유지). 오류: 비유한 위치·0 quaternion, 부모 frame 역변환
    // 실패 (InvalidArgument), Mobility 위반(23.3절). 실패하면 바뀌지 않는다.
    Result<void> SetWorldLocationAndRotation(const Vec3d& location, const Quatd& rotation) noexcept;
    // SetWorldLocationAndRotation이 쓸 상대 Transform이다(바꾸지 않는다 — 편집기가 같은 값을
    // 명령으로 쓸 때, 예: 레벨 viewport gizmo). scale은 지금 상대 값 그대로다. 오류는 위와
    // 같다(Mobility 검사는 없다 — 쓰는 쪽 몫).
    Result<Transform> TryRelativeTransformForWorld(const Vec3d& location,
                                                   const Quatd& rotation) const noexcept;
    // 월드 변환이 world와 같아지는 상대 Transform이다. 위와 달리 크기도 맞춘다. 상자를 늘려 쓰는
    // 볼륨을 편집기가 범위에 맞출 때 쓴다. 바꾸지 않는다. 오류: 유효하지 않은 world와 되돌릴 수
    // 없는 부모 frame(크기에 0이 있음)은 InvalidArgument, 부모 때문에 그 변환이 될 수 없으면(축마다
    // 크기가 다른 부모 아래에서 기울어짐) Unsupported. 뒤집힌 부모(크기의 부호가 음수) 아래에서는
    // 회전이 부모와 나란할 때만 된다: WorldQuaternion은 회전만 곱한 값이라 그 밖의 회전은 월드
    // 행렬과 어긋난다.
    //
    // 사용 예:
    //   auto relative = volume.TryRelativeTransformForWorld(Transform(rotation, corner, size));
    //   if (relative) { (void)volume.SetRelativeTransform(relative.Value()); }
    Result<Transform> TryRelativeTransformForWorld(const Transform& world) const noexcept;

    // 월드 위치·회전·scale을 한 번에 정한다(UE SetWorldTransform). scale은 WorldScale3D가 world의
    // 것이 되게 정하므로, 비균일 scale 아래에서 돌아간 컴포넌트에는 shear가 남는다. teleport가
    // None이 아니면 순간 이동이다: 물리 body가 속도를 받지 않는다. 쓸어 보지 않으며, 겹침은 다른
    // setter와 같이 갱신한다. 오류: TryRelativeComponentsForWorld의 것, Mobility 위반(23.3절).
    // 실패하면 바뀌지 않는다.
    //
    // 사용 예:
    //   Transform target = crane.WorldTransformOrComponents();
    //   target.translation.z += 100.0;
    //   (void)hook.SetWorldTransform(target);
    Result<void> SetWorldTransform(const Transform& world,
                                   TeleportMode teleport = TeleportMode::None) noexcept;
    // SetWorldTransform이 쓸 상대 Transform이다(바꾸지 않는다). 위치, 회전, scale을 성분마다 따로
    // 구하므로 TryRelativeTransformForWorld와 달리 기울어지는 부모 아래에서도 성공한다(UE
    // FTransform::GetRelativeTransform). 월드 행렬까지 같아야 하면 그쪽을 쓴다. 오류: 유한하지 않은
    // 값·0 quaternion, 부모 frame의 역을 구할 수 없음(부모의 scale이 0) (InvalidArgument).
    Result<Transform> TryRelativeComponentsForWorld(const Transform& world) const noexcept;

    // 월드 scale이다(UE GetComponentTransform().GetScale3D()): 부모 사슬의 상대 scale과 부착 socket
    // scale을 성분별로 곱한다(UE FTransform 합성 — 회전과 무관하게 축별 곱이고 부호를 지킨다).
    // absoluteScale이면 상대 scale 그대로다. 행렬 분해(TryWorldTransform)와 달리 반사 부호가 원래
    // 축에 남는다(Docs/Design/EngineRuntime 24.3.6절).
    Vec3d WorldScale3D() const noexcept;

    // 월드 위치·회전·scale이다. TryWorldTransform이 나눌 수 없는 월드 행렬(비균일 scale 아래의
    // 회전)이면 성분마다 따로 구한 값이고 shear는 버린다. 실패하지 않는다.
    Transform WorldTransformOrComponents() const noexcept;

    // 부모 socket 기준의 상대 변환이다. 앵커가 있으면 곱한 값이다(없으면 RelativeTransform()).
    // 앵커를 모르는 쪽에 보낼 때 쓴다. 나눌 수 없으면 성분별 값이다.
    Transform AttachedTransform() const noexcept;

    // 이 component에 placement대로 붙은 것의 월드 변환이다(parent는 보지 않는다). 붙이지 않고
    // 자리만 구한다. 나눌 수 없으면 성분별 값이다.
    Transform WorldTransformOfAttached(const ReceivedPlacement& placement) const noexcept;

    // 월드 회전이다(UE GetComponentQuat): 부모 사슬의 상대 회전과 부착 socket 회전을 합성한다(부모
    // × socket × 상대 — UE FTransform 합성, scale·shear와 무관). absoluteRotation이면 상대
    // 회전이다. 행렬 분해(TryWorldTransform)와 달리 shear·0 scale·반사에서도 UE와 같은 값이다
    // (Docs/Design/EngineRuntime 25.5절).
    Quatd WorldQuaternion() const noexcept;

    // 위의 것을 도 단위로 바꾼 값이다(UE GetComponentRotation).
    ROCKS_FUNCTION(Pure, ScriptCallable) Rotator<double> WorldRotation() const noexcept;

    ObjectHandle Parent() const noexcept {
        return parent_;
    }

    Span<const ObjectHandle> Children() const noexcept {
        return children_.View();
    }

    // other가 부모 사슬에 있는지다(UE USceneComponent::IsAttachedTo — 자기 자신·null은 거짓).
    // 조상은 World에서 빌려 올라간다. 사슬 중간을 빌리지 못하면(장부 어긋남) Error 진단
    // AttachChainBroken과 거짓이다.
    // 예: if (hand.IsAttachedTo(body)) { ... }
    bool IsAttachedTo(ObjectHandle other) const noexcept;

    // parent의 자식으로 붙인다(상대 Transform 유지). 이미 다른 부모가 있으면 먼저 뗀다. null·자기
    // 자신·순환·World 장부 밖 객체(이 객체나 parent)는 InvalidArgument, SceneComponent가 아니면
    // TypeMismatch, 다른 World·파괴된 대상은 StaleHandle, 자식 목록 할당 실패는 OutOfMemory이며
    // 실패하면 기존 계층을 유지한다.
    //
    // 복제하는 Actor의 루트를 다른 복제하는 Actor에 붙이면 거리로 거를 때 둘을 함께 본다. 어느
    // 한쪽만 받는 연결이 없다(ActorReplication, Actor::SetOwner).
    Result<void> AttachTo(ObjectHandle parent) noexcept;

    // 부모에서 뗀다. 부모가 없으면 성공이다. World 장부 밖 객체는 InvalidArgument다.
    Result<void> Detach() noexcept;

    // --- 부착 규칙·socket(23.3절 CR2) ---

    // parent의 socket(비면 parent 자신)에 rules로 붙인다(UE AttachToComponent). 오류: 위 AttachTo와
    // 같고, 표현할 수 없는 KeepWorld 계산(scale 0·shear 분해 실패)은 InvalidArgument(바뀌지
    // 않는다), Mobility 위반은 InvalidArgument(StaticComponentMoved). parent에 없는 socket 이름은
    // UE처럼 받아 두고 parent 자신의 Transform을 쓴다.
    Result<void> AttachTo(ObjectHandle parent, const AttachmentRules& rules,
                          StringView socket = {}) noexcept;

    // rule로 뗀다(KeepRelative는 상대 값을 월드 값으로 둔다 — 위 Detach와 같다, KeepWorld는 월드
    // Transform을 유지한다). SnapToTarget은 InvalidArgument다(UE EDetachmentRule에 없다).
    Result<void> Detach(AttachmentRule rule) noexcept;

    // 기록한 부착 상태를 그대로 되쓴다(에디터 undo·redo와 그 되돌리기 — Docs/Design/RocksStrata/
    // 17-StructuralChanges.ko.md 17.7절). parent(null이면 뗀다)의 socket에 붙이고 상대 Transform을
    // relative로, parent 자식 목록 안 자리를 index(끝을 넘으면 끝)로 둔다. 생성 setter를 지나지
    // 않아 편집 통지(값 기록)가 없다 — UE 트랜잭션 직렬화가 AttachParent·AttachChildren·
    // RelativeLocation을 되쓰는 것과 같다. Mobility 검사를 하지 않는다(기록한 상태다).
    // 오류: World 장부 밖·자기 자신·순환·깊이 초과·무효 relative는 InvalidArgument, 부모가
    // SceneComponent가 아니면 TypeMismatch, 파괴된 부모는 StaleHandle, 할당 실패 OutOfMemory(모두
    // 바뀌지 않는다).
    //
    // 사용 예(부착 기록의 undo):
    //   world.With<SceneComponent>(child, [&](SceneComponent& scene) noexcept {
    //       return scene.RestoreAttachment(before.parent, before.socket, before.relative,
    //                                      before.index);
    //   });
    Result<void> RestoreAttachment(ObjectHandle parent, StringView socket,
                                   const Transform& relative, usize index) noexcept;

    // 자식 목록 안 child를 index 자리로 옮긴다(끝을 넘으면 끝 — UE AttachChildren.Remove·Insert,
    // Component 삭제의 승격). 자식이 아니면 InvalidArgument다(바뀌지 않는다).
    Result<void> ReorderChild(ObjectHandle child, usize index) noexcept;

    // 부착한 socket 이름이다(없으면 빈 값).
    StringView AttachSocketName() const noexcept {
        return attachSocket_.View();
    }

    // 붙일 수 있는 소켓이나 본이 하나라도 있는지다(UE HasAnySockets).
    virtual bool HasAnySockets() const noexcept {
        return false;
    }

    // 붙일 수 있는 소켓과 본을 out 끝에 더한다(UE QuerySupportedSockets). 기본은 더하지 않는다.
    // 오류: 할당 실패(앞의 몇은 이미 더했을 수 있다).
    //
    // 사용 예:
    //   Array<ComponentSocket> sockets(allocator);
    //   if (component.HasAnySockets() && component.CollectSockets(sockets)) { ... }
    virtual Result<void> CollectSockets(Array<ComponentSocket>&) const noexcept {
        return Result<void>::Success();
    }

    // name socket이 있는지다(기본은 없음 — 메시 계열이 재정의한다).
    virtual bool HasSocket(StringView) const noexcept {
        return false;
    }

    // socket의 Transform이다(UE GetSocketTransform). 이름이 비거나 없는 socket이면 Component
    // 자신이다(space가 Component면 단위). 오류: 월드 Transform 분해 실패.
    virtual Result<Transform> GetSocketTransform(StringView socket,
                                                 TransformSpace space) const noexcept;

    // 지금까지 순간이동(TeleportMode가 None이 아닌 이동)한 횟수다. 부모가 순간이동한 것도 센다.
    // 앞서 읽은 값과 다르면 그사이 순간이동했으므로, 두 자리 사이를 이어 그리지 않는다.
    uint32 TeleportCount() const noexcept {
        return teleportCount_;
    }

    // --- 절대 Transform·Mobility(23.3절) ---

    // 켠 성분은 부모를 무시하고 상대 값을 월드 값으로 쓴다(UE SetAbsolute). 오류: Mobility
    // 위반(CheckMovable)은 InvalidArgument.
    Result<void> SetAbsolute(bool location, bool rotation, bool scale) noexcept;

    bool IsAbsoluteLocation() const noexcept {
        return absoluteLocation_;
    }

    bool IsAbsoluteRotation() const noexcept {
        return absoluteRotation_;
    }

    bool IsAbsoluteScale() const noexcept {
        return absoluteScale_;
    }

    ComponentMobility Mobility() const noexcept {
        return mobility_;
    }

    // 편집에서 쓰는 필드 이름이다(mobility 경로).
    static constexpr StringView MobilityFieldName = "mobility";
    // 편집기가 이 컴포넌트를 Static으로 바꿔도 되는지다(UE CanHaveStaticMobility). 거짓이면
    // Static이 되는 자식을 이 컴포넌트에서 뗀다.
    virtual bool CanHaveStaticMobility() const noexcept {
        return true;
    }

    // Mobility를 바꾼다(UE SetMobility). 값이 바뀌고 등록돼 있으면 시스템 상태를 종류마다 그
    // 자리에서 다시 만든다(UE는 재등록 — Docs/Design/PhysicsModule 7.1.5절, 물리 body의 Static ↔
    // Movable). Movable이 되면 자식도 Movable로 바꾼다(Static 자식을 Movable 부모 아래 둘 수 없다 —
    // UE와 같다). 다시 만들기 실패는 그 종류 없이 두고 Warning SystemStateRecreateFailed다(값은
    // 바뀐다).
    ROCKS_FUNCTION(ScriptCallable) void SetMobility(ComponentMobility mobility) noexcept;

    // overlap을 다시 계산한다(UE USceneComponent::UpdateOverlaps — Docs/Design/PhysicsModule 5.3절·
    // 7.1.11절). 이 클래스는 자식만 갱신하고(복사본으로 돈다), PrimitiveComponent는 자기 장부를
    // 갱신한 뒤 자식으로 내려간다. 소유 Actor가 Playing이 아니면 하지 않는다. transform을 바꾸는
    // setter는 루트 통지 끝에 이것을 부른다.
    virtual void UpdateOverlaps() noexcept;

    // --- 묶은 이동 갱신(Docs/Design/PhysicsModule 11.3절) ---

    // 미루는 묶은 이동 갱신 범위(ScopedMovementUpdate Deferred) 안인지다(UE
    // IsDeferringMovementUpdates). 범위 안에서는 이 컴포넌트와 자손의 transform 통지·overlap
    // 갱신·막는 hit 발행이 가장 바깥 범위 끝까지 미뤄진다.
    bool IsDeferringMovementUpdates() const noexcept {
        return !scopedMovements_.IsEmpty();
    }

    // 쌓인 미루는 범위 수다(0이면 범위 밖). UE GetCurrentScopedMovement는 범위 포인터를 돌려주지만
    // Rocks 컴포넌트는 스택 범위 주소를 갖지 않는다(11.3.2절).
    usize GetCurrentScopedMovementDepth() const noexcept {
        return scopedMovements_.Size();
    }

    // --- 가시성(23.3절) ---

    // visible을 바꾼다(UE SetVisibility). propagateToChildren이면 자손에도 같은 값을 쓴다.
    void SetVisibility(bool visible, bool propagateToChildren = false) noexcept;

    // hiddenInGame을 바꾼다(UE SetHiddenInGame).
    void SetHiddenInGame(bool hidden, bool propagateToChildren = false) noexcept;

    bool GetVisibleFlag() const noexcept {
        return visible_;
    }

    bool IsHiddenInGame() const noexcept {
        return hiddenInGame_;
    }

    // 보이는지다: visible이고, 게임 World(Game·Tryout)면 hiddenInGame도 아니다(UE ShouldRender).
    ROCKS_FUNCTION(Pure, ScriptCallable) bool IsVisible() const noexcept;

    // --- 속도·bounds(23.3절) ---

    // Component 속도(cm/s, UE ComponentVelocity)다. 이동 컴포넌트가 쓴다.
    const Vec3d& ComponentVelocity() const noexcept {
        return velocity_;
    }

    // 지금 실제로 움직이는 속도(cm/s)다. 기본은 ComponentVelocity다. 물리로 움직이는 component는
    // body의 것, 다른 것에 용접된 것은 용접 루트의 것으로 재정의한다(Actor::Velocity가 쓴다).
    virtual Vec3d CurrentVelocity() const noexcept {
        return velocity_;
    }

    void SetComponentVelocity(const Vec3d& velocity) noexcept {
        const bool changed =
            placementTracking_ != ActorTransformTracking::None && velocity_ != velocity;
        velocity_ = velocity;
        if (changed) {
            MarkOwnerMoved();
        }
    }

    // --- 서버가 정하는 위치(Docs/Design/EngineRuntime 44.15절, 게임 네트워킹 6.33절·6.35절) ---

    // 복제하는 이 component의 자리를 클라이언트가 따라가게 할지 정한다. 기본은 켜짐이다. 끄면
    // 클라이언트는 그때의 자리를 받고 그 뒤로는 스스로 움직인다. 보임과 켜짐은 계속 간다. 양쪽이
    // 같은 규칙으로 돌리는 장식(풍차 날개)은 끈다. 켜 두면 도는 동안 계속 보내고, 클라이언트의
    // 이동 component는 멈춘다. Actor의 루트에는 뜻이 없다(Actor::SetReplicateTransform이 정한다).
    // 오류는 SetReplicated와 같다.
    //
    // 사용 예:
    //   (void)blades.SetReplicateTransform(false);
    Result<void> SetReplicateTransform(bool replicated) noexcept;

    bool ReplicatesTransform() const noexcept {
        return replicateTransform_;
    }

    // 서버가 이 component의 위치를 정하는지다. 서버가 옮기는 Actor의 루트이거나
    // (World::SetActorMovedByServer), 배치를 서버에서 받는 component다
    // (World::SetComponentMovedByServer). 참이면 엔진의 이동 코드는 이 component를 옮기지 않고,
    // 물리 body는 시뮬레이션하지 않는다. 스스로 component를 옮기는 코드는 먼저 이것을 본다.
    //
    // 사용 예:
    //   if (root.IsMovedByServer()) {
    //       return; // 다음 위치는 서버가 보낸다
    //   }
    bool IsMovedByServer() const noexcept {
        return rootMovedByServer_ || partMovedByServer_;
    }

    // 앵커(World::SetComponentAnchor)가 있는지다. 있으면 배치를 읽는 데 World의 앵커 표가 든다.
    bool HasAnchor() const noexcept {
        return anchored_;
    }

    // World::TrackActorTransform이 추적하는 Actor의 루트이면 그 범위다. 아니면 None이다.
    ActorTransformTracking PlacementTracking() const noexcept {
        return placementTracking_;
    }

    // 그 가운데 Actor의 루트라서인지다. 뼈마다의 body(ragdoll)처럼 component의 자리를 정하지 않는
    // 것은 이것을 본다. 루트가 아닌 mesh의 ragdoll은 이쪽 화면만의 것이라 서버가 mesh를 옮겨도
    // 돈다.
    bool IsRootMovedByServer() const noexcept {
        return rootMovedByServer_;
    }

    // 서버에서 받은 배치를 한 번에 쓴다. Mobility를 보지 않고 막힘도 보지 않는다. 통지와 겹침
    // 갱신은 한 번이고, 이미 같은 배치면 쓰지 않는다. 복제 계층이 부른다. 오류: World 밖이거나
    // 유효하지 않은 변환이거나 새 부모가 자기 아래에 있으면 InvalidArgument, 부모가 없으면
    // StaleHandle, 없어지는 중이면 Destroyed, OutOfMemory. 실패하면 아무것도 바뀌지 않는다.
    Result<void> ApplyReceivedPlacement(const ReceivedPlacement& placement) noexcept;

    // 월드 자리를 지키며 부모에서 뗀다. Detach(KeepWorld)와 달리 Mobility를 보지 않고, 월드 변환을
    // 위치·회전·크기로 나눌 수 없으면 성분별로 근사해 실패하지 않는다. 부모가 없으면 할 일이 없다.
    void DetachInPlace() noexcept;

    // 캐시한 경계다(월드 Transform이 바뀌면 다음 호출에서 CalcBounds로 다시 계산한다).
    const ComponentBounds& Bounds() const noexcept;

    // 경계 원기둥이다(UE CalcBoundingCylinder — SceneComponent.cpp:1679): 반경 = Bounds() 상자 XY
    // 반 크기의 길이, 반 높이 = Z 반 크기(cm). CapsuleComponent가 재정의한다. Actor 충돌
    // 원기둥(Actor::SimpleCollisionCylinder — Docs/Design/EngineRuntime 39.2절)이 쓴다.
    virtual void CalcBoundingCylinder(double& radius, double& halfHeight) const noexcept;

    // 충돌이 켜져 있는지다(UE IsCollisionEnabled — 기반은 거짓, PrimitiveComponent가 재정의).
    virtual bool IsCollisionEnabled() const noexcept {
        return false;
    }

    // 월드 Transform에서 경계를 계산한다(UE CalcBounds). 기본은 지역 bounds(TryLocalBounds)를
    // world로 옮긴 값이고, 없으면 위치의 점(extent·반지름 0)이다.
    virtual ComponentBounds CalcBounds(const Transform& world) const noexcept;

    // 에셋이 아직 오지 않아 CalcBounds가 크기를 모르는 Component면, 에셋의 지역 bounds를 source에
    // 물어 월드 경계를 bounds에 쓰고 참이다. 그 값은 같은 지역 bounds의 에셋을 읽은 뒤의
    // CalcBounds(world)와 같다. 거짓이면 bounds는 그대로이고 CalcBounds를 쓴다: 에셋을 기다리지
    // 않는다. source가 모르는 에셋은 크기가 없는 것으로 치므로 거짓이거나 CalcBounds와 같은
    // 값이다. 기본은 TryLocalBoundsFromAssets의 값을 world로 옮긴다. 레벨 저장이 스트리밍 행을 적을
    // 때 쓴다(Docs/Design/WorldStreaming 2.5.1절).
    virtual bool TryBoundsFromAssets(const Transform& world, ComponentAssetBoundsSource& source,
                                     ComponentBounds& bounds) const noexcept;

    // 지금 자리의 월드 경계를 TryBoundsFromAssets처럼 구한다. 그 값은 같은 지역 bounds의 에셋을
    // 읽은 뒤의 Bounds()와 같다: 지역 bounds가 있는 Component는 월드 행렬로 옮기므로 TRS로 나눌 수
    // 없는 자리(shear)에서도 회전과 크기를 잃지 않는다. 거짓이면 Bounds()를 쓴다.
    bool TryWorldBoundsFromAssets(ComponentAssetBoundsSource& source,
                                  ComponentBounds& bounds) const noexcept;

    // 월드 행렬이 world일 때의 경계다. 다른 좌표계에서 딱 맞는 상자를 구할 때 쓴다(편집기가
    // 볼륨을 물체의 범위에 맞출 때). 월드 상자를 돌려 쓰면 필요보다 커진다. 아직 읽지 않은 에셋의
    // 크기는 source에 묻는다. 지역 bounds가 없는데 world를 위치, 회전, 크기로 나눌 수 없으면 지금의
    // 월드 상자를 옮긴 더 넓은 상자다.
    //
    // 사용 예(frame에서 본 상자):
    //   const Mat4d toFrame = frame.ToMatrix().TryInverse().Value();
    //   const ComponentBounds local = component.BoundsUnder(component.WorldMatrix() * toFrame,
    //                                                       source);
    ComponentBounds BoundsUnder(const Mat4d& world,
                                ComponentAssetBoundsSource& source) const noexcept;

    // --- 물리 볼륨(Docs/Design/EngineRuntime 35.14절 — UE USceneComponent PhysicsVolume) ---

    // 지금 물리 볼륨(PhysicsVolume Actor)이다. null이면 World 기본 볼륨이다(UE GetPhysicsVolume —
    // 값은 ResolvePhysicsVolume으로 읽는다). shouldUpdatePhysicsVolume일 때 overlap 갱신이 고른다.
    ObjectHandle PhysicsVolumeHandle() const noexcept {
        return physicsVolume_;
    }

    bool ShouldUpdatePhysicsVolume() const noexcept {
        return shouldUpdatePhysicsVolume_;
    }

    // 물리 볼륨을 추적할지다(UE SetShouldUpdatePhysicsVolume). 켜면 다음 overlap 갱신부터
    // 고른다(바로 고르려면 UpdatePhysicsVolume). 이동 컴포넌트가 갱신 대상에 켠다(MovementComponent
    // componentShouldUpdatePhysicsVolume).
    void SetShouldUpdatePhysicsVolume(bool update) noexcept {
        shouldUpdatePhysicsVolume_ = update;
    }

    // 물리 볼륨을 정한다(UE SetPhysicsVolume). notify이고 바뀌면 옛 볼륨 OnActorLeavingVolume(소유
    // Actor) → physicsVolumeChanged → 값 → 새 볼륨 OnActorEnteredVolume 순이다. notify가 아니면
    // 값만 바꾼다. 오류: volume이 null도 이 World의 PhysicsVolume Actor도 아님(TypeMismatch·
    // StaleHandle), World 장부 밖 컴포넌트에 null 아닌 값(InvalidArgument).
    Result<void> SetPhysicsVolume(ObjectHandle volume, bool notify) noexcept;

    // 지금 자리에서 물리 볼륨을 다시 고른다(UE UpdatePhysicsVolume — SceneComponent.cpp:3142).
    // shouldUpdatePhysicsVolume이고 소유 Actor가 Playing일 때만 한다. World 볼륨 목록에서 위치 점이
    // 안에 든 것 가운데 priority가 가장 큰 볼륨이다(UE의 반지름 0 구 overlap과 같은 답 —
    // PrimitiveComponent는 겹침 장부로 재정의한다). overlap 갱신 끝에 불리므로 직접 부를 일은
    // 드물다.
    virtual void UpdatePhysicsVolume(bool notify) noexcept;

    // 물리 볼륨이 바뀌었다(UE PhysicsVolumeChangedDelegate — SetPhysicsVolume의 notify). 인자는 새
    // 볼륨(PhysicsVolume Actor)이고 기본 볼륨이면 빈 참조다.
    //
    // 사용 예:
    //   (void)capsule.physicsVolumeChanged.TryAddLambda(
    //       [](WeakObjectRef<Actor> newVolume) noexcept { ... });
    ROCKS_PROPERTY(Category = "PhysicsVolume", Params = "newVolume")
    Event<WeakObjectRef<Actor>> physicsVolumeChanged;

    // 월드 transform이 바뀌었다(UE USceneComponent::TransformUpdated — Docs/Design/Navigation
    // 2.7.3절). 인자는 바뀐 컴포넌트(자기)다. 부모 바뀜으로 전해진 자손도 각자 낸다. 미루는 이동
    // 범위 안이면 범위 끝 통지 때 낸다. 구독자는 변환 전파 도중에 불린다 — 이동·파괴·구독 바꾸기를
    // 하지 말고 할 일을 미룬다.
    //
    // 사용 예:
    //   (void)root.transformUpdated.TryAddLambda(
    //       [](WeakObjectRef<SceneComponent> moved) noexcept { ... });
    ROCKS_PROPERTY(Category = "Transform", Params = "component")
    Event<WeakObjectRef<SceneComponent>> transformUpdated;

#if ROCKS_WITH_EDITOR_DATA
    // --- 뷰포트 아이콘(Docs/Design/RocksStrata 45.3절 — UE CreateSpriteComponent) ---

    // 이 컴포넌트의 아이콘 텍스처다. null이면 아이콘이 없다(기본). 그려지는 모양이 없는
    // 컴포넌트(라이트·안개 등)가 재정의한다. 값은 타입마다 고정이어야 한다.
    //
    // 사용 예:
    //   AssetId EditorSprite() const noexcept override {
    //       return editor_sprites::PointLight;
    //   }
    virtual AssetId EditorSprite() const noexcept {
        return AssetId{};
    }

    // 지금 상태 때문에 EditorSprite 대신 보일 아이콘이다. null이면 바꾸지 않는다(기본). 값은 언제든
    // 바뀔 수 있고, 바뀌면 RenderVisualizerScene::NotifyVisualizersChanged를 부른다. 아이콘이 없는
    // 컴포넌트에 아이콘을 만들지는 못한다(EditorSprite가 null이면 묻지 않는다).
    virtual AssetId EditorSpriteOverride() const noexcept {
        return AssetId{};
    }

    // 에디터 뷰포트에 그릴 아이콘이다. EditorSpriteOverride, EditorSprite 순서로 먼저고, 없으면 이
    // 컴포넌트가 루트일 때 소유 Actor의 RootEditorSprite다. 둘 다 없으면 null이다.
    AssetId DisplayedEditorSprite() const noexcept;

    // 아이콘에 곱할 색(sRGB)이다. 기본은 흰색(그림 그대로)이다. 라이트가 자기 색으로 재정의한다.
    virtual Color EditorSpriteTint() const noexcept {
        return Color::White();
    }

    // 아이콘과 함께 그릴 방향 화살표(+X)의 색이다. 없으면 화살표가 없다(기본). 방향이 뜻을 갖는
    // 컴포넌트(Directional Light 등)가 재정의한다. 아이콘이 없으면 화살표도 그리지 않는다.
    virtual Optional<Color> EditorArrowColor() const noexcept {
        return {};
    }

    // 에디터 뷰포트에 그릴 화살표 색이다. EditorArrowColor가 먼저고, 없으면 이 컴포넌트가 루트일 때
    // 소유 Actor의 RootEditorArrowColor다.
    Optional<Color> DisplayedEditorArrowColor() const noexcept;

    // 고른 동안 AppendEditorSelectionLines가 불리는 컴포넌트인지다: 아이콘이 있거나
    // HasEditorSelectionLines가 참이다.
    bool ShowsEditorSelectionLines() const noexcept;
#endif

private:
    friend class World;
    // 편입 시험이 장부 밖 그래프를 손상시킨다(Private/LevelGraphTestAccess.h — Tests/ 전용).
    friend struct detail::LevelGraphTestAccess;
    // 범위가 기록을 쌓고 끝낸다(11.3.2절).
    friend class ScopedMovementUpdate;
    // 옮긴 Level 저장이 상대 Transform을 잠시 레벨 좌표로 바꾼다(World/LevelTransformSaveSwap.h —
    // Prefab 16.42절 T5).
    friend class LevelTransformSaveSwap;
    // 레벨 쿠커가 편입하지 않은 사본의 자리와 부착을 고친다(World/LevelEmbed.h).
    friend struct detail::LevelStripAccess;
    // 선언이 사라진 부착 부모의 자식을 편입 전에 다시 붙인다(World/VanishedComponents.h).
    friend class detail::VanishedComponentRelocation;

    // 파괴 직전에 World가 부른다(등록 여부·파생 재정의와 무관). 부모에서 떼고, 남아 있는 자식들을
    // 루트로 만든다(자식의 상대 Transform 유지, 월드 행렬은 다시 계산). 살아남을 자식은
    // World::RehomeChildren이 먼저 옮겼으므로 여기 남은 것은 함께 없어진다.
    void DetachForDestroy() noexcept;
    // 부모가 없어진다. 월드 자리를 지키며 newParent에(null이거나 붙일 수 없으면 루트로) 옮긴다.
    // Mobility를 검사하지 않는다. 떼기는 메모리가 들지 않으므로 언제나 옛 부모에서 떨어진다.
    void LeaveDestroyedParent(ObjectHandle newParent) noexcept;

protected:
    // 재생성 뒤 native handle 옮기기(ScriptRuntime 31장 32.65절 c5d2-D2 표).
    uint32 RemapRegenerationHandles(ActorRegenerationRemap remap, void* user) noexcept override;

#if ROCKS_WITH_EDITOR_DATA
    // EditorSprite 상태(에디터 World이고 아이콘이 있을 때만)를 여기서 만들고 지운다. 파생이 자기
    // 상태를 더하려면 모르는 종류를 이 구현으로 넘긴다.
    bool WantsSystemState(SystemStateKind kind) const noexcept override;
    Result<void> CreateSystemState(SystemStateKind kind) noexcept override;
    void DestroySystemState(SystemStateKind kind) noexcept override;
#endif

    // 자신이나 조상의 Transform·부착이 바뀐 뒤 그 변경 호출이 끝날 때 한 번 불린다(UE
    // OnUpdateTransform — 자신 → 자손 순). Render 시스템 상태는 다시 만들지 않는다: Render 상태를
    // 가진 컴포넌트가 이 hook에서 변환만 보낼 표지를 세운다(UE MarkRenderTransformDirty —
    // Docs/Design/Renderer 23.7절 RS0b4b).
    virtual void OnTransformUpdated() noexcept {
    }

    // 지금 순간 이동으로 옮기는 중이면 그 방식이고, 밖이면 None이다(Docs/Design/PhysicsModule
    // 7.1.10절). 부모가 순간 이동했을 때 불린 자손의 OnTransformUpdated에서도 같다.
    static TeleportMode CurrentMoveTeleport() noexcept;

    // 가시성(visible·hiddenInGame)이 바뀌었다.
    virtual void OnVisibilityChanged() noexcept {
    }

    // 서버가 위치를 정하는 까닭(루트라서, 배치를 받아서) 가운데 하나가 바뀌었다. IsMovedByServer는
    // 그대로일 수 있다. 물리 body를 가진 파생이 운동 종류를 다시 정한다. 떼기 통지가 나갈 수 있다.
    virtual void OnMovedByServerChanged() noexcept {
    }

    // 서버에서 받은 용접 여부다(ApplyReceivedPlacement의 끝). 물리 body를 가진 파생이 따른다.
    virtual void ApplyReceivedWeld(bool welded) noexcept {
        (void)welded;
    }

    // 용접, 부모, socket, 절대 플래그가 바뀐 뒤 부른다. 추적하는 루트면 소유 Actor를, 추적하는
    // component면 자기를 다시 붙은 것으로 적는다(MovedActor::isRelinked). 자리만 바뀐 것으로 적으면
    // 복제가 앞의 부모와 용접을 그대로 보낸다.
    void MarkRelinked() noexcept;

    // 생성자에서 SetReplicateTransform의 클래스 기본값을 정한다(통지 없이).
    void InitializeReplicateTransform(bool replicated) noexcept {
        replicateTransform_ = replicated;
    }

    // 부모에서 떼기 직전(Detach, 다른 부모에 붙이기 — 링크를 바꾸기 전)에 불린다(UE
    // DetachFromComponent의 UnWeldFromParent — PhysicsModule 7.1.23절).
    virtual void OnDetachingFromParent() noexcept {
    }

    // 붙인 뒤(transform 통지 다음) 불린다(UE AttachToComponent의 weld — 7.1.23절).
    virtual void OnAttachedToParent(const AttachmentRules&) noexcept {
    }

    // 붙은 부모의 모양 크기(상자 반 크기, 구와 캡슐의 반지름과 높이)가 바뀌었다. 부모의 변경이
    // 끝난 뒤 직계 자식에만 한 번 불린다. 부모의 모양을 복사해 두는 컴포넌트가 재정의한다. 옮기거나
    // scale이 바뀐 것은 OnTransformUpdated가 알린다. 부모 모양을 쓸 때마다 읽는 컴포넌트는
    // 재정의하지 않아도 된다.
    //
    // 사용 예:
    //   void OnParentShapeChanged() noexcept override {
    //       ResendZoneShape();
    //   }
    virtual void OnParentShapeChanged() noexcept {
    }

    // 직계 자식에게 OnParentShapeChanged를 부른다(ShapeComponent가 크기를 바꾼 뒤 부른다).
    void NotifyChildrenShapeChanged() noexcept;

    // 미룬 모양 크기 효과(EditEffect::Geometry)를 지금 한다. ShapeComponent가 재정의한다.
    virtual void OnGeometryEdited() noexcept {
    }

    // 지금 OnTransformUpdated가 부모의 변경에서 전해진 것인지다(UE EUpdateTransformFlags::
    // PropagateFromParent — 7.1.23절). OnTransformUpdated 안에서만 의미가 있다.
    bool IsTransformUpdateFromParent() const noexcept {
        return transformFromParent_;
    }

    // Render 시스템 상태가 있으면 다시 보내기를 표시한다(실패는 무시 — 다음 변경이 다시 표시한다).
    // 데이터 컴포넌트 setter가 값이 바뀐 뒤 부른다(Docs/Design/EngineRuntime 24.1절).
    void MarkRenderStateDirtyIfPresent() noexcept;

    // 지역 bounds가 있으면 채우고 참이다(기본 거짓 — Shape·메시 계열이 재정의한다). 참이면
    // Bounds()가 TransformComponentBounds(local, WorldMatrix())로 계산한다. 월드 행렬이 TRS로
    // 분해되지 않아도(0 scale 축·shear) 회전·scale을 잃지 않는다(24.3.6절).
    virtual bool TryLocalBounds(ComponentBounds&) const noexcept {
        return false;
    }

    // 에셋을 읽은 뒤 TryLocalBounds가 낼 값을 source에 물어 채우고 참이다(기본 거짓). 에셋을
    // 기다리지 않거나, 읽은 뒤에도 TryLocalBounds가 거짓이거나, source가 모르면 거짓이다.
    virtual bool TryLocalBoundsFromAssets(ComponentAssetBoundsSource&,
                                          ComponentBounds&) const noexcept {
        return false;
    }

    // TryLocalBounds를 옮길 때의 구 반지름 규칙이다(기본 TransformedSphere — 스플라인은 BoxExtent).
    virtual BoundsSphereRule LocalBoundsSphereRule() const noexcept {
        return BoundsSphereRule::TransformedSphere;
    }

    // 이 컴포넌트의 socket Transform(GetSocketTransform 결과)이 바뀌었음을 자식에게 알린다: 자식의
    // 월드 행렬을 무효로 하고 Transform 통지를 보낸다(UE UpdateChildTransforms — SpringArm이 쓴다).
    void NotifyChildSocketsChanged() noexcept;

    // 생성자에서 hiddenInGame 기본값을 정한다(hook·다시 보내기 없이 — Shape 기본값).
    void InitializeHiddenInGame(bool hidden) noexcept {
        hiddenInGame_ = hidden;
    }

    // 생성자에서 absoluteScale 기본값을 정한다(hook·전파 없이 — UE 생성자의 SetUsingAbsoluteScale,
    // Billboard 기본값).
    void InitializeAbsoluteScale(bool absolute) noexcept {
        absoluteScale_ = absolute;
    }

    // 캐시한 bounds를 버린다(다음 Bounds()가 CalcBounds를 다시 부른다 — UE UpdateBounds). 기하
    // 데이터(Shape 크기 등)가 바뀐 setter가 부른다. 물을 때 기하를 다시 만드는 component가 부를 수
    // 있게 const다.
    void InvalidateBounds() const noexcept {
        boundsDirty_ = true;
    }

    // 미룬 편집 효과 중 이 클래스 몫(EditEffect Transform·AbsoluteFlags·Visibility·Geometry
    // 비트)을 지금 한다. 실행 중 API는 setter 직후, 편집·undo는 World::FlushDeferredEditEffects가
    // 부른다. 파생은 자기 비트를 더하고 기반을 부른다.
    void ApplyEditEffects(uint16 effects) noexcept override;

    // 게임 World에서 초기화가 끝났는지다: 등록되어 있고 World가 Game·Tryout이며 소유 Actor가
    // Initialized 이후다(23.3절 이동 검사와 같은 조건 — Spawn·OnAwake 안에서는 거짓).
    bool IsPastGameInitialization() const noexcept;

    // 데이터 변경의 Mobility 검사다(UE AreDynamicDataChangesAllowed — Docs/Design/EngineRuntime
    // 24.2.3절). IsPastGameInitialization이고 Static이면(blockStationary면 Stationary도)
    // InvalidArgument와 Warning 진단 StaticComponentDataChanged다. property는 진단 문구의 필드
    // 이름이다.
    Result<void> CheckDynamicDataChange(const char* property, bool blockStationary) const noexcept;

    // 게임 World 초기화 뒤에는 바꿀 수 없는 데이터의 검사다(Mobility 무관 — 예: 광원
    // affectsWorld). 막으면 InvalidArgument와 Warning 진단 ComponentDataLockedInGame이다.
    Result<void> CheckChangeBeforeGameInitialization(const char* property) const noexcept;

    // 게임 World에서 초기화 뒤 Static·Stationary면 InvalidArgument(Warning 진단)다. action은 진단
    // 문구의 동작 이름이다.
    Result<void> CheckMovable(const char* action) const noexcept;

    // 참이면 루트 transform 통지 뒤의 overlap 갱신을 하지 않고 overlapUpdateSkipped_를 켠다
    // (MoveComponent·ApplyPhysicsTransform이 옮기기를 끝낸 뒤 직접 갱신하는 동안 — PhysicsModule
    // 7.1.11절).
    ROCKS_NATIVE() bool overlapUpdateDeferred_ = false;
    ROCKS_NATIVE() bool overlapUpdateSkipped_ = false;
    // 부모의 변경을 전해 받는 중이다(IsTransformUpdateFromParent).
    ROCKS_NATIVE() bool transformFromParent_ = false;

    // 물리 볼륨을 고를 수 있으면 World다(shouldUpdatePhysicsVolume, World 장부 안, 소유 Actor
    // Playing). 아니면 nullptr다.
    World* PhysicsVolumeWorld() const noexcept;

    // 묶은 이동 갱신 접점(11.3.3절·11.3.5절)이다. 미룬 겹침·hit 목록 길이(기본 0 —
    // PrimitiveComponent가 목록을 갖는다)다.
    virtual void ScopedMovementListSizes(usize& overlaps, usize& hits) const noexcept {
        overlaps = 0;
        hits = 0;
    }

    // 미룬 겹침·hit 목록을 그 길이로 자른다(RevertMove·파괴 — 기본 무동작).
    virtual void TruncateScopedMovementLists(usize overlaps, usize hits) noexcept {
        (void)overlaps;
        (void)hits;
    }

    // 가장 바깥 범위 끝(11.3.5절)이다. 범위 기록은 이미 꺼냈다. 기본은 PropagateScopedMovement 뒤
    // overlap 갱신(자식·물리 볼륨)이다. 미룬 목록을 갖는 재정의는 전파 전에 목록을 꺼낸다 — 전파가
    // 부르는 자손 hook이 같은 컴포넌트에 새 범위를 열 수 있다.
    virtual void CompleteScopedMovement(const ScopedMovementRecord& record) noexcept;

    // 범위 끝 전파다: 월드 transform이 범위 시작과 다르면 범위 이동 방식으로 자기·자손에
    // OnTransformUpdated를 전한다(UE PropagateTransformUpdate(true, None, TeleportType)). overlap을
    // 갱신해야 하면(바뀌었거나 범위 안에서 움직였으면) 참이다.
    bool PropagateScopedMovement(const ScopedMovementRecord& record) noexcept;

    // 지금 범위에 overlap 갱신이 미뤄졌음을 표시한다(UE ForceOverlapUpdate·SetHasMoved). 범위
    // 밖이면 무동작이다.
    void MarkScopedMovementMoved() noexcept;

private:
    // 자신과 자손에 OnTransformUpdated를 부르고 bounds를 표시한 뒤 overlap을 갱신한다(루트 통지 —
    // 7.1.11절). Render 상태는 다시 만들지 않는다(OnTransformUpdated가 변환만 보낸다).
    void NotifyTransformUpdated() noexcept;
    // NotifyTransformUpdated의 전파 몫이다(자식 전파는 overlap을 갱신하지 않는다).
    void PropagateTransformUpdated() noexcept;
    // 링크만 바꾼다(검사·규칙 계산 뒤).
    Result<void> LinkParent(ObjectHandle parent, StringView socket) noexcept;
    // current(월드 값)를 지키는, target(새 부모 socket의 월드 값) 아래의 상대 값이다. rules가
    // KeepWorld인 성분만 바꾼다. 부모 scale에 0이 있어 나타낼 수 없으면 InvalidArgument다.
    Result<Transform> KeepWorldRelative(const Transform& current, const Transform& target,
                                        const AttachmentRules& rules) const noexcept;
    void ApplyVisibility(bool visible, bool hidden, bool setVisible, bool propagate) noexcept;
    // 가시성이 바뀐 뒤의 효과(Render 상태 dirty·OnVisibilityChanged)다.
    void NotifyVisibilityChanged() noexcept;

    // 자기 배치(상대 변환, 부모, socket, 절대 플래그)를 쓴 뒤 부른다. 추적하면 적고, 자기와 자손의
    // 월드 행렬을 다시 계산하게 한다.
    void MarkDirty() noexcept {
        if (placementTracking_ != ActorTransformTracking::None ||
            TransformTracking() != ComponentTransformTracking::None || IsMovedByServer()) {
            OnPlacementMarked(false);
        }

        InvalidateWorld();
    }

    // 자기와 자손의 월드 행렬을 다시 계산하게 한다. 부모가 바뀐 것을 전할 때는 이것만 부른다.
    void InvalidateWorld() noexcept;
    // 배치가 바뀐 것을 World에 적는다(SceneComponentPlacement.cpp). fromParent면 부모가 움직였다.
    void OnPlacementMarked(bool fromParent) noexcept;
    // 배치를 추적하는 루트면 소유 Actor를 움직인 것으로 적는다(World::MarkActorMoved).
    void MarkOwnerMoved() noexcept;
    // reason은 아래 두 까닭 가운데 하나다. 바뀌면 OnMovedByServerChanged를 부른다.
    void SetMovedByServer(bool& reason, bool moved) noexcept;
    // 부모와의 링크를 끊는다. 상대 변환은 그대로다. 부모가 있을 때만 부른다.
    void UnlinkParent() noexcept;
    // 소유 Actor의 루트면 부모가 바뀌었음을 Actor 관찰자에게 알린다.
    void NoteParentChanged() noexcept;
    // 링크를 바꾼 뒤 상대 변환을 쓰고 알린다. 앵커는 앞 부모의 것이라 버린다.
    void WritePlacement(const Transform& relative) noexcept;
    // 묶은 이동 갱신 범위 기록(11.3.2절)이다. Begin은 새 깊이(실패하면 0)를 돌려주고 serial에 범위
    // 번호를 쓴다. 나머지는 (깊이, 번호)가 지금 기록과 맞을 때만 그 기록을 쓴다.
    usize BeginScopedMovement(uint64& serial) noexcept;
    // 미룬 transform 통지의 이동 방식(t_moveTeleport)을 지금 범위에 올린다(큰 쪽).
    void RecordScopedMovementTeleport() noexcept;
    void EndScopedMovement(usize depth, uint64 serial) noexcept;
    // 가장 안쪽 범위(depth)의 RevertMove다(11.3.6절). deferring이 아니면 Immediate 범위다.
    void RevertScopedMovement(usize depth, uint64 serial, const Transform& relative,
                              ObjectHandle parent, const Transform& initialWorld) noexcept;
    bool ScopedMovementHasMoved(usize depth, uint64 serial) const noexcept;
    TeleportMode ScopedMovementTeleport(usize depth, uint64 serial) const noexcept;
    // 깊이 depth 기록이 있고 번호가 serial인지다(파괴가 비웠거나 같은 깊이에 새 범위면 거짓).
    bool ScopedMovementMatches(usize depth, uint64 serial) const noexcept;
    // CalcBounds에 넘기는 월드 Transform이다. TRS로 나눌 수 없으면 위치만 든다.
    Transform BoundsTransform() const noexcept;
    // 월드 위치·회전·scale 성분이다(범위 시작 값과 비교하는 UE FTransform).
    Transform WorldTransformComponents() const noexcept;
    // 월드 transform 성분이 initial과 SmallNumber 안에서 다른지다(UE FTransform::Equals).
    bool WorldTransformDiffers(const Transform& initial) const noexcept;
    // 자식의 overlap을 갱신한다(UpdateOverlaps의 자식 몫).
    void UpdateChildOverlaps(World& world) noexcept;
    // relativeTransform·절대 플래그·가시성 setter의 Apply다. 쓰기 borrow·통지 묶음 안에서
    // 불리므로 다른 객체·사용자 콜백을 건드리지 않고 미룬 편집 효과만 표시한다(WorldEditing 3.1절
    // 3항). relativeTransform 값이 Transform::IsValid가 아니면 경고 로그를 남긴다(편집 경로는
    // 받는다 — 3.1절 4항).
    void OnRelativeTransformAssigned() noexcept;
    void OnAbsoluteAssigned() noexcept;
    void OnVisibilityAssigned() noexcept;
    void OnMobilityAssigned() noexcept;
    // 이 컴포넌트의 시스템 상태를 지금 Mobility로 다시 만든다(등록돼 있을 때만).
    void RecreateForMobility() noexcept;
    void OnReplicateTransformAssigned() noexcept {
        OnReplicationAssigned();
    }

#if ROCKS_WITH_EDITOR_DATA
    // 편집 경로의 상태 검사다(WorldEditing 3.1절 5항): Tryout·게임 World에서 시작한 Static·
    // Stationary Component의 변환·절대 플래그 편집을 거부한다(편집 World는 허용 — CheckMovable과
    // 같은 규칙).
    Result<void> BeforeEdit(const EditChange& change) noexcept;
#endif
    // 부모 frame(앵커 frame × 앵커 × 부모 기준 socket Transform × 부모 월드) 행렬이다. 부모·앵커가
    // 없으면 단위다.
    Mat4d ParentFrameMatrix() const noexcept;
    // 상대 Transform이 relative일 때의 월드 행렬이다. parentFrame은 ParentFrameMatrix()다.
    Mat4d ComposeWorldMatrix(const Transform& relative, const Mat4d& parentFrame) const noexcept;
    // 앵커다(anchored_가 아니거나 World 밖이면 단위).
    Transform AnchorTransform() const noexcept;
    // 앵커 frame의 성분별 합성이다(FrameScale·FrameQuaternion용 — 없으면 단위).
    Transform AnchorFrameComponents() const noexcept;
    // 부모 frame이 단위가 아닐 수 있다(부모 또는 앵커가 있고 World 장부 안).
    bool HasParentFrame() const noexcept {
        return (!parent_.IsNull() || anchored_) && HasWorld();
    }

    // 앵커를 지운다(부착이 바뀔 때 — 앵커는 그때의 부모 frame 앞 값이다).
    void DropAnchor() noexcept;
    // 부모 frame scale(부모 월드 scale × socket scale × 앵커 scale)이다. 부모·앵커가 없으면 1이다.
    Vec3d FrameScale() const noexcept;
    // 부모 frame 회전(부모 회전 × socket 회전 × 앵커 회전)이다. 부모·앵커가 없으면 단위다.
    Quatd FrameQuaternion() const noexcept;
    Result<void> AddChild(ObjectHandle child) noexcept;
    void RemoveChild(ObjectHandle child) noexcept;

    // 상대 Transform이다. ReadOnly를 유지하고 setter를 둔다(Docs/Design/WorldEditing.ko.md 3.1절 —
    // 리플렉션·경로 쓰기·EditField·undo가 setter·Apply를 지난다). 실행 중 API
    // SetRelativeTransform은 검사(무효 값·Mobility 거부) 뒤 같은 setter를 부른다(통지 지점 하나 —
    // WE-D7·WE-D16). 편집 경로는 무효 값을 받고 미룬 효과 적용(ApplyEditEffects)이 경고를
    // 남긴다(UE와 같다 — WE-D8), Mobility 검사는 BeforeEdit다.
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "OnRelativeTransformAssigned",
                   Name = "relativeTransform", ScriptReadOnly, Edit, Category = "Transform",
                   Help = "Location, rotation and scale relative to the attach parent.")
    Transform relative_;
    ROCKS_SETTER(AssignRelativeTransform, relative_)
    // 월드 행렬 캐시다(Component::world_를 가리지 않게 worldMatrix_라 한다).
    ROCKS_NATIVE() mutable Mat4d worldMatrix_;
    ROCKS_NATIVE() mutable bool worldDirty_ = true;
    ROCKS_NATIVE() uint32 teleportCount_ = 0;
    // EditorSprite 상태의 렌더 장면 항목이다. 만들고 지우는 코드는 에디터 데이터 빌드에만 있고,
    // 다른 빌드에서는 늘 비어 있다(리플렉션 선언은 조건 블록 안에 둘 수 없다 — RMC2501).
    ROCKS_NATIVE() RenderVisualizerSlot editorSprite_;
    // World 앵커 표에 항목이 있다(World::SetComponentAnchor — 월드 행렬 계산이 표를 볼지).
    ROCKS_NATIVE() bool anchored_ = false;
    ROCKS_NATIVE() ObjectHandle parent_;
    // parent_에서 유도되는 값이다(UE AttachChildren처럼 Transient — 편입이 다시 만든다).
    ROCKS_NATIVE() Array<ObjectHandle> children_;
    // 부착 부모·socket이다(영속 — 23.3절 CR3, 편입이 계층을 복원한다). parent_와 같은 값이다.
    ROCKS_PROPERTY(ReadOnly, Name = "attachParent", ScriptReadOnly)
    WeakObjectRef<SceneComponent> attachParent_;
    ROCKS_PROPERTY(ReadOnly, Name = "attachSocket") String attachSocket_;
    // 절대 플래그다(편집·경로 쓰기는 setter — Apply가 변환 전파를 미룬다, 실행 중 API SetAbsolute는
    // 검사 뒤 같은 setter를 부른다. WorldEditing 3.2절).
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "OnAbsoluteAssigned", Name = "absoluteLocation",
                   ScriptReadOnly, Edit, Advanced, Category = "Transform",
                   Help = "Treat the relative location as a world location.")
    bool absoluteLocation_ = false;
    ROCKS_SETTER(AssignAbsoluteLocation, absoluteLocation_)
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "OnAbsoluteAssigned", Name = "absoluteRotation",
                   ScriptReadOnly, Edit, Advanced, Category = "Transform",
                   Help = "Treat the relative rotation as a world rotation.")
    bool absoluteRotation_ = false;
    ROCKS_SETTER(AssignAbsoluteRotation, absoluteRotation_)
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "OnAbsoluteAssigned", Name = "absoluteScale", Edit,
                   Advanced, Category = "Transform",
                   Help = "Treat the relative scale as a world scale.", ScriptReadOnly)
    bool absoluteScale_ = false;
    ROCKS_SETTER(AssignAbsoluteScale, absoluteScale_)
    // 편집 명령(EditCommands::SetProperty)은 이 값을 쓸 때 부모와 자식의 값도 함께 맞춘다.
    // 되돌리기가 값을 쓸 때도 setter의 Apply가 시스템 상태를 다시 만든다(WorldEditing 3.1절 6항).
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "OnMobilityAssigned", Name = "mobility",
                   ScriptReadOnly, Edit, Category = "Mobility",
                   Help = "Whether the component can move after the world starts. Static and "
                          "Stationary components cannot move in a game world.")
    ComponentMobility mobility_ = ComponentMobility::Movable;
    ROCKS_SETTER(AssignMobility, mobility_)
    // 가시성이다(편집·경로 쓰기는 setter — Apply가 Render 상태·OnVisibilityChanged를 미룬다, 실행
    // 중 API SetVisibility·SetHiddenInGame은 같은 setter를 부른다).
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "OnVisibilityAssigned", Name = "visible",
                   ScriptReadOnly, Edit, Category = "Rendering",
                   Help = "Whether the component is rendered.")
    bool visible_ = true;
    ROCKS_SETTER(AssignVisible, visible_)
    ROCKS_PROPERTY(
        ReadOnly, Notify, Apply = "OnVisibilityAssigned", Name = "hiddenInGame", ScriptReadOnly,
        Edit, Category = "Rendering",
        Help = "Hide the component in game worlds while keeping it visible in the editor.")
    bool hiddenInGame_ = false;
    ROCKS_SETTER(AssignHiddenInGame, hiddenInGame_)
    // 배치의 복제 설정이다(설정 자체는 복제하지 않는다). 실행 중 API는 SetReplicateTransform이다.
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "OnReplicateTransformAssigned",
                   Name = "replicateTransform", ScriptReadOnly, Edit, Advanced,
                   Category = "Replication", DisplayName = "Replicate Component Movement",
                   Help = "Sends the location and rotation of the component while it replicates.")
    bool replicateTransform_ = true;
    ROCKS_SETTER(AssignReplicateTransform, replicateTransform_)
    ROCKS_NATIVE() Vec3d velocity_;
    // 물리 볼륨 추적(35.14절)이다. 볼륨은 영속하지 않는다(UE Transient weak pointer).
    ROCKS_PROPERTY(Name = "shouldUpdatePhysicsVolume", Edit, Advanced, Category = "Physics",
                   Help = "Track the physics volume this component is in. Movement components "
                          "use it for swimming and volume terminal velocity.")
    bool shouldUpdatePhysicsVolume_ = false;
    ROCKS_NATIVE() ObjectHandle physicsVolume_;
    ROCKS_NATIVE() mutable ComponentBounds bounds_;
    ROCKS_NATIVE() mutable bool boundsDirty_ = true;
    // 미루는 묶은 이동 갱신 범위 기록(깊이 순 — 11.3.2절)이다. 파괴 때 비운다.
    ROCKS_NATIVE() Array<ScopedMovementRecord> scopedMovements_;
    // 마지막으로 연 범위 번호다(11.3.2절).
    ROCKS_NATIVE() uint64 scopedMovementSerial_ = 0;
    // 정리가 시작돼 자식을 더 받지 않는다(World::RehomeChildren). LinkParent가 Destroyed로
    // 거부한다.
    ROCKS_NATIVE() bool closedToChildren_ = false;
    // 이 component가 추적하는 Actor의 루트일 때만 None이 아니다(World::TrackActorTransform).
    ROCKS_NATIVE() ActorTransformTracking placementTracking_ = ActorTransformTracking::None;
    // 서버가 위치를 정하는 까닭이다. 서버가 옮기는 Actor의 루트라서와, 자기 배치를 받아서다. 따로
    // 켜지고 꺼지므로 하나로 합치지 않는다.
    ROCKS_NATIVE() bool rootMovedByServer_ = false;
    ROCKS_NATIVE() bool partMovedByServer_ = false;
    // 엔진이 서버의 뜻대로 옮기는 중이다.
    ROCKS_NATIVE() bool placedByEngine_ = false;
};

} // namespace rocks
