#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Math/Vector3.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Meta/Annotations.h>
#include <ProceduralMesh/RuntimeCollisionShape.h>
#include <WorldIntegration/Components/MeshComponent.h>

namespace rocks {

class PhysicsScene;
class RuntimeCollisionCookSubsystem;

// 실행 중에 바뀌는 메시로 충돌하는 컴포넌트의 기반이다(Docs/Design/DynamicMesh 4.3·4.6·6.5절).
// ProceduralMeshComponent와 DynamicMeshComponent가 상속한다. 파생 클래스는 지금 메시의 충돌 형상을
// 만드는 법만 알려 주고, 이 클래스가 형상을 body에 넣고, 위치만 바뀌면 정점만 보내고, 큰 형상을
// 작업 스레드에 맡긴다.
//
// 새 컴포넌트를 만들 때: 아래 두 순수 가상 함수와 NumMaterials를 쓰고, 메시를 바꾼 뒤
// UpdateCollisionShape를 부른다. 메시가 필드로 바뀌는 자리(Apply)에서는 DropCollisionShape를 부르고
// Rebuild 편집 효과를 미룬다.
//
// 오류: 충돌 형상을 만들지 못한 것은 오류가 아니다. 앞 형상이 남고 Warning으로 알린다. 물리가
// 형상을 거부하면 body 없이 두고 Error로 알린다.
//
// 스레드: World의 게임 스레드 전용이다.
ROCKS_CLASS(Abstract)
class ROCKS_PROCEDURALMESH_API RuntimeCollisionMeshComponent : public MeshComponent {
    ROCKS_GENERATED_BODY()

public:
    explicit RuntimeCollisionMeshComponent(Allocator& allocator) noexcept
        : MeshComponent(allocator), allocator_(&allocator) {
    }

    // 충돌 형상을 작업 스레드에서 만든다(기본 거짓 — UE bUseAsyncCooking). 게임과 Tryout
    // World에서만 듣는다. 켜면 메시의 삼각형이나 볼록체를 바꾼 뒤 몇 프레임 동안 앞 형상으로
    // 충돌하고, 처음 만들 때는 충돌이 없다. 등록할 때 이미 있던 메시는 바로 만든다. 끄면 기다리던
    // 것을 바로 만든다.
    ROCKS_FUNCTION(ScriptCallable) void SetUseAsyncCooking(bool enabled) noexcept;

    ROCKS_FUNCTION(ScriptCallable, Pure) bool UsesAsyncCooking() const noexcept {
        return useAsyncCooking_;
    }

    // 지금 충돌이 앞 형상이고 새 형상을 만드는 중이다. 만들지 못하면 Warning을 남기고 앞 형상을 둔
    // 채 거짓이 된다.
    //
    // 사용 예(새로 판 길이 준비된 뒤에 문을 연다):
    //   if (!mesh.IsCollisionPending()) { OpenGate(); }
    ROCKS_FUNCTION(ScriptCallable, Pure) bool IsCollisionPending() const noexcept {
        return cookState_ != CookState::Idle;
    }

    // 기다리는 충돌을 이 스레드에서 바로 만든다. 기다리는 것이 없으면 아무 일도 하지 않는다.
    //
    // 사용 예(캐릭터를 방금 만든 바닥으로 옮기기 전에):
    //   mesh.BuildPendingCollision();
    void BuildPendingCollision() noexcept;

    Result<void> BuildBodyGeometry(BodyGeometry& geometry) const noexcept override;

protected:
    // 메시를 바꾼 뒤 충돌에서 다시 만들 것이다.
    enum class CollisionChange : uint8 {
        // 충돌 원소가 그대로다. 삼각형을 충돌에 넣지 않은 메시를 바꾼 때도 이것이다.
        None,
        // 삼각형 메시 원소의 정점 위치만 바뀌었다. 정점의 수와 차례, 면, 면의 재질 슬롯은 그대로다.
        Vertices,
        // 그 밖의 모든 변경이다.
        Shape
    };

    // 지금 메시의 충돌 원소를 shape.elements에 더한다. 삼각형 메시 원소는 많아야 하나이고 마지막에
    // 두며, BodyShapeElement::DeformableTriangleMesh로 만든다(다른 것은 정점만 보낼 수 없다).
    // 삼각형의 재질 슬롯은 shape.slotCount(부를 때의 NumMaterials)보다 작아야 한다. 충돌할 것이
    // 없으면 더하지 않는다. 원소의 메모리는 shape.elements의 allocator에서 받는다. 작업 스레드도 이
    // 형상을 읽으므로 이 컴포넌트의 값을 가리키면 안 된다. 오류: 할당 실패, Overflow.
    virtual Result<void> BuildCollisionShape(RuntimeCollisionShape& shape) const noexcept = 0;
    // 삼각형 메시 원소의 정점을 BuildCollisionShape와 같은 차례로 더한다. 오류: 위와 같다.
    virtual Result<void> AppendCollisionVertices(Array<Vec3d>& vertices) const noexcept = 0;

    // 메시를 바꾼 뒤 충돌을 맞춘다. 이 동안 겹침 이벤트를 받은 코드가 메시를 다시 바꾸거나 등록을
    // 풀 수 있다.
    void UpdateCollisionShape(CollisionChange change) noexcept;
    // 부탁했지만 아직 시작하지 않은 비동기 충돌을 거두고, 거둔 것을 준다. 없으면 None이다. 이미
    // 도는 작업은 그대로 끝나서 들어간다. 충돌 갱신을 미루기 시작하는 파생 클래스가 부르고, 받은
    // 것을 나중에 UpdateCollisionShape에 넘긴다.
    CollisionChange WithdrawCollisionUpdate() noexcept;

    // 형상을 만들지 못해 body가 앞 형상을 쓰고 있다. UpdateCollisionShape(Shape)가 다시 만들어
    // 본다.
    bool IsBodyShapeStale() const noexcept {
        return bodyShapeStale_;
    }

    // 작업 스레드가 형상을 만들고 있다. 그동안 메시를 바꿔도 그 형상에는 들어가지 않는다.
    bool IsCollisionCooking() const noexcept {
        return cookState_ == CookState::Running;
    }

    // 작업의 결과(실패도)를 처리한 뒤에 부른다. 새 형상은 CurrentCollisionShape다. 작업이 도는
    // 동안의 변경을 새 형상과 견주어 정하는 파생 클래스가 재정의한다. 기본은 아무 일도 하지 않는다.
    virtual void OnCollisionCookFinished() noexcept {
    }

    // 충돌 메시에 hit의 UV를 두는지다(PhysicsSettings::supportUvFromHitResults — Docs/Design/
    // PhysicsModule 14.11절). World 밖이면 거짓이다.
    bool SupportsHitUvs() const noexcept;

    // 기다리던 작업과 앞 형상을 버린다. 다음에 body를 만들 때 지금 값으로 만든다.
    void DropCollisionShape() noexcept;
    // body가 쓰는 형상이다. 메시를 바꾼 뒤 새 형상을 기다리는 동안에는 앞 형상이다. 없으면 지금
    // 값으로 만든다. 첫 작업을 기다리거나 만들지 못하면 null이다.
    const RuntimeCollisionShape* BodyCollisionShape() const noexcept;

    // 위와 같고, 없을 때 만들지 않는다. 바뀐 메시를 body의 형상과 견줄 때 쓴다.
    const RuntimeCollisionShape* CurrentCollisionShape() const noexcept {
        return collisionShape_.Get();
    }

    Result<void> OnRegister() noexcept override;
    void OnUnregister() noexcept override;
    BodyMaterial FallbackBodyMaterial() const noexcept override;
    Result<void> BuildTriangleMaterials(Array<BodyMaterial>& out) const noexcept override;
    void ApplyEditEffects(uint16 effects) noexcept override;
    // 물리가 형상을 거부해도 등록은 성공한다. Error를 남기고 body 없이 둔다.
    Result<void> CreateSystemState(SystemStateKind kind) noexcept override;

private:
    friend class RuntimeCollisionCookSubsystem;

    enum class CookState : uint8 {
        Idle,
        // 하위 시스템이 다음 갱신에 작업을 보낸다.
        Queued,
        Running
    };

    // 충돌 형상을 지금 값으로 다시 만든다. 비동기면 작업을 부탁한다.
    void RefreshCollision() noexcept;
    // 기다리던 작업을 버리고 충돌 형상을 바로 다시 만든다.
    void BuildCollisionNow() noexcept;
    // body를 collisionShape_로 바꾼다. 없으면 지금 값으로 만든다. body가 새 형상을 받지 못하고 앞
    // 형상을 그대로 쓰면 previous로 되돌린다.
    void ApplyCollisionShape(SharedPtr<RuntimeCollisionShape>&& previous) noexcept;
    // 형상을 버리고, 앞 body에 대해 적어 둔 것도 지운다. body를 처음부터 다시 만들 때 쓴다.
    void ResetCollision() noexcept;
    // 삼각형은 그대로이고 위치만 바뀐 충돌 메시에 새 정점을 보낸다.
    void MoveCollisionVertices() noexcept;
    Result<void> SendCollisionVertices(PhysicsScene& scene) noexcept;
    bool HasWeldedParts() noexcept;
    // 지금 값으로 만든 형상이다. 충돌할 것이 없으면 원소가 없다.
    Result<SharedPtr<RuntimeCollisionShape>>
    MakeCollisionShape(Allocator& allocator) const noexcept;
    // collisionShape_가 없으면 지금 값으로 만든다. 첫 작업을 기다리는 동안은 만들지 않는다.
    Result<void> EnsureCollisionShape() const noexcept;

    // 아래 넷은 RuntimeCollisionCookSubsystem과 주고받는다.
    // 비동기로 만들 수 있으면 작업을 부탁한다. 아니면 거짓이고 기다리던 작업도 버린다.
    bool QueueCook() noexcept;

    bool WaitsForCook() const noexcept {
        return cookState_ == CookState::Queued;
    }

    // 작업을 보냈다. 결과를 가릴 번호를 준다.
    uint32 StartCook() noexcept;
    // 작업이 끝났다. error가 None이면 shape로 바꾼다.
    void FinishCook(uint32 ticket, ErrorCode error,
                    SharedPtr<RuntimeCollisionShape>&& shape) noexcept;
    void ReportCookFailure(ErrorCode error) noexcept;
    // useAsyncCooking의 Apply다.
    void OnAsyncCookingAssigned() noexcept;

    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "OnAsyncCookingAssigned", Name = "useAsyncCooking",
                   Edit, Category = "Collision",
                   Help = "Builds the collision on a worker thread while the game runs, so large "
                          "changes do not stall a frame. The previous collision stays until the "
                          "new one is ready.")
    bool useAsyncCooking_ = false;
    ROCKS_SETTER(AssignUseAsyncCooking, useAsyncCooking_)

    // 형상과 임시 배열의 메모리다. 컴포넌트를 만든 allocator다.
    ROCKS_NATIVE() Allocator* allocator_;
    // body가 쓰는 형상이다. 새 형상을 만드는 동안에는 앞 형상이다. 없으면 지금 값으로 만든다.
    ROCKS_NATIVE() mutable SharedPtr<RuntimeCollisionShape> collisionShape_;
    ROCKS_NATIVE() CookState cookState_ = CookState::Idle;
    // 작업이 도는 동안 바뀐 것이다. 끝난 뒤 그만큼 다시 만든다.
    ROCKS_NATIVE() CollisionChange cookChange_ = CollisionChange::None;
    // 마지막으로 보내거나 버린 작업의 번호다.
    ROCKS_NATIVE() uint32 cookTicket_ = 0;
    // 작업이 실패했다고 알렸다. 성공할 때까지 다시 알리지 않는다.
    ROCKS_NATIVE() bool cookFailed_ = false;
    // body가 지금 삼각형과 다른 앞 형상을 가지고 있다. 정점만 보낼 수 없다.
    ROCKS_NATIVE() bool bodyShapeStale_ = false;
    // 정점 보내기가 실패한 채다. 성공할 때까지 다시 알리지 않는다.
    ROCKS_NATIVE() bool vertexMoveFailed_ = false;
    // 물리가 형상을 거부했다고 알렸다. body가 생기면 지운다.
    ROCKS_NATIVE() bool bodyRejected_ = false;
    // body에 형상을 넣은 횟수다.
    ROCKS_NATIVE() uint32 bodyRefreshes_ = 0;
};

} // namespace rocks
