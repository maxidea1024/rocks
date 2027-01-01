#pragma once

#include <Core/Containers/Array.h>
#include <Core/Result.h>
#include <Object/AssetId.h>
#include <Object/ObjectHandle.h>

namespace rocks {

class EditorPackageSet;
class StaticMesh;
class StaticMeshBakeDisplacement;
class StaticMeshBakeOccluderInput;
struct TargetProfile;

} // namespace rocks

// 메시의 굽기 모양 가운데 다른 패키지에 있는 것을 읽는다. 추출과 IgnisValidityProvider가 같은
// 판정을 하도록 함께 쓴다.
//
// 두 함수에 공통이다.
// - asset은 열려 있는 패키지이고 mesh는 그 안의 StaticMesh다. 부품과 높이 텍스처의 패키지를 열 수
//   있으므로 mesh를 빌린 채 부르지 않는다. 게임 스레드에서 부른다.
// - dependencies에는 결과가 기댄 다른 에셋의 id를 한 번씩 뒤에 더한다. 부품과 높이 텍스처, 그리고
//   열 때 찾지 못한 메시와 텍스처다. 실패해도 그때까지의 것이 있다. 이 가운데 하나라도 달라지면
//   다시 읽는다.
// - 부품이나 높이 텍스처의 참조가 끊겨 비어 있으면 쿠킹처럼 실패한다. 나중에 이어질 수 있으면
//   DependencyFailed이고(다른 프로그램이 파일을 쥐고 있거나, 쥔 동안에 연 메시가 아직 열려 있다),
//   에셋이 없거나 손상되었으면 NotFound다. 사용자가 비워 둔 칸은 실패가 아니다.
namespace rocks::detail {

// 원본이 있는 보통 메시이고 높이 그림의 칸이 있는지다. 참이면 메시의 나머지보다 먼저
// ReadMeshDisplacement를 부른다. 칸의 참조가 끊겨 비어 있어도 참이다.
bool HasDisplacementMaps(const StaticMesh& mesh) noexcept;

// 조립 메시(붙임이 있는 StaticMesh)의 모양을 읽는다(Docs/Design/Ignis 14.8.9절). 나머지 오류는
// ReadStaticMeshBakeOccluder와 같다.
Result<void> ReadAssemblyMesh(EditorPackageSet& packages, AssetId asset, ObjectHandle mesh,
                              const TargetProfile& profile, StaticMeshBakeOccluderInput& out,
                              Array<AssetId>& dependencies) noexcept;

// 보통 메시를 미는 높이 그림을 읽는다(Docs/Design/Ignis 14.8.10절). HasDisplacementMaps가 참인
// 메시에 부른다. 나머지 오류는 ReadStaticMeshBakeDisplacement와 같다.
Result<void> ReadMeshDisplacement(EditorPackageSet& packages, AssetId asset, ObjectHandle mesh,
                                  StaticMeshBakeDisplacement& out,
                                  Array<AssetId>& dependencies) noexcept;

} // namespace rocks::detail
