#pragma once

#include "FoliageTypeSources.h"

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

namespace rocks {

class EditorPackageSet;

// 편집기가 연 패키지에서 식생 타입을 찾는다. 열지 않은 것은 연다. 수명: packages를 빌린다.
class FoliagePackageTypeSources final : public FoliageTypeSources {
public:
    explicit FoliagePackageTypeSources(EditorPackageSet& packages) noexcept : packages_(packages) {
    }

    Result<FoliageTypeSource> Open(const AssetId& type) noexcept override;

private:
    EditorPackageSet& packages_;
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
