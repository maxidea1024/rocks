#pragma once

#include <Core/Containers/Array.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <NetBase/NetHistogram.h>
#include <NetBase/NetMemory.h>
#include <NetBots/NetBot.h>

namespace rocks::net {

inline constexpr uint32 NetBotMaxThreads = 8;
inline constexpr uint32 NetBotsPerThread = 100;
// 봇의 번호는 늘 이 안이다.
inline constexpr uint32 NetBotMaxCount = 65'536;
// tickRate와 joinRate의 상한이다.
inline constexpr uint32 NetBotMaxPerSecond = 1'000;

// 봇들이 붙을 서버다. 상태 질의(NetServerStatus)나 같은 프로세스의 서버에서 얻는다.
struct NetBotTarget {
    NetAddress address;
    crypto::ChannelPublicKey publicKey;
    NetSessionHash schemaHash;
    NetSessionHash contentHash;
    // 서버 비밀번호의 키다. publicKey의 ID로 만든다. 없으면 비운다. 토큰을 쓰는 무리에는 비운다.
    // 함께 주면 봇이 InvalidArgument로 실패한다.
    SharedPtr<const NetSharedSecret> secret;
};

struct NetBotCrowdDesc {
    uint32 count = 1;
    // 0이면 봇 NetBotsPerThread개마다 하나, 많아야 NetBotMaxThreads개다. 봇보다 많으면 줄인다.
    uint32 threads = 0;
    // 봇이 받고 보내는 빈도다. 서버의 tick rate와 같게 준다.
    uint32 tickRate = 60;
    // 초당 접속을 시작하는 수다. 다시 붙는 것도 이 안에서 한다. 서버는 한 주소에서 초당 20까지만
    // 받는다(net.handshake.prefix_*).
    uint32 joinRate = 15;
    // 망의 조건을 쓰는 난수의 씨다. 봇마다 다른 값을 만들어 쓴다.
    uint64 seed = 1;
    // None이 아니면 FollowLevels로 온전한 명단을 주어야 봇이 시작한다. 주지 않으면 joining에
    // 머문다(NetBotCrowdStatus::waitingForLevels).
    NetBotLevels levels = NetBotLevels::None;
    // 서버가 아직 월드를 열지 않아 거절하거나(Rejected) 멈춰서 답하지 않으면(Timeout) 시한 없이
    // 다시 붙는다. 처음 붙는 봇도 그렇다. 서버와 한 프로세스에서 도는 무리가 쓴다. 서버가 살아 있는
    // 것은 알지만 맵을 여는 동안은 답하지 않기 때문이다. 거짓이면 처음 붙는 봇은 한 번만 해 보고,
    // Travel 뒤의 봇은 1분쯤 해 본다.
    bool keepsTrying = false;
    NetSimulationConditions conditions = {};
    NetSocketDesc socket;
    NetConnectionSettings connection;
    // 플레이어의 이름은 이것 뒤에 1부터의 번호를 붙인 것이다.
    String namePrefix{NetAllocator()};
    String buildId{NetAllocator()};
    // 봇마다 하나씩 쓰는 토큰이다. 비었거나 count개 이상이다. target의 secret과 함께 줄 수 없다.
    Array<Array<uint8>> tokens{NetAllocator()};
};

// 봇의 차례가 이보다 늦었으면 봇을 돌린 기계가 멈췄던 것이다.
inline constexpr uint64 NetBotStallNs = 100'000'000;

// 봇들을 모두 더한 상태다. 봇은 waiting, joining, playing, left, failed 가운데 하나에만 든다.
struct ROCKS_NETBOTS_API NetBotCrowdStatus {
    // 접속할 차례를 기다린다.
    uint32 waiting = 0;
    // 접속하고 있다. 처음 상태를 받는 동안도 든다.
    uint32 joining = 0;
    uint32 playing = 0;
    // Leave 뒤에 끝났다. 나가다가 끊긴 것도 든다.
    uint32 left = 0;
    // 붙지 못했거나 Travel 밖의 까닭으로 끊겼다. 다시 붙지 않는다.
    uint32 failed = 0;
    // waiting과 joining 가운데 Travel 뒤에 다시 붙고 있는 수다.
    uint32 returning = 0;
    // 한 번도 playing이 되지 않은 수다. 어느 자리의 봇이든 센다.
    uint32 neverPlayed = 0;
    // joining 가운데 서버는 받아들였고 레벨의 명단을 기다리는 수다.
    uint32 waitingForLevels = 0;

    // Travel로 끊긴 횟수다.
    uint64 travels = 0;
    // 거절되거나 답을 받지 못해 다시 붙기로 한 횟수다.
    uint64 retries = 0;
    // failed의 까닭이다. 소켓이나 메모리 탓은 errors에 든다.
    uint32 reasons[NetCloseReasonCount] = {};
    uint32 errors = 0;
    ErrorCode lastError = ErrorCode::None;

    // 봇마다 playing이던 시간의 합이다. 받은 것을 봇마다의 속도로 나눌 때 쓴다.
    uint64 playingNs = 0;
    // 끝난 접속의 것도 든다. 푼 frame과 메시지의 본문이고, 패킷의 머리는 들지 않는다.
    uint64 receivedBytes = 0;
    uint64 stateFrames = 0;
    uint64 rpcFrames = 0;
    NetHistogram stateGapMs;
    // playing인 봇마다 1초에 한 번 잰 것이다.
    NetHistogram rttMs;
    // 봇이 보낸 probe 가운데 결말이 난 수와 서버에 닿지 않은 수다. 둘의 비가 보낸 것의 손실률이다.
    uint64 probes = 0;
    uint64 lostProbes = 0;
    // 지금 붙어 있는 봇들의 것이다.
    uint64 loadedLevels = 0;
    uint64 skippedLevels = 0;

    // 봇의 차례를 센 수와, 간격의 절반보다 늦었거나 건너뛴 수다. 늦은 비율이 높으면 잰 값은 서버가
    // 아니라 봇을 돌린 기계의 것이다.
    uint64 steps = 0;
    uint64 lateSteps = 0;
    // NetBotStallNs보다 늦은 것이다. lateSteps에도 든다.
    uint64 stalledSteps = 0;
    double longestLateMs = 0.0;

    NetBotCrowdStatus() noexcept;

    uint32 Count() const noexcept {
        return waiting + joining + playing + left + failed;
    }

    // 더 할 일이 없다. 모두 나갔거나 실패했다.
    bool IsOver() const noexcept {
        return waiting + joining + playing == 0;
    }

    void Merge(const NetBotCrowdStatus& other) noexcept;
};

// 플레이어 이름의 앞글로 쓸 수 있는지다. 뒤에 번호가 붙을 자리를 남긴다.
ROCKS_NETBOTS_API bool IsNetBotNamePrefix(StringView text) noexcept;

// 봇 여럿을 스레드에 나눠 돌린다(Docs/Design/GameNetworking 7.58절). 실제 시각과 OS 소켓을 쓴다.
// 결정적으로 견줄 것은 NetLoad의 장면이 맡는다. 봇의 스레드는 CVar를 읽지 않는다. 설정은 desc에
// 모두 넣는다.
//
// 사용 예:
//   NetBotCrowdDesc desc;
//   desc.count = 200;
//   if (auto named = desc.namePrefix.TryAssign("Bot "); !named) { return named; }
//   NetBotCrowd crowd;
//   if (auto started = crowd.TryStart(Move(desc), target); !started) { return started; }
//   while (!crowd.Status().IsOver() && !wantsToQuit) {
//       // 1초마다: 새 명단이 있으면 FollowLevels, returning이 있으면 상태를 물어 Retarget.
//   }
//   crowd.Leave(); // 모두 나갈 때까지 Status를 본다
//   crowd.Stop();
//
// 한 스레드에서 부른다.
class ROCKS_NETBOTS_API NetBotCrowd final {
public:
    NetBotCrowd() noexcept;
    // Stop과 같다.
    ~NetBotCrowd() noexcept;

    NetBotCrowd(const NetBotCrowd&) = delete;
    NetBotCrowd& operator=(const NetBotCrowd&) = delete;

    // 스레드를 만들고 접속을 시작한다. 한 번 부른다(두 번째는 AlreadyExists). 오류: count가 0이거나
    // NetBotMaxCount를 넘는다, tickRate나 joinRate가 0이거나 1,000을 넘는다, threads가
    // NetBotMaxThreads를 넘는다, 토큰이 모자라거나 비밀번호와 함께 왔다, 이름이 규칙에 어긋나면
    // InvalidArgument. 조건이 있는데 시뮬레이터가 없으면 Unsupported. 스레드를 만들지 못하면
    // DependencyFailed. OutOfMemory. 봇 하나가 붙지 못한 것은 오류가 아니라 Status에 센다.
    Result<void> TryStart(NetBotCrowdDesc desc, const NetBotTarget& target) noexcept;

    // 이제부터 접속을 시작하는 봇이 붙을 서버다. 이미 붙은 봇은 그대로다.
    void Retarget(const NetBotTarget& target) noexcept;

    // 서버가 새로 쓴 명단이다. 규칙은 NetBot::FollowLevels와 같다. 뒤에 붙는 봇도 받는다.
    void FollowLevels(SharedPtr<const NetLevelRoster> roster) noexcept;

    // 모두 서버에 알리고 나간다. 아직 붙지 않은 봇은 붙지 않는다.
    void Leave() noexcept;

    // 스레드가 마지막으로 내놓은 것을 더한 것이다. 0.1초까지 묵었을 수 있다.
    NetBotCrowdStatus Status() const noexcept;

    uint32 ThreadCount() const noexcept;

    // 스레드를 끝내고 봇을 없앤다. 서버에 알리지 않으므로 먼저 Leave를 부른다. 그 뒤에도 Status는
    // 마지막 값을 낸다.
    void Stop() noexcept;

private:
    struct Shared;
    struct Worker;

    Result<void> TryStartWorkers(const NetBotTarget& target) noexcept;

    UniquePtr<Shared> shared_;
    Array<UniquePtr<Worker>> workers_{NetAllocator()};
};

} // namespace rocks::net
