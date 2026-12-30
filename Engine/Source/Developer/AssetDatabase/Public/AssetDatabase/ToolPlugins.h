#pragma once

#include <Core/Result.h>

namespace rocks {

class ProjectLayout;
class ProjectPluginSet;

// layout(Initialize한 배치)의 프로젝트가 켠 플러그인을 도구 문맥으로 읽고 해석한다
// (MakeToolPluginContext — Docs/Design/ModularGameplay 6.1절). 에디터 셸, 에셋 명령, 콘텐츠
// 마운트가 모두 이 함수를 써서 같은 플러그인을 켜진 것으로 본다. 엔진 전용 배치는 빈 목록이다.
//
// 예:
//   ProjectPluginSet plugins;
//   if (auto resolved = ResolveToolPlugins(layout, plugins); !resolved) {
//       report(plugins.ErrorText());
//   }
//
// 오류: ProjectPluginSet::Load·Resolve와 같다(이유는 plugins.ErrorText()).
ROCKS_ASSETDATABASE_API Result<void> ResolveToolPlugins(const ProjectLayout& layout,
                                                        ProjectPluginSet& plugins) noexcept;

} // namespace rocks
