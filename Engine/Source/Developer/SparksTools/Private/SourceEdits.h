#pragma once

#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <Core/Text/StringBuilder.h>
#include <Core/Text/StringView.h>
#include <SparksCompiler/Compilation.h>

// `.spark` 원문에 줄을 넣는 편집의 공용 계산이다(빠른 수정 —
// Docs/Design/SparksTools/07-EditorFeatures.ko.md 11.7절, 레벨 스크립트 편집 —
// Docs/Design/SparksLevelScriptCommands.ko.md). 위치는 원문의 byte 위치이고 contentBegin은 BOM 뒤
// 첫 자리(SourceFile::ContentBegin)다.
namespace rocks::sparks::tools::detail {

// offset이 있는 줄의 시작이다.
uint32 SourceLineStart(StringView text, uint32 contentBegin, uint32 offset) noexcept;

// offset 뒤 첫 LF 다음 자리다(없으면 원문 끝).
uint32 SourceNextLineStart(StringView text, uint32 offset) noexcept;

// 문서의 첫 줄 끝 모양이다(없으면 LF).
StringView SourceLineEnding(StringView text, uint32 contentBegin) noexcept;

// offset이 있는 줄의 들여쓰기다(text를 가리킨다).
StringView SourceIndent(StringView text, uint32 contentBegin, uint32 offset) noexcept;

// offset부터 줄 끝까지 공백이나 줄 주석뿐인지다.
bool SourceLineRestIsBlank(StringView text, uint32 offset) noexcept;

// module에서 target을 import하는 문 한 줄(`import Game.Combat.Score;` — 같은 패키지면 패키지 이름을
// 뺀다, 줄 끝 없음)을 line에 붙인다. 값 false는 경로나 패키지가 정해지지 않은 모듈이다.
bool AppendImportStatement(const Compilation& compilation, uint32 module, uint32 target,
                           StringBuilderBase& line) noexcept;

// module에 targets를 import하는 줄들을 넣을 자리(at)와 글자(inserted 뒤에 붙인다)다: 마지막 import
// 문 다음 줄, 그 줄에 선언·블록 주석이 이어지면 그 import 바로 뒤, import가 없으면 원문 처음(뒤에
// 빈 줄 하나). 값 false는 import 문을 만들 수 없는 target이 있음이다. 할당 실패는 inserted에
// 남는다.
bool PlanImports(const Compilation& compilation, const SourceSet& sources, uint32 module,
                 Span<const uint32> targets, uint32& at, StringBuilderBase& inserted) noexcept;

} // namespace rocks::sparks::tools::detail
