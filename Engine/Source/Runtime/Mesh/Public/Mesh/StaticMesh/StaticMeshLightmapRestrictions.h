#pragma once

#include <Base/Compiler.h>
#include <Core/Containers/Span.h>
#include <Mesh/StaticMesh/StaticMesh.h>

namespace rocks {

class NamePool;

// 라이트맵 굽기가 받는 UV 채널 수 상한이다(UE Lightmass MAX_TEXCOORDS).
inline constexpr uint32 StaticMeshLightmapMaxTexCoords = 4;

// 라이트맵 해상도의 하한이다(UE EnforceLightmapRestrictions — 텍스처 라이트맵만 쓰므로 4 미만은
// 4).
inline constexpr int32 StaticMeshMinLightMapResolution = 4;

// LightmapSettingAdjusted 경고의 detail(쿠킹 진단 setting·임포트 경고 detail)이다. 바뀐 필드마다
// 경고 하나를 남긴다.
enum class StaticMeshLightmapField : uint32 {
    LightMapResolution,
    LightMapCoordinateIndex
};

// 렌더 LOD 하나의 정점 수와 UV 채널 수다(render 경로 입력).
struct StaticMeshLodUvInfo {
    uint32 vertexCount = 0;
    uint32 texCoordChannels = 0;
};

// 제약을 적용한 라이트맵 설정이다. changed는 두 값 가운데 하나라도 메시 값과 다른지다.
struct StaticMeshLightmapSettings {
    int32 lightMapResolution = StaticMeshDefaultLightMapResolution;
    int32 lightMapCoordinateIndex = 0;
    bool changed = false;
};

// 쿠킹 렌더 LOD의 UV 채널 수다(texCoords stream마다 두 채널, 마지막 stream이 2성분 형식이면 한
// 채널). 형식이 UV 형식이 아닌 stream은 두 채널로 센다(로드 검사 ValidateStaticMeshRenderData가
// 먼저 거른다).
ROCKS_MESH_API uint32 StaticMeshRenderLodTexCoordCount(const StaticMeshRenderLod& lod) noexcept;

// 라이트맵 설정 제약이다(Docs/Design/Ignis 14.7.3절, UE UStaticMesh::EnforceLightmapRestrictions —
// bUseRenderData = true, StaticMesh.cpp:9731–9815). 메시를 바꾸지 않고 적용할 값을 돌려준다.
// - 해상도 = max(값, StaticMeshMinLightMapResolution).
// - 채널 수 상한 NumUVs = StaticMeshLightmapMaxTexCoords에서 시작해, builtLods 가운데 정점이 있는
//   LOD마다 min(NumUVs, max(채널 수, 1))이다(UE 정점 버퍼는 UV를 1채널 이상으로 잡는다). 정점 0인
//   LOD(MinLod로 벗긴 LOD 등)는 건너뛴다. builtLods가 비면(렌더 데이터 없음) NumUVs = 1이다.
// - 좌표 번호 = clamp(값, 0, NumUVs − 1).
//
// 빌드 결과를 소비하는 곳(쿠킹 처리기, 굽기 장면 추출, 렌더 proxy의 라이트맵 좌표 번호)이 이 값을
// 쓴다. 값이 바뀌면 쓰는 쪽이 LightmapSettingAdjusted 경고를 남긴다.
//
// 사용 예(쿠킹 — 쿠킹한 렌더 LOD로 센다. 캐시 적중에도 빌드 결과 없이 셀 수 있다):
//   StaticMeshLodUvInfo lods[StaticMeshMaxLods] = {};
//   for (usize i = 0; i < count; ++i) {
//       lods[i].vertexCount = renderLods[i].vertexCount;
//       lods[i].texCoordChannels = StaticMeshRenderLodTexCoordCount(renderLods[i]);
//   }
//   const StaticMeshLightmapSettings applied =
//       EnforceStaticMeshLightmapRestrictions(mesh, Span<const StaticMeshLodUvInfo>(lods, count));
//   if (applied.changed) {
//       // 바뀐 필드마다 LightmapSettingAdjusted 경고, 쿠킹 패키지 값에 적용
//   }
ROCKS_MESH_API StaticMeshLightmapSettings EnforceStaticMeshLightmapRestrictions(
    const StaticMesh& mesh, Span<const StaticMeshLodUvInfo> builtLods) noexcept;

// 메시 대신 메시의 lightMapResolution과 lightMapCoordinateIndex를 받는다. 메시를 닫은 뒤에 쓴다.
ROCKS_MESH_API StaticMeshLightmapSettings
EnforceStaticMeshLightmapRestrictions(int32 lightMapResolution, int32 lightMapCoordinateIndex,
                                      Span<const StaticMeshLodUvInfo> builtLods) noexcept;

#if ROCKS_WITH_EDITOR_DATA
// 원본 LOD로 하는 라이트맵 설정 제약이다(UE bUseRenderData = false — StaticMeshEditorTools.cpp:305,
// 임포트가 쓴다). 해상도·좌표 번호 규칙은 위와 같고 NumUVs만 원본에서 센다.
// - LOD i가 생성 LOD(IsStaticMeshLodGenerated)면 원본 LOD = reduction.baseLod, 아니면 i다. 생성
//   LOD이면서 원본 LOD가 자기가 아니면 건너뛴다(base LOD가 따로 센다).
// - 남는 LOD(생성 LOD가 아니거나 원본 LOD가 자기)에 원본(hasSource)이 없으면 NumUVs = 1로 끝낸다
//   (UE GetMeshDescription null). 원본 LOD 번호는 늘 자기라 범위 밖이 생기지 않는다.
// - 코너가 없는 원본은 건너뛴다. 아니면 채널 수 = 원본 코너 TexCoord 속성의 채널 수(속성이
//   없으면 1 — UE 정적 메시 속성은 UV 1채널로 등록된다)이고, 그 LOD 빌드 설정이
//   generateLightmapUVs면 max(그것, dstLightmapIndex + 1)이다. NumUVs = min(NumUVs, 채널 수)다.
// - LOD가 없으면 NumUVs = 1이다.
// 원본 채널 수는 MeshSourceData 속성 레코드에서 읽는다(bulk를 읽지 않는다). names는 레코드 이름을
// 비교할 pool이다(레코드 Name을 만든 pool).
ROCKS_MESH_API StaticMeshLightmapSettings
EnforceStaticMeshLightmapRestrictionsFromSource(const StaticMesh& mesh, NamePool& names) noexcept;
#endif

} // namespace rocks
