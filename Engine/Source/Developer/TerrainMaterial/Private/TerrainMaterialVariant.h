#pragma once

#include <AssetDatabase/DerivedAssetDescription.h>
#include <Core/Result.h>
#include <Core/Text/NamePool.h>
#include <Core/Text/StringView.h>
#include <Material/MaterialInstance.generated.h>
#include <Material/MaterialInstance.h>
#include <MaterialCook/MaterialDerivedInstance.h>
#include <Object/AssetId.h>

// 지형 머티리얼의 정적 변형 instance를 만드는 파생 에셋 생성기들이 함께 쓴다(Docs/Design/Terrain
// 14.5절). 지형과 무관한 부분(부모 연결·정점 입력 하나만·참조 모으기·채우기)은 MaterialCook
// MaterialDerivedInstance.h다.
namespace rocks {

// 원본 source를 부모로 하는 instance의 색인 항목을 채운다(DescribeMaterialDerivedInstance).
// hasLayers면 layer weight 목록이 비지 않아 빈 weightmap 엔진 텍스처 Hard 의존을 더한다. 오류: 할당
// 실패.
Result<void> DescribeTerrainVariant(const AssetId& source, bool hasLayers,
                                    DerivedAssetDescription& out) noexcept;

// layer의 weight 자리를 더한다. 오류: 할당 실패.
Result<void> AddTerrainVariantLayer(NamePool& names, StringView layer, uint32 weightmapIndex,
                                    MaterialInstance& instance) noexcept;

// 그래프에 노드가 없는 정적 스위치 name을 켠다(material::IsGeneratedStaticSwitch). 오류: 할당 실패.
Result<void> EnableGeneratedSwitch(StringView name, MaterialInstance& instance) noexcept;

} // namespace rocks
