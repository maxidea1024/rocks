#pragma once

#include <Core/Delegate.h>
#include <Core/Memory/UniquePtr.h>
#include <SettingsEditor/SettingsSectionEditing.h>

namespace rocks::editor {

class EditorCommands;
class EditorPreviewScene;
class InspectorClassLayouts;
class InspectorValueEditors;

// PreviewSceneSettings가 쓰는 다른 모듈의 재료다(EditorViewport 모듈이 채운다). editing은
// AssetPreviewSettings를 고치는 창구다. 창구나 editors가 null이면 요소는 안내 글만 보인다. 포인터는
// 요소의 Release까지 산다.
struct PreviewSceneSettingsSetup {
    UniquePtr<SettingsSectionEditing> editing{};
    const InspectorValueEditors* editors = nullptr;
    const InspectorClassLayouts* layouts = nullptr;
    const EditorCommands* commands = nullptr;
    Delegate<EditorPreviewScene*()> scene{};
};

} // namespace rocks::editor
