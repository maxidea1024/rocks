#pragma once

#include <Base/NumericLimits.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Core/Text/StringBuilder.h>
#include <Core/Text/StringView.h>
#include <SparksCompiler/ScriptDeclarations.h>
#include <SparksCompiler/Source.h>
#include <SparksCompiler/Token.h>
#include <SparksVm/Bytecode.h>

// 실행 중인 게임에 보낸 문장 몇 줄을 그 게임의 선언으로 컴파일한다(Docs/Design/
// SparksRelease.ko.md 8.2절).
//
// 사용 예:
//   SnippetCompiler compiler(allocator);
//   compiler.Open(Move(declarations), reason);
//   BytecodeModule code(allocator);
//   auto compiled = compiler.Compile("let score = TotalOf(3);\nscore * 2", "", code, problems);
//   if (compiled && compiled.Value()) {
//       // code의 0번 함수를 부른다. 값이 있으면 그 함수의 결과이고, 타입 표기는 지역 `$result`에
//       있다.
//   }                                     // 아니면 problems가 "2:1: error S0317: ..." 줄들이다
//
// 받은 글은 `@test` 함수처럼 World를 바꿀 수 있는 함수의 본문이다. 선언(타입·함수·import)과
// `await`는 쓸 수 없고, 마지막 문장의 `;`는 빼도 된다. 글에 나온 이름을 공개한 모듈을 스스로
// import한다.
//
// 한 객체는 한 스레드에서 쓴다. Open한 선언을 여러 번의 Compile이 함께 쓴다.

namespace rocks::sparks {

// 한 번에 받는 글의 최대 byte 수다.
inline constexpr usize MaxSnippetBytes = usize{64} * 1024;

// 컴파일한 코드의 줄 번호에서 이 수를 빼면 보낸 글의 줄이다(도구가 넣은 줄이 앞에 있다).
inline constexpr uint32 SnippetLinesBefore = 1;

class ROCKS_SPARKSCOMPILER_API SnippetCompiler final {
public:
    explicit SnippetCompiler(Allocator& allocator) noexcept;

    SnippetCompiler(const SnippetCompiler&) = delete;
    SnippetCompiler& operator=(const SnippetCompiler&) = delete;

    // 선언 묶음을 받아 공개 이름과 import를 모은다(이전 묶음은 버린다). 실패(reason에 영어 한 줄):
    // 묶음의 파일을 읽을 수 없으면 CorruptData, 할당 실패는 OutOfMemory.
    Result<void> Open(ScriptDeclarations&& declarations, StringBuilderBase& reason) noexcept;

    // source를 컴파일해 out에 둔다. module은 여러 모듈이 같은 이름을 공개할 때 고를 모듈의 import
    // 경로(`Combat.Score`)이고 비어도 된다. 진단이 있으면 false이고 problems에 한 줄씩
    // 붙인다(줄·열은 source 기준). 실패: Open하지 않았으면 WrongContext, source가 MaxSnippetBytes를
    // 넘으면 CapacityExceeded, 할당 실패는 OutOfMemory.
    Result<bool> Compile(StringView source, StringView module, BytecodeModule& out,
                         StringBuilderBase& problems) noexcept;

private:
    static constexpr uint32 NoEntry = NumericLimits<uint32>::Max();

    struct Package {
        explicit Package(Allocator& allocator) noexcept : name(allocator) {
        }

        String name;
    };

    // 모듈 하나다. first*·*Count는 아래 표의 구간이다.
    struct Module {
        explicit Module(Allocator& allocator) noexcept : path(allocator) {
        }

        uint32 file = 0; // declarations_의 번호
        uint32 package = 0;
        String path; // import 경로
        uint32 firstImport = 0;
        uint32 importCount = 0;
        bool service = false; // manifest `services`가 가리킨다(늘 함께 컴파일한다)
    };

    // 공개 이름 하나다. 글자는 declarations_가 가진다.
    struct Export {
        StringView name;
        uint32 module = 0;
    };

    Result<void> ReadManifests() noexcept;
    Result<void> ReadModules() noexcept;
    Result<void> ReadModule(uint32 module) noexcept;
    Result<void> ResolveImports() noexcept;
    uint32 FindModule(uint32 package, StringView path) const noexcept;
    uint32 FindPackage(StringView name) const noexcept;
    // 패키지·모듈·공개 이름 어디에도 없는 이름을 만든다(`Eval`, `Eval2`, ...).
    Result<void> MakeName(StringBuilderBase& out) const noexcept;
    // 보낸 글 file의 이름을 공개한 모듈을 고른다. 겹친 이름이 있으면 false이고 problems에 쓴다.
    Result<bool> ChooseModules(const SourceFile& file, Span<const Token> tokens,
                               StringView preferred, Array<uint8>& chosen,
                               StringBuilderBase& problems) const noexcept;

    Allocator* allocator_;
    ScriptDeclarations declarations_;
    Array<Package> packages_;
    Array<Module> modules_;
    Array<Export> exports_;         // 이름 byte 순, 같으면 모듈 순
    Array<String> importPaths_;     // Module::firstImport의 구간(원문의 import 경로)
    Array<uint32> imports_;         // importPaths_와 같은 번호의 모듈(없으면 NoEntry)
    Array<String> services_;        // manifest `services`의 클래스 경로
    Array<uint32> servicePackages_; // services_와 같은 번호의 패키지
    bool open_ = false;
};

} // namespace rocks::sparks
