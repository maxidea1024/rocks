#pragma once

#include "../SkeletonAssetCreate.h"

#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <EditorFramework/Shell/AssetEditorSampleArgs.h>
#include <EditorFramework/Shell/PanelSelfCheckContext.h>
#include <Object/AssetId.h>

namespace rocks::editor {

class IkRigWindow;

// 셸 self-test가 부르는 IK Rig 창의 검사다(Docs/Design/IkRig 6.15절). 메시의 로드와 장면은 진짜
// 셸에만 있으므로, 푼 자세가 캐릭터에 닿는 것은 이 검사만 본다.

// args.skeletalMesh를 미리 보기 메시로 적은 빈 rig를 만들어 저장한다. 오류: 메시가 빈 id
// InvalidArgument, CreateIkRigFromMesh와 같다.
Result<AssetId> MakeIkRigSample(const SkeletonAssetCreateServices& services,
                                const AssetEditorSampleArgs& args) noexcept;

// 미리 보기 메시가 없는 rig면 까닭을 보이는지만 본다. 메시가 있고 context.scratchProject가 참이면
// 솔버, 마지막 본의 목표, 사슬을 하나씩 만든다. 아니면 그렇게 만들어 저장한 것을 다시 연 것으로
// 본다. 그다음 목표가 본을 돌리는지, 목록 셋에 만든 것이 보이는지 본다. 맞지 않는 것마다 Error
// 로그를 남기고 거짓이다.
bool RunIkRigSelfCheck(Allocator& allocator, IkRigWindow& window,
                       const PanelSelfCheckContext& context) noexcept;

} // namespace rocks::editor
