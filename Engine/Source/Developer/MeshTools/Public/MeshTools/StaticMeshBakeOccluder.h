#pragma once

#include <AssetRuntime/BulkData.h>
#include <Core/Containers/Array.h>
#include <Core/Hash/ContentHash.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <Object/AssetId.h>
#include <Object/ObjectHandle.h>

namespace rocks {

class NamePool;
class PackageBulkSource;
class WorkerScheduler;
struct AssetDiagnostic;
struct CookContext;
struct StaticMeshBuildResult;

namespace mesh_cook {

struct StaticMeshBakeOccluderData;

} // namespace mesh_cook

// 빌드가 읽을 원본 하나와 그것을 담은 패키지다.
struct StaticMeshBakeBulk {
    AssetId package{};
    BulkDataRef ref{};
};

// 조립 메시(StaticMesh::assembly)를 부품까지 펼치는 데 드는 값의 사본이다(Docs/Design/Ignis
// 14.8.9절). 메시와 패키지를 가리키지 않으므로, 모두 닫은 뒤에 다른 스레드에서 빌드할 수 있다.
//
// 예:
//   StaticMeshBakeOccluderInput input(allocator);
//   // 메시를 연 스레드에서 읽는다.
//   auto read = ReadStaticMeshBakeOccluder(context, mesh, input, dependencies);
//   // 빌드는 아무 스레드에서나 한다.
//   auto built = BuildStaticMeshBakeOccluder(input, bulk, names, nullptr, nullptr, out);
class ROCKS_MESHTOOLS_API StaticMeshBakeOccluderInput final {
public:
    explicit StaticMeshBakeOccluderInput(Allocator& allocator) noexcept;
    ~StaticMeshBakeOccluderInput();
    StaticMeshBakeOccluderInput(StaticMeshBakeOccluderInput&& other) noexcept;
    StaticMeshBakeOccluderInput& operator=(StaticMeshBakeOccluderInput&& other) noexcept;
    StaticMeshBakeOccluderInput(const StaticMeshBakeOccluderInput&) = delete;
    StaticMeshBakeOccluderInput& operator=(const StaticMeshBakeOccluderInput&) = delete;

    // 읽었는지다. 거짓이면 아래 함수들이 빈 값을 준다.
    bool IsRead() const noexcept {
        return data_.Get() != nullptr;
    }

    // 조립 메시의 굽기 모양 키다. 보통 메시의 ComputeStaticMeshBakeShapeKey에 해당한다. 펼친 모양을
    // 정하는 값만 담는다. 엔진의 빌드 버전은 넣지 않는다(엔진을 올릴 때 구운 조명이 모두 무효가
    // 되지 않게 한다).
    ContentHash ShapeKey() const noexcept;

    // 메시나 부품에 LOD 그룹이 있어 context.profile이 결과를 바꿀 수 있는지다. 거짓이면 어느
    // 프로파일로 읽어도 같다.
    bool UsesLodGroup() const noexcept;

    // 빌드가 읽을 원본을 out 뒤에 한 번씩 더한다. 오류: 할당 실패.
    Result<void> ListBulks(Array<StaticMeshBakeBulk>& out) const noexcept;

private:
    friend ROCKS_MESHTOOLS_API Result<void>
    ReadStaticMeshBakeOccluder(CookContext& context, ObjectHandle mesh,
                               StaticMeshBakeOccluderInput& out,
                               Array<AssetId>& dependencies) noexcept;
    friend ROCKS_MESHTOOLS_API Result<void>
    BuildStaticMeshBakeOccluder(const StaticMeshBakeOccluderInput& input, PackageBulkSource& bulk,
                                NamePool& names, WorkerScheduler* scheduler, Allocator* scratch,
                                StaticMeshBuildResult& out, AssetDiagnostic* failure) noexcept;

    Allocator* allocator_ = nullptr;
    UniquePtr<mesh_cook::StaticMeshBakeOccluderData> data_;
};

// 조립 메시를 펼치는 데 드는 값을 읽는다. 빌드하지 않는다. 펼친 메시는 쿠킹하는 LOD
// 0(Docs/Design/Polyte 11.7절)과 같은 삼각형이다. 붙임들이 같은 UV를 나눠 쓰므로 라이트맵은 받지
// 않는다.
//
// 인자:
// - context: allocator, registry, access, package(mesh의 것), bulkSource, profile을 채운다. entry는
//   로그의 경로에 쓰고 없어도 된다. dependencies는 부품과 높이 텍스처의 패키지를 여는 길이다.
// - mesh: 붙임이 있는 StaticMesh다. 패키지를 열 수 있으므로 빌린 채 부르지 않는다.
// - out: 성공하면 통째로 바뀐다. 실패하면 그대로다.
// - dependencies: 다른 패키지에서 읽은 에셋(부품, 부품의 부품, 높이 텍스처)의 id를 한 번씩 뒤에
//   더한다. 열기 전에 적으므로 실패해도 그때까지의 것이 있다. 틀린 부품을 고치면 다시 읽을 수 있게
//   하려는 것이다.
//
// 오류(진단은 context.failure): mesh가 비었거나 조립 메시가 아님, 채우지 않은 인자 InvalidArgument,
// 틀린 조립 목록이나 voxel 설정 InvalidSetting, 열 수 없는 부품이나 텍스처 MissingDependency,
// 원본이 없는 부품이나 텍스처 InvalidSource, 할당 실패. 스레드: Registry 소유 스레드에서 부른다.
ROCKS_MESHTOOLS_API Result<void> ReadStaticMeshBakeOccluder(CookContext& context, ObjectHandle mesh,
                                                            StaticMeshBakeOccluderInput& out,
                                                            Array<AssetId>& dependencies) noexcept;

// 읽어 둔 값으로 펼친 메시를 만든다. UV는 쿠킹처럼 half로 반올림한다(useFullPrecisionUVs가
// 거짓이면). 같은 입력이면 결과가 bit까지 같고 scheduler와 관계없다.
//
// 인자: bulk는 ListBulks가 준 원본을 모두 읽을 수 있어야 한다. names는 mesh를 담은 Registry의 Name
// pool이다. scheduler와 scratch가 모두 있으면 나눠 만들고, 이때 scratch는 여러 스레드가 함께 쓸 수
// 있어야 한다. out은 성공하면 통째로 바뀌고, 실패하면 그대로다. failure는 없어도 된다.
//
// 오류: 읽은 적이 없는 입력 InvalidArgument, 원본 읽기와 빌드의 오류, 없는 UV 채널로 미는 메시
// InvalidArgument, 한 cluster에 머티리얼이 지나치게 많음 Unsupported, 할당 실패. 스레드: 아무
// 스레드. bulk는 부른 스레드에서만 읽는다.
ROCKS_MESHTOOLS_API Result<void>
BuildStaticMeshBakeOccluder(const StaticMeshBakeOccluderInput& input, PackageBulkSource& bulk,
                            NamePool& names, WorkerScheduler* scheduler, Allocator* scratch,
                            StaticMeshBuildResult& out,
                            AssetDiagnostic* failure = nullptr) noexcept;

} // namespace rocks
