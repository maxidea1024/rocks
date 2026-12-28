#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>
#include <Platform/File.h>

// 레벨 스크립트에 Actor 참조 필드와 이벤트 handler를 넣는 원문 편집이다
// (Docs/Design/SparksLevelScriptCommands.ko.md — 편집기의 "레벨 스크립트에 참조 추가"·"이벤트
// 추가"). VS Code로 여는 사용자는 언어 서버의 `sparks/levelScript/*` 요청이 같은 계산을 쓰고, 다른
// 편집기를 쓰는 사용자는 편집기 프로그램이 EditLevelScript로 얻은 원문을 파일에 쓴다.
namespace rocks::sparks::tools {

// 넣을 참조 필드 `@edit var <name>: <type>?;`다.
struct LevelScriptReference {
    StringView name;
    // 엔진 타입의 schema 이름이나 Sparks 클래스 이름이다.
    StringView type;
    // type이 Sparks 클래스일 때 그 모듈이다: `<패키지>/<모듈 경로>`(`Game/Characters/Door`). 엔진
    // 타입이면 빈 글자다. 필요한 import는 편집이 넣는다.
    StringView module;
};

// 편집 하나다. reference.name이 비면 참조를 넣지 않고, event가 비면 handler를 넣지 않는다(둘 다
// 비면 거부한다).
struct LevelScriptEditRequest {
    // 파일의 최상위 클래스 이름이다. LevelScript에서 파생해야 한다.
    StringView className;
    LevelScriptReference reference;
    // handler `on <field>.<event>(...)`의 필드와 이벤트다. reference와 함께 주면 field는
    // reference.name과 같아야 한다.
    StringView field;
    StringView event;
};

// 원문에 넣는 글자 하나다. at은 편집 전 원문의 byte 위치다.
struct LevelScriptInsertion {
    explicit LevelScriptInsertion(Allocator& allocator) noexcept : text(allocator) {
    }

    uint32 at = 0;
    String text;
};

// 편집 결과다.
struct LevelScriptEdit {
    explicit LevelScriptEdit(Allocator& allocator) noexcept
        : insertions(allocator), text(allocator), problem(allocator) {
    }

    void Clear() noexcept {
        insertions.Clear();
        text.Clear();
        cursor = 0;
        problem.Clear();
        nameTaken = false;
    }

    // 위치 순이다. 같은 위치면 배열 순서대로 넣는다. 이미 있는 필드와 handler는 넣지 않으므로 비어
    // 있을 수 있다.
    Array<LevelScriptInsertion> insertions;
    // 편집한 원문 전체다.
    String text;
    // 편집한 원문에서 커서를 둘 byte 위치다(넣었거나 이미 있던 필드의 끝, handler의 본문 시작).
    uint32 cursor = 0;
    // 편집하지 못한 까닭이다(영어 한 문장).
    String problem;
    // 거부한 까닭이 reference.name뿐인지다. 다른 이름이면 될 수 있다.
    bool nameTaken = false;
};

// 디스크의 file에 request의 편집을 계산한다. 파일을 쓰지 않는다(호출자가 out.text를 쓴다). paths와
// schemaFolders는 `sparks check`의 인자와 같다(패키지를 담은 폴더, binding schema 폴더). 편집은
// 다시 컴파일해 새 진단이 없을 때만 돌려준다.
//
// 값 false는 편집할 수 없음이고 까닭이 out.problem에 있다(구문 오류가 있는 파일, LevelScript가 아닌
// 클래스, 겹치는 이름, 모르는 타입·이벤트, 읽을 수 없는 작업 공간). 실패: 할당 실패. out은 먼저
// 비우므로 다시 써도 되고, 거부나 실패면 problem 말고는 빈 채다.
//
// 사용 예:
//   LevelScriptEditRequest request;
//   request.className = "Forest";
//   request.reference = {"Gate", "Door", "Game/Characters/Door"};
//   LevelScriptEdit edit(allocator);
//   auto planned = EditLevelScript(allocator, files, paths, schemas, scriptPath, request, edit);
//   if (planned && planned.Value()) { /* edit.text를 scriptPath에 쓴다 */ }
ROCKS_SPARKSTOOLS_API Result<bool>
EditLevelScript(Allocator& allocator, platform::FileSystem& files, Span<const StringView> paths,
                Span<const StringView> schemaFolders, StringView file,
                const LevelScriptEditRequest& request, LevelScriptEdit& out) noexcept;

} // namespace rocks::sparks::tools
