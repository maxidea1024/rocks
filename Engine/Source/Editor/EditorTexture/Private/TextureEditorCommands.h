#pragma once

#include <Core/Delegate.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>

namespace rocks::config {

class ConfigContext;

} // namespace rocks::config

namespace rocks::ui {

class BindingManager;
class CommandList;
class CommandSet;

} // namespace rocks::ui

namespace rocks::editor {

class AssetWindowReimport;
class TextureEditorPreferences;
class TexturePreviewPanel;

// 설정 화면의 Texture Editor 절을 연다(모듈이 준다). 오류는 여는 쪽이 로그로 남긴다.
using TextureSettingsOpener = Delegate<void(config::ConfigContext& settings)>;

// 화면 밖의 일을 하는 명령의 재료다. 비운 것을 쓰는 명령은 꺼져 있다. 목록보다 오래 산다.
struct TextureEditorCommandServices {
    // 창의 재임포트다(Reimport — 원본이 없는 render target은 비운다).
    AssetWindowReimport* reimport = nullptr;
    // 설정 화면과 그 문맥이다(Advanced Settings — 둘 다 있어야 켜진다).
    const TextureSettingsOpener* openSettings = nullptr;
    config::ConfigContext* settings = nullptr;
};

// 텍스처 편집기 명령을 set에 넣는다(Docs/Design/TextureEditor.ko.md 3장 2 — 이미 있는 id는 둔다,
// 모듈을 다시 시작해도 같은 셋을 쓴다). 오류: CommandSet::Add의 오류.
Result<void> DefineTextureEditorCommands(ui::CommandSet& set) noexcept;

// 창 하나의 명령 목록을 만든다. 명령은 panel을 움직이고, 배경·테두리·표본·맞춤 방식은
// preferences에도 저장한다. panel이 없어졌거나 Release됐으면 모두 꺼진다. set은 목록이 함께 쥔다.
// preferences와 services의 것은 목록보다 오래 산다. 오류: set·panel이 없음 InvalidArgument, 할당
// 실패.
Result<SharedPtr<ui::CommandList>> MakeTextureEditorCommandList(
    Allocator& allocator, const SharedPtr<ui::CommandSet>& set, const ui::BindingManager& bindings,
    const SharedPtr<TexturePreviewPanel>& panel, TextureEditorPreferences& preferences,
    const TextureEditorCommandServices& services = {}) noexcept;

} // namespace rocks::editor
