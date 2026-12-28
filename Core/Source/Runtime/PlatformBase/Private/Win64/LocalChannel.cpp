#include "../Common/LocalChannelInternal.h"
#include "../Common/WaitDeadline.h"
#include "WindowsError.h"

#include <Base/PlacementNew.h>
#include <Platform/Memory.h>
#include <Platform/Process.h>

#include <Platform/Win64/WindowsHeadersBegin.h>

#include <Windows.h>

#include <AclAPI.h>

#include <Platform/Win64/WindowsHeadersEnd.h>

// Windows 로컬 채널이다. byte 방식의 overlapped named pipe를 쓰고, 막히는 호출은 완료 event와 멈춤
// event를 함께 기다린다. 다음 연결을 받을 pipe instance 하나를 늘 만들어 두므로 이름이 살아 있는
// 동안 붙는 쪽이 이름을 못 찾는 틈이 없다.
namespace rocks::platform {
namespace detail {
namespace {

// pipe 방향마다 OS가 잡는 버퍼와 한 번에 옮기는 최대 byte 수다. 더 큰 쓰기는 나누어 보낸다(한
// 요청이 그만큼의 커널 메모리를 쓴다).
constexpr DWORD PipeBufferBytes = 64u * 1024u;

constexpr char PipeRoot[] = "\\\\.\\pipe\\";
constexpr usize PipeRootUnits = sizeof(PipeRoot) - 1u;

// "\\.\pipe\<채널 이름>"이다. 이름은 ASCII다(IsLocalChannelPrefix).
struct PipePath {
    wchar_t text[PipeRootUnits + LocalChannelNameCapacity]{};

    explicit PipePath(const LocalChannelName& name) noexcept {
        for (usize i = 0; i < PipeRootUnits; ++i) {
            text[i] = static_cast<wchar_t>(PipeRoot[i]);
        }

        for (usize i = 0; i <= name.bytes; ++i) {
            text[PipeRootUnits + i] = static_cast<wchar_t>(name.text[i]);
        }
    }
};

// 현재 프로세스 사용자의 SID다.
struct CurrentUser {
    alignas(TOKEN_USER) uint8 storage[sizeof(TOKEN_USER) + SECURITY_MAX_SID_SIZE]{};

    FileStatus Read() noexcept {
        HANDLE token = nullptr;
        if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &token)) {
            return NativeError(GetLastError());
        }

        DWORD written = 0;
        const BOOL read = GetTokenInformation(token, TokenUser, storage, sizeof(storage), &written);
        const DWORD error = read ? ERROR_SUCCESS : GetLastError();
        CloseHandle(token);
        return read ? FileStatus{} : NativeError(error);
    }

    PSID Sid() noexcept {
        return reinterpret_cast<TOKEN_USER*>(storage)->User.Sid;
    }
};

// 현재 사용자만 허용하고 소유자도 현재 사용자인 보안 서술자다. 소유자를 정하는 까닭: 관리자
// 권한으로 돌면 기본 소유자가 Administrators 그룹이라 붙는 쪽의 소유자 확인이 어긋난다.
struct CurrentUserSecurity {
    CurrentUser user;
    alignas(ACL) uint8 acl[sizeof(ACL) + sizeof(ACCESS_ALLOWED_ACE) + SECURITY_MAX_SID_SIZE]{};
    SECURITY_DESCRIPTOR descriptor{};
    SECURITY_ATTRIBUTES attributes{};

    FileStatus Build() noexcept {
        if (const FileStatus read = user.Read(); !read) {
            return read;
        }

        ACL* list = reinterpret_cast<ACL*>(acl);
        if (!InitializeAcl(list, sizeof(acl), ACL_REVISION) ||
            !AddAccessAllowedAce(list, ACL_REVISION, GENERIC_ALL, user.Sid()) ||
            !InitializeSecurityDescriptor(&descriptor, SECURITY_DESCRIPTOR_REVISION) ||
            !SetSecurityDescriptorOwner(&descriptor, user.Sid(), FALSE) ||
            !SetSecurityDescriptorDacl(&descriptor, TRUE, list, FALSE) ||
            !SetSecurityDescriptorControl(&descriptor, SE_DACL_PROTECTED, SE_DACL_PROTECTED)) {
            return NativeError(GetLastError());
        }

        attributes.nLength = sizeof(attributes);
        attributes.lpSecurityDescriptor = &descriptor;
        return {};
    }
};

// pipe를 연 쪽이 현재 사용자인지 확인한다. pipe 이름은 누구나 먼저 만들 수 있으므로 다른 사용자가
// 같은 이름으로 기다리는 경우를 막는다.
FileStatus CheckOwner(HANDLE pipe) noexcept {
    CurrentUser user;
    if (const FileStatus read = user.Read(); !read) {
        return read;
    }

    PSID owner = nullptr;
    PSECURITY_DESCRIPTOR descriptor = nullptr;
    const DWORD error = GetSecurityInfo(pipe, SE_KERNEL_OBJECT, OWNER_SECURITY_INFORMATION, &owner,
                                        nullptr, nullptr, nullptr, &descriptor);
    if (error != ERROR_SUCCESS) {
        return NativeError(error);
    }

    const bool same = owner != nullptr && EqualSid(owner, user.Sid());
    LocalFree(descriptor);
    return same ? FileStatus{} : FileStatus{FileCode::AccessDenied, 0};
}

void CloseChannelHandle(HANDLE handle) noexcept {
    if (handle != nullptr && handle != INVALID_HANDLE_VALUE) {
        CloseHandle(handle);
    }
}

template <typename State>
State* NewState() noexcept {
    void* memory = AlignedAllocate(sizeof(State), alignof(State));
    return memory != nullptr ? ::new (memory) State() : nullptr;
}

template <typename State>
void DeleteState(State* state) noexcept {
    if (state != nullptr) {
        state->~State();
        AlignedFree(state);
    }
}

bool IsSignaled(HANDLE event) noexcept {
    return WaitForSingleObject(event, 0) == WAIT_OBJECT_0;
}

// 시작한 overlapped 요청이 끝나거나 stop이 설 때까지 기다린다. started는 요청 함수의 반환값,
// error는 그 직후의 GetLastError다. 돌아온 뒤에는 커널이 operation과 버퍼를 더 쓰지 않는다.
struct Completion {
    DWORD bytes = 0;
    DWORD error = ERROR_SUCCESS;
    bool stopped = false;
};

Completion Complete(HANDLE pipe, OVERLAPPED& operation, HANDLE stop, BOOL started,
                    DWORD error) noexcept {
    Completion result;
    if (!started && error != ERROR_IO_PENDING) {
        result.error = error;
        return result;
    }

    if (!started) {
        const HANDLE waits[] = {operation.hEvent, stop};
        if (WaitForMultipleObjects(2, waits, FALSE, INFINITE) != WAIT_OBJECT_0) {
            result.stopped = true;
            CancelIoEx(pipe, &operation);
        }
    }

    if (!GetOverlappedResult(pipe, &operation, &result.bytes, TRUE)) {
        result.error = GetLastError();
    }

    return result;
}

bool IsPeerClosed(DWORD error) noexcept {
    return error == ERROR_BROKEN_PIPE || error == ERROR_NO_DATA ||
           error == ERROR_PIPE_NOT_CONNECTED || error == ERROR_HANDLE_EOF;
}

FileStatus TransferError(DWORD error) noexcept {
    return IsPeerClosed(error) ? FileStatus{FileCode::EndOfFile, static_cast<uint32>(error)}
                               : NativeError(error);
}

} // namespace
} // namespace detail

struct LocalConnection::State {
    HANDLE pipe = INVALID_HANDLE_VALUE;
    HANDLE stop = nullptr;
    HANDLE readDone = nullptr;
    HANDLE writeDone = nullptr;

    ~State() noexcept {
        detail::CloseChannelHandle(pipe);
        detail::CloseChannelHandle(stop);
        detail::CloseChannelHandle(readDone);
        detail::CloseChannelHandle(writeDone);
    }

    FileStatus CreateEvents() noexcept {
        stop = CreateEventW(nullptr, TRUE, FALSE, nullptr);
        readDone = CreateEventW(nullptr, TRUE, FALSE, nullptr);
        writeDone = CreateEventW(nullptr, TRUE, FALSE, nullptr);
        return stop != nullptr && readDone != nullptr && writeDone != nullptr
                   ? FileStatus{}
                   : detail::NativeError(GetLastError());
    }
};

struct LocalListener::State {
    explicit State(const detail::LocalChannelName& name) noexcept : path(name) {
    }

    ~State() noexcept {
        detail::CloseChannelHandle(next);
        detail::CloseChannelHandle(stop);
        detail::CloseChannelHandle(accepted);
    }

    // 다음 연결을 받을 instance를 만든다. first면 이 이름의 첫 instance여야 한다.
    FileStatus CreateInstance(bool first) noexcept {
        const DWORD open =
            PIPE_ACCESS_DUPLEX | FILE_FLAG_OVERLAPPED | (first ? FILE_FLAG_FIRST_PIPE_INSTANCE : 0);
        next = CreateNamedPipeW(path.text, open,
                                PIPE_TYPE_BYTE | PIPE_READMODE_BYTE | PIPE_WAIT |
                                    PIPE_REJECT_REMOTE_CLIENTS,
                                PIPE_UNLIMITED_INSTANCES, detail::PipeBufferBytes,
                                detail::PipeBufferBytes, 0, &security.attributes);
        if (next != INVALID_HANDLE_VALUE) {
            // 이름이 비었던 사이 다른 사용자가 먼저 만들었으면 그쪽의 보안 서술자가 남는다.
            const FileStatus owner = first ? FileStatus{} : detail::CheckOwner(next);
            if (!owner) {
                CloseHandle(next);
                next = INVALID_HANDLE_VALUE;
            }

            return owner;
        }

        const DWORD error = GetLastError();
        // FILE_FLAG_FIRST_PIPE_INSTANCE는 이름이 이미 있으면 ERROR_ACCESS_DENIED를 준다.
        return first && error == ERROR_ACCESS_DENIED
                   ? FileStatus{FileCode::AlreadyExists, static_cast<uint32>(error)}
                   : detail::NativeError(error);
    }

    detail::PipePath path;
    detail::CurrentUserSecurity security;
    HANDLE next = INVALID_HANDLE_VALUE;
    HANDLE stop = nullptr;
    HANDLE accepted = nullptr;
};

FileStatus LocalConnection::Connect(const char* prefix, usize prefixBytes, uint32 processId,
                                    uint32 timeoutMilliseconds) noexcept {
    if (state_ != nullptr) {
        return {FileCode::AlreadyOpen, 0};
    }

    if (!detail::IsLocalChannelPrefix(prefix, prefixBytes) || processId == 0) {
        return {FileCode::InvalidArgument, 0};
    }

    State* created = detail::NewState<State>();
    if (created == nullptr) {
        return {FileCode::OutOfMemory, 0};
    }

    if (const FileStatus events = created->CreateEvents(); !events) {
        detail::DeleteState(created);
        return events;
    }

    const detail::PipePath path(detail::MakeLocalChannelName(prefix, prefixBytes, processId));
    const detail::WaitDeadline deadline(timeoutMilliseconds);
    FileStatus status;
    for (;;) {
        // SECURITY_IDENTIFICATION: 이름을 가로챈 서버가 이 사용자로 행세하지 못한다.
        created->pipe = CreateFileW(
            path.text, GENERIC_READ | GENERIC_WRITE, 0, nullptr, OPEN_EXISTING,
            FILE_FLAG_OVERLAPPED | SECURITY_SQOS_PRESENT | SECURITY_IDENTIFICATION, nullptr);
        if (created->pipe != INVALID_HANDLE_VALUE) {
            status = detail::CheckOwner(created->pipe);
            break;
        }

        const DWORD error = GetLastError();
        if (error != ERROR_PIPE_BUSY) {
            status = detail::NativeError(error);
            break;
        }

        // 모든 instance가 쓰이는 중이다. 자리가 나면 다시 연다(그 사이 다른 쪽이 먼저 붙을 수
        // 있다).
        const uint32 remaining = deadline.RemainingMilliseconds();
        if (remaining == 0) {
            status = {FileCode::NoProgress, 0};
            break;
        }

        static_assert(InfiniteTimeout == NMPWAIT_WAIT_FOREVER);
        if (!WaitNamedPipeW(path.text, remaining)) {
            const DWORD waited = GetLastError();
            if (waited != ERROR_SEM_TIMEOUT) {
                status = detail::NativeError(waited);
                break;
            }
        }
    }

    if (!status) {
        detail::DeleteState(created);
        return status;
    }

    state_ = created;
    return {};
}

FileTransfer LocalConnection::Read(void* buffer, usize capacity) noexcept {
    FileTransfer result;
    if (buffer == nullptr || capacity == 0) {
        result.status.code = FileCode::InvalidArgument;
        return result;
    }

    const DWORD request =
        static_cast<DWORD>(capacity < detail::PipeBufferBytes ? capacity : detail::PipeBufferBytes);
    // 상대의 0 byte 쓰기는 0 byte 완료로 온다. 데이터가 올 때까지 다시 읽는다.
    while (result.bytes == 0) {
        if (state_ == nullptr || detail::IsSignaled(state_->stop)) {
            result.status.code = FileCode::NotOpen;
            return result;
        }

        OVERLAPPED operation{};
        operation.hEvent = state_->readDone;
        const BOOL started = ReadFile(state_->pipe, buffer, request, nullptr, &operation);
        const detail::Completion completed =
            detail::Complete(state_->pipe, operation, state_->stop, started, GetLastError());
        result.bytes = completed.bytes;
        if (completed.error != ERROR_SUCCESS) {
            result.status = completed.stopped ? FileStatus{FileCode::NotOpen, 0}
                                              : detail::TransferError(completed.error);
            return result;
        }
    }

    return result;
}

FileTransfer LocalConnection::Write(const void* data, usize bytes) noexcept {
    FileTransfer result;
    if (data == nullptr && bytes != 0) {
        result.status.code = FileCode::InvalidArgument;
        return result;
    }

    if (state_ == nullptr) {
        result.status.code = FileCode::NotOpen;
        return result;
    }

    while (result.bytes < bytes) {
        if (detail::IsSignaled(state_->stop)) {
            result.status.code = FileCode::NotOpen;
            return result;
        }

        const usize left = bytes - result.bytes;
        const DWORD request =
            static_cast<DWORD>(left < detail::PipeBufferBytes ? left : detail::PipeBufferBytes);
        OVERLAPPED operation{};
        operation.hEvent = state_->writeDone;
        const BOOL started = WriteFile(state_->pipe, static_cast<const uint8*>(data) + result.bytes,
                                       request, nullptr, &operation);
        const detail::Completion completed =
            detail::Complete(state_->pipe, operation, state_->stop, started, GetLastError());
        result.bytes += completed.bytes;
        if (completed.error != ERROR_SUCCESS) {
            result.status = completed.stopped ? FileStatus{FileCode::NotOpen, 0}
                                              : detail::TransferError(completed.error);
            return result;
        }

        if (completed.bytes == 0) {
            result.status.code = FileCode::NoProgress;
            return result;
        }
    }

    return result;
}

void LocalConnection::Shutdown() noexcept {
    if (state_ != nullptr) {
        SetEvent(state_->stop);
    }
}

void LocalConnection::Close() noexcept {
    detail::DeleteState(state_);
    state_ = nullptr;
}

FileStatus LocalListener::Open(const char* prefix, usize prefixBytes) noexcept {
    if (state_ != nullptr) {
        return {FileCode::AlreadyOpen, 0};
    }

    if (!detail::IsLocalChannelPrefix(prefix, prefixBytes)) {
        return {FileCode::InvalidArgument, 0};
    }

    void* memory = AlignedAllocate(sizeof(State), alignof(State));
    if (memory == nullptr) {
        return {FileCode::OutOfMemory, 0};
    }

    State* created =
        ::new (memory) State(detail::MakeLocalChannelName(prefix, prefixBytes, CurrentProcessId()));
    FileStatus status = created->security.Build();
    if (status) {
        created->stop = CreateEventW(nullptr, TRUE, FALSE, nullptr);
        created->accepted = CreateEventW(nullptr, TRUE, FALSE, nullptr);
        if (created->stop == nullptr || created->accepted == nullptr) {
            status = detail::NativeError(GetLastError());
        }
    }

    if (status) {
        status = created->CreateInstance(true);
    }

    if (!status) {
        detail::DeleteState(created);
        return status;
    }

    state_ = created;
    return {};
}

FileStatus LocalListener::Accept(LocalConnection& connection) noexcept {
    if (connection.state_ != nullptr) {
        return {FileCode::AlreadyOpen, 0};
    }

    if (state_ == nullptr || detail::IsSignaled(state_->stop)) {
        return {FileCode::NotOpen, 0};
    }

    // 앞선 Accept가 다음 instance를 만들지 못했으면 여기서 다시 만든다.
    if (state_->next == INVALID_HANDLE_VALUE) {
        if (const FileStatus instance = state_->CreateInstance(false); !instance) {
            return instance;
        }
    }

    // 붙은 상대를 잃지 않게 기다리기 전에 연결 상태를 준비한다.
    auto* created = detail::NewState<LocalConnection::State>();
    if (created == nullptr) {
        return {FileCode::OutOfMemory, 0};
    }

    if (const FileStatus events = created->CreateEvents(); !events) {
        detail::DeleteState(created);
        return events;
    }

    OVERLAPPED operation{};
    operation.hEvent = state_->accepted;
    const BOOL started = ConnectNamedPipe(state_->next, &operation);
    const detail::Completion completed =
        detail::Complete(state_->next, operation, state_->stop, started, GetLastError());
    // ERROR_PIPE_CONNECTED는 이미 붙은 상대, ERROR_NO_DATA는 붙었다가 벌써 닫은 상대다. 뒤쪽도 쓰고
    // 간 데이터를 읽을 수 있으므로 연결로 넘긴다.
    const bool connected = completed.error == ERROR_SUCCESS ||
                           completed.error == ERROR_PIPE_CONNECTED ||
                           completed.error == ERROR_NO_DATA;
    if (completed.stopped || !connected) {
        detail::DeleteState(created);
        return completed.stopped ? FileStatus{FileCode::NotOpen, 0}
                                 : detail::NativeError(completed.error);
    }

    created->pipe = state_->next;
    state_->next = INVALID_HANDLE_VALUE;
    connection.state_ = created;
    // 실패하면 next가 비어 다음 Accept가 다시 만들고 그 오류를 돌려준다. 받은 연결은 유효하다.
    static_cast<void>(state_->CreateInstance(false));
    return {};
}

void LocalListener::Shutdown() noexcept {
    if (state_ != nullptr) {
        SetEvent(state_->stop);
    }
}

void LocalListener::Close() noexcept {
    detail::DeleteState(state_);
    state_ = nullptr;
}

FileStatus EnumerateLocalChannels(const char* prefix, usize prefixBytes, uint32* processIds,
                                  usize capacity, usize& count) noexcept {
    count = 0;
    if (!detail::IsLocalChannelPrefix(prefix, prefixBytes) ||
        (processIds == nullptr && capacity != 0)) {
        return {FileCode::InvalidArgument, 0};
    }

    WIN32_FIND_DATAW entry{};
    HANDLE search = FindFirstFileW(L"\\\\.\\pipe\\*", &entry);
    if (search == INVALID_HANDLE_VALUE) {
        const DWORD error = GetLastError();
        return error == ERROR_FILE_NOT_FOUND || error == ERROR_NO_MORE_FILES
                   ? FileStatus{}
                   : detail::NativeError(error);
    }

    FileStatus status;
    for (;;) {
        // 채널 이름은 ASCII다. 길거나 ASCII가 아닌 이름은 우리 것이 아니다.
        char name[detail::LocalChannelNameCapacity]{};
        usize bytes = 0;
        while (bytes < sizeof(name) && entry.cFileName[bytes] != 0 &&
               entry.cFileName[bytes] < 0x80) {
            name[bytes] = static_cast<char>(entry.cFileName[bytes]);
            ++bytes;
        }

        const bool whole = bytes < sizeof(name) && entry.cFileName[bytes] == 0;
        const uint32 processId =
            whole ? detail::ParseLocalChannelName(prefix, prefixBytes, name, bytes) : 0;
        if (processId != 0) {
            if (count < capacity) {
                processIds[count] = processId;
            }

            ++count;
        }

        if (!FindNextFileW(search, &entry)) {
            const DWORD error = GetLastError();
            if (error != ERROR_NO_MORE_FILES) {
                status = detail::NativeError(error);
            }

            break;
        }
    }

    FindClose(search);
    if (status && count > capacity) {
        status.code = FileCode::Overflow;
    }

    return status;
}

} // namespace rocks::platform
