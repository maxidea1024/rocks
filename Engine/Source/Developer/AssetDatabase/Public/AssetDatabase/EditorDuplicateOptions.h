#pragma once

#include <AssetRuntime/PackageAssetRemap.h>
#include <Core/Containers/Span.h>

namespace rocks {

class AssetDuplicateGroup;

// EditorPackageSet::Duplicate의 옵션이다(Docs/Design/AssetSystem 7.1절 31). 가리키는 것은 부르는
// 동안 살아 있어야 한다.
struct EditorDuplicateOptions {
    // 사본에서 바꿀 참조다. from 오름차순(GuidLess)이다.
    Span<const PackageAssetRemap> remap{};
    // 묶음 복제 문맥이다. 있으면 remap은 그 표와 같아야 한다.
    AssetDuplicateGroup* group = nullptr;
    // 대상 경로에 있는 newId의 파일을 사본으로 교체한다. 그 에셋은 닫혀 있고 원본과 타입이 같아야
    // 한다. 실패하면 앞의 파일이 그대로 있다.
    bool overwrites = false;
    // 원본의 임포트 기록을 옮기지 않는다. 사본은 다시 임포트할 수 없는 에셋이 된다.
    bool dropsImportRecord = false;
};

} // namespace rocks
