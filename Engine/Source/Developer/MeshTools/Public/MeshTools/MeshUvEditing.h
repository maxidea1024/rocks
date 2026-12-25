#pragma once

#include <AssetRuntime/BulkData.h>
#include <Core/Optional.h>
#include <Core/Result.h>
#include <Mesh/MeshBuildSettings.h>
#include <Object/AssetId.h>

// 정적 메시 원본의 UV 채널을 지우는 함수다(Docs/Design/MeshEditor 16.8절 — UE
// UStaticMesh::RemoveUVChannel). 정적 메시 편집기가 쓴다. 차례는 FindStaticMeshCookedLod(보이는
// LOD의 원본 번호) → StageUvsWithoutChannel(새 bulk를 열린 패키지에 둠) → 편집 안에서
// RemoveStaticMeshUvChannel이다.
namespace rocks {

class EditorPackageSet;
class NamePool;
class StaticMesh;
struct MeshSourceData;

// 쿠킹한 LOD 하나가 읽는 원본이다.
struct StaticMeshCookedLod {
    // 원본 LOD 번호다.
    uint32 sourceLod = 0;
    // 자료를 읽는 원본 LOD 번호다. 앞 LOD를 줄여 만드는 LOD면 그 기준의 번호다.
    uint32 dataLod = 0;
    // 원본 대신 baked를 읽는다(생성 LOD).
    bool baked = false;

    // 제 원본을 읽는지다. 거짓이면 그 LOD의 원본을 고쳐도 쿠킹한 LOD가 바뀌지 않는다.
    bool ReadsOwnSource() const noexcept {
        return dataLod == sourceLod && !baked;
    }
};

// 쿠킹한 메시의 LOD 번호 cookedLod가 읽는 원본이다. 원본 없는 LOD는 쿠킹에서 빠져 번호가
// 당겨지므로, 화면에 보이는 LOD의 원본을 고치기 전에 이것으로 번호를 바꾼다. 없는 번호면 빈 값이다.
//
// 사용 예:
//   const Optional<StaticMeshCookedLod> lod = FindStaticMeshCookedLod(mesh, shownLod);
//   if (lod.HasValue() && lod.Value().ReadsOwnSource()) { ...
//   mesh.sourceLods[lod.Value().sourceLod] ... }
ROCKS_MESHTOOLS_API Optional<StaticMeshCookedLod>
FindStaticMeshCookedLod(const StaticMesh& mesh, uint32 cookedLod) noexcept;

// 메시를 쿠킹하면 나오는 LOD 수다.
ROCKS_MESHTOOLS_API uint32 StaticMeshCookedLodCount(const StaticMesh& mesh) noexcept;

// 원본의 UV 채널 수다. UV가 없으면 0이다.
ROCKS_MESHTOOLS_API uint32 MeshSourceUvChannels(const MeshSourceData& data,
                                                const NamePool& names) noexcept;

// UV 채널이 sourceChannels개인 원본을 build로 쿠킹하면 나오는 채널 수다. 라이트맵 UV를 만드는
// 설정은 채널을 늘릴 수 있다. baked를 읽는 LOD는 채널을 늘리지 않으므로 쓰지 않는다.
ROCKS_MESHTOOLS_API uint32 StaticMeshCookedUvChannels(const MeshBuildSettings& build,
                                                      uint32 sourceChannels) noexcept;

// 쿠킹이 읽는 원본이 모두 id의 파일에 있는 값인지다. 저장한 뒤 원본을 바꿨거나(LOD 임포트, UV 채널
// 지우기, 그 실행 취소) 아직 저장하지 않은 패키지면 거짓이다. 화면이 저장된 메시를 보이는 동안
// 보이는 LOD와 채널의 번호를 믿어도 되는지 이것으로 안다.
ROCKS_MESHTOOLS_API bool AreStaticMeshSourcesSaved(const EditorPackageSet& packages, AssetId id,
                                                   const StaticMesh& mesh) noexcept;

// 라이트맵 UV 만들기가 채널을 쓰는 방식이다.
enum class LightmapUvUse : uint8 {
    None,
    // 배치할 UV를 읽는 채널이다(srcLightmapIndex).
    Source,
    // 만든 UV를 쓰는 채널이다(dstLightmapIndex).
    Destination,
};

// 빌드 설정이 라이트맵 UV를 만들면 channel을 쓰는 방식이고, 만들지 않으면 None이다. None이 아닌
// 채널은 지울 수 없다.
ROCKS_MESHTOOLS_API LightmapUvUse LightmapUseOfUvChannel(const MeshBuildSettings& build,
                                                         uint32 channel) noexcept;

// data의 UV에서 channel을 뺀 값을 열린 패키지 id의 저장 전 bulk로 두고 그 ref를 준다. data는
// 그대로다. 편집이 실패하면 부른 쪽이 EditorPackageSet::UnstageBulk로 뗀다.
//
// 오류: 채널이 하나뿐이거나 없는 channel InvalidArgument, 열리지 않은 패키지 NotFound, UV bulk의
// 크기가 맞지 않음 CorruptData, bulk 읽기의 오류, 할당 실패.
ROCKS_MESHTOOLS_API Result<BulkDataRef> StageUvsWithoutChannel(EditorPackageSet& packages,
                                                               AssetId id, const NamePool& names,
                                                               const MeshSourceData& data,
                                                               uint32 channel) noexcept;

// 원본 LOD lod의 UV channel을 지운다. uvs는 StageUvsWithoutChannel이 둔 값이다. 지운 채널보다 큰
// 라이트맵 번호는 하나씩 준다: 그 LOD의 srcLightmapIndex·dstLightmapIndex와 메시의
// lightMapCoordinateIndex(UE와 같다). 할당하지 않는다.
//
// 사용 예:
//   auto uvs = StageUvsWithoutChannel(packages, id, names, mesh.sourceLods[lod].source, channel);
//   ...편집 안에서...
//   auto removed = RemoveStaticMeshUvChannel(mesh, names, lod, channel, uvs.Value());
//
// 오류(InvalidArgument, 아무것도 고치지 않는다): 원본이 없는 LOD, 채널이 하나뿐이거나 없는
// channel, 라이트맵 UV 만들기가 쓰는 channel, 크기가 맞지 않는 uvs.
ROCKS_MESHTOOLS_API Result<void> RemoveStaticMeshUvChannel(StaticMesh& mesh, const NamePool& names,
                                                           uint32 lod, uint32 channel,
                                                           const BulkDataRef& uvs) noexcept;

} // namespace rocks
