#pragma once

#include <Core/Memory/SharedPtr.h>
#include <Core/Module/ModuleImplementation.h>
#include <Core/Result.h>
#include <EditorViewport/PreviewSceneSettings.h>

namespace rocks::editor {

// EditorViewport 모듈의 공개 이음이다(Docs/Design/MeshEditor 13.7절 7 — UE
// FAdvancedPreviewSceneModule). 다른 Editor 모듈이 로더의 Find로 얻는다. UI 스레드 전용이다.
//
// 사용 예(에셋 편집기 모듈의 Startup):
//   auto* viewports =
//       context.Loader().Find<EditorViewportModuleApi>(EditorViewportModuleApi::ModuleName);
class EditorViewportModuleApi : public ModuleImplementation {
public:
    static constexpr const char* ModuleName = "EditorViewport";

    // Preview Scene Settings 탭 내용을 만든다. 설정 화면 모듈이나 설정이 없으면 안내 글만 보이는
    // 요소다(까닭은 로그). 창은 자기 미리보기 장면을 놓기 전에 요소의 Release를 부른다. 오류:
    // 셰이퍼 없음 InvalidArgument, 부품 만들기의 오류.
    //
    // 사용 예:
    //   auto tab = viewports->MakePreviewSceneSettings(
    //       {.settings = args.preview.settings, .commands = args.preview.commands,
    //        .shaper = args.details.shaper, .scene = ...});
    virtual Result<SharedPtr<PreviewSceneSettings>>
    MakePreviewSceneSettings(PreviewSceneSettingsArgs args) noexcept = 0;
};

} // namespace rocks::editor
