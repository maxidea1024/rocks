#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/SlotArray.h>
#include <Core/Containers/Span.h>
#include <Core/Error.h>
#include <Core/Math/IntVector.h>
#include <Core/Math/Vector4.h>
#include <Core/Optional.h>
#include <Core/Result.h>
#include <Terrain/Render/TerrainCombinations.h>
#include <Terrain/Render/TerrainMaterialInstance.h>
#include <Terrain/Render/TerrainMaterialParameterValue.h>
#include <Terrain/Render/TerrainWeightmaps.h>

namespace rocks {

class RenderMaterialScene;
class RenderTerrainScene;
class World;
struct DerivedAssetRecipeView;

} // namespace rocks

// 지형 component의 조합 머티리얼 instance를 만들고 놓는다(Docs/Design/Terrain 14.7.2절 — UE
// ULandscapeComponent::UpdateMaterialInstances_Internal, LandscapeEdit.cpp:659–790).
namespace rocks::terrain {

// component 하나의 instance에 넣을 값이다. 모두 빌림이고 만드는 함수의 호출 동안만 쓴다.
struct TerrainMaterialInputs {
    // 그리는 weightmap 묶음이다(null이면 칠 layer 없음). 텍스처는 지금 연결에 올라가 있어야 한다.
    const TerrainWeightmaps* weightmaps = nullptr;
    SlotHandle heightmap{};
    // 위 값 다음에 넣는 proxy의 값이다(TerrainProxy::MaterialParameterValues).
    Span<const TerrainMaterialParameterValue> parameters;
    // Polyte 메시의 정규 좌표를 weightmap 텍스처의 자리로 옮기는 scale(xy)과 bias(zw)다(Terrain
    // 16.5절). heightmap으로 그리는 조합에는 없다.
    Optional<Vec4> weightmapUvScaleBias{};
};

// heightmap으로 그리는 component의 instance들이다. CreateMaterialInstances 호출 동안만 쓴다.
struct TerrainMaterialValues {
    // combinations의 앞 count개 원본만 만든다(그리지 않는 LOD의 원본은 뺀다).
    const TerrainCombinations& combinations;
    usize count = 0;
    TerrainMaterialInputs inputs;
    // 로그에 적는 component 자리다.
    IntVec2 sectionBase{};
    // 조합을 얻지 못했을 때 Error를 남긴다. 같은 실패를 이미 알렸으면 거짓이다.
    bool reportMissing = true;
};

// instance들이 같은 조합의 것인지다(원본 목록만 본다 — 조합 값 글은 부르는 쪽이 비교한다).
bool HasSameSources(const TerrainCombinations& combinations, usize count,
                    Span<const TerrainMaterialInstance> instances) noexcept;

// out을 새로 채운다(비어 있어야 한다). 원본이 null인 자리는 빈 instance다. 조합을 얻지 못한 자리는
// IsMissing이고 성공이다. 오류: 머티리얼 접점이 없는데 원본이 있음 NotReady, 할당 실패, 접점의
// 오류. 오류면 만든 것을 모두 놓고 out을 비운다.
Result<void> CreateMaterialInstances(World& world, const TerrainMaterialValues& values,
                                     Array<TerrainMaterialInstance>& out) noexcept;

// 조합 하나의 instance를 만든다(source는 recipe의 원본이다). 조합을 얻지 못하면 out이 IsMissing이고
// 성공이며, missing이 그 까닭이다(얻었으면 None). 알리는 일은 부르는 쪽이 한다. 오류(out은 빈 값):
// 머티리얼 접점이 없음 NotReady, 할당 실패, 접점의 오류.
Result<void> CreateMaterialInstance(World& world, const DerivedAssetRecipeView& recipe,
                                    const TerrainMaterialInputs& inputs,
                                    TerrainMaterialInstance& out, ErrorCode& missing) noexcept;

// 값 하나를 material에 넣는다. 그 이름이 없거나 종류가 다르면 아무것도 하지 않고 성공이다. 오류:
// 할당 실패, 모르는 material.
Result<void> SetMaterialParameter(RenderMaterialScene& scene, RuntimeMaterialId material,
                                  const TerrainMaterialParameterValue& value) noexcept;

// 런타임 머티리얼의 사용자와 조합의 사용을 놓고 비운다. World가 내려가며 접점이 먼저 떼어졌으면
// 런타임 머티리얼은 이미 사라졌다.
void ReleaseMaterialInstances(World& world, Array<TerrainMaterialInstance>& instances) noexcept;
void ReleaseMaterialInstance(World& world, TerrainMaterialInstance& instance) noexcept;

// 묶음의 텍스처를 모두 렌더 장면에 잡는다. 하나라도 실패하면 앞서 잡은 것을 놓는다.
Result<void> AcquireWeightmaps(RenderTerrainScene& scene, uint64 connectionSerial,
                               const TerrainWeightmaps& weightmaps) noexcept;
// 연결 번호가 connectionSerial일 때 잡은 것을 놓는다. scene은 null이어도 된다.
void ReleaseWeightmaps(RenderTerrainScene* scene, uint64 connectionSerial,
                       const TerrainWeightmaps& weightmaps) noexcept;

} // namespace rocks::terrain
