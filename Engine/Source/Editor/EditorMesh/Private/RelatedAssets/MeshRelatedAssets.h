#pragma once

#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>

namespace rocks {
class Allocator;
} // namespace rocks

namespace rocks::editor {

class MeshEditorWindow;
class RelatedAssetBar;
class RelatedAssetHistory;
class TransactionHistory;
struct AssetEditorArgs;
struct PanelSelfCheckContext;

// 스킨 메시 창의 관련 에셋 줄을 만든다(Docs/Design/MeshEditor 20.4절). 줄은 editor의 문서가 담은
// 메시의 스켈레톤과 물리 에셋을 지금 값으로 읽는다. 창은 문서를 놓기 전에 줄의 Release를 부른다.
// 기록, 에셋 세션, 종류 등록부가 없거나 문서가 에셋이 아니면 null인 성공이다. 오류:
// RelatedAssetBar::Make의 오류.
//
// 사용 예:
//   auto bar = MakeMeshRelatedAssets(allocator, *args.editor, args.relatedAssets);
Result<SharedPtr<RelatedAssetBar>> MakeMeshRelatedAssets(Allocator& allocator,
                                                         const AssetEditorArgs& editor,
                                                         RelatedAssetHistory* history) noexcept;

// 셸 self-test 검사다. 줄에 스켈레톤과 메시의 칸이 있는지 보고, 스켈레톤을 고쳐 저장 안 됨 표시가
// 있는 줄과 펼친 메뉴를 찍은 뒤 되돌린다. 실패는 항목마다 Error 로그와 거짓이다.
bool CheckMeshRelatedAssets(MeshEditorWindow& window, TransactionHistory& history,
                            const PanelSelfCheckContext& context) noexcept;

} // namespace rocks::editor
