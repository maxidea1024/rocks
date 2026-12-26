#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Color.h>
#include <Core/Math/Vector2.h>
#include <Core/Math/Vector3.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Meta/Annotations.h>
#include <ProceduralMesh/ProceduralCollisionConvex.h>
#include <ProceduralMesh/ProceduralMeshSection.h>
#include <ProceduralMesh/ProceduralMeshStreams.h>
#include <ProceduralMesh/ProceduralMeshTangent.h>
#include <WorldIntegration/Components/MeshComponent.h>

namespace rocks {

class PhysicsScene;
class ProceduralMeshCookSubsystem;

namespace detail {
struct ProceduralCollisionShape;
} // namespace detail

// 게임 코드가 넣은 정점과 삼각형을 그리고 그것으로 충돌하는 메시 컴포넌트다(UE
// UProceduralMeshComponent — Docs/Design/DynamicMesh 4장). 메시는 번호가 붙은 구간으로 나뉘고, 구간
// 번호가 머티리얼 슬롯 번호다(SetMaterial).
//
// 그리기: 구간의 모양을 바꾸면 그 프레임에 새 모양으로 바뀐다. 새로 쓰는 머티리얼의 셰이더를
// 기다리는 동안은 앞 모양을 그린다. 길이가 0이거나 유한하지 않은 법선과
// 접선은 고쳐 그리고 Warning을 한 번 남긴다. 저장한 값은 그대로다.
//
// 충돌: collisionEnabled인 구간의 삼각형이 메시 충돌 하나가 되고, AddCollisionConvexMesh로 넣은
// 볼록체가 단순 충돌이 된다. 물리로 움직이는 body는 삼각형으로 부딪칠 수 없으므로, 움직이려면
// 볼록체를 넣는다.
//
// 갱신: UpdateMeshSection은 삼각형을 그대로 두고 정점만 바꾼다. 그릴 때는 그 구간의 정점만 GPU로
// 보낸다. 충돌이 켜진 구간의 위치를 바꾸면 충돌 메시와 navmesh도 따라간다. 프레임마다 바꾸는 메시는
// SetCanEverAffectNavigation(false)로 navmesh 다시 만들기를 끈다. 정점 수나 삼각형이 바뀌면
// CreateMeshSection을 쓴다.
//
// 큰 메시: 충돌 형상을 만드는 데 오래 걸리면 SetUseAsyncCooking(true)로 작업 스레드에 맡긴다. 끝날
// 때까지 앞 형상으로 충돌한다.
//
// 값은 World와 함께 저장된다. 네트워크로는 보내지 않는다(UE와 같다).
//
// 사용 예(갱도의 벽을 새로 판 모양으로 바꾼다):
//   auto tunnel = world.AddComponent<ProceduralMeshComponent>(actor);
//   world.With<ProceduralMeshComponent>(tunnel.Value(), [&](ProceduralMeshComponent& mesh) noexcept
//   {
//       ProceduralMeshStreams streams;
//       streams.positions = wall.positions.View();
//       streams.normals = wall.normals.View();
//       return mesh.CreateMeshSection(0, streams, wall.indices.View(), true);
//   });
//
// 오류: 번호가 음수이거나 MaxMaterialSlots 이상이면 InvalidArgument, 없는 구간을 바꾸면 NotFound,
// 할당 실패 OutOfMemory. 필드 통지를 낼 수 없는 문맥이면 그 오류다. 실패하면 값은 그대로다. 충돌
// 형상을 만들지 못한 것은 오류가 아니다: 값은 바뀌고 앞 형상이 남으며 Warning으로 알린다. 그릴
// 메시를 만들지 못해도 값은 바뀐다: 다음에 바꿀 때까지 그리지 않고 Error로 알린다.
//
// 스레드: World의 게임 스레드 전용이다.
ROCKS_CLASS(DisplayName = "Procedural Mesh", Category = "Rendering")
class ROCKS_PROCEDURALMESH_API ProceduralMeshComponent : public MeshComponent {
    ROCKS_GENERATED_BODY()

public:
    // 볼록체의 최대 수다. body가 받는 원소 수(BodyGeometryMaxElements)에서 삼각형 몫 하나를 뺐다.
    static constexpr usize MaxCollisionConvexes = 65534;

    explicit ProceduralMeshComponent(Allocator& allocator) noexcept;

    // --- 구간 ---

    // 구간을 만들거나 통째로 바꾼다(UE CreateMeshSection). 번호가 구간 수를 넘으면 사이를 빈
    // 구간으로 채운다. 만든 구간은 보인다. 배열의 규칙과 오류는 BuildProceduralSection이고, 버린
    // 삼각형이 있으면 Warning이다.
    Result<void> CreateMeshSection(int32 index, const ProceduralMeshStreams& streams,
                                   Span<const uint32> indices,
                                   bool collisionEnabled = false) noexcept;
    // 있는 배열만 정점에 덮어쓴다(UE UpdateMeshSection). 배열의 규칙은 UpdateProceduralSection이다.
    Result<void> UpdateMeshSection(int32 index, const ProceduralMeshStreams& streams) noexcept;
    // 구간의 위치·삼각형·UV0으로 법선과 접선을 다시 계산해 넣는다(UE CalculateTangentsForMesh를
    // 부르고 다시 만드는 일). 규칙은 CalculateMeshTangents다.
    //
    // 사용 예(파도 모양으로 정점을 옮긴 뒤):
    //   if (mesh.UpdateMeshSection(0, moved)) { (void)mesh.RecalculateMeshSectionTangents(0); }
    ROCKS_FUNCTION(ScriptCallable)
    Result<void> RecalculateMeshSectionTangents(int32 index) noexcept;
    // 구간을 빈 기본값으로 되돌린다. 뒤 구간의 번호는 그대로다(UE ClearMeshSection).
    ROCKS_FUNCTION(ScriptCallable) Result<void> ClearMeshSection(int32 index) noexcept;
    ROCKS_FUNCTION(ScriptCallable) Result<void> ClearAllMeshSections() noexcept;
    // 그리기만 끄고 켠다. 충돌은 그대로다(UE와 같다).
    ROCKS_FUNCTION(ScriptCallable)
    Result<void> SetMeshSectionVisible(int32 index, bool visible) noexcept;
    // 없는 번호면 거짓이다.
    ROCKS_FUNCTION(ScriptCallable, Pure) bool IsMeshSectionVisible(int32 index) const noexcept;

    usize NumSections() const noexcept {
        return sections_.Size();
    }

    // 없는 번호면 null이다. 다음에 구간을 바꿀 때까지만 쓸 수 있다.
    const ProceduralMeshSection* MeshSection(int32 index) const noexcept;
    // 구간을 section의 사본으로 바꾼다(UE SetProcMeshSection). 유한하지 않은 위치와 범위 밖 정점
    // 번호는 InvalidArgument다. section은 이 컴포넌트의 구간이어도 된다.
    Result<void> SetMeshSection(int32 index, const ProceduralMeshSection& section) noexcept;

    Span<const ProceduralMeshSection> MeshSections() const noexcept {
        return sections_.View();
    }

    // 구간에 정점이 있고 위치와 정점 번호가 온전하다. 온전하지 않은 구간은 경계와 충돌에서 빠진다.
    // 저장한 파일이 깨졌을 때만 생긴다. 빈 구간과 없는 번호도 거짓이다.
    bool IsSectionUsable(usize index) const noexcept;

    // 모든 구간과 볼록체를 한 번에 바꾼다. 충돌 형상도 한 번만 다시 만든다. 온전하지 않은 구간과
    // 볼록체는 Error를 남기고 충돌과 경계에서 뺀다. 구간이 MaxMaterialSlots보다 많거나 볼록체가
    // MaxCollisionConvexes보다 많으면 CapacityExceeded다. 실패하면 두 인자도 그대로다.
    //
    // 사용 예(미리 계산한 동굴을 넣는다):
    //   mesh.ReplaceContents(Move(cave.sections), Move(cave.convexes));
    Result<void> ReplaceContents(Array<ProceduralMeshSection>&& sections,
                                 Array<ProceduralCollisionConvex>&& convexes) noexcept;

    // 구간이나 볼록체를 바꿀 때마다 커지는 번호다. 내용을 읽어 오래 계산한 뒤 그사이에 바뀌었는지
    // 볼 때 쓴다. 저장하지 않는다.
    uint64 ContentRevision() const noexcept {
        return contentRevision_;
    }

    // --- 볼록 충돌 ---

    // 볼록체를 더한다(UE AddCollisionConvexMesh). 점이 넷보다 적거나 65535보다 많거나 유한하지
    // 않거나 한 평면에 모여 있으면 InvalidArgument다. 65534개까지 둔다(넘으면 CapacityExceeded).
    Result<void> AddCollisionConvexMesh(Span<const Vec3> points) noexcept;
    ROCKS_FUNCTION(ScriptCallable) Result<void> ClearCollisionConvexMeshes() noexcept;
    // 모두 바꾼다. convexes는 이 컴포넌트의 배열이어도 된다.
    Result<void> SetCollisionConvexMeshes(Span<const ProceduralCollisionConvex> convexes) noexcept;

    Span<const ProceduralCollisionConvex> CollisionConvexMeshes() const noexcept {
        return collisionConvexes_.View();
    }

    // 볼록체에 부피가 있어 충돌에 쓴다. 저장한 파일이 깨졌을 때만 거짓이다. 없는 번호도 거짓이다.
    bool IsCollisionConvexUsable(usize index) const noexcept;

    // 삼각형을 단순 질의에도 쓴다(기본 참 — UE bUseComplexAsSimpleCollision). 끄면 단순 질의는
    // 볼록체만 본다.
    ROCKS_FUNCTION(ScriptCallable) void SetUseComplexAsSimpleCollision(bool enabled) noexcept;

    ROCKS_FUNCTION(ScriptCallable, Pure) bool UsesComplexAsSimpleCollision() const noexcept {
        return useComplexAsSimpleCollision_;
    }

    // 충돌 형상을 작업 스레드에서 만든다(기본 거짓 — UE bUseAsyncCooking). 게임과 Tryout
    // World에서만 듣는다. 켜면 구간의 삼각형이나 볼록체를 바꾼 뒤 몇 프레임 동안 앞 형상으로
    // 충돌하고, 처음 만들 때는 충돌이 없다. 등록할 때 이미 있던 구간과 자른 조각은 바로 만든다.
    // 끄면 기다리던 것을 바로 만든다.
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

    // --- 재질 ---

    usize NumMaterials() const noexcept override {
        return sections_.Size();
    }

    // 그리는 메시다. 모든 구간을 이은 것이고 구간 번호가 같다. 그리지 않는 동안(장면이 없거나
    // 숨었거나 그릴 삼각형이 없다)에는 null이다.
    SharedPtr<SceneMesh> RuntimeMesh() const noexcept override;

    // UE 절차 메시의 Wireframe 색(하늘색)이다.
    Color WireframeColorForSceneProxy() const noexcept override;

    // 충돌 삼각형이 속한 구간의 번호다(UE GetMaterialFromCollisionFaceIndex). face는
    // QueryParams::returnFaceIndex를 켠 질의의 HitResult::faceIndex다. 삼각형이 아니면 -1이다.
    //
    // 사용 예:
    //   const int32 section = mesh.SectionFromCollisionFace(hit.faceIndex);
    //   const SoftObjectRef<MaterialBase>* material = mesh.OverrideMaterial(section);
    ROCKS_FUNCTION(ScriptCallable, Pure)
    int32 SectionFromCollisionFace(int32 face) const noexcept;

    // --- Sparks 함수 ---
    //
    // 이름이 같은 C++ 함수의 배열판이다. 오류도 같다. 정점 번호는 int32이고 음수는 범위 밖이다. 빈
    // 배열은 "없음"이다.
    //
    // 사용 예(Sparks — 삼각형 하나):
    //   _ = mesh.CreateMeshSection(0, [vec3(0, 0, 0), vec3(0, 100, 0), vec3(100, 0, 0)],
    //                              [0, 1, 2], [], [], true);

    // UV0만 받는다. 나머지 채널·색·접선은 SetMeshSection… 함수로 넣는다.
    ROCKS_FUNCTION(ScriptCallable, ScriptName = "CreateMeshSection")
    Result<void> ScriptCreateMeshSection(int32 index, const Array<Vec3>& positions,
                                         const Array<int32>& indices, const Array<Vec3>& normals,
                                         const Array<Vec2>& uvs, bool collision) noexcept;
    ROCKS_FUNCTION(ScriptCallable, ScriptName = "UpdateMeshSection")
    Result<void> ScriptUpdateMeshSection(int32 index, const Array<Vec3>& positions,
                                         const Array<Vec3>& normals,
                                         const Array<Vec2>& uvs) noexcept;
    // channel은 0–3이다. 아니면 InvalidArgument다.
    ROCKS_FUNCTION(ScriptCallable, ScriptName = "SetMeshSectionUvs")
    Result<void> ScriptSetMeshSectionUvs(int32 index, int32 channel,
                                         const Array<Vec2>& uvs) noexcept;
    // 색은 0–1이고 정점의 8 bit로 반올림한다. srgb가 참이면 sRGB로 바꿔 담는다.
    ROCKS_FUNCTION(ScriptCallable, ScriptName = "SetMeshSectionColors")
    Result<void> ScriptSetMeshSectionColors(int32 index, const Array<LinearColor>& colors,
                                            bool srgb) noexcept;
    ROCKS_FUNCTION(ScriptCallable, ScriptName = "SetMeshSectionTangents")
    Result<void>
    ScriptSetMeshSectionTangents(int32 index,
                                 const Array<ProceduralMeshTangent>& tangents) noexcept;
    ROCKS_FUNCTION(ScriptCallable, ScriptName = "AddCollisionConvexMesh")
    Result<void> ScriptAddCollisionConvexMesh(const Array<Vec3>& points) noexcept;

    // 구간 값의 사본이다(UE GetSectionFromProceduralMesh). 없는 구간이면 빈 배열이다. 할당이
    // 실패하면 빈 배열이고 Warning을 남긴다.
    ROCKS_FUNCTION(ScriptCallable, Pure, ScriptName = "NumSections")
    int32 ScriptNumSections() const noexcept;
    ROCKS_FUNCTION(ScriptCallable, Pure, ScriptName = "MeshSectionPositions")
    Array<Vec3> ScriptMeshSectionPositions(int32 index) const noexcept;
    ROCKS_FUNCTION(ScriptCallable, Pure, ScriptName = "MeshSectionIndices")
    Array<int32> ScriptMeshSectionIndices(int32 index) const noexcept;
    ROCKS_FUNCTION(ScriptCallable, Pure, ScriptName = "MeshSectionNormals")
    Array<Vec3> ScriptMeshSectionNormals(int32 index) const noexcept;
    // channel이 0–3이 아니면 빈 배열이다.
    ROCKS_FUNCTION(ScriptCallable, Pure, ScriptName = "MeshSectionUvs")
    Array<Vec2> ScriptMeshSectionUvs(int32 index, int32 channel) const noexcept;
    // 정점의 8 bit 값을 255로 나눈 색이다. sRGB를 풀지 않는다.
    ROCKS_FUNCTION(ScriptCallable, Pure, ScriptName = "MeshSectionColors")
    Array<LinearColor> ScriptMeshSectionColors(int32 index) const noexcept;
    ROCKS_FUNCTION(ScriptCallable, Pure, ScriptName = "MeshSectionTangents")
    Array<ProceduralMeshTangent> ScriptMeshSectionTangents(int32 index) const noexcept;

    Result<void> BuildBodyGeometry(BodyGeometry& geometry) const noexcept override;

protected:
    Result<void> OnRegister() noexcept override;
    void OnUnregister() noexcept override;
    bool TryLocalBounds(ComponentBounds& local) const noexcept override;
    BodyMaterial FallbackBodyMaterial() const noexcept override;
    Result<void> BuildTriangleMaterials(Array<BodyMaterial>& out) const noexcept override;
    void ApplyEditEffects(uint16 effects) noexcept override;
    bool WantsSystemState(SystemStateKind kind) const noexcept override;
    // 물리가 형상을 거부하거나 그릴 메시를 만들지 못해도 등록은 성공한다. Error를 남기고 body나
    // 그림 없이 둔다.
    Result<void> CreateSystemState(SystemStateKind kind) noexcept override;
    void DestroySystemState(SystemStateKind kind) noexcept override;

private:
    friend class ProceduralMeshCookSubsystem;

    // 저장하지 않는 구간의 요약이다. 구간 값에서 다시 셀 수 있다.
    struct SectionState {
        Vec3 low;
        Vec3 high;
        // 정점이 있고 번호와 위치가 온전하다. 아니면 경계·충돌에서 뺀다.
        bool usable = false;
        // 넓이가 있는 삼각형이 있다. 없으면 충돌에서 뺀다(물리가 빈 메시를 거부한다).
        bool hasSurface = false;
    };

    // 구간을 바꾼 뒤 충돌에서 다시 만들 것이다.
    enum class CollisionChange : uint8 {
        None,
        // 삼각형은 그대로이고 위치만 바뀌었다.
        Vertices,
        Shape
    };

    // 구간을 바꾼 뒤 그리는 메시에서 다시 만들 것이다.
    enum class DrawChange : uint8 {
        None,
        // 한 구간의 정점 값만 바뀌었다.
        Vertices,
        // 한 구간의 보이기만 바뀌었다.
        Visibility,
        Mesh
    };

    enum class CookState : uint8 {
        Idle,
        // 하위 시스템이 다음 갱신에 작업을 보낸다.
        Queued,
        Running
    };

    static SectionState MeasureSection(const ProceduralMeshSection& section) noexcept;
    Result<void> CheckSectionEdit(int32 index) const noexcept;
    bool HasSection(int32 index) const noexcept;
    // 값이 있는데 쓸 수 없는 구간이면 true다.
    bool IsSectionBroken(usize index) const noexcept;
    // 쓸 수 없는 구간과 볼록체의 번호를 모은 값이다. 하나도 없으면 0이다.
    uint64 FindProblems() const noexcept;
    // 충돌 메시에 삼각형을 넣는 구간이면 true다.
    bool IsCollisionSection(usize index) const noexcept;
    // 모든 구간의 요약을 다시 센다. 쓸 수 없는 구간과 볼록체는 Error로 남긴다(읽어 온 값).
    Result<void> MeasureSections() noexcept;
    // 구간을 넣고 알린다. 실패하면 값은 그대로다.
    Result<void> PlaceSection(int32 index, ProceduralMeshSection&& section) noexcept;
    // 구간을 바꾼 뒤 경계·렌더·충돌을 맞추고 알린다. section은 draw가 Vertices나 Visibility일 때 그
    // 구간이다.
    void CommitSections(CollisionChange collision, DrawChange draw, usize section = 0) noexcept;

    // 그릴 삼각형이 있는 구간이면 true다. 숨긴 구간도 센다.
    bool IsDrawnSection(usize index) const noexcept;
    // 그릴 메시를 준비하고 프리미티브를 장면에 넣는다.
    Result<void> CreateRenderState() noexcept;
    // drawMesh_를 지금 값으로 만든다. 실패하면 비우고 Error를 남긴다.
    void BuildDrawMesh() noexcept;
    // 모든 구간을 이은 메시다. 그릴 삼각형이 없으면 null이다.
    Result<SharedPtr<SceneMesh>> MakeDrawMesh() noexcept;
    void ReportDrawRepair(usize vertices) noexcept;
    // 다음에 장면을 맞출 때 메시를 새로 만든다.
    void RebuildDrawMesh() noexcept;
    // 구간 index의 정점 값을 그리는 메시에 옮긴다.
    void MoveDrawVertices(usize index) noexcept;
    // 구간 index의 보이기를 그리는 메시에 옮긴다.
    void ShowDrawSection(usize index) noexcept;
    // 볼록체를 바꾼 뒤 충돌을 맞추고 알린다.
    void CommitConvexes() noexcept;
    // 충돌 형상을 지금 값으로 다시 만든다. 비동기면 작업을 부탁한다.
    void RefreshCollision() noexcept;
    // 기다리던 작업을 버리고 충돌 형상을 바로 다시 만든다.
    void BuildCollisionNow() noexcept;
    // body를 collisionShape_로 바꾼다. 없으면 지금 값으로 만든다. body가 새 형상을 받지 못하고 앞
    // 형상을 그대로 쓰면 previous로 되돌린다.
    void ApplyCollisionShape(SharedPtr<detail::ProceduralCollisionShape>&& previous) noexcept;
    // 기다리던 작업과 앞 형상을 버린다. 다음에 body를 만들 때 지금 값으로 만든다.
    void DropCollisionShape() noexcept;
    // 삼각형은 그대로이고 위치만 바뀐 충돌 메시에 새 정점을 보낸다.
    void MoveCollisionVertices() noexcept;
    Result<void> SendCollisionVertices(PhysicsScene& scene) noexcept;
    bool HasWeldedParts() noexcept;
    Result<void> AppendCollisionVertices(Array<Vec3d>& vertices) const noexcept;
    // 지금 값으로 만든 형상이다. 충돌할 것이 없으면 원소가 없다.
    Result<SharedPtr<detail::ProceduralCollisionShape>>
    MakeCollisionShape(Allocator& allocator) const noexcept;
    Result<void> AppendCollisionTriangles(detail::ProceduralCollisionShape& shape,
                                          Allocator& allocator) const noexcept;
    Result<void> AppendCollisionHulls(detail::ProceduralCollisionShape& shape,
                                      Allocator& allocator) const noexcept;
    bool HasCollisionTriangles() const noexcept;
    // collisionShape_가 없으면 지금 값으로 만든다. 첫 작업을 기다리는 동안은 만들지 않는다.
    Result<void> EnsureCollisionShape() const noexcept;

    // 아래 넷은 ProceduralMeshCookSubsystem과 주고받는다.
    // 비동기로 만들 수 있으면 작업을 부탁한다. 아니면 거짓이고 기다리던 작업도 버린다.
    bool QueueCook() noexcept;

    bool WaitsForCook() const noexcept {
        return cookState_ == CookState::Queued;
    }

    // 작업을 보냈다. 결과를 가릴 번호를 준다.
    uint32 StartCook() noexcept;
    // 작업이 끝났다. error가 None이면 shape로 바꾼다.
    void FinishCook(uint32 ticket, ErrorCode error,
                    SharedPtr<detail::ProceduralCollisionShape>&& shape) noexcept;
    void ReportCookFailure(ErrorCode error) noexcept;
    // sections의 Apply다.
    void OnSectionsAssigned() noexcept;
    // collisionConvexes의 Apply다.
    void OnConvexesAssigned() noexcept;
    // useComplexAsSimpleCollision의 Apply다.
    void OnComplexAsSimpleAssigned() noexcept;
    // useAsyncCooking의 Apply다.
    void OnAsyncCookingAssigned() noexcept;

    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "OnSectionsAssigned", Name = "sections")
    Array<ProceduralMeshSection> sections_;
    ROCKS_SETTER(AssignSections, sections_)
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "OnConvexesAssigned", Name = "collisionConvexes")
    Array<ProceduralCollisionConvex> collisionConvexes_;
    ROCKS_SETTER(AssignCollisionConvexes, collisionConvexes_)
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "OnComplexAsSimpleAssigned",
                   Name = "useComplexAsSimpleCollision", Edit, Category = "Collision",
                   Help =
                       "Uses the section triangles for simple collision queries too. Turn it off "
                       "to answer simple queries with the collision convexes only.")
    bool useComplexAsSimpleCollision_ = true;
    ROCKS_SETTER(AssignUseComplexAsSimpleCollision, useComplexAsSimpleCollision_)
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "OnAsyncCookingAssigned", Name = "useAsyncCooking",
                   Edit, Category = "Collision",
                   Help = "Builds the collision on a worker thread while the game runs, so large "
                          "changes do not stall a frame. The previous collision stays until the "
                          "new one is ready.")
    bool useAsyncCooking_ = false;
    ROCKS_SETTER(AssignUseAsyncCooking, useAsyncCooking_)

    // sections_와 길이가 같다. 리플렉션이 sections_를 바꾸면 비우고, 편집 효과가 다시 센다.
    ROCKS_NATIVE() Array<SectionState> sectionStates_;
    // 그리는 메시다. 처음 그릴 때 만들고, 숨거나 등록을 풀면 놓는다.
    ROCKS_NATIVE() SharedPtr<SceneMesh> drawMesh_;
    // drawMesh_가 지금 구간과 다르다. 새로 만들 때까지 앞 모양을 그린다.
    ROCKS_NATIVE() bool drawMeshStale_ = false;
    // 메시를 만들지 못했다고 알렸다. 만들면 지운다.
    ROCKS_NATIVE() bool drawMeshFailed_ = false;
    // 고쳐 그린 정점이 있다고 알렸다. 고칠 것 없이 메시를 새로 만들면 지운다.
    ROCKS_NATIVE() bool drawRepairReported_ = false;
    // body가 쓰는 형상이다. 새 형상을 만드는 동안에는 앞 형상이다. 없으면 지금 값으로 만든다.
    ROCKS_NATIVE() mutable SharedPtr<detail::ProceduralCollisionShape> collisionShape_;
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
    // RefreshCollision을 부른 횟수다.
    ROCKS_NATIVE() uint32 bodyRefreshes_ = 0;
    ROCKS_NATIVE() uint64 contentRevision_ = 0;
    // 마지막으로 알린 FindProblems의 값이다.
    ROCKS_NATIVE() uint64 reportedProblems_ = 0;
};

} // namespace rocks
