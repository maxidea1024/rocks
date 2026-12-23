#pragma once

#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>
#include <Projects/EnabledPluginSet.h>
#include <Projects/PluginCatalog.h>
#include <Projects/PluginResolveContext.h>
#include <Projects/ProjectDescriptor.h>

namespace rocks {

class ProjectLayout;

} // namespace rocks

namespace rocks::asset_database_detail {

// 플러그인 폴더 안의 콘텐츠 폴더 이름이다.
inline constexpr StringView PluginContentFolder = "Content";

// 프로젝트를 여는 도구(에셋 명령·에디터 원천)의 해석 문맥이다: Editor 타깃, 호스트 플랫폼, 이
// 빌드의 구성, 호스트 도구 규칙(Docs/Design/BuildTargets 3.10절 2항).
extern const PluginResolveContext ToolPluginContext;

// 프로젝트의 플러그인을 디스크에서 읽고 문맥에 맞게 해석한다.
// ProjectPluginModules·ProjectPluginMounts· ProjectCookPluginMounts가 같이 쓴다 — 세 곳이 같은
// 플러그인을 켜진 것으로 본다(Docs/Design/AssetSystem 4.8절 1).
//
// 사용 예:
//   ProjectPluginSet plugins(allocator);
//   if (auto loaded = plugins.Load(layout); !loaded) { return loaded; }   // plugins.ErrorText()
//   EnabledPluginSet enabled;
//   if (auto resolved = plugins.Resolve(ToolPluginContext, enabled); !resolved) { ... }
class ProjectPluginSet {
public:
    explicit ProjectPluginSet(Allocator& allocator) noexcept;
    ProjectPluginSet(const ProjectPluginSet&) = delete;
    ProjectPluginSet& operator=(const ProjectPluginSet&) = delete;

    // layout의 프로젝트 기술자와 플러그인 폴더(엔진 디렉터리가 있으면 `<엔진>/Plugins`,
    // `<프로젝트>/Plugins`)를 읽는다. 오류: 프로젝트 기술자 없음 NotFound, 기술자·카탈로그 오류
    // 그대로, 할당 실패 OutOfMemory.
    Result<void> Load(const ProjectLayout& layout) noexcept;

    // context에서 켜지는 플러그인을 정한다(Load 뒤). enabled는 이 객체의 카탈로그를 빌린다. 오류:
    // EnabledPluginSet::TryResolve와 같다.
    Result<void> Resolve(const PluginResolveContext& context, EnabledPluginSet& enabled) noexcept;

    const PluginCatalog& Catalog() const noexcept {
        return catalog_;
    }

    // 마지막 실패의 `<경로>: <이유>`다(성공이나 할당 실패면 빈 문자열).
    StringView ErrorText() const noexcept {
        return error_.View();
    }

    // error_를 `<path>: <reason>`으로 쓰고 error를 돌려준다(할당 실패면 OutOfMemory).
    Result<void> Fail(ErrorCode error, StringView path, StringView reason) noexcept;

private:
    Allocator* allocator_;
    // 프로젝트 이름이다(타깃 이름은 여기에 타깃 종류를 붙인다).
    String name_;
    String directory_;
    String error_;
    ProjectDescriptor project_;
    PluginCatalog catalog_;
};

// plugin의 플러그인 폴더다(기술자 파일이 있는 폴더 — descriptor가 가리키는 텍스트).
StringView PluginFolder(const PluginDescriptor& plugin) noexcept;

// folder(플러그인 폴더) 아래에 `Content` 폴더가 있는지다. scratch는 경로를 만드는 저장소다. 오류:
// 할당 실패, 없는 것이 아닌 파일 시스템 오류.
Result<bool> HasPluginContent(Allocator& scratch, StringView folder) noexcept;

} // namespace rocks::asset_database_detail
