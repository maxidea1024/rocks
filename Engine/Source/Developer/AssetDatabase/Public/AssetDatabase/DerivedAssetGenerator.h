#pragma once

#include <AssetDatabase/DerivedAssetBuildContext.h>
#include <AssetDatabase/DerivedAssetDescription.h>
#include <AssetRuntime/DerivedAssetRecipeView.h>
#include <Base/Types.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>

namespace rocks {

// 파생 에셋 한 종류를 만드는 규칙이다(Docs/Design/AssetSystem 24.3절). 상태가 없는 객체이고 여러
// 스레드가 함께 부른다. 쿠킹 처리기 테이블(CookProcessorTable::AddDerivedGenerator)에 등록한다.
//
// 사용 예:
//   class TerrainMaterialCombination final : public DerivedAssetGenerator {
//       StringView Name() const noexcept override { return "TerrainMaterial"; }
//       uint32 Version() const noexcept override { return 1; }
//       ...
//   };
//   table.AddDerivedGenerator(combination);   // combination은 table보다 오래 산다
class ROCKS_ASSETDATABASE_API DerivedAssetGenerator {
public:
    virtual ~DerivedAssetGenerator() = default;

    // 레시피의 generator와 비교하는 이름이다(DerivedAssetRecipeView의 이름 규칙).
    virtual StringView Name() const noexcept = 0;

    // 만드는 내용의 판이다. 같은 레시피에서 다른 내용이 나오게 고치면 올린다. 파생 id는 그대로이고
    // 쿠킹 키가 바뀐다.
    virtual uint32 Version() const noexcept = 0;

    // 레시피가 만들 에셋의 색인 항목 내용을 out(비어 있다)에 쓴다. 레시피만 보고 정한다(원본을 열지
    // 않는다). 오류: 값이 이 생성기의 정규형이 아니면 InvalidArgument, 할당 실패.
    virtual Result<void> Describe(const DerivedAssetRecipeView& recipe,
                                  DerivedAssetDescription& out) const noexcept = 0;

    // context.asset을 채운다. 패키지 집합의 소유 스레드에서 부른다. 오류: 원본의 타입이 맞지 않음
    // TypeMismatch 등 생성기가 정한 오류. 실패하면 새 패키지는 버려진다. 다만 참조가 남아 있을 수
    // 있는 패키지(EditorPackageSet::OpenForReference로 먼저 연 것)는 남고, 다시 열 때 같은 에셋을
    // 받는다. 그래서 쓰는 필드는 있던 값에 더하지 말고 통째로 바꾼다.
    virtual Result<void> Build(const DerivedAssetBuildContext& context) const noexcept = 0;
};

} // namespace rocks
