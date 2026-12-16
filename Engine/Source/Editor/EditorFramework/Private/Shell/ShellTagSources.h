#pragma once

#include <Core/Containers/Array.h>
#include <Core/Result.h>
#include <Core/Text/String.h>

namespace rocks {
class ProjectLayout;
} // namespace rocks

namespace rocks::tags {
class TagDictionaryBuilder;
} // namespace rocks::tags

namespace rocks::editor {

// 셸 태그 원천 폴더 이름이다(Config 폴더 아래 — 엔진이 쓰는 `Config/Tags`, STD170).
inline constexpr StringView ShellTagSourceDirectoryName = "Tags";

// 셸이 사전 원천을 읽는 Config 폴더를 out에 더한다(Docs/Design/RocksStrata 34장 STD170·40.12절
// SN1b): 엔진 Config 다음 프로젝트 Config다. 이미 out에 있는 폴더는 다시 넣지 않는다(엔진 전용이면
// 둘이 같다). 빈 폴더 이름은 건너뛴다. Sparks 사전 내보내기(ShellSparksDictionary)와 셸 태그
// 사전(ShellTags)이 같은 목록을 쓴다 — 두 사전의 번호가 같아야 한다.
//
// 사용 예:
//   Array<String> configs(allocator);
//   if (auto collected = CollectShellConfigDirectories(allocator, layout, configs); !collected) {
//       return collected;
//   }
//
// 오류: 경로 합치기·할당 실패.
Result<void> CollectShellConfigDirectories(Allocator& allocator, const ProjectLayout& layout,
                                           Array<String>& out) noexcept;

// 셸 태그 원천을 builder에 더한다: 등록된 C++ 선언(ROCKS_DEFINE_TAG)과 configs 폴더마다
// `Tags`(없는 폴더는 건너뛴다). 원천 순서가 같으면 같은 사전(같은 번호)이 나온다.
//
// 사용 예:
//   tags::TagDictionaryBuilder builder(allocator);
//   if (auto added = AddShellTagSources(allocator, builder, configs.View()); !added) { ... }
//
// 오류: 할당 실패(폴더 확인·열거·읽기 실패는 builder의 원천 오류로 모여 TryBuild가 보고한다).
Result<void> AddShellTagSources(Allocator& allocator, tags::TagDictionaryBuilder& builder,
                                Span<const String> configs) noexcept;

} // namespace rocks::editor
