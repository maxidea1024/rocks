#pragma once

#include <Core/Module/ModuleImplementation.h>
#include <Inspector/InspectorClassLayout.h>
#include <Inspector/InspectorValueEditors.h>

namespace rocks::editor {

// Inspector 모듈의 공개 이음이다(Docs/Design/RocksStrata 29장 ST6d 세부 3 — UE
// FPropertyEditorModule의 RegisterCustomClassLayout·RegisterCustomPropertyTypeLayout 자리). 다른
// Editor 모듈이 로더의 Find<InspectorModuleApi>(ModuleName)로 등록부를 얻어 자기 owner 이름으로
// 클래스 배치·값 칸 공장을 등록하고, 내릴 때 UnregisterOwner로 지운다. 보기는 다음 대상 설정부터
// 새 등록을 본다. 소유 스레드(편집기 UI 스레드) 전용이다.
//
// 사용 예(다른 Editor 모듈의 Startup):
//   auto* inspector = context.Loader().Find<InspectorModuleApi>(InspectorModuleApi::ModuleName);
//   if (inspector != nullptr) {
//       (void)inspector->ClassLayouts().Register(GeneratedType<Lamp>::Id(), "LampEditor",
//                                                &LayoutLamp);
//   }
class InspectorModuleApi : public ModuleImplementation {
public:
    static constexpr const char* ModuleName = "Inspector";

    virtual InspectorClassLayouts& ClassLayouts() noexcept = 0;
    virtual InspectorValueEditors& ValueEditors() noexcept = 0;
};

} // namespace rocks::editor
