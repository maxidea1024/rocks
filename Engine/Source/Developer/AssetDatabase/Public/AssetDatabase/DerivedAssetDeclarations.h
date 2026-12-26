#pragma once

#include <AssetDatabase/AssetIndex.h>
#include <AssetRuntime/DerivedAssetRecipe.h>
#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Object/AssetId.h>

namespace rocks {

// 색인의 패키지들이 저장 태그로 선언한 레시피를 모아 둔 것이다(Docs/Design/AssetSystem 24.7절).
// 색인을 자주 푸는 쪽(에디터 소스)이 쥐고 ResolveDerivedAssets에 준다. 태그는 색인의 Revision이
// 바뀐 때만 다시 읽는다. 색인 하나에 하나씩 쓰고 색인의 소유 스레드에서 부른다.
class ROCKS_ASSETDATABASE_API DerivedAssetDeclarations final {
public:
    struct Declaration {
        explicit Declaration(Allocator& allocator) noexcept : recipe(allocator), tag(allocator) {
        }

        // 선언한 패키지다.
        AssetId declarer{};
        // 파생 에셋이다. 태그가 레시피가 아니면 null이고 recipe는 비어 있다.
        AssetId derived{};
        DerivedAssetRecipe recipe;
        // 태그의 글이다("키=값").
        String tag;
    };

    explicit DerivedAssetDeclarations(Allocator& allocator) noexcept : rows_(allocator) {
    }

    DerivedAssetDeclarations(const DerivedAssetDeclarations&) = delete;
    DerivedAssetDeclarations& operator=(const DerivedAssetDeclarations&) = delete;

    // index의 지금 태그와 맞춘다. 마지막에 읽은 Revision과 같으면 아무것도 하지 않는다. 오류: 할당
    // 실패(앞의 내용은 그대로이고 다음 호출이 다시 읽는다).
    Result<void> Refresh(const AssetIndex& index) noexcept;

    // 색인 순서의 선언이다. 같은 id 둘인 패키지의 선언은 없다. 다음 Refresh까지 유효하다.
    Span<const Declaration> Rows() const noexcept {
        return rows_.View();
    }

private:
    Array<Declaration> rows_;
    uint64 revision_ = 0;
    bool read_ = false;
};

} // namespace rocks
