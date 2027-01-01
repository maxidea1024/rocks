#include <NetBotTool/NetBotRun.h>

#include <Base/Compiler.h>
#include <Core/FileRead.h>
#include <Core/Move.h>
#include <Platform/Memory.h>

namespace rocks::net {
namespace {

constexpr uint64 WatchNs = 1'000'000'000;
constexpr uint64 LeaveLimitNs = 2'000'000'000;
// 레벨 하나가 500 byte를 넘지 않는다. 스트리밍 월드의 셀 10만 개보다 넉넉하다.
constexpr uint64 MaxLevelsFileBytes = 256ull << 20;

} // namespace

StringView NetBotRunEndName(NetBotRunEnd end) noexcept {
    switch (end) {
    case NetBotRunEnd::Running:
        return "running";
    case NetBotRunEnd::Time:
        return "time";
    case NetBotRunEnd::Request:
        return "request";
    case NetBotRunEnd::Failure:
        return "failure";
    case NetBotRunEnd::NoBots:
        return "no_bots";
    }

    return "unknown";
}

StringView NetBotRunStageName(NetBotRunStage stage) noexcept {
    switch (stage) {
    case NetBotRunStage::Idle:
        return "idle";
    case NetBotRunStage::Asking:
        return "asking";
    case NetBotRunStage::Running:
        return "running";
    case NetBotRunStage::Leaving:
        return "leaving";
    case NetBotRunStage::Done:
        return "done";
    }

    return "unknown";
}

StringView NetBotLevelsFileName(NetBotLevelsFile state) noexcept {
    switch (state) {
    case NetBotLevelsFile::Unused:
        return "unused";
    case NetBotLevelsFile::Missing:
        return "missing";
    case NetBotLevelsFile::Unreadable:
        return "unreadable";
    case NetBotLevelsFile::OtherRun:
        return "other_run";
    case NetBotLevelsFile::Incomplete:
        return "incomplete";
    case NetBotLevelsFile::Followed:
        return "followed";
    }

    return "unknown";
}

NetBotRun::NetBotRun() noexcept = default;

NetBotRun::~NetBotRun() noexcept = default;

Result<void> NetBotRun::TryStart(NetBotRunDesc desc, uint64 nowNs) noexcept {
    if (stage_ != NetBotRunStage::Idle) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    const bool hasPassword = !desc.password.View().IsEmpty();
    const bool usesLevels = desc.crowd.levels != NetBotLevels::None;
    if (desc.addressCount == 0 || desc.addressCount > NetBotRunDesc::MaxAddresses ||
        ((hasPassword || !desc.crowd.tokens.IsEmpty()) && !desc.hasKey) ||
        (usesLevels && (desc.levelsPath.View().IsEmpty() || desc.files == nullptr))) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    desc_ = Move(desc);
    levelsFile_ = usesLevels ? NetBotLevelsFile::Missing : NetBotLevelsFile::Unused;
    if (auto ready =
            browser_.TryInitialize({.memoryNetwork = desc_.crowd.socket.memoryNetwork}, *this);
        !ready) {
        return ready;
    }

    ErrorCode error = ErrorCode::None;
    for (uint32 index = 0; index < desc_.addressCount; ++index) {
        // 이 기계에 없는 주소 체계가 섞여 있어도 된다.
        if (auto asked = browser_.TryQuery(desc_.addresses[index]); asked) {
            ++pendingQueries_;
        } else {
            error = asked.Error();
        }
    }

    if (pendingQueries_ == 0) {
        return Result<void>::Failure(error);
    }

    updatedNs_ = nowNs;
    stage_ = NetBotRunStage::Asking;
    return Result<void>::Success();
}

void NetBotRun::Update(uint64 nowNs) noexcept {
    if (stage_ == NetBotRunStage::Idle || stage_ == NetBotRunStage::Done) {
        return;
    }

    updatedNs_ = nowNs;
    if (auto updated = browser_.Update(); !updated && stage_ == NetBotRunStage::Asking) {
        Fail("The server could not be asked: {}", ErrorCodeName(updated.Error()));
    }

    if (stage_ == NetBotRunStage::Asking && (wantsToLeave_ || hasFailed_)) {
        end_ = hasFailed_ ? NetBotRunEnd::Failure : NetBotRunEnd::Request;
        stage_ = NetBotRunStage::Done;
        return;
    }

    if (stage_ == NetBotRunStage::Asking && isAimed_) {
        StartCrowd();
    }

    if (stage_ == NetBotRunStage::Running || stage_ == NetBotRunStage::Leaving) {
        Watch(nowNs);
    }
}

void NetBotRun::StartCrowd() noexcept {
    startNs_ = updatedNs_;
    desc_.crowd.tickRate = tickRate_;
    // 봇의 설정은 보고에도 쓰므로 토큰만 넘긴다.
    NetBotCrowdDesc crowd;
    crowd.count = desc_.crowd.count;
    crowd.threads = desc_.crowd.threads;
    crowd.tickRate = desc_.crowd.tickRate;
    crowd.joinRate = desc_.crowd.joinRate;
    crowd.seed = desc_.crowd.seed;
    crowd.levels = desc_.crowd.levels;
    crowd.conditions = desc_.crowd.conditions;
    crowd.socket = desc_.crowd.socket;
    crowd.connection = desc_.crowd.connection;
    crowd.tokens = Move(desc_.crowd.tokens);
    auto named = crowd.namePrefix.TryAssign(desc_.crowd.namePrefix.View());
    if (named) {
        // 빌드가 같아야 붙는 서버도 있으므로 서버의 것을 그대로 낸다.
        named = crowd.buildId.TryAssign(buildId_.View());
    }

    if (named) {
        named = crowd_.TryStart(Move(crowd), target_);
    }

    if (!named) {
        Fail("The bots could not be started: {}", ErrorCodeName(named.Error()));
        end_ = NetBotRunEnd::Failure;
        stage_ = NetBotRunStage::Done;
        return;
    }

    hasStarted_ = true;
    stage_ = NetBotRunStage::Running;
    ReadLevels();
    watchedNs_ = updatedNs_;
}

void NetBotRun::Watch(uint64 nowNs) noexcept {
    status_ = crowd_.Status();
    if (stage_ == NetBotRunStage::Leaving) {
        if (status_.IsOver() || nowNs - leaveNs_ >= LeaveLimitNs) {
            Finish(end_);
        }

        return;
    }

    beforeLeaving_ = status_;
    const uint64 limitNs = uint64{desc_.durationMs} * 1'000'000;
    if (status_.IsOver()) {
        Finish(NetBotRunEnd::NoBots);
        return;
    }

    const bool isTimeUp = limitNs != 0 && RunningNs() >= limitNs;
    const bool isOnTime = isTimeUp && !wantsToLeave_ && !hasFailed_;
    if (isOnTime && status_.neverPlayed != 0) {
        Fail("{} of {} bots had not started when the time was up", status_.neverPlayed,
             status_.Count());
    }

    if (wantsToLeave_ || hasFailed_ || isTimeUp) {
        end_ = isOnTime     ? NetBotRunEnd::Time
               : hasFailed_ ? NetBotRunEnd::Failure
                            : NetBotRunEnd::Request;
        crowd_.Leave();
        stage_ = NetBotRunStage::Leaving;
        leaveNs_ = nowNs;
        return;
    }

    if (nowNs - watchedNs_ < WatchNs) {
        return;
    }

    watchedNs_ = nowNs;
    ReadLevels();
    AskAgain();
}

void NetBotRun::AskAgain() noexcept {
    // 봇이 1초 안에 돌아오면 돌아오는 것을 보지 못한다. 그래서 횟수도 본다.
    if (status_.returning != 0 || status_.travels != seenTravels_) {
        seenTravels_ = status_.travels;
        needsAnswer_ = true;
    }

    // 상태를 답한 뒤 봇이 붙기 전에 서버가 다시 뜨면 명단은 새 실행의 것이다.
    const bool isOtherRun =
        levelsFile_ == NetBotLevelsFile::OtherRun && status_.waitingForLevels != 0;
    if (!(needsAnswer_ || isOtherRun) || browser_.PendingCount() != 0) {
        return;
    }

    // 묻는 것이 실패하면 1초 뒤에 또 한다.
    auto asked = browser_.TryQuery(target_.address);
    hasTravelQuery_ = asked.IsOk();
    travelQuery_ = asked ? asked.Value() : 0;
    isAskedWhileReturning_ = status_.returning != 0;
}

void NetBotRun::Finish(NetBotRunEnd end) noexcept {
    end_ = end;
    crowd_.Stop();
    status_ = crowd_.Status();
    stage_ = NetBotRunStage::Done;
}

void NetBotRun::OnServerFound(uint32 query, const NetFoundServer& server) noexcept {
    // 먼저 답한 주소만 쓴다. 나머지의 답은 봇이 도는 동안에도 오고, 다른 서버일 수 있다.
    const bool isExpected =
        stage_ == NetBotRunStage::Asking
            ? !isAimed_
            : stage_ == NetBotRunStage::Running && hasTravelQuery_ && query == travelQuery_;
    if (!isExpected) {
        return;
    }

    isAimed_ = TryAim(server);
    if (isAimed_ && stage_ == NetBotRunStage::Running) {
        needsAnswer_ = needsAnswer_ && isAskedWhileReturning_;
        crowd_.Retarget(target_);
    }
}

void NetBotRun::OnQueryFinished(uint32, uint32 serverCount) noexcept {
    // 돌고 있을 때 답이 없는 것은 월드를 바꾸는 서버다. 봇의 60초 시한이 끝을 정한다.
    if (stage_ == NetBotRunStage::Asking && --pendingQueries_ == 0 && serverCount == 0 &&
        !isAimed_) {
        Fail("No answer from {}. There is no server, or it does not answer status queries",
             desc_.addresses[0]);
    }
}

bool NetBotRun::TryAim(const NetFoundServer& server) noexcept {
    const NetServerStatus& status = server.status;
    if (status.protocolVersion != NetProtocolVersion) {
        Fail("The server speaks protocol {} and this program speaks {}", status.protocolVersion,
             NetProtocolVersion);
        return false;
    }

    if (desc_.instance != 0 && status.instance != desc_.instance) {
        Fail("Another server than the expected one answers at {}", server.address);
        return false;
    }

    if (status.contentHash == NetSessionHash{}) {
        Fail("The server has no content hash and refuses everyone. Cook its content first");
        return false;
    }

    if (desc_.hasKey &&
        !platform::MemoryEquals(status.publicKey.bytes, desc_.key, crypto::ChannelKeyBytes)) {
        Fail("The server has another public key than the one given");
        return false;
    }

    if (status.tickRate == 0 || status.tickRate > NetBotMaxPerSecond) {
        Fail("The server answered a tick rate of {}", status.tickRate);
        return false;
    }

    if (status.requiresPassword && desc_.password.View().IsEmpty()) {
        Fail("The server needs a password");
        return false;
    }

    if (!desc_.password.View().IsEmpty() && secretKey_ != status.publicKey.id) {
        auto derived = NetSharedSecret::TryDerive(desc_.password.View(), status.publicKey.id);
        auto shared =
            derived ? SharedPtr<NetSharedSecret>::TryMake(NetAllocator(), Move(derived.Value()))
                    : Result<SharedPtr<NetSharedSecret>>::Failure(derived.Error());
        if (!shared) {
            Fail("The password could not be prepared: {}", ErrorCodeName(shared.Error()));
            return false;
        }

        target_.secret = Move(shared.Value());
        secretKey_ = status.publicKey.id;
    }

    if (!serverName_.TryAssign(status.name) || !worldName_.TryAssign(status.worldName) ||
        !buildId_.TryAssign(status.buildId)) {
        Fail("The server's answer could not be kept: {}", ErrorCodeName(ErrorCode::OutOfMemory));
        return false;
    }

    target_.address = server.address;
    target_.publicKey = status.publicKey;
    target_.schemaHash = status.schemaHash;
    target_.contentHash = status.contentHash;
    instance_ = status.instance;
    // 봇의 빈도는 처음 답한 것 그대로다.
    tickRate_ = tickRate_ == 0 ? status.tickRate : tickRate_;
    return true;
}

void NetBotRun::ReadLevels() noexcept {
    if (levelsFile_ != NetBotLevelsFile::Unused) {
        levelsFile_ = TryReadLevels();
    }
}

NetBotLevelsFile NetBotRun::TryReadLevels() noexcept {
    // 큰 월드의 명단을 1초마다 다시 풀지 않는다. 따르고 있는 파일이 그대로인지만 본다.
    platform::FileInfo info;
    const StringView path = desc_.levelsPath.View();
    if (!desc_.files->Stat(path.Data(), path.ByteCount(), info)) {
        info = {};
    }

    if (levelsFile_ == NetBotLevelsFile::Followed && levelsRun_ == instance_ &&
        info.modifiedTicks != 0 && info.modifiedTicks == levelsModified_ &&
        info.size == levelsBytes_) {
        return NetBotLevelsFile::Followed;
    }

    Array<uint8> bytes(NetAllocator());
    bool existed = false;
    if (auto read = ReadWholeFile(*desc_.files, path, MaxLevelsFileBytes, bytes, existed); !read) {
        return NetBotLevelsFile::Unreadable;
    }

    if (!existed) {
        return NetBotLevelsFile::Missing;
    }

    auto roster = SharedPtr<NetLevelRoster>::TryMake(NetAllocator());
    const StringView text(reinterpret_cast<const char*>(bytes.Data()), bytes.Size());
    if (!roster || !ReadNetLevelRoster(text, *roster.Value())) {
        return NetBotLevelsFile::Unreadable;
    }

    const NetLevelRoster& read = *roster.Value();
    if (read.run != instance_) {
        return NetBotLevelsFile::OtherRun;
    }

    if (!read.isComplete) {
        return NetBotLevelsFile::Incomplete;
    }

    // 바뀌지 않은 명단을 1초마다 모든 봇에 다시 대지 않는다.
    if (levelsFile_ != NetBotLevelsFile::Followed || read.run != levelsRun_ ||
        read.sequence != levelsSequence_ || read.worldNumber != levelsWorld_) {
        levelsRun_ = read.run;
        followedLevels_ = {.listed = static_cast<uint32>(read.levels.Size()),
                           .waiting = read.waitingLevels};
        levelsSequence_ = read.sequence;
        levelsWorld_ = read.worldNumber;
        crowd_.FollowLevels(Move(roster.Value()));
    }

    levelsBytes_ = info.size;
    levelsModified_ = info.modifiedTicks;
    return NetBotLevelsFile::Followed;
}

template <class... Args>
void NetBotRun::Fail(StringView format, const Args&... args) noexcept {
    // 처음 까닭만 남긴다. 메모리가 없어 글이 비어도 실패는 남는다.
    if (!hasFailed_) {
        hasFailed_ = true;
        (void)failure_.TryAppendFormat(format, args...);
    }
}

} // namespace rocks::net
