#pragma once

#include "SkeletonAssetCreate.h"

#include <Core/Delegate.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <EditorBackend/AssetEditing/EditorAssetSession.h>
#include <EditorFramework/Shell/AssetEditorSampleArgs.h>
#include <Meta/TypeSchema.h>
#include <Object/AssetId.h>
#include <Object/ObjectHandle.h>

// 셸 self-test가 부르는 창 검사(SelfCheck)가 함께 쓰는 것이다. 버려도 되는 프로젝트에서만 에셋을
// 만든다.
namespace rocks::editor {

// condition이 거짓이면 Error를 남기고 passed를 거짓으로 한다. editor는 창의 이름, check는 맞아야
// 하는 것이다.
void ExpectSelfCheck(bool condition, StringView editor, StringView check, bool& passed) noexcept;

// path에 에셋을 만들고 연다. 오류: 만들거나 여는 오류.
Result<ObjectHandle> MakeSelfCheckAsset(EditorAssetSession& session, StringView path, TypeId type,
                                        const AssetCreateInitializer& init,
                                        Allocator& allocator) noexcept;
// 30fps로 frames프레임인 클립을 만들고 연다. 키는 없다.
Result<ObjectHandle> MakeSelfCheckClip(EditorAssetSession& session, StringView path,
                                       ObjectHandle skeleton, uint32 frames,
                                       Allocator& allocator) noexcept;

// 스켈레톤의 마지막 본이 앞뒤로 숙이는 각도(도)다. 클립의 처음부터 끝까지 고르게 바뀐다.
struct SelfCheckTurn {
    float from = 0.0f;
    float to = 0.0f;
};

// MakeSelfCheckClip과 같되 마지막 본이 turn만큼 숙인다. 자세가 캐릭터에 닿는지 볼 때 쓴다. 오류:
// 본이 없는 스켈레톤 InvalidArgument도 있다.
//
// 사용 예:
//   auto bend = MakeSelfCheckTurnClip(session, "/Game/SelfTest/A_Bend", skeleton, 24,
//                                     {.from = 0.0f, .to = 60.0f}, allocator);
Result<ObjectHandle> MakeSelfCheckTurnClip(EditorAssetSession& session, StringView path,
                                           ObjectHandle skeleton, uint32 frames,
                                           const SelfCheckTurn& turn,
                                           Allocator& allocator) noexcept;

// 새 에셋에 미리 보기 메시를 적는 함수다.
using SelfCheckMeshWriter = Delegate<Result<void>(const AssetCreateInitArgs& args, AssetId mesh)>;

// args.skeletalMesh의 스켈레톤으로 kind의 새 에셋을 만들어 저장하고, writeMesh로 그 메시를 적는다.
// 메뉴의 "새로 만들기"와 같은 길이다. 편집기의 makeSample이 부른다. 오류: 열린 에셋 세션이 없음
// NotReady, 메시를 열지 못함, 메시에 스켈레톤이 없음, CreateSkeletonAsset과 writeMesh의 오류.
Result<AssetId> MakeSelfCheckMeshSample(const SkeletonAssetCreateServices& services,
                                        const AssetEditorSampleArgs& args,
                                        const SkeletonAssetKind& kind,
                                        const SelfCheckMeshWriter& writeMesh) noexcept;

} // namespace rocks::editor
