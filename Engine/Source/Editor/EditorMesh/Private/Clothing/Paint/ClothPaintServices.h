#pragma once

namespace rocks {

class ModuleLoader;

} // namespace rocks

namespace rocks::editor {

class InspectorModuleApi;
class SettingsEditorModuleApi;

// 천 칠하기 설정을 고치는 데 쓰는 다른 모듈이다(EditorMesh 모듈이 찾는다). 하나라도 null이면 설정
// 칸은 안내 글만 보인다. 창 내용의 release까지 산다.
struct ClothPaintServices {
    SettingsEditorModuleApi* settings = nullptr;
    InspectorModuleApi* inspector = nullptr;
    ModuleLoader* modules = nullptr;
};

} // namespace rocks::editor
