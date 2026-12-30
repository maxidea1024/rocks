#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <AssetCooker/CookProcessor.h>
#include <Core/Containers/Array.h>
#include <LevelAssetsEditor/LevelComponentCookInput.h>
#include <TerrainTools/Cook/TerrainCookedGrassMaterial.h>

namespace rocks {

class AssetIndex;
class NuggetKeyWriter;
class TerrainComponent;
struct AssetIndexEntry;
struct TerrainComponentEditData;

} // namespace rocks

// 지형 component 행의 grass map 쿠킹이다(Docs/Design/Terrain 6.8.2절 "쿠킹"·4.7.5절).
namespace rocks::terrain_tools {

// 주인 proxy의 bakeMaterialPositionOffsetIntoCollision과 stripPhysicsWhenCookedServer, grass
// 머티리얼의 id와, 그것에서 따라간 머티리얼, instance, 함수, aggregate의 지문을 쓴다. 저장한 grass
// map이 낡았는지와 그것을 볼지는 이 값들이 정한다. 오류: 주인 proxy를 읽지 못함, 할당 실패.
Result<void> WriteCookedGrassKey(NuggetKeyWriter& writer, const LevelComponentCookInput& input,
                                 const TerrainComponent& component) noexcept;

// 굽는 레벨 embedded에 TerrainComponent가 있으면, 레벨이 의존하는 머티리얼마다 id와 따라간 지문을
// 쓴다. 색인만으로는 어느 것이 지형의 머티리얼인지 모르므로 모두 쓴다. 오류: 할당 실패.
Result<void> WriteEmbeddedGrassKey(NuggetKeyWriter& writer, const AssetIndexEntry& embedded,
                                   const AssetIndex& index) noexcept;

// 저장된 grass map이 지금 입력의 것인지 보고 누른 byte를 out에 쓴다. 머티리얼이 grass를 내지 않거나
// 계산한 map이 비었거나 그래픽 backend가 없는 profile이면 out은 비어 있다. known은 앞의 행에서 읽은
// 머티리얼이다.
//
// 충돌을 바꾸는 머티리얼(물리 머티리얼 출력이 있거나 높이를 굽는 지형)이면 그래픽 backend가 없는
// profile에서도 본다: 저장된 충돌이 같은 그림에서 나왔다. 물리를 빼는 서버는 보지 않는다.
//
// 오류: map이 없거나 낡았거나 머티리얼을 열 수 없는 쿠킹이면 NotReady, 머티리얼 읽기 오류, 할당
// 실패.
Result<void> CookGrassMap(CookContext& context, const LevelComponentCookInput& input,
                          const TerrainComponent& component, const TerrainComponentEditData& edit,
                          Array<TerrainCookedGrassMaterial>& known, Array<uint8>& out) noexcept;

} // namespace rocks::terrain_tools

#endif // ROCKS_WITH_EDITOR_DATA
