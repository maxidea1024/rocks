#pragma once

#include <Core/Memory/Allocator.h>
#include <Core/Result.h>

namespace rocks {

class ProjectLayout;

namespace tags {
class TagDictionary;
} // namespace tags

// layout의 프로젝트의 태그 사전을 에디터와 같은 원본으로 만든다(Docs/Design/Abilities 3.6절): 이
// 실행 파일에 링크된 C++ 선언, 그 뒤 엔진·프로젝트·도구에서 켜진 플러그인(ResolveToolPlugins)의
// `Config/Tags`다. 만들었으면 true다. 원본이 틀리거나 읽지 못하면 이유를 Error로 남기고 false다.
// 오류: 할당 실패.
//
// 사용 예:
//   tags::TagDictionary dictionary(allocator);
//   auto built = BuildCookTagDictionary(allocator, layout, dictionary);
//   if (!built) { return built.Error(); }
ROCKS_PRODUCTCOOKPROCESSORS_API Result<bool>
BuildCookTagDictionary(Allocator& allocator, const ProjectLayout& layout,
                       tags::TagDictionary& out) noexcept;

} // namespace rocks
