#pragma once

#include <Core/Containers/Array.h>
#include <Core/Math/Vector3.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>
#include <Meta/Annotations.h>
#include <Object/ClassRef.h>
#include <Object/Object.h>
#include <Object/ObjectRefs.h>
#include <ReflectionTestFixtures/ReplicatedFixture.h>

// RPC 선언의 시험 대상이다(Docs/Design/GameNetworking 8.10–8.13절): 세 방향, 지정자와 매개변수의
// 여러 형식, 검증 함수, RPC를 더하는 파생. 등록과 갈래(NetRpcTests), 인자의
// schema(NetRpcSchemaTests), 실행 문맥(RpcContextTests), 주고받기(NetClientRpcsTests,
// NetServerRpcsTests, NetRpcEvent*Tests)가 쓴다. 본문은 받은 것을 적어 두고 hook을 부른다.
namespace rocks::reflection_fixture {

ROCKS_CLASS()
class ROCKS_REFLECTIONTESTFIXTURES_API RpcModel : public Object {
    ROCKS_GENERATED_BODY()

public:
    explicit RpcModel(Allocator& allocator) noexcept
        : text(allocator), title(allocator), marks(allocator), hit(allocator) {
    }

    // 본문이 끝나기 전에 불린다. 시험이 본문 안에서 일을 벌일 때 쓴다.
    using Hook = void (*)(RpcModel& model, void* user) noexcept;
    // 검증 함수 안에서 불린다.
    using CheckHook = void (*)(void* user) noexcept;

    ROCKS_FUNCTION(Rpc = "Server", Reliable, NetRateLimit = 10, NetBurst = 4, Validate = "CanAim")
    void RequestAim(ROCKS_PARAMETER(NetPrecision = 0.01) const Vec3& direction,
                    ROCKS_PARAMETER(NetRange = "0..100") int32 power) noexcept {
        aim = direction;
        lastPower = power;
        Ran();
    }
    ROCKS_RPC_SENDER(SendRequestAim, RpcModel::RequestAim)

    bool CanAim(const Vec3& direction, int32 power) const noexcept {
        if (checkHook != nullptr) {
            checkHook(hookUser);
        }

        return allowed && power <= 50 && direction.x >= 0.0F;
    }

    ROCKS_FUNCTION(Rpc = "OwnerClient", Reliable)
    void ShowText(StringView words, const String& heading) noexcept {
        failed = !text.TryAssign(words) || !title.TryAssign(heading.View());
        Ran();
    }
    ROCKS_RPC_SENDER(SendShowText, RpcModel::ShowText)

    ROCKS_FUNCTION(Rpc = "AllClients", Unreliable, SkipOwner)
    void PlayHit(const ReplicatedHit& received, ReplicatedStance pose,
                 ROCKS_PARAMETER(NetMaxCount = 4) const Array<int32>& points,
                 WeakObjectRef<RpcModel> other) noexcept {
        hit.point = received.point;
        hit.damage = received.damage;
        stance = pose;
        marks.Clear();
        failed = !marks.TryAppend(points.View());
        target = other.Handle();
        Ran();
    }
    ROCKS_RPC_SENDER(SendPlayHit, RpcModel::PlayHit)

    ROCKS_PROPERTY(Replicated) int32 score = 0;

    ROCKS_NATIVE() Vec3 aim {};
    ROCKS_NATIVE() int32 lastPower = 0;
    ROCKS_NATIVE() String text;
    ROCKS_NATIVE() String title;
    ROCKS_NATIVE() Array<int32> marks;
    ROCKS_NATIVE() ReplicatedHit hit;
    ROCKS_NATIVE() ReplicatedStance stance = ReplicatedStance::Stand;
    ROCKS_NATIVE() ObjectHandle target;
    ROCKS_NATIVE() uint32 calls = 0;
    ROCKS_NATIVE() bool allowed = true;
    ROCKS_NATIVE() bool failed = false;
    ROCKS_NATIVE() Hook hook = nullptr;
    ROCKS_NATIVE() CheckHook checkHook = nullptr;
    ROCKS_NATIVE() void* hookUser = nullptr;

protected:
    void Ran() noexcept {
        ++calls;
        if (hook != nullptr) {
            hook(*this, hookUser);
        }
    }
};

// 기반의 번호가 앞이고 자기 것이 뒤다. RPC 함수는 private여도 된다.
ROCKS_CLASS()
class ROCKS_REFLECTIONTESTFIXTURES_API RpcModelChild final : public RpcModel {
    ROCKS_GENERATED_BODY()

public:
    using RpcModel::RpcModel;

private:
    ROCKS_FUNCTION(Rpc = "Server", Unreliable) void Boost() noexcept {
        Ran();
    }

public:
    ROCKS_RPC_SENDER(SendBoost, RpcModelChild::Boost)
};

// 서버로 가는 흐름의 시험 대상이다. 빈도에 걸리지 않게 한도가 넉넉하다. 받은 순서를 log에 적는다.
ROCKS_CLASS()
class ROCKS_REFLECTIONTESTFIXTURES_API RpcCommands final : public Object {
    ROCKS_GENERATED_BODY()

public:
    explicit RpcCommands(Allocator& allocator) noexcept
        : log(allocator), blob(allocator), asset(allocator) {
    }

    using Hook = void (*)(RpcCommands& commands, int32 value, void* user) noexcept;

    ROCKS_FUNCTION(Rpc = "Server", Reliable, NetRateLimit = 10000)
    void Step(int32 value) noexcept {
        Ran(value);
    }
    ROCKS_RPC_SENDER(SendStep, RpcCommands::Step)

    ROCKS_FUNCTION(Rpc = "Server", Unreliable, NetRateLimit = 10000)
    void Wave(int32 value) noexcept {
        Ran(value);
    }
    ROCKS_RPC_SENDER(SendWave, RpcCommands::Wave)

    // 천천히만 돈다. 보내는 쪽의 한도도 같다.
    ROCKS_FUNCTION(Rpc = "Server", Reliable, NetRateLimit = 2, NetBurst = 2)
    void Slow(int32 value) noexcept {
        Ran(value);
    }
    ROCKS_RPC_SENDER(SendSlow, RpcCommands::Slow)

    ROCKS_FUNCTION(Rpc = "Server", Reliable, NetRateLimit = 10000)
    void Point(WeakObjectRef<Object> other, Name text, ClassRef<ReplicatedModel> type,
               const SoftObjectRef<>& icon) noexcept {
        target = other.Handle();
        label = text;
        kind = type;
        failed = !asset.TryAssign(icon);
        Ran(0);
    }
    ROCKS_RPC_SENDER(SendPoint, RpcCommands::Point)

    // 한 패킷에 들어가지 않는 크기까지 받는다.
    ROCKS_FUNCTION(Rpc = "Server", Reliable, NetRateLimit = 10000)
    void Upload(ROCKS_PARAMETER(NetMaxCount = 2000) const Array<uint8>& bytes) noexcept {
        blob.Clear();
        failed = !blob.TryAppend(bytes.View());
        Ran(static_cast<int32>(bytes.Size()));
    }
    ROCKS_RPC_SENDER(SendUpload, RpcCommands::Upload)

    // null은 몇 bit로 가지만 받는 쪽에서는 원소마다 자리를 차지한다.
    ROCKS_FUNCTION(Rpc = "Server", Reliable, NetRateLimit = 10000)
    void Gather(ROCKS_PARAMETER(NetMaxCount = 200)
                    const Array<WeakObjectRef<Object>>& objects) noexcept {
        Ran(static_cast<int32>(objects.Size()));
    }
    ROCKS_RPC_SENDER(SendGather, RpcCommands::Gather)

    // null이 1 bit라 작은 인자 몇 개가 받는 쪽에서 서버 대기열의 상한보다 크게 풀린다.
    ROCKS_FUNCTION(Rpc = "Server", Reliable, NetRateLimit = 10000)
    void Crowd(ROCKS_PARAMETER(NetMaxCount = 3000)
                   const Array<WeakObjectRef<Object>>& objects) noexcept {
        Ran(static_cast<int32>(objects.Size()));
    }
    ROCKS_RPC_SENDER(SendCrowd, RpcCommands::Crowd)

    // 메시지로만 갈 수 있는 크기까지 받는다.
    ROCKS_FUNCTION(Rpc = "Server", Reliable, NetRateLimit = 10000)
    void Pour(WeakObjectRef<Object> other,
              ROCKS_PARAMETER(NetMaxCount = 60000) const Array<uint8>& bytes) noexcept {
        target = other.Handle();
        blob.Clear();
        failed = !blob.TryAppend(bytes.View());
        Ran(static_cast<int32>(bytes.Size()));
    }
    ROCKS_RPC_SENDER(SendPour, RpcCommands::Pour)

    // 비신뢰는 패킷보다 크면 가지 못한다.
    ROCKS_FUNCTION(Rpc = "Server", Unreliable, NetRateLimit = 10000)
    void Spray(ROCKS_PARAMETER(NetMaxCount = 2000) const Array<uint8>& bytes) noexcept {
        Ran(static_cast<int32>(bytes.Size()));
    }
    ROCKS_RPC_SENDER(SendSpray, RpcCommands::Spray)

    ROCKS_PROPERTY(Replicated) int32 score = 0;

    // 본문이 받은 값이다. 온 순서다.
    ROCKS_NATIVE() Array<int32> log;
    ROCKS_NATIVE() ObjectHandle target;
    ROCKS_NATIVE() Name label;
    ROCKS_NATIVE() ClassRef<ReplicatedModel> kind;
    ROCKS_NATIVE() Array<uint8> blob;
    ROCKS_NATIVE() SoftObjectRef<> asset;
    ROCKS_NATIVE() bool failed = false;
    ROCKS_NATIVE() Hook hook = nullptr;
    ROCKS_NATIVE() void* hookUser = nullptr;

private:
    void Ran(int32 value) noexcept {
        failed = !log.TryPushBack(value) || failed;
        if (hook != nullptr) {
            hook(*this, value, hookUser);
        }
    }
};

// 클라이언트로 가는 흐름의 시험 대상이다. 받은 순서를 log에 적는다.
ROCKS_CLASS()
class ROCKS_REFLECTIONTESTFIXTURES_API RpcEvents final : public Object {
    ROCKS_GENERATED_BODY()

public:
    explicit RpcEvents(Allocator& allocator) noexcept
        : log(allocator), blob(allocator), asset(allocator) {
    }

    using Hook = void (*)(RpcEvents& events, int32 value, void* user) noexcept;

    ROCKS_FUNCTION(Rpc = "AllClients", Reliable)
    void Tell(int32 value) noexcept {
        Ran(value);
    }
    ROCKS_RPC_SENDER(SendTell, RpcEvents::Tell)

    ROCKS_FUNCTION(Rpc = "AllClients", Reliable, SkipOwner)
    void TellOthers(int32 value) noexcept {
        Ran(value);
    }
    ROCKS_RPC_SENDER(SendTellOthers, RpcEvents::TellOthers)

    ROCKS_FUNCTION(Rpc = "OwnerClient", Reliable)
    void Answer(int32 value) noexcept {
        Ran(value);
    }
    ROCKS_RPC_SENDER(SendAnswer, RpcEvents::Answer)

    ROCKS_FUNCTION(Rpc = "AllClients", Unreliable)
    void Flash(int32 value) noexcept {
        Ran(value);
    }
    ROCKS_RPC_SENDER(SendFlash, RpcEvents::Flash)

    ROCKS_FUNCTION(Rpc = "AllClients", Unreliable)
    void Point(WeakObjectRef<Object> other) noexcept {
        target = other.Handle();
        Ran(-1);
    }
    ROCKS_RPC_SENDER(SendPoint, RpcEvents::Point)

    ROCKS_FUNCTION(Rpc = "Server", Reliable)
    void Ask(int32 value) noexcept {
        Ran(value);
    }
    ROCKS_RPC_SENDER(SendAsk, RpcEvents::Ask)

    ROCKS_FUNCTION(Rpc = "AllClients", Reliable)
    void Show(WeakObjectRef<Object> other, Name text, ClassRef<ReplicatedModel> type,
              const SoftObjectRef<>& icon) noexcept {
        target = other.Handle();
        label = text;
        kind = type;
        failed = !asset.TryAssign(icon);
        Ran(0);
    }
    ROCKS_RPC_SENDER(SendShow, RpcEvents::Show)

    // 레코드에 붙을 수 없는 크기까지 받는다.
    ROCKS_FUNCTION(Rpc = "AllClients", Reliable)
    void Load(ROCKS_PARAMETER(NetMaxCount = 2000) const Array<uint8>& bytes) noexcept {
        blob.Clear();
        failed = !blob.TryAppend(bytes.View());
        Ran(static_cast<int32>(bytes.Size()));
    }
    ROCKS_RPC_SENDER(SendLoad, RpcEvents::Load)

    // null은 몇 bit로 가지만 받는 쪽에서는 원소마다 자리를 차지한다.
    ROCKS_FUNCTION(Rpc = "AllClients", Reliable)
    void Gather(ROCKS_PARAMETER(NetMaxCount = 200)
                    const Array<WeakObjectRef<Object>>& objects) noexcept {
        Ran(static_cast<int32>(objects.Size()));
    }
    ROCKS_RPC_SENDER(SendGather, RpcEvents::Gather)

    // 메시지로만 갈 수 있는 크기까지 받는다.
    ROCKS_FUNCTION(Rpc = "AllClients", Reliable)
    void Pour(WeakObjectRef<Object> other,
              ROCKS_PARAMETER(NetMaxCount = 60000) const Array<uint8>& bytes) noexcept {
        target = other.Handle();
        blob.Clear();
        failed = !blob.TryAppend(bytes.View());
        Ran(static_cast<int32>(bytes.Size()));
    }
    ROCKS_RPC_SENDER(SendPour, RpcEvents::Pour)

    // 비신뢰는 패킷보다 크면 가지 못한다.
    ROCKS_FUNCTION(Rpc = "AllClients", Unreliable)
    void Spray(ROCKS_PARAMETER(NetMaxCount = 2000) const Array<uint8>& bytes) noexcept {
        Ran(static_cast<int32>(bytes.Size()));
    }
    ROCKS_RPC_SENDER(SendSpray, RpcEvents::Spray)

    ROCKS_PROPERTY(Replicated) int32 score = 0;

    // 본문이 받은 값이다. 온 순서다.
    ROCKS_NATIVE() Array<int32> log;
    ROCKS_NATIVE() ObjectHandle target;
    ROCKS_NATIVE() Name label;
    ROCKS_NATIVE() ClassRef<ReplicatedModel> kind;
    ROCKS_NATIVE() Array<uint8> blob;
    ROCKS_NATIVE() SoftObjectRef<> asset;
    ROCKS_NATIVE() bool failed = false;
    ROCKS_NATIVE() Hook hook = nullptr;
    ROCKS_NATIVE() void* hookUser = nullptr;

private:
    void Ran(int32 value) noexcept {
        failed = !log.TryPushBack(value) || failed;
        if (hook != nullptr) {
            hook(*this, value, hookUser);
        }
    }
};

} // namespace rocks::reflection_fixture
