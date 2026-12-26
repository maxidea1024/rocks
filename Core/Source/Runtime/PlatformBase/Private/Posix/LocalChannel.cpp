#include "../Common/LocalChannelInternal.h"
#include "../Common/WaitDeadline.h"
#include "PosixFileError.h"

#include <Base/Compiler.h>
#include <Base/PlacementNew.h>
#include <Platform/Atomics.h>
#include <Platform/Memory.h>
#include <Platform/Process.h>
#include <Platform/Sync.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <stdio.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <sys/un.h>
#include <unistd.h>

// POSIX 로컬 채널이다. /tmp/rocks-<uid>(0700) 안의 Unix domain socket을 쓴다. TMPDIR을 쓰지 않는
// 까닭: 프로세스마다 다를 수 있고 socket 경로 한도(macOS 104 byte)에 걸린다. 폴더의 주인과 권한을
// 확인하므로 다른 사용자가 만들어 둔 폴더는 쓰지 않는다.
namespace rocks::platform {

#if ROCKS_PLATFORM_ANDROID || ROCKS_PLATFORM_IOS

struct LocalConnection::State {};
struct LocalListener::State {};

FileStatus LocalConnection::Connect(const char*, usize, uint32, uint32) noexcept {
    return {FileCode::Unsupported, 0};
}

FileTransfer LocalConnection::Read(void*, usize) noexcept {
    return {{FileCode::NotOpen, 0}, 0};
}

FileTransfer LocalConnection::Write(const void*, usize) noexcept {
    return {{FileCode::NotOpen, 0}, 0};
}

void LocalConnection::Shutdown() noexcept {
}

void LocalConnection::Close() noexcept {
}

FileStatus LocalListener::Open(const char*, usize) noexcept {
    return {FileCode::Unsupported, 0};
}

FileStatus LocalListener::Accept(LocalConnection&) noexcept {
    return {FileCode::NotOpen, 0};
}

void LocalListener::Shutdown() noexcept {
}

void LocalListener::Close() noexcept {
}

FileStatus EnumerateLocalChannels(const char*, usize, uint32*, usize, usize& count) noexcept {
    count = 0;
    return {FileCode::Unsupported, 0};
}

#else

namespace detail {
namespace {

// "/tmp/rocks-<uid>"와 NUL이 들어가는 크기다.
constexpr usize FolderCapacity = 32;

struct SocketPath {
    char folder[FolderCapacity]{};
    sockaddr_un address{};

    explicit SocketPath(const char* name) noexcept {
        snprintf(folder, sizeof(folder), "/tmp/rocks-%u", static_cast<unsigned>(geteuid()));
        address.sun_family = AF_UNIX;
        snprintf(address.sun_path, sizeof(address.sun_path), "%s/%s", folder, name);
    }

    const sockaddr* Address() const noexcept {
        return reinterpret_cast<const sockaddr*>(&address);
    }
};

static_assert(FolderCapacity + LocalChannelNameCapacity <= sizeof(sockaddr_un::sun_path));

// 폴더가 이 사용자의 것이고 다른 사용자가 들어올 수 없는지 확인한다.
FileStatus CheckFolder(const char* folder) noexcept {
    struct stat info{};
    if (lstat(folder, &info) != 0) {
        return PosixFileError(errno);
    }

    if (!S_ISDIR(info.st_mode)) {
        return {FileCode::WrongType, 0};
    }

    return info.st_uid == geteuid() && (info.st_mode & 077) == 0
               ? FileStatus{}
               : FileStatus{FileCode::AccessDenied, 0};
}

void CloseDescriptor(int& descriptor) noexcept {
    if (descriptor >= 0) {
        close(descriptor);
        descriptor = -1;
    }
}

// 자식 프로세스가 물려받지 않고, 닫힌 상대에게 써도 SIGPIPE가 오지 않는 socket으로 만든다.
// accepted는 Accept로 받은 socket이다.
bool ConfigureSocket(int descriptor, bool accepted) noexcept {
    if (fcntl(descriptor, F_SETFD, FD_CLOEXEC) != 0) {
        return false;
    }

#if ROCKS_PLATFORM_MAC
    // macOS는 상대가 이미 닫은 socket의 setsockopt를 EINVAL로 거부한다. 받은 socket은 듣는 socket의
    // SO_NOSIGPIPE를 물려받으므로 그대로 쓴다(상대가 쓰고 간 데이터를 읽어야 한다).
    const int enabled = 1;
    return setsockopt(descriptor, SOL_SOCKET, SO_NOSIGPIPE, &enabled, sizeof(enabled)) == 0 ||
           (accepted && errno == EINVAL);
#else
    static_cast<void>(accepted);
    return true;
#endif
}

#if ROCKS_PLATFORM_MAC
constexpr int SendFlags = 0;
#else
constexpr int SendFlags = MSG_NOSIGNAL;
#endif

// 실패하면 음수이고 errno가 원인이다.
int CreateSocket() noexcept {
    const int descriptor = socket(AF_UNIX, SOCK_STREAM, 0);
    if (descriptor >= 0 && !ConfigureSocket(descriptor, false)) {
        const int error = errno;
        close(descriptor);
        errno = error;
        return -1;
    }

    return descriptor;
}

int ConnectSocket(int descriptor, const SocketPath& path) noexcept {
    for (;;) {
        if (connect(descriptor, path.Address(), sizeof(path.address)) == 0) {
            return 0;
        }

        if (errno != EINTR) {
            return errno;
        }
    }
}

// 이 프로세스가 열어 둔 채널이다. 이름에 자기 ID가 있으므로 같은 이름의 산 주인은 이
// 프로세스뿐이다.
struct OpenChannel {
    OpenChannel* next = nullptr;
    const SocketPath* path = nullptr;
};

Mutex openChannelsMutex;
OpenChannel* openChannels = nullptr; // openChannelsMutex가 지킨다

// 이름을 이 프로세스의 것으로 적고 socket을 묶어 듣기 시작한다. 목록에 없는데 이름이 있으면 같은
// ID를 쓰던 끝난 프로세스가 남긴 것이므로 지운다.
FileStatus PublishChannel(int descriptor, const SocketPath& path, OpenChannel& entry) noexcept {
    LockGuard lock(openChannelsMutex);
    for (const OpenChannel* open = openChannels; open != nullptr; open = open->next) {
        if (strcmp(open->path->address.sun_path, path.address.sun_path) == 0) {
            return {FileCode::AlreadyExists, 0};
        }
    }

    if (unlink(path.address.sun_path) != 0 && errno != ENOENT) {
        return PosixFileError(errno);
    }

    if (bind(descriptor, path.Address(), sizeof(path.address)) != 0) {
        return PosixFileError(errno);
    }

    if (listen(descriptor, SOMAXCONN) != 0) {
        const int error = errno;
        unlink(path.address.sun_path);
        return PosixFileError(error);
    }

    entry.path = &path;
    entry.next = openChannels;
    openChannels = &entry;
    return {};
}

void WithdrawChannel(OpenChannel& entry) noexcept {
    LockGuard lock(openChannelsMutex);
    for (OpenChannel** at = &openChannels; *at != nullptr; at = &(*at)->next) {
        if (*at == &entry) {
            unlink(entry.path->address.sun_path);
            *at = entry.next;
            return;
        }
    }
}

// path에 붙은 socket을 descriptor에 둔다. 대기열에 자리가 없으면 자리가 날 때까지 기다린다.
FileStatus ConnectChannel(const SocketPath& path, uint32 processId, uint32 timeoutMilliseconds,
                          int& descriptor) noexcept {
#if ROCKS_PLATFORM_MAC
    // macOS의 connect는 기다리지 않는다. 대기열이 찬 것도 주인이 끝난 것도 ECONNREFUSED이므로
    // 주인이 살아 있는 동안 다시 붙는다.
    constexpr int RetryMilliseconds = 10;
    const WaitDeadline deadline(timeoutMilliseconds);
    for (;;) {
        descriptor = CreateSocket();
        if (descriptor < 0) {
            return PosixFileError(errno);
        }

        const int error = ConnectSocket(descriptor, path);
        if (error == 0) {
            return {};
        }

        CloseDescriptor(descriptor);
        if (error != ECONNREFUSED) {
            return PosixFileError(error);
        }

        if (!IsProcessRunning(processId)) {
            return {FileCode::NotFound, static_cast<uint32>(error)};
        }

        if (deadline.RemainingMilliseconds() == 0) {
            return {FileCode::NoProgress, static_cast<uint32>(error)};
        }

        poll(nullptr, 0, RetryMilliseconds);
    }
#else
    static_cast<void>(processId);
    descriptor = CreateSocket();
    if (descriptor < 0) {
        return PosixFileError(errno);
    }

    // connect가 자리를 기다리는 한도다. 0은 "무한"이라는 뜻이므로 가장 짧은 시간으로 바꾼다.
    if (timeoutMilliseconds != InfiniteTimeout) {
        timeval limit{};
        limit.tv_sec = static_cast<time_t>(timeoutMilliseconds / 1000u);
        limit.tv_usec = static_cast<suseconds_t>((timeoutMilliseconds % 1000u) * 1000u);
        if (timeoutMilliseconds == 0) {
            limit.tv_usec = 1;
        }

        setsockopt(descriptor, SOL_SOCKET, SO_SNDTIMEO, &limit, sizeof(limit));
    }

    if (const int error = ConnectSocket(descriptor, path); error != 0) {
        // ECONNREFUSED는 연 프로세스가 끝나고 이름만 남은 것이다.
        return error == ECONNREFUSED ? FileStatus{FileCode::NotFound, static_cast<uint32>(error)}
               : error == EAGAIN     ? FileStatus{FileCode::NoProgress, static_cast<uint32>(error)}
                                     : PosixFileError(error);
    }

    // 쓰기에는 시간 한도가 없다.
    const timeval unlimited{};
    return setsockopt(descriptor, SOL_SOCKET, SO_SNDTIMEO, &unlimited, sizeof(unlimited)) == 0
               ? FileStatus{}
               : PosixFileError(errno);
#endif
}

} // namespace
} // namespace detail

struct LocalConnection::State {
    int descriptor = -1;
    // 이쪽에서 Shutdown했는지다. 상대가 닫은 것과 구별한다.
    Atomic<uint32> stopped{0};

    ~State() noexcept {
        detail::CloseDescriptor(descriptor);
    }

    static State* Create() noexcept {
        void* memory = AlignedAllocate(sizeof(State), alignof(State));
        return memory != nullptr ? ::new (memory) State() : nullptr;
    }

    static void Destroy(State* state) noexcept {
        if (state != nullptr) {
            state->~State();
            AlignedFree(state);
        }
    }
};

struct LocalListener::State {
    explicit State(const detail::LocalChannelName& name) noexcept : path(name.text) {
    }

    ~State() noexcept {
        detail::WithdrawChannel(published);
        detail::CloseDescriptor(descriptor);
        detail::CloseDescriptor(wake[0]);
        detail::CloseDescriptor(wake[1]);
    }

    detail::SocketPath path;
    int descriptor = -1;
    // Shutdown이 쓰고 비우지 않는 pipe다. 한 번 쓰면 이후의 poll이 모두 바로 깬다.
    int wake[2] = {-1, -1};
    detail::OpenChannel published;
};

FileStatus LocalConnection::Connect(const char* prefix, usize prefixBytes, uint32 processId,
                                    uint32 timeoutMilliseconds) noexcept {
    if (state_ != nullptr) {
        return {FileCode::AlreadyOpen, 0};
    }

    if (!detail::IsLocalChannelPrefix(prefix, prefixBytes) || processId == 0) {
        return {FileCode::InvalidArgument, 0};
    }

    const detail::LocalChannelName name =
        detail::MakeLocalChannelName(prefix, prefixBytes, processId);
    const detail::SocketPath path(name.text);
    if (const FileStatus folder = detail::CheckFolder(path.folder); !folder) {
        return folder;
    }

    State* created = State::Create();
    if (created == nullptr) {
        return {FileCode::OutOfMemory, 0};
    }

    if (const FileStatus status =
            detail::ConnectChannel(path, processId, timeoutMilliseconds, created->descriptor);
        !status) {
        State::Destroy(created);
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

    for (;;) {
        if (state_ == nullptr || state_->stopped.Load<MemoryOrder::Acquire>() != 0) {
            result.status.code = FileCode::NotOpen;
            return result;
        }

        const ssize_t received = recv(state_->descriptor, buffer, capacity, 0);
        if (received > 0) {
            result.bytes = static_cast<usize>(received);
            return result;
        }

        if (received < 0 && errno == EINTR) {
            continue;
        }

        const int error = received < 0 ? errno : 0;
        result.status = state_->stopped.Load<MemoryOrder::Acquire>() != 0
                            ? FileStatus{FileCode::NotOpen, 0}
                        : error == 0 || error == ECONNRESET
                            ? FileStatus{FileCode::EndOfFile, static_cast<uint32>(error)}
                            : detail::PosixFileError(error);
        return result;
    }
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
        if (state_->stopped.Load<MemoryOrder::Acquire>() != 0) {
            result.status.code = FileCode::NotOpen;
            return result;
        }

        const ssize_t sent =
            send(state_->descriptor, static_cast<const uint8*>(data) + result.bytes,
                 bytes - result.bytes, detail::SendFlags);
        if (sent < 0) {
            const int error = errno;
            if (error == EINTR) {
                continue;
            }

            result.status = state_->stopped.Load<MemoryOrder::Acquire>() != 0
                                ? FileStatus{FileCode::NotOpen, 0}
                            : error == EPIPE || error == ECONNRESET
                                ? FileStatus{FileCode::EndOfFile, static_cast<uint32>(error)}
                                : detail::PosixFileError(error);
            return result;
        }

        if (sent == 0) {
            result.status.code = FileCode::NoProgress;
            return result;
        }

        result.bytes += static_cast<usize>(sent);
    }

    return result;
}

void LocalConnection::Shutdown() noexcept {
    if (state_ != nullptr) {
        state_->stopped.Store<MemoryOrder::Release>(1);
        // 막힌 recv·send를 깨운다. 상대가 한쪽을 먼저 닫았으면 그 방향은 실패하므로 따로
        // 닫는다(함께 닫으면 macOS는 나머지 방향을 건드리지 않고 ENOTCONN으로 끝난다).
        shutdown(state_->descriptor, SHUT_RD);
        shutdown(state_->descriptor, SHUT_WR);
    }
}

void LocalConnection::Close() noexcept {
    State::Destroy(state_);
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

    state_ =
        ::new (memory) State(detail::MakeLocalChannelName(prefix, prefixBytes, CurrentProcessId()));
    const auto fail = [this](const FileStatus& status) noexcept {
        Close();
        return status;
    };

    if (mkdir(state_->path.folder, 0700) != 0 && errno != EEXIST) {
        return fail(detail::PosixFileError(errno));
    }

    if (const FileStatus folder = detail::CheckFolder(state_->path.folder); !folder) {
        return fail(folder);
    }

    if (pipe(state_->wake) != 0 || fcntl(state_->wake[0], F_SETFD, FD_CLOEXEC) != 0 ||
        fcntl(state_->wake[1], F_SETFD, FD_CLOEXEC) != 0 ||
        // Shutdown을 여러 번 불러도 pipe가 차서 막히지 않게 한다.
        fcntl(state_->wake[1], F_SETFL, O_NONBLOCK) != 0) {
        return fail(detail::PosixFileError(errno));
    }

    state_->descriptor = detail::CreateSocket();
    // poll 뒤 상대가 연결을 거두어도 accept가 막히지 않게 한다.
    if (state_->descriptor < 0 || fcntl(state_->descriptor, F_SETFL, O_NONBLOCK) != 0) {
        return fail(detail::PosixFileError(errno));
    }

    if (const FileStatus published =
            detail::PublishChannel(state_->descriptor, state_->path, state_->published);
        !published) {
        return fail(published);
    }

    return {};
}

FileStatus LocalListener::Accept(LocalConnection& connection) noexcept {
    if (connection.state_ != nullptr) {
        return {FileCode::AlreadyOpen, 0};
    }

    if (state_ == nullptr) {
        return {FileCode::NotOpen, 0};
    }

    LocalConnection::State* created = LocalConnection::State::Create();
    if (created == nullptr) {
        return {FileCode::OutOfMemory, 0};
    }

    const auto fail = [created](const FileStatus& status) noexcept {
        LocalConnection::State::Destroy(created);
        return status;
    };

    for (;;) {
        pollfd waits[2]{};
        waits[0].fd = state_->wake[0];
        waits[0].events = POLLIN;
        waits[1].fd = state_->descriptor;
        waits[1].events = POLLIN;
        if (poll(waits, 2, -1) < 0) {
            if (errno == EINTR) {
                continue;
            }

            return fail(detail::PosixFileError(errno));
        }

        if (waits[0].revents != 0) {
            return fail({FileCode::NotOpen, 0});
        }

        created->descriptor = accept(state_->descriptor, nullptr, nullptr);
        if (created->descriptor < 0) {
            if (errno == EINTR || errno == EAGAIN || errno == EWOULDBLOCK ||
                errno == ECONNABORTED) {
                continue;
            }

            return fail(detail::PosixFileError(errno));
        }

        // macOS는 받은 socket이 듣는 socket의 O_NONBLOCK을 물려받는다.
        if (!detail::ConfigureSocket(created->descriptor, true) ||
            fcntl(created->descriptor, F_SETFL, 0) != 0) {
            return fail(detail::PosixFileError(errno));
        }

        connection.state_ = created;
        return {};
    }
}

void LocalListener::Shutdown() noexcept {
    if (state_ != nullptr) {
        const uint8 signal = 1;
        // pipe가 찼으면(EAGAIN) 이미 깨우는 신호가 있다.
        while (write(state_->wake[1], &signal, 1) < 0 && errno == EINTR) {
        }
    }
}

void LocalListener::Close() noexcept {
    if (state_ != nullptr) {
        state_->~State();
        AlignedFree(state_);
        state_ = nullptr;
    }
}

FileStatus EnumerateLocalChannels(const char* prefix, usize prefixBytes, uint32* processIds,
                                  usize capacity, usize& count) noexcept {
    count = 0;
    if (!detail::IsLocalChannelPrefix(prefix, prefixBytes) ||
        (processIds == nullptr && capacity != 0)) {
        return {FileCode::InvalidArgument, 0};
    }

    const detail::SocketPath root("");
    if (const FileStatus folder = detail::CheckFolder(root.folder); !folder) {
        // 아직 아무도 채널을 열지 않았다.
        return folder.code == FileCode::NotFound ? FileStatus{} : folder;
    }

    DIR* directory = opendir(root.folder);
    if (directory == nullptr) {
        return detail::PosixFileError(errno);
    }

    FileStatus status;
    for (;;) {
        errno = 0;
        const dirent* entry = readdir(directory);
        if (entry == nullptr) {
            if (errno != 0) {
                status = detail::PosixFileError(errno);
            }

            break;
        }

        const uint32 processId = detail::ParseLocalChannelName(prefix, prefixBytes, entry->d_name,
                                                               strlen(entry->d_name));
        if (processId == 0) {
            continue;
        }

        if (!IsProcessRunning(processId)) {
            unlinkat(dirfd(directory), entry->d_name, 0);
            continue;
        }

        if (count < capacity) {
            processIds[count] = processId;
        }

        ++count;
    }

    closedir(directory);
    if (status && count > capacity) {
        status.code = FileCode::Overflow;
    }

    return status;
}

#endif

} // namespace rocks::platform
