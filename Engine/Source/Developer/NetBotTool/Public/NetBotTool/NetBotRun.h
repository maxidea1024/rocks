#pragma once

#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Core/Text/StringBuilder.h>
#include <NetBots/NetBotCrowd.h>
#include <NetSession/NetServerBrowser.h>
#include <Platform/File.h>

namespace rocks::net {

struct NetBotRunDesc {
    static constexpr uint32 MaxAddresses = 4;

    // 이름 하나가 가리키는 주소들이다(TryResolveNetTarget). 모두 묻고 먼저 답한 것에 붙는다.
    NetAddress addresses[MaxAddresses];
    uint32 addressCount = 0;
    // tickRate는 서버가 답한 것으로 바뀐다. 망(socket.memoryNetwork)은 상태를 묻는 데도 쓴다.
    // levels가 None이 아니면 levelsPath가 있어야 한다.
    NetBotCrowdDesc crowd;
    // 서버가 이 공개키를 답해야 붙는다. 상태의 답은 인증되지 않으므로, 비밀번호나 토큰을 주려면
    // 있어야 한다.
    bool hasKey = false;
    uint8 key[crypto::ChannelKeyBytes] = {};
    String password{NetAllocator()};
    // 서버의 net.levels.file이다.
    String levelsPath{NetAllocator()};
    // 0이 아니면 서버가 답한 NetServerStatus::instance가 이것이어야 붙는다. 그 포트에 있던 다른
    // 서버에 붙지 않게 한다.
    uint64 instance = 0;
    // 접속을 시작한 때부터다. 0이면 끝내라고 할 때까지 돈다. 이때까지 한 번도 시작하지 못한 봇이
    // 있으면 실패다.
    uint32 durationMs = 0;
    // levelsPath를 읽는다. run보다 오래 산다.
    platform::FileSystem* files = nullptr;
};

enum class NetBotRunStage : uint8 {
    Idle,
    Asking, // 서버의 상태를 묻는다
    Running,
    Leaving,
    Done
};

// 명단 파일을 마지막으로 본 결과다. Followed가 아니면 레벨을 기다리는 봇이 시작하지 못한다.
enum class NetBotLevelsFile : uint8 {
    Unused,
    Missing,
    Unreadable, // 읽지 못했거나 형식이 다르다
    OtherRun,   // 다른 실행의 서버가 쓴 것이다
    Incomplete, // 서버가 아직 레벨을 올리고 있다
    Followed
};

// 실행이 끝난 까닭이다.
enum class NetBotRunEnd : uint8 {
    Running, // 아직 끝나지 않았다
    Time,    // durationMs가 지났다
    Request, // Leave를 불렀다
    Failure, // Failure에 까닭이 있다
    NoBots   // 모든 봇이 실패했다
};

// 따르고 있는 명단의 수다. 봇들을 더한 것이 아니다.
struct NetBotFollowedLevels {
    uint32 listed = 0;
    // 서버가 번호를 기다리느라 아직 내보내지 못한 것이다.
    uint32 waiting = 0;
};

ROCKS_NETBOTTOOL_API StringView NetBotRunEndName(NetBotRunEnd end) noexcept;
ROCKS_NETBOTTOOL_API StringView NetBotRunStageName(NetBotRunStage stage) noexcept;
ROCKS_NETBOTTOOL_API StringView NetBotLevelsFileName(NetBotLevelsFile state) noexcept;

// 서버 하나에 봇들을 붙였다 떼는 한 번의 실행이다(Docs/Design/GameNetworking 7.58절). 상태를 물어
// 붙을 수 있는지 보고, 명단 파일과 Travel을 따라가고, 시간이 되면 내보낸다.
//
// 사용 예:
//   NetBotRun run;
//   if (auto started = run.TryStart(Move(desc), platform::MonotonicNanoseconds()); !started) {
//       return started;
//   }
//   while (run.Stage() != NetBotRunStage::Done) {
//       if (wantsToQuit) { run.Leave(); }
//       run.Update(platform::MonotonicNanoseconds());
//       platform::SleepFor(10);
//   }
//   return run.HasFailed() ? 1 : 0;
//
// 한 스레드에서 쓴다.
class ROCKS_NETBOTTOOL_API NetBotRun final : private NetServerBrowserHandler {
public:
    NetBotRun() noexcept;
    ~NetBotRun() noexcept;

    NetBotRun(const NetBotRun&) = delete;
    NetBotRun& operator=(const NetBotRun&) = delete;

    // 상태를 묻기 시작한다. 한 번 부른다(두 번째는 AlreadyExists). 오류: 주소가 없거나, 비밀번호나
    // 토큰을 공개키 없이 주거나, 레벨을 고르고 파일을 주지 않으면 InvalidArgument, 그 밖은
    // NetServerBrowser의 것. 그 뒤의 실패는 Done과 Failure로 온다.
    Result<void> TryStart(NetBotRunDesc desc, uint64 nowNs) noexcept;

    // 자주(10 ms쯤마다) 부른다. nowNs는 단조 시각이다.
    void Update(uint64 nowNs) noexcept;

    // 봇을 모두 내보낸다. 2초 안에 다 나가지 못해도 끝난다. 묻고 있었으면 바로 끝난다.
    void Leave() noexcept {
        wantsToLeave_ = true;
    }

    NetBotRunStage Stage() const noexcept {
        return stage_;
    }

    // 실행을 그만둔 까닭이 있거나, 붙지 못했거나 끊긴 봇이 있다.
    bool HasFailed() const noexcept {
        return hasFailed_ || status_.failed != 0;
    }

    // 실행을 그만둔 까닭이다. 봇들이 저마다 실패한 것은 Status에 있다.
    StringView Failure() const noexcept {
        return failure_.View();
    }

    // 마지막 Update 때의 것이다.
    const NetBotCrowdStatus& Status() const noexcept {
        return status_;
    }

    // 내보내기 바로 앞의 것이다. 몇이 붙어 있었고 레벨을 얼마나 올렸는지는 나가면 알 수 없다.
    const NetBotCrowdStatus& StatusBeforeLeaving() const noexcept {
        return stage_ > NetBotRunStage::Running ? beforeLeaving_ : status_;
    }

    NetBotRunEnd End() const noexcept {
        return end_;
    }

    // LevelsFile이 한 번도 Followed가 아니었으면 모두 0이다.
    const NetBotFollowedLevels& FollowedLevels() const noexcept {
        return followedLevels_;
    }

    const NetBotRunDesc& Desc() const noexcept {
        return desc_;
    }

    uint32 ThreadCount() const noexcept {
        return crowd_.ThreadCount();
    }

    NetBotLevelsFile LevelsFile() const noexcept {
        return levelsFile_;
    }

    // 봇들이 접속을 시작한 때부터 끝날 때까지다. 시작하지 않았으면 0이다.
    uint64 RunningNs() const noexcept {
        return hasStarted_ ? updatedNs_ - startNs_ : 0;
    }

    // 서버가 답한 이름, 월드, 빌드다. 인증되지 않았다.
    StringView ServerName() const noexcept {
        return serverName_.View();
    }

    StringView WorldName() const noexcept {
        return worldName_.View();
    }

    StringView BuildId() const noexcept {
        return buildId_.View();
    }

    uint64 Instance() const noexcept {
        return instance_;
    }

private:
    void OnServerFound(uint32 query, const NetFoundServer& server) noexcept override;
    void OnQueryFinished(uint32 query, uint32 serverCount) noexcept override;

    // 이 서버에 붙을 수 있으면 target_을 채운다. 없으면 까닭을 적고 거짓이다.
    bool TryAim(const NetFoundServer& server) noexcept;
    void StartCrowd() noexcept;
    void Watch(uint64 nowNs) noexcept;
    void AskAgain() noexcept;
    void ReadLevels() noexcept;
    NetBotLevelsFile TryReadLevels() noexcept;
    template <class... Args>
    void Fail(StringView format, const Args&... args) noexcept;
    void Finish(NetBotRunEnd end) noexcept;

    NetBotRunDesc desc_;
    NetServerBrowser browser_;
    NetBotCrowd crowd_;
    NetBotCrowdStatus status_;
    NetBotCrowdStatus beforeLeaving_;
    NetBotTarget target_;
    // target_.secret을 만든 키다.
    crypto::KeyId secretKey_;
    String serverName_{NetAllocator()};
    String worldName_{NetAllocator()};
    String buildId_{NetAllocator()};
    StringBuilder<> failure_{NetAllocator()};
    uint64 instance_ = 0;
    uint64 levelsRun_ = 0;
    // 따르고 있는 명단 파일의 크기와 고친 때다.
    uint64 levelsBytes_ = 0;
    int64 levelsModified_ = 0;
    uint64 seenTravels_ = 0;
    NetBotFollowedLevels followedLevels_;
    uint64 updatedNs_ = 0;
    uint64 startNs_ = 0;
    uint64 watchedNs_ = 0;
    uint64 leaveNs_ = 0;
    uint32 pendingQueries_ = 0;
    // 도는 동안 다시 물은 것이다. 처음에 물은 다른 주소의 늦은 답과 가른다.
    uint32 travelQuery_ = 0;
    uint32 levelsSequence_ = 0;
    uint32 levelsWorld_ = 0;
    uint16 tickRate_ = 0;
    NetBotRunStage stage_ = NetBotRunStage::Idle;
    NetBotRunEnd end_ = NetBotRunEnd::Running;
    NetBotLevelsFile levelsFile_ = NetBotLevelsFile::Unused;
    bool hasStarted_ = false;
    bool hasTravelQuery_ = false;
    // 모두 돌아온 뒤에 물은 답을 받을 때까지 묻는다. 앞의 답은 지난 월드의 것일 수 있다.
    bool needsAnswer_ = false;
    bool isAskedWhileReturning_ = false;
    bool wantsToLeave_ = false;
    bool isAimed_ = false;
    bool hasFailed_ = false;
};

} // namespace rocks::net
