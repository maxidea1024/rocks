#pragma once

#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Text/StringView.h>

namespace rocks {
class ModuleLoader;
class PluginDescriptor;
} // namespace rocks

namespace rocks::launch::detail {

// 프로젝트가 켜지 않은 엔진 플러그인 plugins(EnabledPluginSet::AppendDisabledEnginePlugins)의
// 모듈을 loader 테이블에서 뺀다(Docs/Design/BuildTargets 3.13절). 플러그인마다 따로 빼므로 하나를
// 빼지 못해도 나머지는 빠진다. 서로 기대는 플러그인은 기대는 쪽부터 빠진다(목록 순서와 상관없다).
// 남는 모듈이 기대는 플러그인(붙인 게임 모듈이 직접 의존)은 남기고 이름을 Warning으로 적는다.
// 실패해도 시작은 계속한다. 어떤 모듈도 시작하기 전에 로더 스레드에서 부른다. 뺀 모듈 수를
// 돌려준다.
//
// 사용 예(Application.cpp):
//   const usize left = ExcludePluginModules(loader, disabled.View(), project_.name, allocator_);
ROCKS_LAUNCH_API usize ExcludePluginModules(ModuleLoader& loader,
                                            Span<const PluginDescriptor* const> plugins,
                                            StringView project, Allocator& allocator) noexcept;

} // namespace rocks::launch::detail
