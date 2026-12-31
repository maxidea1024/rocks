#pragma once

#include <Core/Containers/Array.h>
#include <Core/Result.h>
#include <Object/AssetId.h>
#include <Object/ObjectHandle.h>

namespace rocks {

class EditorPackageSet;
class StaticMeshBakeOccluderInput;
struct TargetProfile;

} // namespace rocks

namespace rocks::detail {

// 열려 있는 패키지 asset의 조립 메시 mesh에서 굽기 모양을 읽는다(Docs/Design/Ignis 14.8.9절).
// 추출과 IgnisValidityProvider가 같은 판정을 하도록 함께 쓴다.
//
// 인자:
// - mesh: 붙임이 있는 StaticMesh다. 부품과 높이 텍스처의 패키지를 열 수 있으므로 빌린 채 부르지
//   않는다.
// - dependencies: 결과가 기댄 다른 에셋의 id를 한 번씩 뒤에 더한다. 부품과 높이 텍스처, 그리고
//   열 때 찾지 못한 메시와 텍스처다. 실패해도 그때까지의 것이 있다. 이 가운데 하나라도 달라지면
//   다시 읽는다.
//
// 오류: 부품이나 높이 텍스처의 참조가 비어 있지만 나중에 이어질 수 있으면 DependencyFailed다. 다른
// 프로그램이 파일을 쥐고 있거나, 쥔 동안에 연 메시가 아직 열려 있는 경우다. 손상된 파일이면 없는
// 에셋과 같다. 그 밖은 ReadStaticMeshBakeOccluder와 같다. 게임 스레드에서 부른다.
Result<void> ReadAssemblyMesh(EditorPackageSet& packages, AssetId asset, ObjectHandle mesh,
                              const TargetProfile& profile, StaticMeshBakeOccluderInput& out,
                              Array<AssetId>& dependencies) noexcept;

} // namespace rocks::detail
