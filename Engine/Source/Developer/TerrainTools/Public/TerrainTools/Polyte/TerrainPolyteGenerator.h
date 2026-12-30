#pragma once

#include <AssetDatabase/DerivedAssetGenerator.h>
#include <Base/Types.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>

namespace rocks {

struct TargetProfile;

// 지형의 Polyte 메시를 만드는 파생 에셋 생성기다(Docs/Design/Terrain 16.3·16.4절). 원본은 지형을
// 저장한 레벨이고 값은 TerrainPolyteRecipe의 글이다. 결과는 묶음 하나의 StaticMesh다: 원본 LOD
// 하나, component마다 빈 머티리얼 슬롯과 섹션 하나, 충돌과 거리장 없음.
//
// 레벨에서 읽는 것은 저장된 component 편집 데이터뿐이다. World는 열지 않는다.
//
// 사용 예(제품 쿠킹 등록):
//   TerrainPolyteGenerator terrainPolyte;   // table보다 오래 산다
//   auto added = table.AddDerivedGenerator(terrainPolyte, &TerrainPolyteGenerator::IsCookedFor);
class ROCKS_TERRAINTOOLS_API TerrainPolyteGenerator final : public DerivedAssetGenerator {
public:
    StringView Name() const noexcept override;
    uint32 Version() const noexcept override;

    // StaticMesh다. 의존과 태그가 없다: 만든 메시는 다른 에셋을 참조하지 않는다. 오류: 값이
    // TerrainPolyteRecipe::Encode의 글이 아니면 InvalidArgument, 할당 실패.
    Result<void> Describe(const DerivedAssetRecipeView& recipe,
                          DerivedAssetDescription& out) const noexcept override;

    // 까닭마다 Error 로그를 남긴다. 오류:
    // - TypeMismatch: 원본이 레벨이 아니다.
    // - InvalidArgument: 값이 이 생성기의 글이 아니다. 레시피의 설정이 component 크기에 맞지 않다.
    // - CorruptData: 레벨에 묶음의 component가 없다. 저장된 높이와 구멍이 레시피의 해시와 다르다.
    //   읽을 수 없는 편집 데이터다.
    // - NotReady: 병합이 남은 채 저장된 component가 있다. 주인을 적지 않은 옛 데이터만 있다.
    //   레벨을 다시 저장하면 된다.
    // - Unsupported: 이 코드보다 새 판의 편집 데이터다. 에디터 데이터가 없는 빌드다.
    // - 그 밖: bulk 읽기, 원본 두기, Registry의 오류, 할당 실패.
    Result<void> Build(const DerivedAssetBuildContext& context) const noexcept override;

    // profile에서 이 메시를 쿠킹하는지다(16.8절): Polyte를 켰고 그래픽 backend가 있는 대상만이다.
    static bool IsCookedFor(const TargetProfile& profile) noexcept;
};

} // namespace rocks
