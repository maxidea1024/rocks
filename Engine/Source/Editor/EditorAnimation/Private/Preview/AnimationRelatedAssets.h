#pragma once

#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <SkeletonView/RelatedAssetKind.h>

namespace rocks {

class Allocator;

} // namespace rocks

namespace rocks::editor {

class AnimationPreviewPanel;
class RelatedAssetBar;
class RelatedAssetHistory;
struct AssetEditorArgs;

// 애니메이션 에셋 창의 툴바 끝에 놓을 관련 에셋 줄을 만든다(Docs/Design/AnimationBlend 10.11.7절).
// 줄은 panel이 보이는 에셋의 스켈레톤과 메시를 지금 값으로 읽는다. 창의 에셋이 기록에 적히므로 창의
// 다른 부품을 모두 지은 뒤에 부른다. 창은 panel을 놓기 전에 줄의 Release를 부른다. history, 에셋
// 세션, 종류 등록부 가운데 하나라도 없으면 null인 성공이다. 오류: panel이 없음 InvalidArgument,
// RelatedAssetBar::Make의 오류.
//
// 사용 예(창의 Build 끝):
//   auto bar = MakeAnimationRelatedAssets(allocator, *args.editor, args.relatedAssets,
//                                         preview_->Panel());
Result<SharedPtr<RelatedAssetBar>>
MakeAnimationRelatedAssets(Allocator& allocator, const AssetEditorArgs& editor,
                           RelatedAssetHistory* history,
                           const SharedPtr<AnimationPreviewPanel>& panel) noexcept;

// 셸 self-test 검사다. 줄에 창의 에셋인 own 칸이 눌려 있고, 에셋에 스켈레톤이나 보이는 메시가
// 있으면 그 칸도 있는지 본다. editor는 로그에 적을 편집기의 이름이다. 실패는 항목마다 Error 로그와
// 거짓이다.
bool CheckAnimationRelatedAssets(const SharedPtr<RelatedAssetBar>& bar,
                                 const SharedPtr<AnimationPreviewPanel>& panel,
                                 RelatedAssetKind own, StringView editor) noexcept;

} // namespace rocks::editor
