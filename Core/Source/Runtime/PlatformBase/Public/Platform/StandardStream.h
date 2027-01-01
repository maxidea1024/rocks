#pragma once

#include <Platform/Sync/WaitTypes.h>

#include <Platform/File.h>

// 이 프로세스의 표준 스트림이다(Docs/Design/SparksTools/02-StagesStructure.ko.md T2 —
// SparksEngineIntegration SE-B7). CLI 도구의 출력과 언어 서버의 stdio 통신이 쓴다. CRT stdio를
// 거치지 않는다(text 모드 변환이 없다 — pipe·파일은 byte 그대로).
//
// 사용 예:
//   const char line[] = "ok\n";
//   if (!WriteStandardStream(StandardStream::Output, line, sizeof(line) - 1).status) { ... }
//   char buffer[4096];
//   const FileTransfer read = ReadStandardInput(buffer, sizeof(buffer));
//   // read.status.code == FileCode::EndOfFile면 입력이 끝났다.
//
// 스레드: 같은 스트림을 여러 스레드가 동시에 쓰면 조각이 섞일 수 있다(호출자가 직렬화한다).
namespace rocks::platform {

enum class StandardStream : uint8 {
    Output,
    Error
};

// bytes(UTF-8)를 stream에 모두 쓴다. 스트림이 콘솔이면 Windows는 UTF-16으로 바꿔 쓰고(글자 경계로
// 나눈다), pipe·파일이면 byte 그대로다. 결과 bytes는 이미 쓴 byte 수다. 실패: 스트림이 없으면
// NotOpen, 콘솔에 UTF-8이 아닌 byte열이면 InvalidArgument, 쓰기 실패는 그 OS 오류(받는 쪽이 닫힌
// pipe는 EndOfFile).
ROCKS_PLATFORMBASE_API FileTransfer WriteStandardStream(StandardStream stream, const char* bytes,
                                                        usize count) noexcept;

// 표준 입력에서 최대 capacity byte를 읽는다. 데이터가 올 때까지 기다리며 데이터가 있으면 Success와
// 1 byte 이상이다. 입력이 끝났으면(쓰는 쪽이 닫힘) EndOfFile과 0이다. 실패: 표준 입력이 없으면
// NotOpen, capacity가 0이거나 buffer가 null이면 InvalidArgument, 그 밖은 OS 오류.
ROCKS_PLATFORMBASE_API FileTransfer ReadStandardInput(void* buffer, usize capacity) noexcept;

// ReadStandardInput과 같되 데이터가 없으면 최대 timeoutMilliseconds만 기다린다. 시간이 다하면
// NoProgress와 0이다(InfiniteTimeout이면 위와 같다). 전용 스레드가 표준 입력을 읽다가 끝내야 할 때
// (Docs/Design/ProgressReporting 10.2절 부모 제어 수신 — 부모가 stdin을 열어 둔 채 자식이 먼저
// 끝나는 경우) 쓴다. Windows: pipe는 남은 byte를 확인하며(PeekNamedPipe) 5 ms씩 쉬며
// 기다리고(그동안 초당 수십 번 깬다), 파일은 바로 읽고, 콘솔은 Unsupported다(줄 입력이 Enter까지
// 막고 입력 handle이 포커스·마우스 사건에도 깨어 시간 제한을 지킬 수 없다). POSIX: poll로 기다린다.
//
// 사용 예:
//   const FileTransfer read = ReadStandardInput(buffer, sizeof(buffer), 100);
//   if (read.status.code == FileCode::NoProgress) { /* 멈춤 요청 확인 뒤 다시 */ }
ROCKS_PLATFORMBASE_API FileTransfer ReadStandardInput(void* buffer, usize capacity,
                                                      uint32 timeoutMilliseconds) noexcept;

// 표준 입력이 pipe인지다(Posix에서는 소켓도 참이다). 콘솔, 파일, null 장치, 없는 입력은 거짓이다.
// 부모가 죽은 것을 입력의 끝으로 아는 프로그램이 시작할 때 본다. 파일과 null 장치는 바로 끝이라,
// 확인하지 않으면 뜨자마자 끝난다.
//
// 사용 예:
//   if (exitsOnInputEnd && !IsStandardInputPipe()) { /* 인자 오류로 끝낸다 */ }
ROCKS_PLATFORMBASE_API bool IsStandardInputPipe() noexcept;

// 이 프로그램을 띄운 쪽이 표준 입력을 닫았는지 가끔 본다. 띄운 쪽은 입력을 닫아 정상 종료를 청하고,
// 띄운 쪽이 죽어도 입력이 닫히므로 프로그램이 혼자 남지 않는다. 온 글은 버린다. 입력을 읽는 다른
// 코드와 함께 쓰지 않는다.
//
// 사용 예(IsStandardInputPipe를 먼저 확인한다):
//   static StandardInputEndWatch input;   // 읽는 자리가 커서 스택에 두지 않는다
//   while (!input.HasEnded(MonotonicNanoseconds())) { /* ... */ }
//
// 한 스레드에서 쓴다.
class StandardInputEndWatch {
public:
    // 이보다 자주 불러도 이 간격으로만 읽는다.
    static constexpr uint64 CheckIntervalNs = 250'000'000;
    // 한 번에 읽는 양이다. 끝은 온 글을 다 읽은 뒤에야 보인다.
    static constexpr usize ChunkBytes = 64 * 1024;

    // 기다리지 않는다. 끝난 뒤에는 늘 참이다. 읽지 못하는 입력도 끝난 것으로 본다.
    ROCKS_PLATFORMBASE_API bool HasEnded(uint64 nowNs) noexcept;

private:
    uint64 checkedNs_ = 0;
    bool hasEnded_ = false;
    uint8 buffer_[ChunkBytes];
};

} // namespace rocks::platform
