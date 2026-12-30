#pragma once

#include <Core/Result.h>
#include <Projects/ProjectPluginSet.h>

namespace rocks {

class HostServices;
class ProjectLayout;

namespace editor {

// 프로젝트가 켠 플러그인이다(Docs/Design/ModularGameplay 6.1절). 태그와 액션의 소스, 편집 Sparks,
// Tryout과 모듈들이 이 목록 하나를 본다. 창을 띄우는 셸과 창 없는 명령이 함께 쓴다.
//
// 사용 예(에셋 재료 바로 뒤):
//   ShellPlugins plugins;
//   if (auto opened = plugins.Open(assets.Session().Layout(), args.modules->Services()); !opened) {
//       return ExitCode(ShellExit::ProjectOpenFailed);
//   }
//   (void)shellTags.Start(assets.Session().Layout(), plugins.Set());
//
// 수명: Open에 준 services보다 먼저 사라진다. UI 스레드 전용이다.
class ShellPlugins final {
public:
    ShellPlugins() noexcept = default;
    ~ShellPlugins() noexcept;

    ShellPlugins(const ShellPlugins&) = delete;
    ShellPlugins& operator=(const ShellPlugins&) = delete;

    // 목록을 정하고 services에 건다. 한 번만 부른다. 실패의 까닭은 Error로 남긴다. 오류: 깨진
    // 플러그인 기술자, services에 이미 있음, 할당 실패.
    Result<void> Open(const ProjectLayout& layout, HostServices& services) noexcept;

    const ProjectPluginSet& Set() const noexcept {
        return plugins_;
    }

private:
    ProjectPluginSet plugins_;
    HostServices* services_ = nullptr;
};

} // namespace editor

} // namespace rocks
