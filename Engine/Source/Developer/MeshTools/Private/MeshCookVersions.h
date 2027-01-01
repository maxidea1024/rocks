#pragma once

#include <AssetNugget/NuggetKey.h>
#include <Core/Containers/Span.h>
#include <Core/Text/StringView.h>

// 메시 쿠킹의 결과를 바꾸는 빌드 규칙 버전들이다(Docs/Design/MeshAnimationAssets 5.5.2절 10).
//
// 너겟 키는 그 너겟을 만들 때 쓴 버전만 담는다. 패키지를 다시 쿠킹할지는 처리기의 설정 키가
// 정하므로, 너겟 키에만 있는 버전을 올리면 이미 쿠킹한 패키지가 옛 결과로 남는다. 새 버전을 너겟
// 키에 넣으면 그 결과를 담는 아래 테이블에도 넣는다. 너겟 값의 배치만 정하는 머리의 형식 버전은
// 쿠킹 결과를 바꾸지 않으므로 넣지 않는다.
//
// 사용 예:
//   WriteMeshCookVersions(writer, SkeletalMeshCookVersions());
namespace rocks::mesh_cook {

struct MeshCookVersion {
    // 상수의 이름이다(시험이 찾는다. 키에는 넣지 않는다).
    StringView name;
    uint32 value = 0;
};

// 정적 메시 패키지의 것이다(LOD, 대체 메시, Polyte, 조립 메시, 거리장, 카드).
ROCKS_MESHTOOLS_API Span<const MeshCookVersion> StaticMeshCookVersions() noexcept;

// 스킨 메시 패키지의 것이다(LOD, 본 빼기, 천, Polyte, 조립 메시와 그 정적 메시 부품).
ROCKS_MESHTOOLS_API Span<const MeshCookVersion> SkeletalMeshCookVersions() noexcept;

// BuildStaticMeshCollision 결과의 것이다(조립 메시면 펼친 삼각형을 쓴다).
ROCKS_MESHTOOLS_API Span<const MeshCookVersion> StaticMeshCollisionVersions() noexcept;

// 버전 값을 차례로 쓴다.
ROCKS_MESHTOOLS_API void WriteMeshCookVersions(NuggetKeyWriter& writer,
                                               Span<const MeshCookVersion> versions) noexcept;

} // namespace rocks::mesh_cook
