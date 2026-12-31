#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <Projects/PluginCatalog.h>

// 켜진 플러그인을 카탈로그에서 고른다(Docs/Design/ShaderSystem 16.9절 SSD117·SSD118). 플러그인을
// 켜고 끄는 판단은 빌드가 이미 했으므로, 실행 파일의 모듈 표에 모듈이 든 플러그인이 곧 켜진 것이다.
// 플러그인의 셰이더나 아이콘처럼 폴더로 찾는 것을 연결할 때 쓴다.
//
// 두 함수의 공통 규칙이다.
// - 고른 플러그인이 기술자의 `plugins`로 기대는 플러그인도 함께 고른다. 몇 단계를 거쳐도, 서로
//   기대도 된다. 모듈이 없는 플러그인은 이렇게만 들어온다.
// - 결과 plugins는 내용을 바꾼다. 카탈로그의 번호(PluginCatalog::At)이고 오름차순이며 겹치지
//   않는다. 실패하면 비어 있다.
// - 스레드: 카탈로그를 바꾸지 않으므로, 카탈로그가 바뀌지 않는 동안 어느 스레드에서나 부른다.
namespace rocks {

// modules(실행 파일의 모듈 이름, 대소문자 구분)에 모듈이 하나라도 든 플러그인을 고른다. 카탈로그에
// 없는 플러그인의 모듈과 엔진 모듈은 건너뛴다. 아무것도 켜지지 않았으면 빈 결과로 성공한다.
//
// 사용 예:
//   Array<StringView> names(allocator);
//   for (const ModuleTableRow& row : loader.Table()) { (void)names.TryPushBack(row.name); }
//   Array<usize> plugins(allocator);
//   if (FindBuiltPlugins(catalog, names.View(), plugins)) {
//       for (const usize index : plugins) { Use(catalog.At(index).Directory()); }
//   }
//
// 오류: 고른 플러그인이 기대는 플러그인이 카탈로그에 없으면 NotFound, 할당 실패는 할당자의 오류다.
ROCKS_PROJECTS_API Result<void> FindBuiltPlugins(const PluginCatalog& catalog,
                                                 Span<const StringView> modules,
                                                 Array<usize>& plugins) noexcept;

// 이름이 name(대소문자 구분)인 플러그인을 고른다. 실행 파일에 모듈이 들어 있는지는 보지
// 않는다(사람이 이름으로 고른 플러그인을 다루는 도구가 쓴다).
//
// 사용 예:
//   if (auto found = FindPluginWithDependencies(catalog, "TextureGraph", plugins); !found) {
//       // found.Error() == ErrorCode::NotFound: 그런 플러그인이 없다
//   }
//
// 오류: name이나 기대는 플러그인이 카탈로그에 없으면 NotFound, 할당 실패는 할당자의 오류다.
ROCKS_PROJECTS_API Result<void> FindPluginWithDependencies(const PluginCatalog& catalog,
                                                           StringView name,
                                                           Array<usize>& plugins) noexcept;

} // namespace rocks
