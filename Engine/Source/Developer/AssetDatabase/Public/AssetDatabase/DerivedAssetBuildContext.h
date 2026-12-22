#pragma once

#include <AssetRuntime/DerivedAssetRecipeView.h>
#include <Core/Memory/Allocator.h>
#include <Object/ObjectHandle.h>

namespace rocks {

class EditorPackageSet;

// 생성기의 Build가 받는 문맥이다(Docs/Design/AssetSystem 23.3·23.6절). Build 동안만 유효하다.
struct DerivedAssetBuildContext {
    Allocator& allocator;
    // 열린 패키지 집합이다. Describe가 낸 의존은 이미 열려 있다. 다른 패키지를 더 열어도 된다.
    // 실패하면 집합이 이번에 연 것을 모두 닫는다.
    EditorPackageSet& packages;
    // 원본의 대표 에셋이다.
    ObjectHandle source;
    // 채울 대표 에셋이다(Describe가 낸 타입의 빈 객체).
    ObjectHandle asset;
    DerivedAssetRecipeView recipe;
};

} // namespace rocks
