#pragma once

#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <Core/Text/Json.h>
#include <Core/Text/String.h>
#include <Core/Text/StringBuilder.h>
#include <Core/Text/StringView.h>
#include <ScriptDebug/ScriptDebugProbe.h>
#include <SparksVm/VmDebugger.h>

namespace rocks {

// 정지 한 번을 breakpoint들이 어떻게 보는지다.
struct ScriptDebugVerdict {
    explicit ScriptDebugVerdict(Allocator& allocator) noexcept
        : messages(allocator), problems(allocator) {
    }

    bool stops = false;
    Array<String> messages; // 로그 breakpoint가 남길 글자
    Array<String> problems; // 계산하지 못한 식의 까닭(멈춘다)
};

// breakpoint의 조건·횟수·메시지다(Docs/Design/SparksDebugger.ko.md 6.3절). 줄에 맞추고 문장 앞에서
// 부르는 일은 VmDebugger가 한다. 여기서는 그 정지를 받아들일지 정한다.
//
//   breakpoints.Set(request, debugger, code, matched, reason);    // `setBreakpoints` 요청
//   breakpoints.Judge(debugger, stop, verdict);                   // Breakpoint 정지마다
class ScriptDebugBreakpoints final {
public:
    explicit ScriptDebugBreakpoints(Allocator& allocator) noexcept
        : allocator_(allocator), files_(allocator) {
    }

    ScriptDebugBreakpoints(const ScriptDebugBreakpoints&) = delete;
    ScriptDebugBreakpoints& operator=(const ScriptDebugBreakpoints&) = delete;

    // path의 breakpoint를 list(요청의 `breakpoints`)로 바꾸고 맞춘 줄을 matched에 둔다. module은 그
    // 경로의 실행 중인 모듈이다(없으면 nullptr). 줄·조건·횟수·메시지가 같은 것은 세던 수를 잇는다.
    // 실패: 잘못된 요청은 InvalidArgument이고 까닭을 reason에 붙인다. 할당 실패는 OutOfMemory.
    // 실패하면 이전 것이 남는다.
    Result<void> Set(sparks::VmDebugger& debugger, const sparks::BytecodeModule* module,
                     StringView path, const JsonValue& list, Array<uint32>& matched,
                     StringBuilderBase& reason) noexcept;

    // 모두 지운다.
    void Clear(sparks::VmDebugger& debugger) noexcept;

    // Breakpoint 정지 stop에서 멈출지 정한다. live는 stop.module과 경로가 같은, 지금 session의
    // 모듈이다(없으면 nullptr). await로 정지했던 실행은 reload 앞의 코드를 돌므로 둘이 다를 수
    // 있다. VmDebugClient::OnStopped 안에서만 부른다. 실패는 할당 실패뿐이다.
    Result<void> Judge(sparks::VmDebugger& debugger, const sparks::VmStop& stop,
                       const sparks::BytecodeModule* live, ScriptDebugVerdict& out) noexcept;

private:
    enum class HitTest : uint8 {
        Always,
        Equal,
        Greater,
        GreaterOrEqual,
        Less,
        LessOrEqual,
        Multiple
    };

    // breakpoint 하나가 멈추는 문장 하나와 그 자리에서 컴파일한 식이다.
    struct Place {
        uint32 line = 0;
        uint32 column = 0;
        UniquePtr<ScriptDebugProbe> condition;
        UniquePtr<ScriptDebugProbe> message;
    };

    struct Entry {
        explicit Entry(Allocator& allocator) noexcept
            : condition(allocator), message(allocator), places(allocator) {
        }

        uint32 line = 0;  // 요청한 줄
        String condition; // 식의 글자(비면 조건이 없다)
        String message;   // 로그 메시지의 글자(비면 멈춘다)
        HitTest hit = HitTest::Always;
        uint64 count = 0;    // 견줄 횟수
        uint64 hits = 0;     // 조건이 참이던 횟수
        uint64 revision = 0; // places를 받은 때의 모듈 구성
        Array<Place> places;

        bool HasCode() const noexcept {
            return !condition.IsEmpty() || !message.IsEmpty();
        }
    };

    struct File {
        explicit File(Allocator& allocator) noexcept : path(allocator), entries(allocator) {
        }

        String path;
        // places의 식을 컴파일한 원문의 hash다. 모듈이 없었으면 hashed가 거짓이고 places도 없다.
        uint8 hash[sparks::BytecodeHashBytes] = {};
        bool hashed = false;
        Array<Entry> entries;

        bool CompiledFor(const sparks::BytecodeModule& module) const noexcept;
    };

    Result<void> ReadEntry(const JsonValue& from, Entry& out, StringBuilderBase& reason) noexcept;
    Result<void> ReadPlace(const JsonValue& from, const Entry& entry, Place& out,
                           StringBuilderBase& reason) noexcept;
    static bool Reaches(const Entry& entry) noexcept;
    // 식이 있는 breakpoint가 stop에서 쓸 식을 고른다. 쉴 때(코드가 바뀌어 adapter가 다시 보내기를
    // 기다린다)와 까닭을 남기고 멈출 때는 nullptr이다.
    Result<const Place*> FindPlace(sparks::VmDebugger& debugger, const sparks::VmStop& stop,
                                   const sparks::BytecodeModule* live, const File& file,
                                   const Entry& entry, ScriptDebugVerdict& out) noexcept;
    Result<void> JudgeEntry(sparks::VmDebugger& debugger, const sparks::VmStop& stop,
                            const sparks::BytecodeModule* live, const File& file, Entry& entry,
                            ScriptDebugVerdict& out) noexcept;
    // 계산하지 못했다: 멈추고 까닭을 남긴다.
    Result<void> Problem(StringView what, const Result<void>& failed, const StringBuilderBase& why,
                         ScriptDebugVerdict& out) noexcept;
    File* FindFile(StringView path) noexcept;

    Allocator& allocator_;
    Array<File> files_;
};

} // namespace rocks
