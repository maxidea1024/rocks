#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Hash/ContentHash.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Core/Text/StringBuilder.h>
#include <Core/Text/StringView.h>
#include <SparksVm/Bytecode.h>

// 게임이 실행 중에 새 Sparks 문장을 컴파일할 때 쓰는 선언 묶음(`.sparkdecl`)이다(Docs/Design/
// SparksRelease.ko.md 8.1절). 그 게임을 컴파일한 입력(binding schema, 사전, manifest, ID manifest,
// 모듈)이고, 모듈에서는 함수 본문과 주석을 뺐다.
//
// 사용 예:
//   ScriptDeclarations declarations(allocator);              // 빌드 도구
//   declarations.Add(DeclarationKind::Schema, 0, "Rocks.sparkbind.json", schemaText);
//   declarations.Add(DeclarationKind::Manifest, 0, "Game/SparksPackage.json5", manifestText);
//   declarations.Add(DeclarationKind::Module, 0, "Combat/Score.spark", moduleText);
//   declarations.Write(HashScriptProgram(modules), bytes);
//
//   ScriptDeclarations read(allocator);                      // 게임
//   if (!read.Read(bytes, HashScriptProgram(modules), reason)) { /* reason을 보인다 */ }

namespace rocks::sparks {

// 묶음 안 파일의 종류다. 파일에 적는 값이고 묶음은 이 순서로 놓는다.
enum class DeclarationKind : uint8 {
    Schema,
    Dictionary,
    Manifest,
    Ids,
    Module,
    Count
};

struct DeclarationFile {
    explicit DeclarationFile(Allocator& allocator) noexcept : path(allocator), text(allocator) {
    }

    DeclarationKind kind = DeclarationKind::Schema;
    uint32 package = 0; // manifest 번호(Schema·Dictionary는 0)
    String path;        // Module은 패키지 뿌리 기준 경로, 그 밖은 진단에 보이는 이름
    String text;
};

// 프로그램의 정체다: 모듈 경로와 interface hash를 modules 순서로 넣은 hash. 본문만 다른 프로그램은
// 같다(선언이 같으므로 묶음을 그대로 쓸 수 있다).
ROCKS_SPARKSCOMPILER_API ContentHash
HashScriptProgram(Span<const BytecodeModule* const> modules) noexcept;

class ROCKS_SPARKSCOMPILER_API ScriptDeclarations final {
public:
    explicit ScriptDeclarations(Allocator& allocator) noexcept;

    ScriptDeclarations(ScriptDeclarations&&) noexcept = default;
    ScriptDeclarations& operator=(ScriptDeclarations&&) noexcept = default;

    // 파일 하나를 더한다. 종류가 앞 파일보다 앞이면 안 된다. Manifest의 package는 0부터 차례로
    // 하나씩 커지고, Ids·Module은 이미 더한 manifest의 번호다. Module의 text는 본문과 주석을 빼고
    // 담는다. 실패: 순서나 번호가 틀리거나 모듈에 구문 오류가 있으면 InvalidArgument, 상한을 넘으면
    // CapacityExceeded, 할당 실패는 OutOfMemory. 실패하면 더하지 않는다.
    Result<void> Add(DeclarationKind kind, uint32 package, StringView path,
                     StringView text) noexcept;

    Span<const DeclarationFile> Files() const noexcept {
        return files_.View();
    }

    uint32 PackageCount() const noexcept {
        return packages_;
    }

    // 묶음의 byte를 out에 쓴다(이전 내용은 지운다). 결정적이다. 실패: 상한을 넘으면
    // CapacityExceeded, 할당 실패는 OutOfMemory.
    Result<void> Write(const ContentHash& program, Array<uint8>& out) const noexcept;

    // Write가 쓴 byte를 읽는다(이전 내용은 바뀐다). program은 지금 도는 프로그램의 것이다. 실패
    // (reason에 영어 한 줄, 내용은 비어 있다): 형식이 틀리면 CorruptData, 다른 버전의 컴파일러나
    // 다른 프로그램의 묶음이면 Unsupported, 할당 실패는 OutOfMemory.
    Result<void> Read(Span<const uint8> bytes, const ContentHash& program,
                      StringBuilderBase& reason) noexcept;

private:
    Result<void> Append(DeclarationKind kind, uint32 package, StringView path,
                        StringView text) noexcept;
    bool Accepts(DeclarationKind kind, uint32 package, StringView path) const noexcept;

    Allocator* allocator_;
    Array<DeclarationFile> files_;
    uint32 packages_ = 0;
};

} // namespace rocks::sparks
