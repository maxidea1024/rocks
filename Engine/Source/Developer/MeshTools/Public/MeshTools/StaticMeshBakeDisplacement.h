#pragma once

#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <MeshTools/StaticMeshBakeBulk.h>
#include <Object/AssetId.h>
#include <Object/ObjectHandle.h>

namespace rocks {

struct CookContext;

namespace mesh_cook {

struct StaticMeshBakeDisplacementData;

} // namespace mesh_cook

// 정적 메시를 쿠킹할 때 미는 높이 그림(StaticMesh::displacementMaps)의 사본이다(Docs/Design/Ignis
// 14.8.10절). 높이 텍스처가 다른 패키지에 있어 메시를 빌린 채 읽을 수 없으므로, 메시의 나머지
// 값보다 먼저 따로 읽는다. 메시와 패키지를 가리키지 않는다.
//
// 예:
//   StaticMeshBakeDisplacement displacement(allocator);
//   auto read = ReadStaticMeshBakeDisplacement(context, handle, displacement, dependencies);
//   // 이제 메시를 빌려 나머지를 읽는다.
//   auto input = ReadStaticMeshBakeInput(mesh, names, adjustment, out, &displacement);
//   auto key = ComputeStaticMeshBakeShapeKey(registry, access, mesh, adjustment, &displacement);
class ROCKS_MESHTOOLS_API StaticMeshBakeDisplacement final {
public:
    explicit StaticMeshBakeDisplacement(Allocator& allocator) noexcept;
    ~StaticMeshBakeDisplacement();
    StaticMeshBakeDisplacement(StaticMeshBakeDisplacement&& other) noexcept;
    StaticMeshBakeDisplacement& operator=(StaticMeshBakeDisplacement&& other) noexcept;
    StaticMeshBakeDisplacement(const StaticMeshBakeDisplacement&) = delete;
    StaticMeshBakeDisplacement& operator=(const StaticMeshBakeDisplacement&) = delete;

    // 밀 것이 없는지다. 읽은 적이 없어도 참이다.
    bool IsEmpty() const noexcept;

    // 빌드가 읽을 높이 그림의 원본을 out 뒤에 한 번씩 더한다. 오류: 할당 실패.
    Result<void> ListBulks(Array<StaticMeshBakeBulk>& out) const noexcept;

    // 읽기와 빌드가 쓴다. 밀 것이 없으면 null이다.
    const mesh_cook::StaticMeshBakeDisplacementData* Data() const noexcept {
        return data_.Get();
    }

private:
    friend ROCKS_MESHTOOLS_API Result<void>
    ReadStaticMeshBakeDisplacement(CookContext& context, ObjectHandle mesh,
                                   StaticMeshBakeDisplacement& out,
                                   Array<AssetId>& dependencies) noexcept;

    Allocator* allocator_ = nullptr;
    UniquePtr<mesh_cook::StaticMeshBakeDisplacementData> data_;
};

// mesh를 미는 높이 그림과 Polyte 설정을 읽는다. 밀지 않는 메시면 out이 비고 성공이다. 높이 그림의
// 원본은 읽지 않는다.
//
// 인자:
// - context: allocator, registry, access, package(mesh의 것), bulkSource를 채운다. dependencies는
//   높이 텍스처의 패키지를 여는 길이다.
// - mesh: StaticMesh다. 패키지를 열 수 있으므로 빌린 채 부르지 않는다.
// - out: 성공하면 통째로 바뀐다. 실패하면 그대로다.
// - dependencies: 높이 텍스처의 id를 한 번씩 뒤에 더한다. 열기 전에 적으므로 실패해도 그때까지의
//   것이 있다.
//
// 오류(진단은 context.failure): mesh가 비었거나 조립 메시(ReadStaticMeshBakeOccluder가 민다)면
// InvalidArgument, 틀린 voxel 설정이나 유한하지 않은 값 InvalidSetting, 열 수 없는 텍스처
// MissingDependency, 원본이 없거나 2D가 아닌 텍스처 InvalidSource, 할당 실패. 스레드: Registry 소유
// 스레드에서 부른다.
ROCKS_MESHTOOLS_API Result<void>
ReadStaticMeshBakeDisplacement(CookContext& context, ObjectHandle mesh,
                               StaticMeshBakeDisplacement& out,
                               Array<AssetId>& dependencies) noexcept;

} // namespace rocks
