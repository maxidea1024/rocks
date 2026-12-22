#pragma once

#include <AssetDatabase/EditorPackageSet.h>

namespace rocks {

class DerivedAssetGeneratorTable;

// 범위 동안 패키지 집합이 파생 에셋을 만들 수 있게 한다(Docs/Design/AssetSystem 23.6절). 끝나면
// 앞의 테이블로 되돌린다. 겹쳐 써도 된다. generators는 색인을 푼 테이블(ResolveDerivedAssets)과
// 같은 것이어야 하고, 범위 안에서 연 파생 패키지는 범위가 끝나기 전에 닫는다.
//
// 사용 예:
//   DerivedGeneratorScope generators(*request.packages, request.processors->DerivedGenerators());
//   ... // 쿠킹과 산출물 단계
class DerivedGeneratorScope final {
public:
    DerivedGeneratorScope(EditorPackageSet& packages,
                          const DerivedAssetGeneratorTable& generators) noexcept
        : packages_(packages), previous_(packages.SetDerivedGenerators(&generators)) {
    }

    ~DerivedGeneratorScope() {
        (void)packages_.SetDerivedGenerators(previous_);
    }

    DerivedGeneratorScope(const DerivedGeneratorScope&) = delete;
    DerivedGeneratorScope& operator=(const DerivedGeneratorScope&) = delete;

private:
    EditorPackageSet& packages_;
    const DerivedAssetGeneratorTable* previous_;
};

} // namespace rocks
