#pragma once

#include <AssetDatabase/DerivedAssetGenerator.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>

namespace rocks {

// 이름 → 파생 에셋 생성기 테이블이다(Docs/Design/AssetSystem 24.3절). 생성기는 빌림이고 테이블보다
// 오래 산다. 등록을 마친 뒤의 Find는 여러 스레드가 함께 불러도 된다.
class ROCKS_ASSETDATABASE_API DerivedAssetGeneratorTable {
public:
    explicit DerivedAssetGeneratorTable(Allocator& allocator) noexcept : generators_(allocator) {
    }

    DerivedAssetGeneratorTable(const DerivedAssetGeneratorTable&) = delete;
    DerivedAssetGeneratorTable& operator=(const DerivedAssetGeneratorTable&) = delete;

    // 오류: 이름이 레시피의 이름 규칙에 맞지 않으면 InvalidArgument, 같은 이름이 있으면
    // AlreadyExists, 할당 실패.
    Result<void> Add(const DerivedAssetGenerator& generator) noexcept;

    // name(대소문자를 구분한다)의 생성기다. 없으면 nullptr이다.
    const DerivedAssetGenerator* Find(StringView name) const noexcept;

private:
    Array<const DerivedAssetGenerator*> generators_;
};

} // namespace rocks
