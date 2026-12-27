#pragma once

#include <Core/Containers/Array.h>
#include <Core/Math/Vector3.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>
#include <Meta/Annotations.h>
#include <Object/Object.h>
#include <Object/ObjectRefs.h>
#include <ReflectionTestFixtures/ReplicatedFixture.h>

// RPC 선언의 시험 대상이다(Docs/Design/GameNetworking 8.10–8.13절): 세 방향, 지정자와 매개변수의
// 여러 형식, 검증 함수, RPC를 더하는 파생. 등록과 갈래(NetRpcTests), 인자의
// schema(NetRpcSchemaTests), 실행 문맥(RpcContextTests)이 쓴다. 본문은 받은 것을 적어 두고 hook을
// 부른다.
namespace rocks::reflection_fixture {

ROCKS_CLASS()
class RpcModel : public Object {
    ROCKS_GENERATED_BODY()

public:
    explicit RpcModel(Allocator& allocator) noexcept
        : text(allocator), title(allocator), marks(allocator), hit(allocator) {
    }

    // 본문이 끝나기 전에 불린다. 시험이 본문 안에서 일을 벌일 때 쓴다.
    using Hook = void (*)(RpcModel& model, void* user) noexcept;

    ROCKS_FUNCTION(Rpc = "Server", Reliable, NetRateLimit = 10, NetBurst = 4, Validate = "CanAim")
    void RequestAim(ROCKS_PARAMETER(NetPrecision = 0.01) const Vec3& direction,
                    ROCKS_PARAMETER(NetRange = "0..100") int32 power) noexcept {
        aim = direction;
        lastPower = power;
        Ran();
    }
    ROCKS_RPC_SENDER(SendRequestAim, RpcModel::RequestAim)

    bool CanAim(const Vec3& direction, int32 power) const noexcept {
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

    Vec3 aim{};
    int32 lastPower = 0;
    String text;
    String title;
    Array<int32> marks;
    ReplicatedHit hit;
    ReplicatedStance stance = ReplicatedStance::Stand;
    ObjectHandle target;
    uint32 calls = 0;
    bool allowed = true;
    bool failed = false;
    Hook hook = nullptr;
    void* hookUser = nullptr;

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
class RpcModelChild final : public RpcModel {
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

} // namespace rocks::reflection_fixture
