#pragma once

#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Object/AssetId.h>
#include <Object/ObjectHandle.h>

namespace rocks {

class AnimationDocumentNodeRegistry;

} // namespace rocks

namespace rocks::editor {

class AnimationGraphEditorNodes;
class AnimationGraphWindow;
class EditorAssetSession;
struct AssetEditorSampleArgs;
struct PanelSelfCheckContext;
struct SkeletonAssetCreateServices;

// 셸 self-test가 부르는 애니메이션 그래프 창의 검사다(Docs/Design/AnimationGraph 24.9절).

// args.skeletalMesh의 스켈레톤으로 새 그래프를 만들어 저장한다. 미리 보기 메시도 그 메시다. "새로
// 만들기"와 같은 길이다. 오류: 열린 에셋 세션이 없음 NotReady, 메시를 열지 못함, 메시에 스켈레톤이
// 없음, CreateSkeletonAsset의 오류.
Result<AssetId> MakeAnimationGraphSample(const SkeletonAssetCreateServices& services,
                                         AnimationGraphEditorNodes& nodes,
                                         const AssetEditorSampleArgs& args) noexcept;

// 검사할 창과 그 에셋이다. 검사 동안 산다.
struct AnimationGraphSelfCheckArgs {
    Allocator& allocator;
    AnimationGraphWindow& window;
    EditorAssetSession& assets;
    const AnimationDocumentNodeRegistry& nodes;
    ObjectHandle object{};
    AssetId asset{};
};

// context.scratchProject가 참이면 비어 있는 그래프에 상태 기계를 만들어 재생하고 적용한다. 아니면
// 그렇게 만들어 저장한 그래프를 다시 연 것인지만 본다. 맞지 않는 것마다 Error 로그를 남기고
// 거짓이다.
bool RunAnimationGraphSelfCheck(const AnimationGraphSelfCheckArgs& args,
                                const PanelSelfCheckContext& context) noexcept;

} // namespace rocks::editor
