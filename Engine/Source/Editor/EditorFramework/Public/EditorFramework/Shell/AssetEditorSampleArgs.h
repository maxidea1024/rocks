#pragma once

#include <Core/Delegate.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <Object/AssetId.h>

namespace rocks::editor {

// 셸 self-test가 편집기로 열어 볼 에셋을 만들 재료다(Docs/Design/AnimationGraph 24.9절). 경로와
// 메시는 self-test가 만든 버려도 되는 프로젝트의 것이다.
struct AssetEditorSampleArgs {
    // 만들 에셋의 논리 경로다("/Game/SelfTest/AG_SelfTest").
    StringView path{};
    // 프로젝트에 임포트한 스킨 메시다.
    AssetId skeletalMesh{};
};

// 기본값의 에셋으로는 볼 것이 없는 편집기가 등록하는 함수다(AssetEditorDesc::makeSample). 만든
// 에셋의 id를 준다. 편집기는 열지 않는다. 오류: 메시를 읽지 못함, 에셋을 만드는 오류.
//
// 사용 예:
//   .makeSample = AssetEditorSampleMaker::CreateLambda(
//       [this](const AssetEditorSampleArgs& args) noexcept { return MakeSample(args); })
using AssetEditorSampleMaker = Delegate<Result<AssetId>(const AssetEditorSampleArgs& args)>;

} // namespace rocks::editor
