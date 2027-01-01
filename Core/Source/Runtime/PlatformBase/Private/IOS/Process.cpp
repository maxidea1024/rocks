#include "../Common/ProcessInternal.h"

// iOS는 자식 프로세스를 만들지 않는다. 기기는 앱의 posix_spawn·fork를 허용하지 않고, 시뮬레이터도
// 같은 계약을 둔다(Docs/Design/IosPlatform.ko.md 4절 ND4). 프로세스 ID 조회·생존 확인·실행 파일
// 경로는 Apple/ProcessQuery.cpp다.
namespace rocks::platform {

struct Process::State {};

FileStatus Process::Start(const ProcessStartInfo& info) noexcept {
    if (state_ != nullptr) {
        return {FileCode::AlreadyOpen, 0};
    }

    const auto status = detail::ValidateProcessStartInfo(info);
    if (!status) {
        return status;
    }

    return {FileCode::Unsupported, 0};
}

uint32 Process::Id() const noexcept {
    return 0;
}

WaitResult Process::Wait(uint32) noexcept {
    return WaitResult::Failed;
}

bool Process::GetExit(ProcessExit&) const noexcept {
    return false;
}

FileStatus Process::CpuTime(uint64&) const noexcept {
    return {FileCode::NotOpen, 0};
}

FileStatus Process::Terminate() noexcept {
    return {FileCode::NotOpen, 0};
}

FileTransfer Process::WriteInput(const void*, usize, uint32) noexcept {
    return {{FileCode::NotOpen, 0}, 0};
}

FileStatus Process::CloseInput() noexcept {
    return {FileCode::NotOpen, 0};
}

FileTransfer Process::Read(ProcessStream, void*, usize, uint32) noexcept {
    return {{FileCode::NotOpen, 0}, 0};
}

void Process::Close() noexcept {
    state_ = nullptr;
}

ProcessRunResult RunProcess(const ProcessStartInfo& info,
                            const ProcessRunOptions& options) noexcept {
    ProcessRunResult result;
    result.status = detail::ValidateProcessStartInfo(info);
    if (result.status) {
        result.status = detail::ValidateProcessRunOptions(info, options);
    }

    if (result.status) {
        result.status = {FileCode::Unsupported, 0};
    }

    return result;
}

FileStatus LaunchDetachedProcess(const ProcessStartInfo& info, DetachedProcess& launched) noexcept {
    launched = DetachedProcess{};
    const FileStatus status = detail::ValidateDetachedStartInfo(info);
    return status ? FileStatus{FileCode::Unsupported, 0} : status;
}

} // namespace rocks::platform
