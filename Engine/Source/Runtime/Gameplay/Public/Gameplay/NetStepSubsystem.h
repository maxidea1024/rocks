#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/HashMap.h>
#include <Core/Optional.h>
#include <Core/Math/Transform.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/TypeKey.h>
#include <Gameplay/NetStepView.h>
#include <Gameplay/NetSteppable.h>
#include <Object/InstancedStruct.h>
#include <Object/ObjectHandle.h>
#include <World/World.h>

namespace rocks {

class NetStepSubsystem;

// 네트워크 세션이 스텝을 맡는 자리다. NetGame이 구현한다.
class NetStepDriver {
public:
    // 고정 스텝 하나를 돌린다. 맡은 객체를 NetStepSubsystem::ProduceInput과 Step으로 돌리고,
    // 나머지는 StepRest에 맡긴다. context는 그 고정 스텝의 것이다.
    virtual void RunStep(NetStepSubsystem& steps, const TickContext& context) noexcept = 0;
    // 그 스텝의 끝이다. 물리가 돌았고, 스텝을 돈 객체의 CaptureState를 모두 불렀다.
    virtual void EndStep(NetStepSubsystem& steps, const TickContext& context) noexcept = 0;

protected:
    ~NetStepDriver() = default;
};

// World의 NetSteppable을 고정 스텝마다 돌린다(Docs/Design/GameNetworking 9.21절). 모든 Fixed
// hook보다 앞이고, CaptureState는 물리 뒤다. 네트워크 세션이 없으면 등록한 차례로 모두 돌린다.
//
// 사용 예: NetSteppable의 예를 본다.
//
// 스레드: World의 게임 스레드 전용이다.
class ROCKS_GAMEPLAY_API NetStepSubsystem final : public WorldSubsystem {
public:
    explicit NetStepSubsystem(Allocator& allocator) noexcept;

    // World Subsystem 목록에 넣을 생성 정보다(이름 "NetStep"). GameInstance는 스스로 넣는다.
    static WorldSubsystemType Type() noexcept;

    Result<void> Initialize(World& world) noexcept override;
    void Deinitialize(World& world) noexcept override;

    // object를 스텝에 넣는다. Actor나 Component의 OnStart에서 부른다. 객체가 파괴되면 저절로
    // 풀리고, 꺼진 동안에는 돌지 않는다. 스텝 안에서 등록한 것은 다음 스텝부터 돈다. 오류: 이미
    // 등록했으면 AlreadyExists, InputType이 등록된 타입이 아니면 NotFound, NetInput struct가 아니면
    // InvalidArgument, MovesRoot가 참인데 루트를 물리로 시뮬레이션하면 Unsupported, 할당 실패.
    template <typename T>
    Result<void> Register(T& object) noexcept {
        static_assert(IsBaseOfV<NetSteppable, T>, "Only a NetSteppable can be registered");
        const Visit visit = [](World& world, ObjectHandle handle, Visitor visitor,
                               void* user) noexcept {
            const auto visited = world.With<T>(handle, [&](T& value) noexcept {
                const auto state = value.GetState();
                if (state != decltype(state)::Playing || !value.IsEnabled()) {
                    return false;
                }

                visitor(value, user);
                return true;
            });
            return visited && visited.Value();
        };
        return Add(object.Handle(), object.InputType(), object.MovesRoot(), visit);
    }

    // 등록하지 않았으면 아무 일도 없다.
    void Unregister(ObjectHandle object) noexcept;

    bool IsRegistered(ObjectHandle object) const noexcept;

    // 등록할 때의 입력 타입이다. 입력이 없으면 빈 것이고, 등록하지 않았으면 null이다. 등록을 바꿀
    // 때까지 유효하다.
    const TypeId* FindInputType(ObjectHandle object) const noexcept;

    // object가 루트를 옮기는 Actor다(NetSteppable::MovesRoot). 옮기지 않거나 등록하지 않았으면
    // null이다.
    ObjectHandle FindMovedRoot(ObjectHandle object) const noexcept;

    // actor와 그 Component 가운데 등록한 것을 등록한 차례로 준다. function은
    // void(ObjectHandle, TypeId inputType) noexcept이고, 도는 동안 등록을 바꾸지 않는다.
    template <typename Function>
    void ForEachOf(ObjectHandle actor, Function&& function) const noexcept {
        const Chain* chain = actors_.Find(actor);
        for (uint32 at = chain != nullptr ? chain->first : NoEntry; at != NoEntry;
             at = entries_[at].nextOfActor) {
            if (!entries_[at].removed) {
                function(entries_[at].object, entries_[at].inputType);
            }
        }
    }

    // object의 ViewRoot가 루트 아래에서 쉬는 자리를 바꾼다. 웅크려 메시를 내릴 때처럼 쓴다. 그
    // component의 상대 변환을 직접 바꾸면 다음 frame에 덮인다. 오류: 등록하지 않았거나 ViewRoot가
    // 없거나 object가 꺼졌으면 NotFound, base가 유효하지 않으면 InvalidArgument.
    //
    // 사용 예:
    //   Transform crouched = standing;
    //   crouched.translation.z += 40.0;
    //   (void)steps.SetViewBase(Handle(), crouched);
    Result<void> SetViewBase(ObjectHandle object, const Transform& base) noexcept;

    // 바로잡은 예측을 그린 것이 따라가는 방식이다. 세션이 정한다.
    void SetViewSettings(const NetViewSettings& settings) noexcept {
        viewSettings_ = settings;
    }

    // null이면 단독 실행이다. driver는 이 World보다 오래 살거나 먼저 뗀다.
    // 바꾸면 tick의 뜻이 달라지므로 Once의 기록을 비운다.
    void SetDriver(NetStepDriver* driver) noexcept {
        if (driver_ != driver) {
            driver_ = driver;
            events_.Clear();
            lastTick_ = 0;
        }
    }

    // --- driver가 RunStep 안에서 부르는 것 ---

    // object의 입력을 새로 만들어 돌려준다. 스텝이 끝날 때까지 유효하고, Step이 이것을 쓴다.
    // 등록하지 않았거나 꺼졌거나 등록한 입력이 type이 아니면 null이다. 게임 코드가 도는 사이에
    // 입력 타입을 바꿔 다시 등록할 수 있으므로 부를 때마다 채울 타입을 말한다.
    void* ProduceInput(ObjectHandle object, TypeId type) noexcept;
    // 기본값으로 되돌린 입력이다. 받은 입력을 여기에 채운다.
    void* ResetInput(ObjectHandle object, TypeId type) noexcept;
    // object의 스텝을 돈다. context의 input은 채워 넘기지 않는다. 등록하지 않았거나 꺼졌거나 이
    // 스텝에 이미 돌았거나 이 스텝에 등록했으면 거짓이다.
    bool Step(ObjectHandle object, const NetStepContext& context) noexcept;
    // 이 스텝에 아직 돌지 않은 것 가운데 이쪽이 상태를 정하는 것(World::HasActorAuthority)을 모두
    // 돌린다. 입력은 모두의 것을 먼저 만든다. context의 입력과 randomSeed는 객체마다 채운다.
    void StepRest(const NetStepContext& context) noexcept;

    // --- driver가 어긋난 예측을 고칠 때 부르는 것. RunStep 밖이거나, 다른 객체를 돌리기 앞이다 ---

    // 다음 Step이 이 스텝에 이미 돈 객체도 다시 돌게 한다. 다시 돌릴 tick마다 부른다. 등록한
    // 객체는 모두 돌 수 있다.
    void BeginRerun() noexcept;
    // tick의 받은 상태를 놓고 그 뒤를 다시 돌기 시작한다. 이때부터 EndRepair까지 Once는 전에 난
    // 일을 가려내고 Defer는 미룬다.
    void BeginRepair(uint64 tick) noexcept;
    // 마지막 스텝까지 다시 돌았다. 일어나지 않은 일을 알리고 미룬 함수를 돌린다. 게임 코드가
    // 돈다. hasRerun이 거짓이면(놓기만 했거나 도중에 그만두었다) 둘 다 하지 않는다.
    void EndRepair(bool hasRerun) noexcept;
    // 등록하지 않았거나 꺼졌으면 거짓이다.
    bool Capture(ObjectHandle object) noexcept;
    bool Restore(ObjectHandle object) noexcept;
    // NetSteppable::IsSameState다. 등록하지 않았거나 꺼졌으면 거짓이다.
    bool IsSameState(ObjectHandle object, StringView field, Span<const uint8> ours,
                     Span<const uint8> theirs) noexcept;

    // 객체의 NetStep이나 다시 놓는 RestoreState, 그 뒤의 CaptureState가 도는 중이다. 예측을 다시 돌
    // 때마다 되풀이되는 코드다. NetStepContext::Defer에 맡긴 것은 들지 않는다.
    bool IsStepping() const noexcept {
        return stepping_ != 0 && !events_.IsTelling();
    }

private:
    using Visitor = void (*)(NetSteppable& steppable, void* user) noexcept;
    // 객체가 시작했고 켜져 있으면 빌려 visitor를 부르고 참을 준다.
    using Visit = bool (*)(World& world, ObjectHandle handle, Visitor visitor, void* user) noexcept;

    static constexpr uint32 NoEntry = 0xFFFF'FFFF;

    // ViewRoot를 둔 객체의 화면 자리다. 첫 StepView에서 만든다.
    struct Shown {
        NetStepView view;
        ObjectHandle component;
        ObjectHandle root; // component의 부모다
        Transform base;    // 게임이 정한 상대 변환이다
        // 마지막으로 센 루트의 순간이동이다. RestoreState의 것은 더해 두어 새것으로 보이지 않는다.
        uint32 teleports = 0;
        bool hasTeleported = false; // 마지막으로 그린 뒤에 순간이동했다
        bool isRepaired = false;    // 지금 바로잡는 객체다
        bool hasRerun = false;      // 바로잡으며 다시 돌았다
    };

    struct RootState {
        NetViewPlace place;
        Vec3d scale{};
        double speed = 0.0;
        uint32 teleports = 0;
        bool isAttached = false;
    };

    struct Entry {
        ObjectHandle object;
        ObjectHandle actor;
        TypeId inputType;
        Visit visit = nullptr;
        InstancedStruct<> input;
        InstancedStruct<> neutral;
        uint64 order = 0;   // 등록한 차례다
        uint64 ranStep = 0; // 마지막으로 돈 스텝의 serial_이다
        uint32 nextOfActor = NoEntry;
        UniquePtr<Shown> shown;
        ObjectHandle refusedView; // 쓸 수 없다고 알린 ViewRoot다
        bool movesRoot = false;
        bool removed = false;
    };

    // actor 하나의 등록을 차례로 잇는다.
    struct Chain {
        uint32 first = NoEntry;
        uint32 last = NoEntry;
    };

    static Result<void> RunSimulate(World& world, const TickContext& context, void* user) noexcept;
    static Result<void> RunCapture(World& world, const TickContext& context, void* user) noexcept;
    static Result<void> RunView(World& world, const TickContext& context, void* user) noexcept;

    Result<void> Add(ObjectHandle object, NetInputType input, bool movesRoot, Visit visit) noexcept;
    bool IsRootSimulated(ObjectHandle actor) const noexcept;
    const Entry* Find(ObjectHandle object) const noexcept;
    Entry* Find(ObjectHandle object) noexcept;
    Result<void> Link(uint32 at) noexcept;
    // 지금 돌 수 있으면 visitor를 부르고 참을 준다. 그동안 entries_가 늘 수 있다.
    bool Call(const Entry& entry, Visitor visitor, void* user) noexcept;
    void* ResetInputOf(Entry& entry) noexcept;
    // 이 스텝에 아직 돌지 않았고, 이 스텝이 시작하기 앞에 등록했다.
    bool IsDue(const Entry& entry) const noexcept;
    bool RunEntry(uint32 at, const NetStepContext& context) noexcept;
    // --- 화면 자리(NetStepSubsystemView.cpp) ---

    Optional<RootState> ReadRoot(ObjectHandle actor) const noexcept;
    ObjectHandle AskViewRoot(const Entry& entry) noexcept;
    // 아무것도 옮기기 전이다. 스텝의 처음과 다시 돌릴 tick의 처음에 부른다.
    void NoteStepBegin() noexcept;
    // 지금까지의 순간이동을 적어 둔다.
    void NoteTeleports() noexcept;
    // 고정 스텝의 끝이다.
    void NoteStepEnd() noexcept;
    // 바로잡은 객체가 모두 새 자리에 왔다.
    void CorrectViews() noexcept;
    void UpdateView(uint32 at, double alpha, double elapsedSeconds) noexcept;
    // component가 root의 바로 아래에 있고 옮겨도 되는지다. 되면 상대 변환을 준다.
    Optional<Transform> ReadView(ObjectHandle component, ObjectHandle root) const noexcept;
    // 쓰는 동안 게임 코드가 돌아 entries_와 Shown이 바뀔 수 있다.
    void WriteView(ObjectHandle component, ObjectHandle root, const Transform& relative) noexcept;
    // 그린 자리를 거두고 게임이 정한 상대 변환으로 되돌린다.
    void ReleaseView(Entry& entry) noexcept;

    // beforeTick 앞에서 일어나지 않은 것으로 밝혀진 일을 객체에 알린다.
    void TellCancelled(uint64 beforeTick) noexcept;
    // 풀렸거나 객체가 사라진 것을 뺀다. 스텝의 처음에만 부르므로 도는 동안 자리가 바뀌지 않는다.
    void Prune() noexcept;

    Array<Entry> entries_;
    HashMap<ObjectHandle, uint32> index_;
    HashMap<ObjectHandle, Chain> actors_;
    World* world_ = nullptr;
    NetStepDriver* driver_ = nullptr;
    uint64 nextOrder_ = 1;
    // 이 스텝이 시작할 때의 nextOrder_다. 여기부터는 다음 스텝의 것이다.
    uint64 firstLateOrder_ = 0;
    uint64 serial_ = 0;
    NetEventLedger events_;
    NetViewSettings viewSettings_;
    uint64 lastTick_ = 0; // 마지막으로 처음 돈(FirstRun) tick이다
    uint32 stepping_ = 0;
    bool hasRemoved_ = false;
};

} // namespace rocks

ROCKS_DECLARE_NATIVE_TYPE_KEY(rocks::NetStepSubsystem, ROCKS_GAMEPLAY_API)
