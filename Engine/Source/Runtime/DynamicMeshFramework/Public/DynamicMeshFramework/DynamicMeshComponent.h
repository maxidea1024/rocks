#pragma once

#include <Base/Compiler.h>
#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Delegate.h>
#include <Core/Math/Color.h>
#include <Core/Math/Shapes.h>
#include <Core/Math/Transform.h>
#include <Core/Math/Vector3.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <DynamicMesh/DynamicMesh.h>
#include <DynamicMesh/MeshChange.h>
#include <DynamicMeshFramework/DynamicMeshBlock.h>
#include <DynamicMeshFramework/DynamicMeshColorMode.h>
#include <DynamicMeshFramework/DynamicMeshDrawOptions.h>
#include <DynamicMeshFramework/DynamicMeshSimpleCollision.h>
#include <DynamicMeshFramework/DynamicMeshTangentMode.h>
#include <DynamicMeshFramework/DynamicMeshVertexColorSpace.h>
#include <Meta/Annotations.h>
#include <Object/AssetId.h>
#include <PhysicsAssets/SimpleCollision.h>
#include <ProceduralMesh/RuntimeCollisionMeshComponent.h>

namespace rocks {

namespace detail {
class DynamicMeshDrawing;
}

// 편집할 수 있는 메시 하나를 그리는 컴포넌트다(UE UDynamicMeshComponent — Docs/Design/DynamicMesh
// 6장). EditMesh로 메시를 고치면 저장 값, 경계, 그림, 충돌이 따라온다. 무엇을 고쳤는지 알리지
// 않아도 된다. 구간의 배열을 통째로 넣기만 하는 메시에는 ProceduralMeshComponent가 가볍다.
//
// 사용 예(드릴이 닿은 자리의 바위를 깎는다):
//   world.With<DynamicMeshComponent>(rock, [&](DynamicMeshComponent& component) noexcept {
//       return component.EditMesh([&](DynamicMesh& mesh) noexcept -> Result<void> {
//           Dig(mesh, drillTip, radius);
//           return RecomputeNormals(mesh);
//       });
//   });
//
// 그리기: 삼각형이 쓰는 머티리얼 번호마다 구간 하나다. 번호가 머티리얼 슬롯이다(SetMaterial).
// 위치나 속성만 고치면 정점 값만 GPU로 보낸다. 삼각형이나 머티리얼 번호가 바뀌면 그 프레임에
// 메시를 새로 만든다.
//
// 충돌: 처음에는 부딪치지 않는다(profile NoCollision). 메시의 삼각형으로 부딪치려면 profile을
// 정하고 SetComplexAsSimpleCollision(true)를 부른다. 삼각형은 움직이는 body에서 부딪치지 못하므로,
// 물리로 움직이려면 단순 형상도 넣는다(SetSimpleCollision).
//
// 비용: 편집마다 메시를 한 번 훑고 저장 값을 다시 만든다. 여러 군데를 고칠 때는 EditMesh 한 번에
// 모은다. 프레임마다 정점을 모두 움직이는 큰 메시에는 ProceduralMeshComponent를 쓴다.
//
// 저장: 메시와 아래의 저장하는 설정은 레벨과 prefab에 저장된다. 세이브 게임에는 들어가지 않는다.
// 메시 하나는 레벨에서 60 MiB까지다(삼각형 하나가 100–200 byte). 더 크면 정적 메시로 굽는다. 요소의
// 번호까지 그대로이므로 앞서 만든 MeshChange를 읽은 메시에 적용할 수 있다. 네트워크로는 보내지
// 않는다(UE와 같다).
//
// 되돌리기와 복제는 저장 값을 읽는다. 저장 값을 만들지 못한 동안에는 앞 메시가 나온다.
//
// 오류: 그릴 메시나 저장 값을 만들지 못한 것은 편집의 실패가 아니다. 메시는 바뀌고 Error로
// 알린다. 저장 값은 다음 편집과 레벨 저장 앞에서 다시 만든다.
//
// 스레드: World의 게임 스레드 전용이다.
ROCKS_CLASS(DisplayName = "Dynamic Mesh", Category = "Rendering")
class ROCKS_DYNAMICMESHFRAMEWORK_API DynamicMeshComponent : public RuntimeCollisionMeshComponent {
    ROCKS_GENERATED_BODY()

public:
    // 참이면 그 삼각형을 보조 구간으로 옮긴다.
    using TriangleFilter = Delegate<bool(const DynamicMesh& mesh, uint32 triangle)>;
    using TriangleColor = Delegate<Color(const DynamicMesh& mesh, uint32 triangle)>;
    using VertexColorRemap = Delegate<LinearColor(const LinearColor& color)>;

    explicit DynamicMeshComponent(Allocator& allocator) noexcept;
    ~DynamicMeshComponent() noexcept;

    // --- 메시 ---

    // 지금 메시다. 다음에 고칠 때까지만 쓸 수 있다. 저장한 값을 읽지 못했으면 빈 메시다(Error를 한
    // 번 남긴다).
    const DynamicMesh& GetMesh() const noexcept;

    // edit에 메시를 내주고, 끝나면 바뀐 것을 찾아 컴포넌트를 맞춘다. edit는 Result<void>를
    // 돌려준다. 실패를 돌려줘도 그때까지 고친 것은 남고, 컴포넌트는 남은 메시에 맞춘다. 되돌리려면
    // MeshChange를 쓴다. 메시의 참조를 edit 밖으로 가져가지 않는다.
    //
    // 오류: edit의 오류. edit를 부르기 전에는 edit나 그리는 함수(SetSecondaryTriangles,
    // SetTriangleColors, SetVertexColorRemap) 안에서 부르면 Busy, 저장한 메시를 읽을
    // 메모리가 없으면 OutOfMemory, 필드 통지를 낼 수 없는 문맥이면 그 오류다.
    template <typename Edit>
    Result<void> EditMesh(Edit&& edit) noexcept {
        if (auto begun = BeginEdit(); !begun) {
            return begun;
        }

        Result<void> edited = edit(mesh_);
        FinishEdit();
        return edited;
    }

    // 메시를 통째로 바꾼다(UE SetMesh). 이 컴포넌트와 allocator가 다른 메시는 복사한다. 실패하면 둘
    // 다 그대로다. 오류: EditMesh와 같고, 복사할 메모리가 없으면 OutOfMemory다.
    Result<void> SetMesh(DynamicMesh&& mesh) noexcept;

    // 변경 기록을 적용하거나 되돌린다(UE ApplyChange). 실패하면 메시는 그대로다. 오류:
    // MeshChange::Apply와 같다.
    //
    // 사용 예(붓질 한 번을 되돌린다):
    //   return component.RevertChange(stroke);
    Result<void> ApplyChange(const MeshChange& change) noexcept;
    Result<void> RevertChange(const MeshChange& change) noexcept;

    // 정점, 법선, 접선을 옮긴다(UE ApplyTransform). 규칙과 오류는 같은 이름의 자유 함수와 같다.
    Result<void> TransformMesh(const Transform& transform) noexcept;
    Result<void> InverseTransformMesh(const Transform& transform) noexcept;

    // 메시를 바꿀 때마다 커지는 번호다. 메시를 읽어 오래 계산한 뒤 그사이에 바뀌었는지 볼 때 쓴다.
    // 저장하지 않는다.
    uint64 ContentRevision() const noexcept {
        return contentRevision_;
    }

    bool StoresMesh() const noexcept {
        return storesMesh_;
    }

    // 메시를 저장 값으로 갖는지 정한다(기본 참). 끄면 편집이 저장 값을 만들지 않아 가볍다. 대신
    // 저장, 복제, 되돌리기, prefab에는 빈 메시가 들어간다. 프레임마다 바뀌고 다른 곳에 원본이 있는
    // 미리보기가 쓴다. 켜면 지금 메시로 저장 값을 만든다. 이 설정은 저장하지 않는다.
    //
    // 사용 예(편집기가 자세를 따라 움직이는 사본을 보인다):
    //   preview.SetStoresMesh(false);
    //   ...프레임마다 preview.EditMesh(...)...
    //
    // 오류: EditMesh와 그리는 함수 안이면 Busy, 저장한 메시를 읽을 메모리가 없으면 OutOfMemory,
    // 필드 통지를 낼 수 없는 문맥이면 그 오류다. 실패하면 그대로다.
    Result<void> SetStoresMesh(bool stores) noexcept;

    // --- 머티리얼 ---

    // 재정의한 슬롯과 메시가 쓰는 가장 큰 번호까지 센다.
    usize NumMaterials() const noexcept override;
    Result<void> BuildBodyGeometry(BodyGeometry& geometry) const noexcept override;

    // 슬롯을 materials로 통째로 바꾼다(UE ConfigureMaterialSet). 뒤에 남은 슬롯은 없앤다. 오류:
    // SetMaterial과 같다. 앞에서부터 넣다가 실패하면 거기까지는 바뀐 채다.
    Result<void> ConfigureMaterials(Span<const SoftObjectRef<MaterialBase>> materials) noexcept;

    // 메시가 쓰지 않는 뒤쪽 슬롯을 없앤다. 슬롯 하나는 남긴다(UE ValidateMaterialSlots). 메시가
    // 쓰는데 없는 슬롯은 만들지 않아도 기본 머티리얼로 그린다. 저장한 메시를 읽지 못했으면 그
    // 오류를 돌려주고 슬롯을 그대로 둔다.
    ROCKS_FUNCTION(ScriptCallable)
    Result<void> FitMaterialSlots() noexcept;

    SceneMaterialRef SectionMaterial(uint32 section) const noexcept override;
    SharedPtr<SceneMesh> RuntimeMesh() const noexcept override;
    Color WireframeColorForSceneProxy() const noexcept override;
    bool DrawsBackFaces() const noexcept override {
        return twoSided_;
    }

    // --- 저장하는 그리기 설정 ---

    ROCKS_FUNCTION(ScriptCallable, Pure)
    DynamicMeshTangentMode Tangents() const noexcept {
        return tangents_;
    }

    // 접선을 어디서 얻는지 정한다(기본 FromMesh — UE SetTangentsType).
    ROCKS_FUNCTION(ScriptCallable)
    void SetTangents(DynamicMeshTangentMode mode) noexcept;

    ROCKS_FUNCTION(ScriptCallable, Pure)
    bool UsesFlatShading() const noexcept {
        return flatShading_;
    }

    // 면마다 한 법선으로 그린다(기본 거짓 — UE SetEnableFlatShading).
    ROCKS_FUNCTION(ScriptCallable)
    void SetFlatShading(bool enabled) noexcept;

    ROCKS_FUNCTION(ScriptCallable, Pure)
    bool IsTwoSided() const noexcept {
        return twoSided_;
    }

    // 뒷면도 그린다(기본 거짓 — UE bTwoSided). 뒷면의 법선은 앞면과 같다. 메시를 다시 만들지
    // 않는다.
    ROCKS_FUNCTION(ScriptCallable)
    void SetTwoSided(bool enabled) noexcept;

    ROCKS_FUNCTION(ScriptCallable, Pure)
    DynamicMeshColorMode ColorOverride() const noexcept {
        return colorOverride_;
    }

    // 머티리얼 대신 색을 보인다(기본 None — UE SetColorOverrideMode). None이 아니면 다른 머티리얼은
    // 하나도 쓰지 않는다.
    ROCKS_FUNCTION(ScriptCallable)
    void SetColorOverride(DynamicMeshColorMode mode) noexcept;

    Color ConstantColor() const noexcept {
        return constantColor_;
    }

    // SetColorOverride(Constant)가 보이는 색이다(기본 흰색 — UE SetConstantOverrideColor).
    void SetConstantColor(Color color) noexcept;

    ROCKS_FUNCTION(ScriptCallable, Pure)
    DynamicMeshVertexColorSpace VertexColorSpace() const noexcept {
        return vertexColorSpace_;
    }

    // 정점 색을 8 bit로 옮길 때의 변환이다(기본 Unchanged — UE SetVertexColorSpaceTransformMode).
    ROCKS_FUNCTION(ScriptCallable)
    void SetVertexColorSpace(DynamicMeshVertexColorSpace space) noexcept;

    // --- 저장하지 않는 그리기 설정(편집 도구용) ---

    // 모든 구간을 이 머티리얼로 그린다(UE SetOverrideRenderMaterial). 제 머티리얼이 있는 보조
    // 구간은 빼고다. null이면 원래대로다. 에셋만 받는다. 실행 중에 만든 머티리얼은
    // SetRuntimeMaterial로 슬롯에 넣는다.
    void SetOverrideRenderMaterial(AssetId material) noexcept;

    // filter가 참인 삼각형을 보조 구간으로 옮긴다(UE EnableSecondaryTriangleBuffers). 묶지 않은
    // Delegate를 넣으면 끈다. filter는 메시를 그릴 준비를 할 때마다 삼각형마다 한 번 불린다. 메시나
    // 그리는 함수를 바꾸지 않는다(Error를 남기고 무시한다). 아래 두 함수도 같다.
    //
    // 사용 예(고른 면을 노란색으로 보인다. selection은 끌 때까지 살아 있다):
    //   component.SetSecondaryRenderMaterial(selectedFaceMaterial);
    //   component.SetSecondaryTriangles(DynamicMeshComponent::TriangleFilter::CreateLambda(
    //       [&selection](const DynamicMesh&, uint32 triangle) noexcept {
    //           return selection.Contains(triangle);
    //       }));
    //   ...
    //   selection.Add(clicked);
    //   component.RefreshDrawing();
    void SetSecondaryTriangles(TriangleFilter&& filter) noexcept;
    // 보조 구간의 머티리얼이다(UE SetSecondaryRenderMaterial). null이면 다른 구간과 같은 규칙이다.
    void SetSecondaryRenderMaterial(AssetId material) noexcept;

    ROCKS_FUNCTION(ScriptCallable, Pure)
    bool IsSecondaryVisible() const noexcept {
        return secondaryVisible_;
    }

    // 보조 구간을 숨기거나 보인다(기본 참 — UE SetSecondaryBuffersVisibility).
    ROCKS_FUNCTION(ScriptCallable)
    void SetSecondaryVisible(bool visible) noexcept;

    // 삼각형마다 색을 정하는 함수다. 정점 색과 SetColorOverride의 색보다 앞선다(UE
    // SetTriangleColorFunction). 색을 보려면 정점 색을 읽는 머티리얼이거나
    // SetColorOverride(VertexColors)여야 한다. 묶지 않은 Delegate를 넣으면 끈다.
    void SetTriangleColors(TriangleColor&& color) noexcept;
    // 정점 색을 그리기 전에 바꾸는 함수다(UE SetVertexColorRemappingFunction). 끄는 법은 위와 같다.
    void SetVertexColorRemap(VertexColorRemap&& remap) noexcept;
    // 위 세 함수의 결과가 달라졌을 때 다시 부르게 한다(UE FastNotifyColorsUpdated,
    // FastNotifySecondaryTrianglesChanged). 메시를 고치면 저절로 다시 부른다.
    void RefreshDrawing() noexcept;

    // --- 충돌 ---

    ROCKS_FUNCTION(ScriptCallable, Pure)
    bool UsesComplexCollision() const noexcept {
        return complexCollision_;
    }

    // 메시의 삼각형으로 충돌 메시를 만든다(기본 거짓 — UE bEnableComplexCollision). 어떤 질의가
    // 그것을 보는지는 SetCollisionComplexity가 정한다. 넓이가 없는 삼각형은 뺀다. 삼각형이
    // dynamic_mesh.max_collision_triangles보다 많으면 만들지 않고 Warning을 남긴다.
    ROCKS_FUNCTION(ScriptCallable)
    void SetComplexCollision(bool enabled) noexcept;

    ROCKS_FUNCTION(ScriptCallable, Pure)
    CollisionComplexity Complexity() const noexcept {
        return collisionComplexity_;
    }

    // 단순 질의와 complex 질의가 무엇을 보는지다(기본 SimpleAsComplex — UE CollisionType).
    // SimpleAsComplex에서는 단순 형상이 하나라도 있으면 삼각형을 만들지 않는다.
    ROCKS_FUNCTION(ScriptCallable)
    void SetCollisionComplexity(CollisionComplexity complexity) noexcept;

    // 켜면 모든 질의가 메시의 삼각형을 본다. 끄면 삼각형을 쓰지 않는다(UE
    // SetComplexAsSimpleCollisionEnabled). 위의 둘을 함께 바꾼다.
    //
    // 사용 예(깎을 수 있는 바위):
    //   REQUIRE(rock.SetCollisionProfileName("BlockAll"));
    //   rock.SetComplexAsSimpleCollision(true);
    ROCKS_FUNCTION(ScriptCallable)
    void SetComplexAsSimpleCollision(bool enabled) noexcept;

    // 단순 충돌 형상들이다.
    const DynamicMeshSimpleCollision& SimpleShapes() const noexcept {
        return simpleCollision_;
    }

    // 단순 충돌 형상을 통째로 바꾼다(UE SetSimpleCollisionShapes). 실패하면 그대로다. 오류: 쓸 수
    // 없는 형상이 있으면 InvalidArgument(크기가 0 이하, 부피가 없는 볼록체), 형상이 너무 많으면
    // CapacityExceeded, 할당 실패, 필드 통지를 낼 수 없는 문맥이면 그 오류다.
    Result<void> SetSimpleCollision(const DynamicMeshSimpleCollision& shapes) noexcept;
    ROCKS_FUNCTION(ScriptCallable)
    Result<void> ClearSimpleCollision() noexcept;

    ROCKS_FUNCTION(ScriptCallable, Pure)
    bool DefersCollisionUpdates() const noexcept {
        return deferCollisionUpdates_;
    }

    // 켜면 메시나 충돌 설정을 바꿔도 UpdateCollision을 부를 때까지 앞 형상으로 부딪친다(기본 거짓 —
    // UE bDeferCollisionUpdates). 끄면 미룬 것을 바로 만든다. 편집기의 편집과 되돌리기는 미루지
    // 않는다. 켤 때 이미 도는 비동기 작업은 끝나면 들어가고, 아직 시작하지 않은 것은 함께 미룬다.
    ROCKS_FUNCTION(ScriptCallable)
    void SetDeferCollisionUpdates(bool enabled) noexcept;
    // 위와 같고 저장하지 않는다(UE SetTransientDeferCollisionUpdates). 편집 도구가 끄는 동안 쓴다.
    // 둘 중 하나라도 켜져 있으면 미룬다.
    ROCKS_FUNCTION(ScriptCallable)
    void HoldCollisionUpdates(bool hold) noexcept;
    // 미룬 충돌을 지금 메시로 맞춘다. 앞에서 만들지 못한 형상도 다시 만들어 본다. 둘 다 아니면 아무
    // 일도 하지 않는다. 비동기 충돌이면 작업을 부탁한다.
    ROCKS_FUNCTION(ScriptCallable)
    void UpdateCollision() noexcept;

    ROCKS_FUNCTION(ScriptCallable, Pure)
    bool DisablesUvHitResults() const noexcept {
        return disableUvHitResults_;
    }

    // 켜면 물리 설정 supportUvFromHitResults가 켜졌어도 이 메시의 충돌에 UV를 두지 않는다(기본 거짓
    // — UE bDisableMeshUVHitResults). FindCollisionUv는 NotFound가 된다. 메모리가 줄고, UV를 고쳐도
    // 충돌을 다시 만들지 않는다.
    //
    // 사용 예(매 프레임 UV를 흘리는 물결. 맞은 자리의 UV는 묻지 않는다):
    //   water.SetDisableUvHitResults(true);
    ROCKS_FUNCTION(ScriptCallable)
    void SetDisableUvHitResults(bool disabled) noexcept;

    // 맞은 면(HitResult::faceIndex)을 메시의 삼각형 번호로 바꾼다. 삼각형을 맞힌 것이 아니면
    // -1이다. 앞 형상으로 부딪치는 동안 삼각형을 더하거나 지웠으면, 맞은 삼각형이 메시의 같은
    // 자리에 그대로 있을 때만 번호를 준다.
    //
    // 사용 예(드릴이 맞은 삼각형부터 깎는다. 질의는 returnFaceIndex를 켠다):
    //   const int32 triangle = rock.TriangleFromCollisionFace(hit.faceIndex);
    ROCKS_FUNCTION(ScriptCallable, Pure)
    int32 TriangleFromCollisionFace(int32 face) const noexcept;

    // --- 스크립트용 편집 ---
    //
    // 메시를 고치는 연산은 C++에만 있다(EditMesh). Sparks는 도형을 넣고, 설정을 바꾸고, 결과를
    // 읽는다.
    //
    // 사용 예(Sparks — 부딪치는 정육면체):
    //   _ = rock.ResetMeshToCube();
    //   _ = rock.SetCollisionProfileName("BlockAll");
    //   rock.SetComplexAsSimpleCollision(true);

    // 메시를 비우고 EnableStandardLayers의 층만 남긴다(UE UDynamicMesh::Reset).
    ROCKS_FUNCTION(ScriptCallable) Result<void> ResetMesh() noexcept;
    // 메시를 한 변이 100 cm인 정육면체로 바꾼다(BuildCubeMesh — UE ResetToCube).
    ROCKS_FUNCTION(ScriptCallable) Result<void> ResetMeshToCube() noexcept;
    // 삼각형이 없다.
    ROCKS_FUNCTION(ScriptCallable, Pure) bool IsMeshEmpty() const noexcept;
    ROCKS_FUNCTION(ScriptCallable, Pure) int32 MeshTriangleCount() const noexcept;

    // 이름이 같은 C++ 함수와 같고, 머티리얼을 에셋 참조로 받는다. null이면 끈다.
    ROCKS_FUNCTION(ScriptCallable, ScriptName = "ConfigureMaterials")
    Result<void>
    ScriptConfigureMaterials(const Array<SoftObjectRef<MaterialBase>>& materials) noexcept;
    ROCKS_FUNCTION(ScriptCallable, ScriptName = "SetOverrideRenderMaterial")
    void ScriptSetOverrideRenderMaterial(const SoftObjectRef<MaterialBase>& material) noexcept;
    // 색은 0–1이고 8 bit로 반올림한다. 머티리얼은 sRGB를 풀지 않고 이 값을 읽는다.
    ROCKS_FUNCTION(ScriptCallable, Pure, ScriptName = "ConstantColor")
    LinearColor ScriptConstantColor() const noexcept;
    ROCKS_FUNCTION(ScriptCallable, ScriptName = "SetConstantColor")
    void ScriptSetConstantColor(const LinearColor& color) noexcept;
    ROCKS_FUNCTION(ScriptCallable, ScriptName = "SetSecondaryRenderMaterial")
    void ScriptSetSecondaryRenderMaterial(const SoftObjectRef<MaterialBase>& material) noexcept;

protected:
    Result<void> BuildCollisionShape(RuntimeCollisionShape& shape) const noexcept override;
    Result<void> AppendCollisionVertices(Array<Vec3d>& vertices) const noexcept override;
    void OnCollisionCookFinished() noexcept override;

    // 클래스 기본 충돌 profile이다(UE 생성자 — 처음에는 부딪치지 않는다).
    StringView DefaultCollisionProfileName() const noexcept override {
        return "NoCollision";
    }

    Result<void> OnRegister() noexcept override;
    void OnUnregister() noexcept override;
    bool TryLocalBounds(ComponentBounds& local) const noexcept override;
    void ApplyEditEffects(uint16 effects) noexcept override;
    bool WantsSystemState(SystemStateKind kind) const noexcept override;
    // 그릴 메시를 만들지 못해도 등록은 성공한다. Error를 남기고 그림 없이 둔다.
    Result<void> CreateSystemState(SystemStateKind kind) noexcept override;
    void DestroySystemState(SystemStateKind kind) noexcept override;
#if ROCKS_WITH_EDITOR_DATA
    // 저장 값을 만들지 못한 채면 다시 만든다. 그래도 안 되면 저장이 실패한다.
    Result<void> OnLevelSaving() noexcept override;
#endif

private:
    // 메시에서 다시 셀 수 있는 값이다.
    struct Summary {
        Box<double> bounds;
        // 메시가 쓰는 가장 큰 머티리얼 번호 + 1이다. 삼각형이 없으면 0이다.
        usize usedMaterials = 0;
    };

    // 충돌에 아직 반영하지 않은 변경이다. 뒤로 갈수록 많이 바뀐 것이다.
    enum class CollisionDue : uint8 {
        None,
        // UV, 법선, 머티리얼 번호 같은 속성
        Attributes,
        Positions,
        // 정점이나 삼각형의 번호와 이웃
        Topology,
        // 충돌 설정이나 단순 형상
        Settings
    };

    // 메시를 고칠 준비를 한다. 성공하면 FinishEdit를 꼭 부른다.
    Result<void> BeginEdit() noexcept;
    // BeginEdit 뒤에 바뀐 것이 있으면 컴포넌트를 맞추고 알린다.
    void FinishEdit() noexcept;
    // blocks_를 mesh_로 읽는다. 실패하면 빈 메시다. 메모리가 모자랐을 때만 다음에 다시 읽는다.
    Result<void> ReadStorage() const noexcept;
    // mesh_를 blocks_로 쓴다. 실패하면 blocks_는 앞 메시이고 storageStale_이 남는다.
    Result<void> WriteStorage() noexcept;
    const Summary& MeshSummary() const noexcept;
    // 편집 뒤의 WriteStorage다. 실패는 한 번 알린다.
    void StoreEditedMesh() noexcept;
    // 메시에서 센 값을 버린다.
    void NoteMeshChanged() noexcept;

    // 그릴 메시를 준비하고 프리미티브를 장면에 넣는다.
    Result<void> CreateRenderState() noexcept;
    // 지금 메시로 drawing_을 맞춘다. 실패하면 그리지 않고 Error를 한 번 남긴다.
    void BuildDrawing() noexcept;
    Result<void> RefreshDrawMesh() noexcept;
    // 다음에 장면을 맞출 때 그릴 메시를 다시 만든다.
    void RebuildDrawing() noexcept;
    // 정점 값만 바꾸면 되는지 보고, 아니면 RebuildDrawing이다.
    void UpdateDrawing() noexcept;
    // 저장하는 설정을 drawOptions_에 옮긴다.
    void SyncDrawOptions() noexcept;
    void ShowSecondarySections() noexcept;
    // 그리는 함수가 도는 중이면 Error를 남기고 거짓이다. 도는 함수를 없애면 안 된다.
    bool CanChangeDrawFunctions() const noexcept;
    void SetRenderMaterialValue(AssetId& target, AssetId material) noexcept;

    // 바뀐 것을 적고, 미루지 않으면 바로 맞춘다.
    void NoteCollisionChange(CollisionDue due) noexcept;
    // 적어 둔 것을 충돌에 반영한다.
    void ApplyCollisionDue() noexcept;

    bool HoldsCollision() const noexcept {
        return deferCollisionUpdates_ || holdCollisionUpdates_;
    }

    // 아직 시작하지 않은 비동기 작업을 거두어 함께 미룬다.
    void PostponeCook() noexcept;
    CollisionChange CollisionChangeFor(CollisionDue due) const noexcept;
    // 지금 메시로 만들면 삼각형 메시의 면과 UV가 shape와 같은지다. shape에 삼각형 메시가 있어야
    // 한다. 정점의 위치는 보지 않는다.
    bool MatchesCollisionFaces(const RuntimeCollisionShape& shape) const noexcept;
    // 충돌 메시에 UV를 두는지다.
    bool WantsCollisionUvs() const noexcept;
    // 설정으로는 메시의 삼각형을 충돌에 넣는지다. 삼각형 상한은 보지 않는다.
    bool UsesCollisionFaces() const noexcept;
    // 메시의 삼각형을 충돌에 넣는지다.
    bool WantsCollisionFaces() const noexcept;
    bool FitsCollisionLimit(usize triangles) const noexcept;
    void ReportCollisionLimit() const noexcept;
    Result<void> AppendCollisionShapes(RuntimeCollisionShape& shape,
                                       CollisionComplexity complexity) const noexcept;
    void CommitSimpleCollision() noexcept;
    // complexCollision, collisionComplexity, simpleCollision의 Apply다.
    void OnCollisionSettingAssigned() noexcept;
    // deferCollisionUpdates의 Apply다.
    void OnDeferCollisionAssigned() noexcept;

    // twoSided의 Apply다.
    void OnTwoSidedAssigned() noexcept;
    // mesh의 Apply다.
    void OnMeshAssigned() noexcept;

    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "OnMeshAssigned", Name = "mesh")
    Array<DynamicMeshBlock> blocks_;
    ROCKS_SETTER(AssignBlocks, blocks_)
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "RebuildDrawing", Name = "tangents", Edit,
                   Category = "Rendering", DisplayName = "Tangents",
                   Help = "Where the tangents come from: the mesh, computed from the first UV "
                          "layer, or none.")
    DynamicMeshTangentMode tangents_ = DynamicMeshTangentMode::FromMesh;
    ROCKS_SETTER(AssignTangents, tangents_)
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "RebuildDrawing", Name = "flatShading", Edit,
                   Category = "Rendering", DisplayName = "Flat Shading",
                   Help = "Draws every triangle with one normal.")
    bool flatShading_ = false;
    ROCKS_SETTER(AssignFlatShading, flatShading_)
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "OnTwoSidedAssigned", Name = "twoSided", Edit,
                   Category = "Rendering", DisplayName = "Two Sided",
                   Help = "Draws the back of every triangle too.")
    bool twoSided_ = false;
    ROCKS_SETTER(AssignTwoSided, twoSided_)
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "RebuildDrawing", Name = "colorOverride", Edit,
                   Category = "Rendering", DisplayName = "Color Override",
                   Help = "Shows colors instead of the materials.")
    DynamicMeshColorMode colorOverride_ = DynamicMeshColorMode::None;
    ROCKS_SETTER(AssignColorOverride, colorOverride_)
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "RebuildDrawing", Name = "constantColor", Edit,
                   Category = "Rendering", DisplayName = "Constant Color",
                   EnableIf = "colorOverride == DynamicMeshColorMode::Constant",
                   Help = "The color that Color Override shows when it is Constant.")
    Color constantColor_ = Color::White();
    ROCKS_SETTER(AssignConstantColor, constantColor_)
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "RebuildDrawing", Name = "vertexColorSpace", Edit,
                   Category = "Rendering", DisplayName = "Vertex Color Space",
                   Help = "The conversion of the vertex colors before drawing.")
    DynamicMeshVertexColorSpace vertexColorSpace_ = DynamicMeshVertexColorSpace::Unchanged;
    ROCKS_SETTER(AssignVertexColorSpace, vertexColorSpace_)

    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "OnCollisionSettingAssigned",
                   Name = "complexCollision", Edit, Category = "Collision",
                   DisplayName = "Complex Collision",
                   Help = "Builds a collision mesh from the triangles.")
    bool complexCollision_ = false;
    ROCKS_SETTER(AssignComplexCollision, complexCollision_)
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "OnCollisionSettingAssigned",
                   Name = "collisionComplexity", Edit, Category = "Collision",
                   DisplayName = "Collision Complexity",
                   Help = "Which queries hit the simple shapes and which hit the triangles.")
    CollisionComplexity collisionComplexity_ = CollisionComplexity::SimpleAsComplex;
    ROCKS_SETTER(AssignCollisionComplexity, collisionComplexity_)
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "OnCollisionSettingAssigned", Name = "simpleCollision",
                   Edit, Category = "Collision", DisplayName = "Simple Collision",
                   Help = "The boxes, spheres, capsules and convexes that collide.")
    DynamicMeshSimpleCollision simpleCollision_;
    ROCKS_SETTER(AssignSimpleCollision, simpleCollision_)
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "OnDeferCollisionAssigned",
                   Name = "deferCollisionUpdates", Edit, Category = "Collision",
                   DisplayName = "Defer Collision Updates",
                   Help = "Keeps the previous collision after a mesh edit until UpdateCollision is "
                          "called.")
    bool deferCollisionUpdates_ = false;
    ROCKS_SETTER(AssignDeferCollisionUpdates, deferCollisionUpdates_)
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "OnCollisionSettingAssigned",
                   Name = "disableUvHitResults", Edit, Category = "Collision",
                   DisplayName = "Disable UV Hit Results",
                   Help = "Leaves the UVs out of the collision mesh even when the physics settings "
                          "support UVs from hit results. Saves memory and build time.")
    bool disableUvHitResults_ = false;
    ROCKS_SETTER(AssignDisableUvHitResults, disableUvHitResults_)

    // blocks_를 읽은 메시다. 필요할 때 읽는다.
    ROCKS_NATIVE() mutable DynamicMesh mesh_;
    // blocks_가 mesh_보다 새것이다. 만들 때는 읽어 온 값이 있을 수 있어 참이다.
    ROCKS_NATIVE() mutable bool meshStale_ = true;
    // mesh_가 blocks_보다 새것이다. 저장 값을 만들지 못했다.
    ROCKS_NATIVE() bool storageStale_ = false;
    // 편집이 저장 값을 만드는지다. 거짓이면 blocks_는 비어 있다.
    ROCKS_NATIVE() bool storesMesh_ = true;
    // 저장 값을 읽지 못한 까닭이다. 이미 알렸고, 읽거나 메시를 고치면 None이다.
    ROCKS_NATIVE() mutable ErrorCode readError_ = ErrorCode::None;
    // 메모리가 모자라 비어 보이던 메시를 읽었다. 다음 편집이 그림, 경계, 충돌을 맞춘다.
    ROCKS_NATIVE() mutable bool readRecovered_ = false;
    // 쓰기의 실패를 알렸다. 성공하면 지운다.
    ROCKS_NATIVE() bool writeFailed_ = false;
    // EditMesh 안이다.
    ROCKS_NATIVE() bool editing_ = false;
    ROCKS_NATIVE() mutable bool summaryKnown_ = false;
    ROCKS_NATIVE() mutable Summary summary_;
    // BeginEdit 때 mesh_의 세 버전이다.
    ROCKS_NATIVE() uint64 editShapeVersion_ = 0;
    ROCKS_NATIVE() uint64 editTopologyVersion_ = 0;
    ROCKS_NATIVE() uint64 editAttributeVersion_ = 0;
    ROCKS_NATIVE() uint64 contentRevision_ = 0;

    ROCKS_NATIVE() CollisionDue collisionDue_ = CollisionDue::None;
    ROCKS_NATIVE() bool holdCollisionUpdates_ = false;
    // 삼각형이 너무 많다고 알렸다. 상한 안으로 돌아오면 지운다.
    ROCKS_NATIVE() mutable bool collisionLimitReported_ = false;
    // 쓸 수 없는 단순 형상이 있다고 알렸다. 형상을 바꾸면 지운다.
    ROCKS_NATIVE() mutable bool badShapesReported_ = false;

    // 장면에 그리는 동안만 있다. 숨거나 등록을 풀면 놓는다.
    ROCKS_NATIVE() UniquePtr<detail::DynamicMeshDrawing> drawing_;
    // drawing_이 지금 메시나 설정과 다르다. 새로 만들 때까지 앞 모양을 그린다.
    ROCKS_NATIVE() bool drawStale_ = false;
    // 그릴 정점을 만드는 중이다. drawOptions_의 함수가 불릴 수 있다.
    ROCKS_NATIVE() bool preparingDrawing_ = false;
    // 그릴 메시를 만들지 못했다고 알렸다. 만들면 지운다.
    ROCKS_NATIVE() bool drawFailed_ = false;
    ROCKS_NATIVE() bool secondaryVisible_ = true;
    ROCKS_NATIVE() detail::DynamicMeshDrawOptions drawOptions_;
    ROCKS_NATIVE() AssetId overrideRenderMaterial_;
    ROCKS_NATIVE() AssetId secondaryRenderMaterial_;
};

} // namespace rocks
