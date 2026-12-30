#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Error.h>
#include <Core/Math/Vector3.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <Meta/Annotations.h>
#include <Object/ObjectRefs.h>
#include <Object/SoftObjectRef.h>
#include <ProceduralMesh/ProceduralMeshCapOption.h>
#include <ProceduralMesh/ProceduralMeshComponent.h>
#include <ScriptWorld/ScriptWorldSystem.h>
#include <WorldIntegration/Components/StaticMeshComponent.h>

namespace rocks {

struct ProceduralMeshGeometry;

// Sparks가 절차 메시의 도형·자르기·복사 함수를 부르는 World 객체다(UE
// UKismetProceduralMeshLibrary — Docs/Design/DynamicMesh 4.5절). C++는 ProceduralShapes.h·
// ProceduralMeshSlicing.h·StaticMeshSections.h의 함수를 바로 쓴다. 구간을 만들고 바꾸는 함수는
// ProceduralMeshComponent에 있다.
//
// 오류: null이거나 없어진 컴포넌트는 InvalidArgument다. 나머지는 C++ 함수와 같다.
//
// 사용 예(Sparks — 상자를 만들어 반으로 자르고 윗조각을 띄운다):
//   let shapes = World.System<ProceduralMeshSystem>();
//   _ = shapes.CreateBox(mesh, 0, vec3(50, 50, 50), true);
//   let piece = shapes.Slice(mesh, vec3(0, 0, 80), vec3(0, 0, -1), true,
//                            ProceduralMeshCapOption.CreateNewSection, null);
ROCKS_CLASS(ScriptType)
class ROCKS_PROCEDURALMESH_API ProceduralMeshSystem final : public ScriptWorldSystem {
    ROCKS_GENERATED_BODY()

public:
    explicit ProceduralMeshSystem(Allocator& allocator) noexcept;

    // --- 도형: mesh의 구간 section을 새로 만든다 ---

    // 원점이 가운데인 상자다(GenerateBoxMesh). halfExtent는 cm다.
    ROCKS_FUNCTION(ScriptCallable)
    Result<void> CreateBox(WeakObjectRef<ProceduralMeshComponent> mesh, int32 section,
                           Vec3d halfExtent, bool collision) const noexcept;
    // 정점을 나눠 쓰는 평평한 격자다(CreateGridWelded). numX·numY는 정점 수, spacing은 cm다.
    ROCKS_FUNCTION(ScriptCallable)
    Result<void> CreateGrid(WeakObjectRef<ProceduralMeshComponent> mesh, int32 section, int32 numX,
                            int32 numY, float spacing, bool collision) const noexcept;
    // 칸마다 정점을 따로 쓰는 격자다(CreateGridSplit). UV1은 칸의 가운데다.
    ROCKS_FUNCTION(ScriptCallable)
    Result<void> CreateSplitGrid(WeakObjectRef<ProceduralMeshComponent> mesh, int32 section,
                                 int32 numX, int32 numY, float spacing,
                                 bool collision) const noexcept;
    // 격자의 삼각형 번호다(CreateGridTriangles). 정점 (x, y)의 번호는 x * numY + y다. 잘못된 크기와
    // 할당 실패는 빈 배열이고 Warning을 남긴다.
    ROCKS_FUNCTION(ScriptCallable, Pure)
    Array<int32> GridTriangles(int32 numX, int32 numY, bool winding) const noexcept;

    // --- 자르기와 복사 ---

    // 월드 평면으로 자른다(SliceProceduralMesh). planeNormal 쪽이 mesh에 남는다. createOtherHalf가
    // 참이면 빠지는 조각의 새 컴포넌트를 준다. 조각이 비었으면 null이다. 실패도 null이고 Warning을
    // 남긴다(mesh는 그대로다).
    ROCKS_FUNCTION(ScriptCallable)
    WeakObjectRef<ProceduralMeshComponent>
    Slice(WeakObjectRef<ProceduralMeshComponent> mesh, Vec3d planePosition, Vec3d planeNormal,
          bool createOtherHalf, ProceduralMeshCapOption cap,
          const SoftObjectRef<MaterialBase>& capMaterial) const noexcept;
    // source가 그리는 메시를 mesh에 복사한다(CopyFromStaticMeshComponent). mesh의 구간과 볼록체를
    // 모두 바꾼다.
    ROCKS_FUNCTION(ScriptCallable)
    Result<void> CopyFromStaticMesh(WeakObjectRef<StaticMeshComponent> source, int32 lod,
                                    WeakObjectRef<ProceduralMeshComponent> mesh,
                                    bool collision) const noexcept;

private:
    // build(geometry)로 만든 도형을 mesh의 구간에 넣는다.
    template <class Build>
    Result<void> Place(WeakObjectRef<ProceduralMeshComponent> mesh, int32 section, bool collision,
                       Build&& build) const noexcept;
    void WarnFailed(StringView function, ErrorCode error) const noexcept;

    ROCKS_NATIVE() Allocator* allocator_;
};

} // namespace rocks
