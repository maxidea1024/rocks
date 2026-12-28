#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <AssetDatabase/EditorPackageStamp.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <Object/AssetId.h>

namespace rocks {

class EditorPackageSet;
class MaterialTranslationPrepared;

} // namespace rocks

namespace rocks::editor {

class AppliedAssetReader;

// 번역이 읽은 다른 에셋(함수, 텍스처, 파라미터 모음, 그 부모)이 그 뒤에 바뀌었는지 본다. 머티리얼
// 자신은 보지 않는다(쓰는 쪽이 문서 revision을 본다). applied를 주면 적용한 판의 상태를 본다 —
// 다른 창에서 적용하지 않은 편집은 바뀐 것이 아니다(Docs/Design/MaterialEditor 15.1절 MED118).
//
// 사용 예:
//   if (dependencies.HasChanges(packages)) { dependencies.Refresh(packages); ... 다시 번역 ... }
//   ... prepared.Prepare(...) ...
//   (void)dependencies.Track(packages, prepared);
class MaterialDependencies final {
public:
    // applied는 이 객체보다 오래 산다.
    explicit MaterialDependencies(Allocator& allocator,
                                  const AppliedAssetReader* applied = nullptr) noexcept
        : applied_(applied), seen_(allocator) {
    }

    // prepared가 읽은 에셋의 지금 상태를 기억한다. 오류: 할당 실패.
    Result<void> Track(const EditorPackageSet& packages,
                       const MaterialTranslationPrepared& prepared) noexcept;
    // 목록의 에셋을 기억한다. 같은 에셋이 되풀이되어도 된다. 오류: 할당 실패.
    Result<void> Track(const EditorPackageSet& packages, Span<const AssetId> assets) noexcept;
    // 기억한 에셋의 지금 상태를 본 것으로 한다.
    void Refresh(const EditorPackageSet& packages) noexcept;
    bool HasChanges(const EditorPackageSet& packages) const noexcept;

private:
    EditorPackageStamp Stamp(const EditorPackageSet& packages, AssetId asset) const noexcept;

    const AppliedAssetReader* applied_;
    Array<EditorPackageStamp> seen_;
};

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
