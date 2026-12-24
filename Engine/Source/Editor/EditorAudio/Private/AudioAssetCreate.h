#pragma once

#include <Core/Result.h>
#include <EditorBackend/AssetEditing/EditorAssetSession.h>
#include <EditorFramework/Shell/AssetCreateArgs.h>
#include <Object/AssetId.h>

namespace rocks {

class Allocator;

} // namespace rocks

namespace rocks::editor {

class EditorNotifications;
class ShellExtensions;

// 새 오디오 에셋을 만들어 저장한다(종류 등록의 create). 편집기는 열지 않는다. init은 저장 전에 새
// 객체를 채운다(비우면 타입 기본값). 실패는 셸 알림으로도 띄운다. 오류: 열린 에셋 세션이 없음
// NotReady, CreateAsset의 오류.
//
// 사용 예:
//   AssetCreator::CreateLambda([this](const AssetCreateArgs& args) noexcept {
//       return CreateAudioAsset(allocator_, extensions, notifications, args);
//   })
Result<AssetId> CreateAudioAsset(Allocator& allocator, const ShellExtensions& extensions,
                                 EditorNotifications& notifications, const AssetCreateArgs& args,
                                 const AssetCreateInitializer& init = {}) noexcept;

} // namespace rocks::editor
