#pragma once

#include <AssetDatabase/DerivedAssetProblem.h>
#include <Core/Memory/Allocator.h>
#include <Core/Text/String.h>
#include <Object/AssetId.h>

namespace rocks {

// 색인 항목 하나가 파생 에셋 하나를 쓴다는 선언이다(Docs/Design/AssetSystem 24.4절). 패키지의 저장
// 태그에서 읽는다. 쿠킹은 이것을 Hard 의존처럼 따라간다.
struct DerivedAssetEdge {
    explicit DerivedAssetEdge(Allocator& allocator) noexcept : tag(allocator) {
    }

    // 선언한 패키지다.
    AssetId declarer{};
    // 파생 에셋이다. InvalidTag면 null이다.
    AssetId derived{};
    DerivedAssetProblem problem = DerivedAssetProblem::None;
    // 문제가 있을 때 그 태그의 글이다("키=값", 로그에 쓴다). 문제가 없으면 비어 있다.
    String tag;
};

} // namespace rocks
