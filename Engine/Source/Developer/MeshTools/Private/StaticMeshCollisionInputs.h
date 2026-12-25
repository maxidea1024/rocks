#pragma once

#include <AssetCooker/CookProcessor.h>
#include <AssetRuntime/PackageWriter.h>
#include <Core/Hash/ContentHash.h>
#include <Core/Math/Shapes.h>
#include <Core/Text/Name.h>
#include <Mesh/StaticMesh/StaticMeshRenderLod.h>
#include <MeshTools/StaticMeshPacking.h>
#include <Object/ObjectHandle.h>

#include "StaticMeshLodInputs.h"

// 정적 메시의 충돌 삼각형을 만드는 입력과 빌드다(Docs/Design/PhysicsModule 7.1.30절 PH6e5a). 정적
// 메시 쿠킹 처리기와 BuildStaticMeshCollision(Docs/Design/EngineRuntime 46.6절)이 같이 쓴다.
namespace rocks {

class NamePool;

} // namespace rocks

namespace rocks::mesh_cook {

// complex 충돌 메시 쿠킹 입력이다(PhysicsModule 7.1.30절 PH6e5a — UE ComplexCollisionMesh). mesh가
// null이면 없다(이 메시 충돌 LOD를 쓴다).
struct ComplexMeshInput {
    ObjectHandle mesh{};
    AssetId asset{};
    PackageBulkSource* bulk = nullptr;
    // 대상 메시 충돌 LOD의 쿠킹 입력이다(대상 lodForCollision을 대상 쿠킹 LOD 번호로 옮겨 자름).
    LodInput input;
    // 대상 입력의 키 조각이다(asset id·원본 정체성·유효 빌드 설정·섹션 키·lodForCollision).
    ContentHash key{};
};

// complexCollisionMesh를 푼다(주 메시 읽기 Borrow 밖에서 — 의존 Open이 패키지를 연다): 비었거나 이
// 메시 자신(self)이면 없음이다. 같은 패키지의 다른 StaticMesh면 이 패키지 bulk 원본, 다른 패키지면
// 그 bulk 원본(Build 의존 — 없으면 Open)과 대상 충돌 LOD 입력·키 조각을 채운다(UE
// ComplexCollisionMesh != this — 패키지와 무관). 오류(진단은 context.failure, related = 대상 패키지
// id): 의존을 열 수 없음·dependencies 없음·대상이 StaticMesh가 아님·패키지 밖 객체
// MissingDependency, 대상 원본 LOD 수 상한 초과 InvalidSetting, 대상 LOD 입력 없음 InvalidSource,
// Registry·할당 오류.
Result<void> ResolveComplexMesh(CookContext& context, NamePool& names, Name profileName,
                                ObjectHandle self, ObjectHandle complex,
                                ComplexMeshInput& out) noexcept;

// 빌드하고 쿠킹 형식으로 패킹한 LOD 하나다.
struct PackedMeshLod {
    explicit PackedMeshLod(Allocator& allocator) noexcept : lod(allocator), bytes(allocator) {
    }

    StaticMeshRenderLod lod;
    Array<uint8> bytes;
    Box<double> box{};
    double sphereRadius = 0.0;
};

// mesh(context.registry의 StaticMesh, 패키지 asset)의 input LOD를 그 메시의 섹션 정보와 input의
// 빌드 설정으로 빌드하고 패킹한다. bulk는 mesh 패키지의 저장소다. 읽기 Borrow 밖에서 부른다.
// 오류(진단 related = asset): 메시를 읽지 못함 MissingDependency, 소스를 읽지 못함 InvalidSource,
// 빌드 오류, 할당 실패.
Result<void> BuildPackedMeshLod(CookContext& context, NamePool& names, AssetId asset,
                                ObjectHandle mesh, PackageBulkSource& bulk, const LodInput& input,
                                MeshColorFormat color, PackedMeshLod& out) noexcept;

} // namespace rocks::mesh_cook
