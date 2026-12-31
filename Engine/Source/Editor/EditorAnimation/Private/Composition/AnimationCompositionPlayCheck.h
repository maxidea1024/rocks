#pragma once

#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Object/AssetId.h>
#include <Object/ObjectHandle.h>

namespace rocks::editor {

class AnimationCompositionWindow;
class EditorAssetSession;
struct AssetEditorSampleArgs;
struct PanelSelfCheckContext;
struct SkeletonAssetCreateServices;

// 셸 self-test가 부르는, 메시가 있는 컴포지션의 검사다(Docs/Design/AnimationComposition 13.13절).
// 다른 시험은 에셋의 로드를 흉내 내므로, 편집기에서 처음 쓰는 에셋이 로드되어 캐릭터의 자세가 되는
// 것은 이 검사만 본다.

// args.skeletalMesh의 스켈레톤으로 빈 컴포지션을 만들어 저장한다. 미리 보기 메시도 그 메시다.
// 오류: MakeSelfCheckMeshSample과 같다.
Result<AssetId> MakeAnimationCompositionSample(const SkeletonAssetCreateServices& services,
                                               const AssetEditorSampleArgs& args) noexcept;

// 검사할 창과 그 에셋이다. 검사 동안 산다.
struct AnimationCompositionPlayCheckArgs {
    Allocator& allocator;
    AnimationCompositionWindow& window;
    EditorAssetSession& assets;
    ObjectHandle composition{};
};

// composition에 미리 보기 메시를 적어 두었는지다. 읽지 못해도 거짓이다.
bool HasAnimationCompositionPreviewMesh(EditorAssetSession& assets,
                                        ObjectHandle composition) noexcept;

// context.scratchProject가 참이면 빈 컴포지션에 클립 둘, 이어진 섹션 둘, 이벤트를 넣는다. 아니면
// 그렇게 만들어 저장한 것을 다시 연 것으로 본다. 그다음 재생해서 본이 숙이고 시간이 흐르는지 본다.
// 맞지 않는 것마다 Error 로그를 남기고 거짓이다. 끝나면 멈춰 있다.
bool RunAnimationCompositionPlayCheck(const AnimationCompositionPlayCheckArgs& args,
                                      const PanelSelfCheckContext& context) noexcept;

} // namespace rocks::editor
