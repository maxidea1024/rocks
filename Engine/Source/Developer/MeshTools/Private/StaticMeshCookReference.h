#pragma once

#include <AssetCooker/CookProcessor.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>
#include <Core/Text/NamePool.h>
#include <Mesh/StaticMesh/StaticMeshRenderLod.h>
#include <MeshTools/StaticMeshBuilder.h>
#include <MeshTools/StaticMeshPacking.h>

#include "StaticMeshLodInputs.h"

// 정적 메시를 쿠킹하면서 다른 정적 메시의 LOD 하나를 만든다: complex 충돌 메시(PhysicsModule
// 7.1.30절 PH6e5a)와 거리장 대체 메시(Docs/Design/Renderer 37.5a절)가 함께 쓴다.
namespace rocks::mesh_cook {

// 다른 메시를 만드는 규칙과, 메시 자신의 쿠킹이 민 대체 메시에서 충돌을 만드는 규칙의 버전이다.
// 같은 입력에서 결과가 달라지게 고치면 올린다. Collision과 Cooked의 키, 미는 메시의 너겟 키에 든다.
// 2: 충돌 LOD가 높이 그림으로 민 모양을 쓰고(Docs/Design/Polyte 9.8.4절), 삼각형 순서가 그리는
// LOD와 같다.
inline constexpr uint32 ReferencedMeshVersion = 2;

// 대상 메시의 어느 LOD를 만드는지다.
enum class ReferencedMeshLod : uint8 {
    // 대상의 충돌 LOD다(대상 lodForCollision을 대상 쿠킹 LOD 번호로 옮겨 자른다). 높이 그림으로
    // 미는 메시면 쿠킹한 메시처럼 민 모양이다.
    Collision,
    // 대상을 쿠킹했을 때의 LOD 0이다. 높이 그림으로 미는 메시면 민 모양이고, 결과의 bounds는 쿠킹한
    // 메시의 상자다(밀기 전과 민 뒤를 모두 담는다).
    Cooked,
    // Cooked의 bounds만 쓴다. 밀지 않는 메시는 라이트맵 UV를 만들지 않아 빠르고, 그래서 삼각형과
    // 정점의 순서는 쿠킹한 메시와 다를 수 있다.
    Bounds,
    // 대상의 가장 고운 LOD다. 조립 메시가 아니면 밀기 전 모양이다.
    First,
    // 쿠킹하는 메시 자신의 가장 고운 LOD다(target에 self를 준다). 쿠킹이 만든 LOD 0과 같도록
    // 라이트맵 UV도 만든다(Docs/Design/Polyte 3.5절). 조립 메시면 바탕만이다.
    Own,
    // 조립 메시에 넣을 부품의 가장 고운 LOD다. 그 메시도 조립 메시면 바탕만이고(붙임은
    // CollectMeshAssembly가 편다) 바탕이 비었으면 out.mesh가 null이다.
    Part
};

struct ReferencedMeshBuild;

// 대상 메시의 쿠킹 입력이다. mesh가 null이면 쓸 대상이 없다(이 메시를 쓴다).
struct ReferencedMeshInput {
    ROCKS_MESHTOOLS_API ReferencedMeshInput() noexcept;
    ROCKS_MESHTOOLS_API ~ReferencedMeshInput();
    ROCKS_MESHTOOLS_API ReferencedMeshInput(ReferencedMeshInput&& other) noexcept;
    ROCKS_MESHTOOLS_API ReferencedMeshInput& operator=(ReferencedMeshInput&& other) noexcept;
    ReferencedMeshInput(const ReferencedMeshInput&) = delete;
    ReferencedMeshInput& operator=(const ReferencedMeshInput&) = delete;

    ObjectHandle mesh{};
    AssetId asset{};
    // 대상 패키지의 bulk 원본이다. null이면 CookContext::bulkSource다(DetachBulk).
    PackageBulkSource* bulk = nullptr;
    // 만들 LOD까지의 입력이다. 마지막이 만들 LOD이고, 앞의 것은 그 LOD가 차례로 줄이는
    // 기준이다(reduceFrom은 chain 안의 번호다).
    LodInput chain[StaticMeshMaxLods];
    uint32 chainCount = 0;
    // 대상 입력의 키 조각이다(asset id, chain마다 원본 정체성·유효 빌드 설정·섹션 키·축소 설정,
    // 충돌 LOD 번호, 조립 메시면 그 입력).
    ContentHash key{};
    // 만들 LOD가 대상의 LOD 0이거나 그것을 줄인 것이고 대상이 조립 메시다. 그러면 LOD 0은 부품까지
    // 펼친 메시다(Docs/Design/Polyte 11.7절). Own과 Part는 늘 거짓이다.
    bool assembly = false;
    // 만들 LOD가 대상의 LOD 0이거나 그것을 줄인 것이고 대상을 높이 그림으로 민다. 그러면 LOD 0은 민
    // 대체 메시다(Docs/Design/Polyte 9.8.4절). Collision, Cooked, Bounds만 참이고 조립 메시면
    // 거짓이다(펼친 메시에 민 바탕이 이미 있다).
    bool displaced = false;
    // Cooked나 Bounds다. 결과의 bounds에 민 모양을 합친다.
    bool wantsCookedBounds = false;
    // 빌드에 드는 값이다. mesh가 null이 아니면 있다.
    UniquePtr<ReferencedMeshBuild> build;
};

// 메시가 가리키는 다른 에셋이다.
struct ReferencedAsset {
    AssetId asset{};
    PackageBulkSource* bulk = nullptr;
};

// 대상 에셋 때문에 실패했다(CookFail에 진단 related = 대상 패키지 id — 이 메시 실패와 가른다).
Result<void> ReferencedAssetFail(const CookContext& context, AssetId target,
                                 AssetDiagnosticCode code, ErrorCode error,
                                 uint64 detail = 0) noexcept;

// other가 든 패키지의 id와 bulk 원본을 찾는다. 이 패키지의 것이면 이 패키지 bulk이고, 다른 패키지면
// Build 의존에서 찾고 없으면 연다. 오류(진단은 context.failure): 패키지 밖 객체, dependencies
// 없음, 열 수 없음은 모두 MissingDependency다.
Result<ReferencedAsset> OpenReferencedAsset(CookContext& context, ObjectHandle other) noexcept;

// 대상 메시를 푼다(주 메시 읽기 Borrow 밖에서 — 의존 Open이 패키지를 연다). target이 비었거나 이
// 메시 자신(self)이면 out.mesh가 null이다(Own이면 self도 푼다). 같은 패키지의 다른 StaticMesh면 이
// 패키지 bulk 원본, 다른 패키지면 그 bulk 원본(Build 의존 — 없으면 Open)과 LOD 입력·키 조각을
// 채운다. 오류(진단은 context.failure, related = 대상 패키지 id): 의존을 열 수 없음·dependencies
// 없음·대상이 StaticMesh가 아님·패키지 밖 객체 MissingDependency, 대상 원본 LOD 수 상한 초과
// InvalidSetting, 대상 LOD 입력 없음(빈 메시 포함 — 이 메시로 조용히 바꾸지 않는다) InvalidSource,
// Registry·할당 오류. 대상이 조립 메시면 CollectMeshAssembly의 오류, 미는 메시면
// CollectMeshDisplacement의 오류도 난다. 대상의 높이 그림 경고는 대상을 쿠킹할 때 나오므로 여기서는
// 알리지 않는다.
ROCKS_MESHTOOLS_API Result<void> ResolveReferencedMesh(CookContext& context, NamePool& names,
                                                       Name profileName, ObjectHandle self,
                                                       ObjectHandle target, ReferencedMeshLod lod,
                                                       ReferencedMeshInput& out) noexcept;

// 푼 대상과 그 부품, 높이 그림의 bulk 원본을 비운다. 그 뒤의 빌드는 모두
// CookContext::bulkSource에서 읽는다. 패키지를 닫은 뒤에 빌드할 때 부른다.
void DetachBulk(ReferencedMeshInput& target) noexcept;

// 푼 대상(mesh가 null이 아님)의 LOD를 그 패키지 bulk로 빌드한다. 정점 순서를 바꾸기 전 결과다.
// pack은 그 LOD의 섹션 정보다. 밀었으면 라이트맵 UV도 있다. Registry를 보지 않는다. 대상과 부품에
// 스킨 메시가 없으면 context의 allocator와 failure만 있으면 되고, scheduler와 scratch가 있으면 나눠
// 만든다. 오류는 BuildReferencedMesh와 같다.
ROCKS_MESHTOOLS_API Result<void> BuildReferencedLod(CookContext& context, NamePool& names,
                                                    const ReferencedMeshInput& target,
                                                    StaticMeshBuildResult& out,
                                                    Array<MeshSectionInfo>& pack) noexcept;

// 푼 대상(mesh가 null이 아님)의 LOD를 그 패키지 bulk로 빌드하고 패킹한다(대상의 섹션 정보·빌드
// 설정, 색 형식은 color). bounds는 빌드한 메시의 bounds다. 오류: 원본 로드 실패 InvalidSource(그
// 오류), 빌드 실패는 그 진단 코드, 부품과 높이 그림의 오류, 할당 실패.
Result<void> BuildReferencedMesh(CookContext& context, NamePool& names,
                                 const ReferencedMeshInput& target, MeshColorFormat color,
                                 StaticMeshRenderLod& lod, Array<uint8>& bytes,
                                 MeshBuildBounds& bounds) noexcept;

} // namespace rocks::mesh_cook
