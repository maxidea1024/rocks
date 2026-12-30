#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Hash/ContentHash.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Core/Text/StringBuilder.h>
#include <SparksCompiler/Compilation.h>
#include <SparksVm/Bytecode.h>

// 프로그램 목록(`*.sparkprogram.json`)이다(Docs/Design/ScriptRuntime/33-EI6d.ko.md 32.83절 d-D3).
// `sparks build --program`이 모듈을 모두 쓴 뒤 마지막에 쓰는 커밋 지점이다. 적재 쪽(ScriptSession
// 소유자 — EI6e)이 이 순서대로 모듈을 더한다.
namespace rocks::sparks::tools::detail {

// 프로그램 목록 형식 번호다.
inline constexpr int64 ProgramListFormat = 1;

// 순환 묶음에 들지 않은 모듈의 묶음 번호다.
inline constexpr uint32 NoProgramCycle = NumericLimits<uint32>::Max();

// 목록에 넣을 모듈 하나다.
struct ProgramModule {
    explicit ProgramModule(Allocator& allocator) noexcept : file(allocator) {
    }

    uint32 module = NoModule;                 // compilation 모듈 번호
    String file;                              // `--out` 기준 상대 경로(`/` 구분)
    const BytecodeModule* bytecode = nullptr; // compilation이 쥔 bytecode
    ContentHash fileHash;                     // `.sparkc` 파일 byte의 BLAKE3
};

// 목록에 적을 선언 묶음(`.sparkdecl` — Docs/Design/SparksRelease.ko.md 8.1절)이다.
struct ProgramDeclarations {
    explicit ProgramDeclarations(Allocator& allocator) noexcept : file(allocator) {
    }

    String file;          // `--out` 기준 상대 경로(`/` 구분). 비면 묶음이 없다.
    ContentHash fileHash; // 파일 byte의 BLAKE3
};

// modules의 적재 순서를 order(modules 색인)에 채운다. import 간선의 강하게 연결된 묶음(SCC)을
// 위상 순(import되는 쪽 먼저)으로 놓고, 놓을 수 있는 묶음이 여럿이면 (패키지 이름, import 경로)
// byte 순으로 가장 앞선 구성원을 가진 묶음 먼저, 묶음 안은 그 순서다. cycles는 order 자리마다 순환
// 묶음 번호(구성원이 둘 이상인 묶음 — 나온 순서로 0부터)이거나 NoProgramCycle이다. modules 밖
// 모듈로 가는 import는 보지 않는다. 실패: 할당 실패.
//   Array<uint32> order(allocator);
//   Array<uint32> cycles(allocator);
//   auto ordered = OrderProgram(allocator, compilation, modules.View(), order, cycles);
Result<void> OrderProgram(Allocator& allocator, const Compilation& compilation,
                          Span<const ProgramModule> modules, Array<uint32>& order,
                          Array<uint32>& cycles) noexcept;

// 프로그램 목록 원문을 out에 붙인다: `{"format": 1, "modules": [...]}`, 항목은 order 순으로
// `package`·`path`·`file`·`fileHash`·`contentHash`·`interfaceHash`(소문자 hex 64자)와 순환 묶음이면
// `cycle`, 들여쓰기 2칸·LF·끝 LF(Core JsonWriter 기본 형식). `file`은 목록 폴더 기준이다:
// moduleFolder(`--out`의 목록 폴더 기준 상대 경로, `/` 구분, 같으면 빈 값) + `/` + 모듈의 `--out`
// 기준 경로(SparksTools 7.5절 개정 24). 코드를 뺀 컴파일(Compilation::Strip)이면 `format` 다음에
// `"strip": "server"|"client"`를 적는다(SparksLanguage 14.7절). declarations에 묶음이 있으면
// `modules` 앞에 `"declarations": {"file", "fileHash"}`를 적는다. 실패: 할당 실패, 잘못된
// UTF-8(InvalidArgument).
Result<void> AppendProgramList(StringBuilderBase& out, const Compilation& compilation,
                               Span<const ProgramModule> modules, Span<const uint32> order,
                               Span<const uint32> cycles, StringView moduleFolder,
                               const ProgramDeclarations& declarations) noexcept;

} // namespace rocks::sparks::tools::detail
