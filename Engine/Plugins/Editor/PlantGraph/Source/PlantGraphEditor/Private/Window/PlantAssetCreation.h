#pragma once

#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <EditorBackend/AssetEditing/AssetCreateInitializer.h>
#include <Object/AssetId.h>

namespace rocks::editor {

class EditorNotifications;
class ShellExtensions;
struct AssetCreateArgs;

} // namespace rocks::editor

namespace rocks::plant {

// 새 에셋을 만들어 저장한다. 실패는 로그와 셸 알림으로도 알린다. 오류: 열린 에셋 세션이 없음
// NotReady, CreateAsset의 오류.
Result<AssetId> CreatePlantAsset(Allocator& allocator, editor::ShellExtensions* extensions,
                                 editor::EditorNotifications* notifications,
                                 const editor::AssetCreateArgs& args,
                                 const editor::AssetCreateInitializer& init) noexcept;

} // namespace rocks::plant
