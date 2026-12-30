#pragma once

#include <Base/Guid.h>
#include <Object/AssetId.h>

namespace rocks {

// 미리보기 사본을 어떻게 보이는가다(Docs/Design/AssetSystem 22.10절 EPS20). 사본의 파일에는 없는
// 값이고, 원천의 스냅숏 항목에 적혀 쿠커가 읽는다. 원본의 쿠킹에는 영향이 없다.
//
// 사용 예:
//   (void)source.SetPreviewCopy(preview, material, path, {.shownOn = skinnedMesh});
struct AssetCopyUse {
    // 사본을 보이는 에셋이다(없으면 null). 사본을 가리키지는 않지만 용도를 정할 때 함께 본다.
    AssetId shownOn{};
    // 에셋 전체 대신 보일 그래프 노드다(머티리얼의 Start Previewing Node — 없으면 0). 사본에 그
    // 노드가 없으면 전체를 보인다.
    Guid previewNode{};

    friend constexpr bool operator==(const AssetCopyUse& left, const AssetCopyUse& right) noexcept {
        return left.shownOn == right.shownOn && left.previewNode == right.previewNode;
    }
};

} // namespace rocks
