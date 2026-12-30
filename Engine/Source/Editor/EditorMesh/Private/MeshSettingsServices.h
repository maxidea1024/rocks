#pragma once

namespace rocks {

class ModuleLoader;

} // namespace rocks

namespace rocks::editor {

class InspectorModuleApi;
class SettingsEditorModuleApi;

// 메시 편집기가 사용자 설정을 고치는 데 쓰는 다른 모듈이다(EditorMesh 모듈이 찾는다). 하나라도
// null이면 천 칠하기의 설정 칸은 안내 글만 보인다. settings나 modules가 null이면 스켈레톤 보기
// 옵션이 꺼진다. 창 내용의 release까지 산다.
struct MeshSettingsServices {
    SettingsEditorModuleApi* settings = nullptr;
    InspectorModuleApi* inspector = nullptr;
    ModuleLoader* modules = nullptr;
};

} // namespace rocks::editor
