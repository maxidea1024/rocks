#pragma once

#include <Core/Containers/Array.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>

namespace rocks::editor {

// category를 적지 않은 템플릿의 분류다(UE FTemplateCategory 기본 "Games").
inline constexpr StringView DefaultProjectTemplateCategory = "Games";

// 새 게임 프로젝트의 템플릿 하나다(Docs/Design/ProjectFiles.ko.md 11.2절 Template.json).
struct ProjectTemplate {
    explicit ProjectTemplate(Allocator& allocator) noexcept
        : directory(allocator), templateName(allocator), displayName(allocator),
          description(allocator), category(allocator), sortKey(allocator), icon(allocator),
          preview(allocator) {
    }

    // 템플릿 폴더의 경로다('/' 구분).
    String directory;
    // 새 프로젝트 이름으로 바꿔 쓰는 이름이다. 프로젝트 이름은 이것을 담을 수 없다.
    String templateName;
    // 화면에 보이는 이름과 설명, 분류다.
    String displayName;
    String description;
    String category;
    // 목록의 순서를 정하는 글이다.
    String sortKey;
    // 타일과 미리 보기 그림(SVG)의 경로다. 파일이 없으면 비었다.
    String icon;
    String preview;
};

// 엔진과 함께 있는 템플릿을 out에 담는다(앞 내용은 버린다). 자리는
// engineDirectory(FindEngineDirectory 의 `Engine` 폴더) 옆의 `Templates/Game/*`다. sortKey 순이고,
// 같으면 폴더 이름 순이다. `Template.json`이 없는 폴더는 건너뛴다. 읽지 못하거나 형식이 틀린
// 템플릿은 Warning을 남기고 뺀다. 폴더가 없으면 빈 목록으로 성공한다. 오류: 빈 engineDirectory
// InvalidArgument, 폴더 열거 오류, 할당 실패(out은 비었다).
//
// 사용 예:
//   Array<ProjectTemplate> templates(allocator);
//   if (auto found = FindProjectTemplates(allocator, engineDirectory, templates); !found) { ... }
ROCKS_EDITORBACKEND_API Result<void> FindProjectTemplates(Allocator& allocator,
                                                          StringView engineDirectory,
                                                          Array<ProjectTemplate>& out) noexcept;

} // namespace rocks::editor
