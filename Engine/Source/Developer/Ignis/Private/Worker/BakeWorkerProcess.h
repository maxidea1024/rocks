#pragma once

#include <Core/Containers/Array.h>
#include <Core/Error.h>
#include <Core/Text/String.h>
#include <Ignis/BakeWorkerRunDesc.h>
#include <Ignis/BakeWorkerRunResult.h>
#include <IgnisCore/Worker/BakeWorkerFailure.h>
#include <Platform/Process.h>

namespace rocks {

// worker 프로세스 하나를 돌리고 결과 폴더를 확인한다(RunBakeWorker의 본체). 한 번만 쓴다.
class BakeWorkerProcess {
public:
    BakeWorkerProcess(const BakeWorkerRunDesc& desc, BakeWorkerRunResult& out,
                      Allocator& allocator) noexcept
        : desc_(desc), out_(out), allocator_(allocator), texts_(allocator) {
    }

    // 메모리가 모자란 때만 실패한다.
    ErrorCode Run() noexcept;

private:
    // worker를 시작하지 못하면 진단을 남기고 out_.status를 Failed로 둔 채 false다.
    ErrorCode Start(platform::Process& process, bool& isStarted) noexcept;
    // 지난 실행의 result.rigr과 diagnostics.json을 지운다. 지우지 못하면 진단을 남기고 isRemoved가
    // false다.
    ErrorCode RemoveOldOutputs(bool& isRemoved) noexcept;
    static platform::FileStatus RemoveOldOutput(StringView path) noexcept;
    ErrorCode BuildArguments() noexcept;
    ErrorCode ReadDiagnostics() noexcept;
    ErrorCode CheckExit(const platform::ProcessExit& exit, bool hasStalled) noexcept;
    ErrorCode CheckResult() noexcept;
    // 단위 파일과 할당 파일 끝의 해시로 checksum을 다시 만들어 맞춘다.
    ErrorCode CheckFiles(const ignis::BakeResultFile& file, bool& matches) noexcept;
    ErrorCode Fail(ignis::BakeWorkerFailure failure, uint64 value) noexcept;
    bool HasError() const noexcept;
    ErrorCode ReadOutput(StringView name, Array<uint8>& bytes, bool& isRead) noexcept;
    // folder의 0번부터 count개 파일의 해시를 읽는다. 하나라도 읽지 못하면 areRead가 false다.
    ErrorCode ReadHashes(StringView folder, uint32 count,
                         Result<String> (*nameOf)(uint32, Allocator&) noexcept,
                         Array<ContentHash>& hashes, bool& areRead) noexcept;
    // 파일 끝의 해시만 읽는다. 파일은 수백 MB일 수 있어 통째로 읽지 않는다.
    ErrorCode ReadTailHash(StringView folder, const Result<String>& name, ContentHash& hash,
                           bool& isRead) noexcept;

    const BakeWorkerRunDesc& desc_;
    BakeWorkerRunResult& out_;
    Allocator& allocator_;
    // 명령줄 인자다.
    Array<String> texts_;
};

} // namespace rocks
