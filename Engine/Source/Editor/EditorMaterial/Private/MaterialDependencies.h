#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <AssetDatabase/EditorPackageStamp.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Containers/Span.h>
#include <Core/Delegate.h>
#include <Core/Result.h>
#include <Object/AssetId.h>

namespace rocks {

class EditorPackageSet;
class MaterialTranslationPrepared;

} // namespace rocks

namespace rocks::editor {

// 번역이 읽은 다른 에셋(함수, 텍스처, 파라미터 모음, 그 부모)이 그 뒤에 바뀌었는지 본다. 머티리얼
// 자신은 보지 않는다(쓰는 쪽이 문서 revision을 본다).
//
// 사용 예:
//   if (dependencies.HasChanges(packages)) { dependencies.Refresh(packages); ... 다시 번역 ... }
//   ... prepared.Prepare(...) ...
//   (void)dependencies.Track(packages, prepared);
class MaterialDependencies final {
public:
    explicit MaterialDependencies(Allocator& allocator) noexcept : seen_(allocator) {
    }

    // prepared가 읽은 에셋의 지금 상태를 기억한다. 오류: 할당 실패.
    Result<void> Track(const EditorPackageSet& packages,
                       const MaterialTranslationPrepared& prepared) noexcept;
    // 목록의 에셋을 기억한다. 같은 에셋이 되풀이되어도 된다. 오류: 할당 실패.
    Result<void> Track(const EditorPackageSet& packages, Span<const AssetId> assets) noexcept;
    // 기억한 에셋의 지금 상태를 본 것으로 한다.
    void Refresh(const EditorPackageSet& packages) noexcept;
    bool HasChanges(const EditorPackageSet& packages) const noexcept;
    // 바뀐 것이 있고, 바뀐 것 가운데 isHeld가 참인 에셋이 없는가다(적용하지 않은 편집이 있는 동안
    // 기다리는 쪽이 쓴다). 묶이지 않은 isHeld는 늘 거짓으로 본다.
    bool HasChanges(const EditorPackageSet& packages,
                    const Delegate<bool(AssetId)>& isHeld) const noexcept;
    // 기억한 에셋 가운데 isHeld가 참인 것이 있는가다. 묶이지 않은 isHeld는 늘 거짓으로 본다.
    bool HasHeld(const Delegate<bool(AssetId)>& isHeld) const noexcept;

private:
    Array<EditorPackageStamp> seen_;
};

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
