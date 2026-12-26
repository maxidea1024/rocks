#pragma once

#include "../../MeshSettingsServices.h"

#include <Core/Memory/SharedPtr.h>
#include <Core/Memory/UniquePtr.h>
#include <SettingsEditor/SettingsSectionEditing.h>

namespace rocks::config {

class ConfigContext;

} // namespace rocks::config

namespace rocks::editor {

class ClothingState;
class ClothPaintMode;
class EditorCommands;
class InspectorClassLayouts;
class InspectorValueEditors;

// ClothPaintPanel의 재료다. editing은 ClothPaintSettings를 고치는 창구다. 창구나 editors가 null이면
// 요소는 안내 글만 보인다. mode와 state는 필수이고, 포인터는 요소의 Release까지 산다.
struct ClothPaintPanelSetup {
    UniquePtr<SettingsSectionEditing> editing{};
    const InspectorValueEditors* editors = nullptr;
    const InspectorClassLayouts* layouts = nullptr;
    // 셸 명령이다. null이면 칸 안의 Undo·Redo 키가 창의 다른 기록으로 간다.
    const EditorCommands* commands = nullptr;
    SharedPtr<ClothingState> state{};
    ClothPaintMode* mode = nullptr;
};

// 설정 화면·Inspector 모듈에서 setup의 editing·editors·layouts를 채운다. 없으면 Warning을 남기고
// 비워 둔다.
void FindClothPaintSettings(const MeshSettingsServices& services, config::ConfigContext* config,
                            ClothPaintPanelSetup& setup) noexcept;

} // namespace rocks::editor
