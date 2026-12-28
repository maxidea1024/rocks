#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>
#include <EditorFramework/Menus/LevelEditorMenuContext.h>
#include <Localization/Text.h>

namespace rocks {

struct TypeSchema;

} // namespace rocks

namespace rocks::sparks::tools {

class LevelScriptWorkspace;

} // namespace rocks::sparks::tools

namespace rocks::editor {

// 레벨 스크립트 명령이 쓰는 서비스가 context에 모두 있는지다. 셸 밖 시험에는 없을 수 있다.
bool HasLevelScriptServices(const LevelEditorMenuContext& context) noexcept;

// 타입의 도구 이름이다(없으면 타입 이름). 글자는 schema의 것이다.
StringView LevelScriptTypeName(const TypeSchema& schema) noexcept;

// 도구 이름이 Sparks 클래스의 것인지다. Sparks 클래스는 모듈 경로가 붙어 점이 있다
// (`Levels.Stage01.Stage01`).
bool IsSparksClassName(StringView toolName) noexcept;

// 연 프로젝트의 Sparks 패키지와 schema 폴더다(Docs/Design/LevelScript 11.10절 "셸 접점"). 레벨
// 스크립트 명령 하나 동안 쥔다.
//
// 사용 예:
//   LevelScriptSources sources(allocator);
//   LevelScriptWorkspace scripts(allocator);
//   auto loaded = sources.Load(context, true, scripts, problem);
//   if (loaded && loaded.Value()) { /* scripts에 묻는다 */ }
class LevelScriptSources final {
public:
    explicit LevelScriptSources(Allocator& allocator) noexcept;

    // 폴더를 찾아 scripts에 원문을 읽는다. withSchemas가 거짓이면 클래스의 파일만 찾는다(저장
    // 컴파일이 꺼져 있어도 된다). 값 false는 할 수 없음이고 까닭이 problem에 있다. 오류: 폴더
    // 읽기와 할당의 오류. true가 아니면 폴더는 비어 있다.
    Result<bool> Load(const LevelEditorMenuContext& context, bool withSchemas,
                      sparks::tools::LevelScriptWorkspace& scripts, Text& problem) noexcept;

    // 찾은 폴더의 절대 경로다. 다음 Load까지 유효하다.
    Span<const StringView> Packages() const noexcept {
        return packageViews_.View();
    }

    Span<const StringView> Schemas() const noexcept {
        return schemaViews_.View();
    }

private:
    Result<bool> Find(const LevelEditorMenuContext& context, bool withSchemas,
                      sparks::tools::LevelScriptWorkspace& scripts, Text& problem) noexcept;
    void Clear() noexcept;

    Allocator& allocator_;
    Array<String> packages_;
    Array<String> schemas_;
    Array<StringView> packageViews_;
    Array<StringView> schemaViews_;
};

} // namespace rocks::editor
