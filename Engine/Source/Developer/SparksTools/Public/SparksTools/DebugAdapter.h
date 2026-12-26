#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>
#include <Platform/File.h>
#include <SparksTools/LanguageServer.h>

// Sparks 디버그 어댑터다(Docs/Design/SparksDebugger.ko.md 6절, DB5). 편집기와는 Debug Adapter
// Protocol로, 실행 중인 게임이나 Strata와는 SparksDebugLink로 말한다. 원문 파일을 아는 쪽은 여기고
// 게임은 모듈 경로와 줄만 안다.
//
// 언제 쓰나: 프로그램 `SparksLsp`가 첫 인자 `dap`으로 시작하면 표준 입력·출력·오류를 잇는 채널로
// 부른다. 시험은 메모리 채널로 같은 프로세스에서 부른다.
//
// 사용 예:
//   StdioChannel channel;
//   const int32 code = sparks::tools::RunDebugAdapter(allocator, platform::PhysicalFileSystem(),
//                                                     context.Arguments().Subspan(1), channel);
//
// 스레드: 호출한 스레드가 요청과 게임의 알림을 차례로 처리한다. 채널의 Read는 이 함수가 만든 다른
// 스레드가 부르므로, 채널은 Read 하나와 Write 하나가 함께 돌 수 있어야 한다.
namespace rocks::sparks::tools {

// 디버거를 받는 process 하나다.
struct DebugProcess {
    explicit DebugProcess(Allocator& allocator) noexcept
        : project(allocator), kind(allocator), problem(allocator) {
    }

    uint32 id = 0;
    String project;        // 프로젝트 이름(모르면 빈 글자)
    String kind;           // "Strata", "Game"
    String problem;        // 지금 붙을 수 없는 까닭(붙을 수 있으면 빈 글자)
    bool debugged = false; // 이미 디버거가 붙어 있다(problem이 까닭이다)
};

// 붙을 process를 찾는 쪽이다. 시험이 바꿔 끼운다. 여러 스레드에서 부르지만 동시에 부르지는 않는다.
class DebugProcessList {
public:
    virtual ~DebugProcessList() noexcept = default;

    // 지금 있는 것을 out에 둔다(이전 내용은 지운다).
    virtual Result<void> List(Array<DebugProcess>& out) noexcept = 0;
};

// 디버그 어댑터를 돈다. arguments는 `dap` 뒤 인자다: `--stdio`(받고 무시), `--schema <폴더>`(엔진
// binding schema — 조건식과 watch를 컴파일할 때 쓴다. 상대 경로는 첫 작업 공간 폴더 기준),
// `--list`( 디버거를 받는 process의 목록을 JSON 배열 한 줄로 쓰고 끝낸다). processes가 없으면 이
// 컴퓨터에서 도는 게임을 찾는다. 편집기가 disconnect를 보내거나 입력이 끝나면 돌아온다. 종료 코드:
// 0(disconnect), 1(입력 끝·틀 오류), 2(인자 오류), 3(입출력·할당 실패).
ROCKS_SPARKSTOOLS_API int32 RunDebugAdapter(Allocator& allocator, platform::FileSystem& files,
                                            Span<const StringView> arguments,
                                            MessageChannel& channel,
                                            DebugProcessList* processes = nullptr) noexcept;

} // namespace rocks::sparks::tools
