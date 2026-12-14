#include <Core/Memory/SystemAllocator.h>
#include <Core/Text/StringBuilder.h>
#include <SparksVm/Vm.h>
#include <SparksVm/VmSession.h>
#include <TestSupport/Test.h>
#include "ScriptRuntimeTestSupport.h"

// host가 묶은 엔진 Event의 VM 시험이다(Docs/Design/ScriptRuntime/13-EI3c-EI3d.ko.md d1-D2·D3·D5 —
// EI3d1a): 연결 하나마다 통지 한 쌍(같은 발행자로 다시 풀면 통지 없음, Detach·
// DisconnectPublisher·reload의 handler 삭제·CloseSession이 해제 통지), 통지 할당 실패는 Enable의
// 실패, 정규 key(host가 준 글자 — 참조 이름이 아니다)로 대조, 실행 밖 native 발행은 다른 진입이
// 전달하지 않고 다음 OpenPhase가 전달, 실행 중 발행은 같은 진입에서 전달, inbox 상한의 버림 수,
// 문자열 인자 항목이 CloseSession을 지나도 새지 않음, 엔진 Event 대기의 통지 짝(d1b1)이다. 통지는
// 구독 instance handle을 함께 주고(20장 24.8절 c3-D1), PostNativeTo는 그 구독자에게만
// 전달한다(c3-D2). 객체 교체(RemapObjects — 28장 32.34절 EI6c2b)의 엔진 Event 연결·대기 통지와
// 수신함 항목, 실행 중 거부, 초기값 교체도 여기다.
using namespace rocks;
using namespace rocks::sparks;
using namespace rocks::test::script_runtime;
namespace script_session_event_tests_file {

namespace {

constexpr StringView Schema = R"({ "format": 1, "package": "Rocks", "module": "Fixture", "types": [
{ "name": "Actor", "id": "53534556000000000000000000000001", "kind": "object", "scriptExtensible": true },
{ "name": "Beacon", "id": "53534556000000000000000000000002", "kind": "object", "functions": [
  { "name": "Ring", "id": "53534556000000000000000000000201", "parameters": [ { "name": "amount", "type": "int32" } ] } ],
  "events": [
  { "name": "Scored", "id": "53534556000000000000000000000211", "parameters": [ { "name": "amount", "type": "int32" } ] },
  { "name": "Pinged", "id": "53534556000000000000000000000212" },
  { "name": "Labeled", "id": "53534556000000000000000000000213", "parameters": [ { "name": "label", "type": "string" } ] } ] }
] })";

constexpr StringView Program = R"(class Watcher : Actor {
    var Source: Beacon?;
    var Total: int32 = 0;
    var Heard: int32 = 0;

    on Source.Scored(amount: int32) { Total = Total + amount; }
    on Source.Pinged() { Heard = Heard + 1; }
    on Source.Labeled(label: string) {
        if (label == "hi") { Heard = Heard + 10; }
    }

    fn Fire(amount: int32) {
        if (let s = Source) { s.Ring(amount); }
    }

    fn Track(b: Beacon?) { Source = b; }
}
)";

// 같은 Watcher에서 Pinged handler를 지운 다음 revision이다(reload의 handler 삭제 통지).
constexpr StringView ProgramWithoutPinged = R"(class Watcher : Actor {
    var Source: Beacon?;
    var Total: int32 = 0;
    var Heard: int32 = 0;

    on Source.Scored(amount: int32) { Total = Total + amount; }
    on Source.Labeled(label: string) {
        if (label == "hi") { Heard = Heard + 10; }
    }

    fn Fire(amount: int32) {
        if (let s = Source) { s.Ring(amount); }
    }

    fn Track(b: Beacon?) { Source = b; }
}
)";

constexpr StringView AwaitProgram = R"(class Waiter : Actor {
    var Source: Beacon?;
    var Woke: int32 = 0;

    async fn Wait() {
        if (let s = Source) {
            await s.Pinged;
            Woke = Woke + 1;
        }
    }

    async fn WaitRace() {
        if (let s = Source) {
            await Race(s.Pinged, NextTick());
            Woke = Woke + 100;
        }
    }

    fn Track(b: Beacon?) { Source = b; }
}
)";

constexpr uint64 TypeBinding = 50;
constexpr uint64 RingBinding = 60;
constexpr uint64 ScoredBinding = 1;
constexpr uint64 PingedBinding = 2;
constexpr uint64 LabeledBinding = 3;
constexpr uint64 BindingCount = 4;
constexpr uint64 Publisher = 7000;
constexpr uint64 Replacement = 7001; // 객체 교체의 새 발행자

template <class T>
ErrorCode ErrorOf(const Result<T>& result) noexcept {
    return result ? ErrorCode::None : result.Error();
}

constexpr uint64 WatcherA = 1001;
constexpr uint64 WatcherB = 1002;
constexpr uint32 MaxDrainPhases = 64; // 범람 이월 항목을 다 전달하는 단계 수 상한(시험)

// host 정규 key는 참조 이름과 다른 글자다(대조가 host 정체성으로 맞는지 본다).
const VmEventKey ScoredKey{StringView(), "engine/scored"};
const VmEventKey PingedKey{StringView(), "engine/pinged"};
const VmEventKey LabeledKey{StringView(), "engine/labeled"};

// 엔진 없이 엔진 Event 연결 통지를 세는 host다. Ring native는 그 자리에서 Scored를 PostNative로
// 발행한다(조각 안 발행 — 실행 중 길).
class EventHost final : public VmHost {
public:
    VmSession* session = nullptr;
    bool failConnect = false;
    // Ring native 안에서 RemapObjects를 불러 그 결과를 남긴다(실행 중 거부 — 32.34절).
    bool probeRemap = false;
    ErrorCode remapError = ErrorCode::None;
    // Ring native가 부른 instance에게만 발행한다(PostNativeTo — c3-D2).
    bool ringToCaller = false;
    uint32 connects = 0;
    uint32 disconnects = 0;
    int32 live[BindingCount] = {};
    // 통지의 구독자별 살아 있는 연결 수(WatcherA·WatcherB)와 그 밖 구독자 통지 수다(c3-D1).
    int32 bySubscriber[2] = {};
    uint32 strangers = 0;

    void CountSubscriber(uint64 subscriber, int32 delta) noexcept {
        if (subscriber == WatcherA || subscriber == WatcherB) {
            bySubscriber[subscriber == WatcherA ? 0 : 1] += delta;
        } else {
            ++strangers;
        }
    }

    Result<VmHostBinding> Bind(const VmBindRequest& request,
                               StringBuilderBase& reason) noexcept override {
        VmHostBinding binding;
        if (request.kind == BytecodeRefKind::Type) {
            binding.id = TypeBinding;
            return Result<VmHostBinding>::Success(binding);
        }

        if (request.kind == BytecodeRefKind::NativeFunction) {
            binding.id = RingBinding;
            return Result<VmHostBinding>::Success(binding);
        }

        if (request.kind == BytecodeRefKind::Event) {
            const struct {
                StringView suffix;
                uint64 id;
                VmEventKey key;
            } events[] = {{"Scored", ScoredBinding, ScoredKey},
                          {"Pinged", PingedBinding, PingedKey},
                          {"Labeled", LabeledBinding, LabeledKey}};
            for (const auto& entry : events) {
                if (request.name.Find(entry.suffix, StringComparison::CaseSensitive) !=
                    StringView::NotFound) {
                    binding.id = entry.id;
                    binding.eventKey = entry.key;
                    return Result<VmHostBinding>::Success(binding);
                }
            }
        }

        reason.AppendFormat("'{}' is not bound by the event host", request.name);
        return Result<VmHostBinding>::Failure(ErrorCode::Unsupported);
    }

    Result<void> OnEventConnected(uint64 publisher, uint64 subscriber, uint64 binding,
                                  const VmEventKey&) noexcept override {
        if (failConnect) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }

        ++connects;
        live[binding] += publisher == Publisher ? 1 : 0;
        CountSubscriber(subscriber, 1);
        return Result<void>::Success();
    }

    void OnEventDisconnected(uint64 publisher, uint64 subscriber,
                             uint64 binding) noexcept override {
        ++disconnects;
        live[binding] -= publisher == Publisher ? 1 : 0;
        CountSubscriber(subscriber, -1);
    }

    bool IsAlive(uint64 handle) noexcept override {
        return handle != 0;
    }

    void ReleaseHeld(uint64) noexcept override {
    }

    LoadState WatchLoad(uint64, bool, VmLoadOutcome&) noexcept override {
        return LoadState::NotRequest;
    }

    VmFaultKind GetContext(VmHostCall&) noexcept override {
        return VmFaultKind::ContractViolation;
    }

    VmFaultKind GetField(VmHostCall&, uint64) noexcept override {
        return VmFaultKind::ContractViolation;
    }

    VmFaultKind SetField(VmHostCall&, uint64) noexcept override {
        return VmFaultKind::ContractViolation;
    }

    VmFaultKind CallNative(VmHostCall& call) noexcept override {
        if (call.Binding() != RingBinding || call.Scalars().Size() < 1 || call.Refs().Size() < 1) {
            return VmFaultKind::ContractViolation;
        }

        const uint64 amount = call.Scalars()[0];
        if (probeRemap) {
            const VmObjectRemap remaps[] = {{Publisher, Replacement}};
            VmRemapReport report;
            auto remapped = session->RemapObjects(remaps, report);
            remapError = remapped ? ErrorCode::None : remapped.Error();
        }

        auto posted =
            ringToCaller
                ? session->PostNativeTo(call.Viewer(), call.Refs()[0], ScoredKey,
                                        Span<const uint64>(&amount, 1), Span<const uint64>(),
                                        Span<VmBuffer* const>())
                : session->PostNative(call.Refs()[0], ScoredKey, Span<const uint64>(&amount, 1),
                                      Span<const uint64>(), Span<VmBuffer* const>());
        return posted ? VmFaultKind::None : VmFaultKind::ContractViolation;
    }

    VmFaultKind MakeLiteral(VmHostCall&) noexcept override {
        return VmFaultKind::ContractViolation;
    }
};

struct Scene {
    explicit Scene(Allocator& allocator) noexcept
        : compiled(allocator), freshCompiled(allocator), linked(allocator), fresh(allocator),
          session(allocator, &host) {
        host.session = &session;
    }

    ~Scene() {
        session.DetachAll();
    }

    Compiled compiled;
    Compiled freshCompiled;
    EventHost host;
    VmLinkedModule linked;
    VmLinkedModule fresh;
    VmSession session;
    const BytecodeModule* module = nullptr;
    StringView className = "Watcher";

    bool Build(Allocator& allocator, StringView program = Program) noexcept {
        module = compiled.Build(Schema, program);
        if (module == nullptr) {
            return FailWith("compile", compiled.FirstDiagnostic());
        }

        StringBuilder<256> reason(allocator);
        if (!LinkModule(*module, &host, linked, reason)) {
            return FailWith("link", reason.View());
        }

        return session.AddModule(linked).IsOk();
    }

    // Watcher를 handle에 만들어 Enable하고 스크립트가 Source를 Publisher로 둔다(원천 변경이
    // 연결한다 — 쓴 필드라 reload가 옮긴다).
    Result<uint32> Spawn(uint64 handle) noexcept {
        VmCallResult init;
        auto created = session.CreateInstance(handle, linked, ClassNamed(*module, className), init);
        if (!created) {
            return created;
        }

        auto enabled = session.RunHook(created.Value(), BytecodeHookKind::Enable,
                                       Span<const uint64>(), Span<const uint64>());
        if (!enabled) {
            return Result<uint32>::Failure(enabled.Error());
        }

        const uint64 publisher = Publisher;
        const StringView track =
            className == "Waiter" ? StringView("Waiter.Track") : StringView("Watcher.Track");
        auto tracked = session.Call(created.Value(), linked, FunctionNamed(*module, track),
                                    Span<const uint64>(), Span<const uint64>(&publisher, 1),
                                    Span<VmBuffer* const>());
        if (!tracked) {
            return Result<uint32>::Failure(tracked.Error());
        }

        return created;
    }

    // Watcher 필드 name의 bank 저장소 자리다(없으면 NoBytecodeIndex).
    uint32 Slot(StringView name, uint32 bank) const noexcept {
        const uint32 classIndex = ClassNamed(*module, className);
        const BytecodeClass& entry = module->classes[classIndex];
        for (uint32 at = entry.firstField; at < entry.firstField + entry.fieldCount; ++at) {
            VmFieldLocation location;
            if (module->String(module->classFields[at].name) == name &&
                session.FieldLocation(linked, classIndex, at, location) && location.bank == bank) {
                return location.at;
            }
        }

        return NoBytecodeIndex;
    }

    int64 Scalar(uint32 instance, StringView name) noexcept {
        const uint32 slot = Slot(name, 0);
        return slot == NoBytecodeIndex
                   ? -1
                   : static_cast<int64>(session.InstanceStorage(instance).scalars[slot]);
    }

    // 인자 없는 메서드 name을 instance에서 부른다(async면 Suspended로 돌아온다).
    Result<VmCallResult> Start(uint32 instance, StringView name) noexcept {
        return session.Call(instance, linked, FunctionNamed(*module, name), Span<const uint64>(),
                            Span<const uint64>(), Span<VmBuffer* const>());
    }

    Result<void> Post(const VmEventKey& key, uint64 value) noexcept {
        return session.PostNative(Publisher, key, Span<const uint64>(&value, 1),
                                  Span<const uint64>(), Span<VmBuffer* const>());
    }

    Result<void> PostTo(uint64 subscriber, const VmEventKey& key, uint64 value) noexcept {
        return session.PostNativeTo(subscriber, Publisher, key, Span<const uint64>(&value, 1),
                                    Span<const uint64>(), Span<VmBuffer* const>());
    }

    Result<void> PostLabel(StringView text) noexcept {
        auto buffer = session.Execution().NewString(text);
        if (!buffer) {
            return Result<void>::Failure(buffer.Error());
        }

        VmBuffer* const buffers[] = {buffer.Value()};
        auto posted = session.PostNative(Publisher, LabeledKey, Span<const uint64>(),
                                         Span<const uint64>(), Span<VmBuffer* const>(buffers, 1));
        session.Execution().Release(buffer.Value()); // 항목이 자기 참조를 가진다
        return posted;
    }
};

} // namespace

// 연결 통지 짝: 연결마다 하나, 같은 발행자로 다시 풀면 없음, Detach·DisconnectPublisher·
// CloseSession이 해제한다. 실행 밖 발행은 다음 OpenPhase에, 실행 중 발행은 같은 진입에 전달된다.
TEST(ScriptSession_EngineEventConnectionsAndDelivery) {
    SystemAllocator allocator;
    {
        Scene scene(allocator);
        REQUIRE(scene.Build(allocator));
        auto a = scene.Spawn(WatcherA);
        REQUIRE(a);
        CHECK(scene.host.connects == 3);
        CHECK(scene.host.live[ScoredBinding] == 1 && scene.host.live[PingedBinding] == 1 &&
              scene.host.live[LabeledBinding] == 1);
        CHECK(scene.host.bySubscriber[0] == 3);
        auto b = scene.Spawn(WatcherB);
        REQUIRE(b);
        CHECK(scene.host.connects == 6 && scene.host.live[ScoredBinding] == 2);
        CHECK(scene.host.bySubscriber[1] == 3);

        // 같은 발행자로 다시 풀기(Disable → Enable): 연결이 그대로라 통지가 없다.
        REQUIRE(scene.session.RunHook(a.Value(), BytecodeHookKind::Disable, Span<const uint64>(),
                                      Span<const uint64>()));
        REQUIRE(scene.session.RunHook(a.Value(), BytecodeHookKind::Enable, Span<const uint64>(),
                                      Span<const uint64>()));
        CHECK(scene.host.connects == 6 && scene.host.disconnects == 0);

        // 실행 밖 native 발행: 다른 진입은 전달하지 않고 다음 OpenPhase가 전달한다(정규 key 대조).
        REQUIRE(scene.Post(ScoredKey, 5));
        CHECK(scene.session.InboxCount() == 1);
        REQUIRE(scene.session.RunHook(a.Value(), BytecodeHookKind::Tick, Span<const uint64>(),
                                      Span<const uint64>()));
        CHECK(scene.Scalar(a.Value(), "Total") == 0);
        REQUIRE(scene.session.OpenPhase());
        CHECK(scene.session.InboxCount() == 0);
        CHECK(scene.Scalar(a.Value(), "Total") == 5);
        CHECK(scene.Scalar(b.Value(), "Total") == 5);

        // 참조 이름 글자로 발행하면 대조되지 않는다(key는 host 글자로 바뀌었다).
        REQUIRE(scene.Post(VmEventKey{StringView(), "Beacon.Scored"}, 100));
        REQUIRE(scene.session.OpenPhase());
        CHECK(scene.Scalar(a.Value(), "Total") == 5);

        // 실행 중 발행(Ring native 안): 같은 진입이 전달한다.
        const uint64 seven = 7;
        auto fired = scene.session.Call(
            a.Value(), scene.linked, FunctionNamed(*scene.module, "Watcher.Fire"),
            Span<const uint64>(&seven, 1), Span<const uint64>(), Span<VmBuffer* const>());
        REQUIRE(fired);
        CHECK(fired.Value().outcome == VmOutcome::Returned);
        CHECK(scene.session.InboxCount() == 0);
        CHECK(scene.Scalar(a.Value(), "Total") == 12);
        CHECK(scene.Scalar(b.Value(), "Total") == 12);

        // 문자열 인자: 항목이 버퍼를 깊게 가진다.
        REQUIRE(scene.PostLabel("hi"));
        REQUIRE(scene.session.OpenPhase());
        CHECK(scene.Scalar(a.Value(), "Heard") == 10);

        // Detach는 그 구독자의 연결을 통지와 함께 지운다.
        REQUIRE(scene.session.Detach(a.Value()));
        CHECK(scene.host.disconnects == 3 && scene.host.live[ScoredBinding] == 1);
        CHECK(scene.host.bySubscriber[0] == 0 && scene.host.bySubscriber[1] == 3);

        // DisconnectPublisher는 그 발행자의 그 이벤트 연결만 지운다.
        REQUIRE(scene.session.DisconnectPublisher(Publisher, ScoredBinding));
        CHECK(scene.host.disconnects == 4 && scene.host.live[ScoredBinding] == 0 &&
              scene.host.live[PingedBinding] == 1);
        REQUIRE(scene.Post(ScoredKey, 50));
        REQUIRE(scene.Post(PingedKey, 0));
        REQUIRE(scene.session.OpenPhase());
        CHECK(scene.Scalar(b.Value(), "Total") == 12);
        CHECK(scene.Scalar(b.Value(), "Heard") == 11);

        // inbox에 문자열 항목을 남긴 채 닫는다: 남은 연결을 통지와 함께 지우고 버퍼를 놓는다.
        REQUIRE(scene.PostLabel("left"));
        REQUIRE(scene.session.CloseSession());
        CHECK(scene.host.disconnects == 6);
        CHECK(scene.host.live[PingedBinding] == 0 && scene.host.live[LabeledBinding] == 0);
        CHECK(scene.host.connects == scene.host.disconnects);
        CHECK(scene.host.bySubscriber[1] == 0 && scene.host.strangers == 0);
    }

    CHECK(allocator.Stats().liveAllocations == 0);
}

// World 끝의 엔진 객체 상태 버리기(16장 20.1절 g1-D2 — travel): 연결은 통지와 함께 지우고 inbox의
// 문자열 항목도 놓으며 붙은 instance는 0이다. session은 열려 있어 다시 붙이면 연결·전달이 된다.
TEST(ScriptSession_ReleaseWorldStateKeepsSession) {
    SystemAllocator allocator;
    {
        Scene scene(allocator);
        REQUIRE(scene.Build(allocator));
        auto a = scene.Spawn(WatcherA);
        REQUIRE(a);
        auto b = scene.Spawn(WatcherB);
        REQUIRE(b);
        CHECK(scene.host.connects == 6);
        REQUIRE(scene.PostLabel("left"));
        REQUIRE(scene.Post(ScoredKey, 3));
        CHECK(scene.session.InboxCount() == 2);

        REQUIRE(scene.session.ReleaseWorldState());
        CHECK(scene.session.AttachedCount() == 0);
        CHECK(scene.session.InboxCount() == 0);
        CHECK(scene.host.disconnects == 6);
        CHECK(scene.host.connects == scene.host.disconnects);
        CHECK(!scene.session.HasListeners(Publisher));

        // 다시 붙이면 연결 통지가 다시 오고 발행이 전달된다.
        auto again = scene.Spawn(WatcherA);
        REQUIRE(again);
        CHECK(scene.host.connects == 9);
        REQUIRE(scene.Post(ScoredKey, 5));
        REQUIRE(scene.session.OpenPhase());
        CHECK(scene.Scalar(again.Value(), "Total") == 5);
        REQUIRE(scene.session.CloseSession());
        CHECK(scene.host.connects == scene.host.disconnects);
    }

    CHECK(allocator.Stats().liveAllocations == 0);
}

// 통지의 할당 실패는 Enable(연결)의 실패이고 연결도 통지 짝도 남지 않는다.
TEST(ScriptSession_EngineEventConnectFailure) {
    SystemAllocator allocator;
    {
        Scene scene(allocator);
        REQUIRE(scene.Build(allocator));
        scene.host.failConnect = true;
        auto a = scene.Spawn(WatcherA);
        CHECK(!a && a.Error() == ErrorCode::OutOfMemory);
        CHECK(scene.host.connects == 0);
        scene.host.failConnect = false;
        REQUIRE(scene.Post(ScoredKey, 5));
        REQUIRE(scene.session.CloseSession());
        CHECK(scene.host.disconnects == 0);
    }

    CHECK(allocator.Stats().liveAllocations == 0);
}

// inbox 상한: 넘친 native 발행은 버리고 센다(스크립트 fault가 아니다).
TEST(ScriptSession_EngineEventInboxLimit) {
    SystemAllocator allocator;
    {
        Scene scene(allocator);
        REQUIRE(scene.Build(allocator));
        REQUIRE(scene.Spawn(WatcherA));
        for (uint32 at = 0; at < VmSession::MaxNativeInboxItems; ++at) {
            REQUIRE(scene.Post(PingedKey, 0));
        }

        auto over = scene.Post(PingedKey, 0);
        CHECK(!over && over.Error() == ErrorCode::CapacityExceeded);
        CHECK(scene.session.DroppedNativeEvents() == 1);
        CHECK(scene.session.InboxCount() == VmSession::MaxNativeInboxItems);

        // 단계마다 전달 상한보다 많이 발행이 이어져도 큐의 native 항목은 같은 상한이다(리뷰 M2):
        // 남은 이월 항목 위로 옮기지 못한 inbox 항목은 버리고 센다. (handler가 쓴 필드의 항목도
        // 큐에 들므로 native 항목 수로 본다.)
        REQUIRE(scene.session.OpenPhase());
        const uint32 carried = scene.session.NativeQueuedCount();
        CHECK(carried == VmSession::MaxNativeInboxItems - VmSession::MaxDeliveriesPerPhase);
        for (uint32 at = 0; at < VmSession::MaxNativeInboxItems; ++at) {
            REQUIRE(scene.Post(PingedKey, 0));
        }

        REQUIRE(scene.session.OpenPhase());
        CHECK(scene.session.NativeQueuedCount() ==
              VmSession::MaxNativeInboxItems - VmSession::MaxDeliveriesPerPhase);
        CHECK(scene.session.DroppedNativeEvents() == 1 + uint64{carried});
        CHECK(scene.session.NativePendingPublishers() == 1);
        // 이월 항목을 다 전달하면 발행자별 수 표가 빈다(버림·전달이 수를 맞춘다).
        for (uint32 phase = 0; phase < MaxDrainPhases && scene.session.NativeQueuedCount() != 0;
             ++phase) {
            REQUIRE(scene.session.OpenPhase());
        }

        CHECK(scene.session.NativeQueuedCount() == 0);
        CHECK(scene.session.NativePendingPublishers() == 0);
        REQUIRE(scene.session.CloseSession());
        CHECK(scene.session.InboxCount() == 0);
    }

    CHECK(allocator.Stats().liveAllocations == 0);
}

// PostNativeTo(c3-D2): 실행 밖·실행 중 모두 그 구독자의 연결에만 전달한다. 붙지 않은 구독자는
// NotFound(항목 없음), 발행 뒤 떼어진 구독자의 항목은 같은 handle로 다시 만든 instance에도 가지
// 않는다.
TEST(ScriptSession_PostNativeToOneSubscriber) {
    SystemAllocator allocator;
    {
        Scene scene(allocator);
        REQUIRE(scene.Build(allocator));
        auto a = scene.Spawn(WatcherA);
        auto b = scene.Spawn(WatcherB);
        REQUIRE(a);
        REQUIRE(b);

        // 실행 밖: inbox를 거쳐 다음 OpenPhase에 A만 받는다.
        REQUIRE(scene.PostTo(WatcherA, ScoredKey, 5));
        CHECK(scene.session.InboxCount() == 1);
        REQUIRE(scene.session.OpenPhase());
        CHECK(scene.Scalar(a.Value(), "Total") == 5);
        CHECK(scene.Scalar(b.Value(), "Total") == 0);

        // 실행 중(Ring native 안): 부른 instance B만 같은 진입에서 받는다.
        scene.host.ringToCaller = true;
        const uint64 seven = 7;
        auto fired = scene.session.Call(
            b.Value(), scene.linked, FunctionNamed(*scene.module, "Watcher.Fire"),
            Span<const uint64>(&seven, 1), Span<const uint64>(), Span<VmBuffer* const>());
        REQUIRE(fired);
        CHECK(fired.Value().outcome == VmOutcome::Returned);
        CHECK(scene.Scalar(a.Value(), "Total") == 5);
        CHECK(scene.Scalar(b.Value(), "Total") == 7);
        scene.host.ringToCaller = false;

        // 붙지 않은 구독자·0은 NotFound이고 항목·버림 수가 없다.
        const uint64 dropped = scene.session.DroppedNativeEvents();
        CHECK(scene.PostTo(9999, ScoredKey, 1).Error() == ErrorCode::NotFound);
        CHECK(scene.PostTo(0, ScoredKey, 1).Error() == ErrorCode::NotFound);
        CHECK(scene.session.InboxCount() == 0);
        CHECK(scene.session.DroppedNativeEvents() == dropped);

        // 발행 뒤 떼어진 구독자: 같은 handle로 다시 만든 instance도 받지 않는다(생성 번호).
        REQUIRE(scene.PostTo(WatcherB, ScoredKey, 40));
        REQUIRE(scene.session.Detach(b.Value()));
        auto again = scene.Spawn(WatcherB);
        REQUIRE(again);
        REQUIRE(scene.session.OpenPhase());
        CHECK(scene.Scalar(again.Value(), "Total") == 0);
        CHECK(scene.Scalar(a.Value(), "Total") == 5);

        // 일반 발행은 그대로 모두에게 간다.
        REQUIRE(scene.Post(ScoredKey, 1));
        REQUIRE(scene.session.OpenPhase());
        CHECK(scene.Scalar(a.Value(), "Total") == 6);
        CHECK(scene.Scalar(again.Value(), "Total") == 1);
        REQUIRE(scene.session.CloseSession());
        CHECK(scene.host.connects == scene.host.disconnects);
        CHECK(scene.host.strangers == 0);
    }

    CHECK(allocator.Stats().liveAllocations == 0);
}

// reload가 지운 handler의 연결은 확정 때 해제 통지되고, 남는 handler 연결은 통지 없이 남는다.
TEST(ScriptSession_EngineEventReloadNotices) {
    SystemAllocator allocator;
    {
        Scene scene(allocator);
        REQUIRE(scene.Build(allocator));
        REQUIRE(scene.Spawn(WatcherA));
        REQUIRE(scene.Spawn(WatcherB));
        REQUIRE(scene.host.connects == 6);
        const BytecodeModule* next = scene.freshCompiled.Build(Schema, ProgramWithoutPinged);
        if (next == nullptr) {
            FailWith("compile", scene.freshCompiled.FirstDiagnostic());
        }

        REQUIRE(next != nullptr);
        StringBuilder<256> reason(allocator);
        if (!LinkModule(*next, &scene.host, scene.fresh, reason)) {
            FailWith("link", reason.View());
        }

        VmReloadPlan plan(allocator);
        REQUIRE(scene.session.PlanReload(scene.linked, scene.fresh, VmReloadExecutions::Cancel,
                                         plan, reason));
        REQUIRE(scene.session.ApplyReload(plan));
        CHECK(scene.host.connects == 6);
        CHECK(scene.host.disconnects == 2);
        CHECK(scene.host.live[PingedBinding] == 0 && scene.host.live[ScoredBinding] == 2 &&
              scene.host.live[LabeledBinding] == 2);
        CHECK(scene.host.bySubscriber[0] == 2 && scene.host.bySubscriber[1] == 2);
        CHECK(scene.host.strangers == 0);
        REQUIRE(scene.session.CloseSession());
        CHECK(scene.host.connects == scene.host.disconnects);
    }

    CHECK(allocator.Stats().liveAllocations == 0);
}

// 엔진 Event 대기(d1b1): 대기마다 host 통지 한 쌍(끝남·Race 진 쪽 취소·DisconnectPublisher
// 실패·CloseSession), 등록 전 항목은 깨우지 않음, inbox 항목이 다음 단계에 대기를 깨움, 통지
// 할당 실패는 그 실행의 실패다.
TEST(ScriptSession_EngineEventAwait) {
    SystemAllocator allocator;
    {
        Scene scene(allocator);
        scene.className = "Waiter";
        REQUIRE(scene.Build(allocator, AwaitProgram));
        auto waiter = scene.Spawn(WatcherA);
        REQUIRE(waiter);
        CHECK(scene.host.connects == 0); // 대기만 있는 클래스 — 연결 없음

        // 등록 전 항목(inbox)은 깨우지 않는다.
        REQUIRE(scene.Post(PingedKey, 0));
        auto waited = scene.Start(waiter.Value(), "Waiter.Wait");
        REQUIRE(waited);
        CHECK(waited.Value().outcome == VmOutcome::Suspended);
        CHECK(scene.host.connects == 1 && scene.host.live[PingedBinding] == 1);
        CHECK(scene.host.bySubscriber[0] == 1 && scene.host.strangers == 0);
        REQUIRE(scene.session.OpenPhase());
        CHECK(scene.Scalar(waiter.Value(), "Woke") == 0);
        CHECK(scene.host.live[PingedBinding] == 1);

        // 등록 뒤 항목은 다음 단계에 깨운다 — 끝난 대기는 구독을 놓는다.
        REQUIRE(scene.Post(PingedKey, 0));
        CHECK(scene.Scalar(waiter.Value(), "Woke") == 0);
        REQUIRE(scene.session.OpenPhase());
        CHECK(scene.Scalar(waiter.Value(), "Woke") == 1);
        CHECK(scene.host.live[PingedBinding] == 0 && scene.host.disconnects == 1);
        CHECK(scene.host.bySubscriber[0] == 0);
        CHECK(scene.session.SuspendedCount() == 0);

        // Race의 진 쪽(이벤트)은 취소 표시 때 구독을 놓는다.
        auto raced = scene.Start(waiter.Value(), "Waiter.WaitRace");
        REQUIRE(raced);
        CHECK(raced.Value().outcome == VmOutcome::Suspended);
        CHECK(scene.host.live[PingedBinding] == 1);
        REQUIRE(scene.session.Advance(1.0 / 60.0, 1.0 / 60.0));
        CHECK(scene.Scalar(waiter.Value(), "Woke") == 101);
        CHECK(scene.host.live[PingedBinding] == 0 && scene.host.disconnects == 2);

        // 발행자가 죽어 host가 연결을 정리하면 대기도 실패한다(기다리는 실행 취소).
        REQUIRE(scene.Start(waiter.Value(), "Waiter.Wait"));
        CHECK(scene.host.live[PingedBinding] == 1);
        REQUIRE(scene.session.DisconnectPublisher(Publisher, PingedBinding));
        CHECK(scene.session.SuspendedCount() == 0);
        CHECK(scene.host.live[PingedBinding] == 0 && scene.host.disconnects == 3);
        REQUIRE(scene.Post(PingedKey, 0));
        REQUIRE(scene.session.OpenPhase());
        CHECK(scene.Scalar(waiter.Value(), "Woke") == 101);

        // 통지 할당 실패: 대기를 만들지 못하고 그 실행이 실패한다(짝이 남지 않는다).
        scene.host.failConnect = true;
        auto failed = scene.Start(waiter.Value(), "Waiter.Wait");
        CHECK(!failed || failed.Value().outcome != VmOutcome::Suspended);
        scene.host.failConnect = false;
        CHECK(scene.session.SuspendedCount() == 0);
        CHECK(scene.host.connects == scene.host.disconnects);

        // 발행자가 Sparks instance여도 Detach는 엔진 Event 대기를 끝내지 않는다(C++ Event는 엔진
        // 객체의 것 — 이월 항목 먼저, 정리는 host 수리의 DisconnectPublisher).
        REQUIRE(scene.Start(waiter.Value(), "Waiter.Wait"));
        auto publisher = scene.Spawn(Publisher);
        REQUIRE(publisher);
        REQUIRE(scene.Post(PingedKey, 0));
        REQUIRE(scene.session.Detach(publisher.Value()));
        CHECK(scene.session.SuspendedCount() == 1);
        CHECK(scene.host.live[PingedBinding] == 1);
        REQUIRE(scene.session.OpenPhase());
        CHECK(scene.Scalar(waiter.Value(), "Woke") == 102);
        CHECK(scene.host.live[PingedBinding] == 0);
        CHECK(scene.session.NativePendingPublishers() == 0);

        // 기다리는 채 닫으면 해제 통지가 짝을 맞춘다.
        REQUIRE(scene.Start(waiter.Value(), "Waiter.Wait"));
        CHECK(scene.host.live[PingedBinding] == 1);
        REQUIRE(scene.session.CloseSession());
        CHECK(scene.host.live[PingedBinding] == 0);
        CHECK(scene.host.connects == scene.host.disconnects);
    }

    CHECK(allocator.Stats().liveAllocations == 0);
}

// 객체 교체(32.34절 c2b-D3): 엔진 Event 연결은 새 발행자 연결 통지 뒤 옛 발행자 해제 통지이고
// 청취 수가 옮겨 가며, 수신함의 옛 발행자 항목도 새 발행자 것이 된다. 통지 실패는 그 오류이고
// 바꾼 값은 남아 뒤집은 표로 되돌린다(c2b-D5). 실행 중(native 안)은 WrongContext, 검사 오류는
// InvalidArgument다.
TEST(ScriptSession_RemapObjectsMovesEngineEvents) {
    SystemAllocator allocator;
    {
        Scene scene(allocator);
        REQUIRE(scene.Build(allocator));
        auto a = scene.Spawn(WatcherA);
        REQUIRE(a);
        CHECK(scene.host.connects == 3);
        REQUIRE(scene.Post(ScoredKey, 5));

        const VmObjectRemap remaps[] = {{Publisher, Replacement}};
        VmRemapReport report;
        REQUIRE(scene.session.RemapObjects(remaps, report));
        CHECK(report.values == 1 && report.connections == 3);
        CHECK(report.waits == 0 && report.items == 1);
        CHECK(scene.host.connects == 6 && scene.host.disconnects == 3);
        CHECK(scene.host.live[ScoredBinding] == 0 && scene.host.live[PingedBinding] == 0 &&
              scene.host.live[LabeledBinding] == 0);
        CHECK(scene.host.bySubscriber[0] == 3 && scene.host.strangers == 0);
        CHECK(!scene.session.HasListeners(Publisher) && scene.session.HasListeners(Replacement));
        REQUIRE(scene.session.OpenPhase());
        CHECK(scene.Scalar(a.Value(), "Total") == 5);

        // 옛 발행자의 새 발행은 전달되지 않고 새 발행자의 발행은 전달된다.
        REQUIRE(scene.Post(ScoredKey, 100));
        REQUIRE(scene.session.OpenPhase());
        CHECK(scene.Scalar(a.Value(), "Total") == 5);
        const uint64 seven = 7;
        REQUIRE(scene.session.PostNative(Replacement, ScoredKey, Span<const uint64>(&seven, 1),
                                         Span<const uint64>(), Span<VmBuffer* const>()));
        REQUIRE(scene.session.OpenPhase());
        CHECK(scene.Scalar(a.Value(), "Total") == 12);

        // 통지 실패: 값은 바뀌고 연결은 그대로 — 뒤집은 표로 다시 부르면 맞춰진다.
        const VmObjectRemap back[] = {{Replacement, Publisher}};
        scene.host.failConnect = true;
        CHECK(ErrorOf(scene.session.RemapObjects(back, report)) == ErrorCode::OutOfMemory);
        CHECK(report.values == 1 && report.connections == 0);
        CHECK(scene.host.connects == 6 && scene.host.disconnects == 3);
        scene.host.failConnect = false;
        REQUIRE(scene.session.RemapObjects(back, report));
        CHECK(report.values == 0 && report.connections == 3);
        CHECK(scene.host.live[ScoredBinding] == 1 && scene.host.disconnects == 6);
        REQUIRE(scene.Post(ScoredKey, 1));
        REQUIRE(scene.session.OpenPhase());
        CHECK(scene.Scalar(a.Value(), "Total") == 13);

        // 실행 중(native 안)은 WrongContext이고 아무것도 바뀌지 않는다.
        scene.host.probeRemap = true;
        const uint64 two = 2;
        auto fired = scene.session.Call(
            a.Value(), scene.linked, FunctionNamed(*scene.module, "Watcher.Fire"),
            Span<const uint64>(&two, 1), Span<const uint64>(), Span<VmBuffer* const>());
        scene.host.probeRemap = false;
        REQUIRE(fired);
        CHECK(scene.host.remapError == ErrorCode::WrongContext);
        CHECK(scene.Scalar(a.Value(), "Total") == 15);
        CHECK(scene.host.live[ScoredBinding] == 1);

        // 검사 오류(아무것도 바꾸지 않는다): 빈 표·0·같은 값·from 중복·to 중복·to가 from 집합.
        const VmObjectRemap zero[] = {{Publisher, 0}};
        const VmObjectRemap same[] = {{Publisher, Publisher}};
        const VmObjectRemap twice[] = {{Publisher, Replacement}, {Publisher, 7002}};
        const VmObjectRemap merged[] = {{Publisher, Replacement}, {7002, Replacement}};
        const VmObjectRemap chained[] = {{Publisher, Replacement}, {Replacement, 7002}};
        const Span<const VmObjectRemap> invalid[] = {{}, zero, same, twice, merged, chained};
        for (const Span<const VmObjectRemap> table : invalid) {
            CHECK(ErrorOf(scene.session.RemapObjects(table, report)) == ErrorCode::InvalidArgument);
        }

        CHECK(scene.host.live[ScoredBinding] == 1 && scene.session.HasListeners(Publisher));
        REQUIRE(scene.session.CloseSession());
        CHECK(scene.host.connects == scene.host.disconnects);
        CHECK(scene.host.bySubscriber[0] == 0 && scene.host.strangers == 0);
    }

    CHECK(allocator.Stats().liveAllocations == 0);
}

// 엔진 Event 대기의 교체: 새 발행자 연결 통지 뒤 옛 발행자 해제 통지이고, 새 발행자의 발행이
// 기다리던 실행을 깨운다.
TEST(ScriptSession_RemapObjectsMovesEventWait) {
    SystemAllocator allocator;
    {
        Scene scene(allocator);
        scene.className = "Waiter";
        REQUIRE(scene.Build(allocator, AwaitProgram));
        auto waiter = scene.Spawn(WatcherA);
        REQUIRE(waiter);
        auto waited = scene.Start(waiter.Value(), "Waiter.Wait");
        REQUIRE(waited);
        CHECK(waited.Value().outcome == VmOutcome::Suspended);
        CHECK(scene.host.connects == 1 && scene.host.live[PingedBinding] == 1);

        const VmObjectRemap remaps[] = {{Publisher, Replacement}};
        VmRemapReport report;
        REQUIRE(scene.session.RemapObjects(remaps, report));
        CHECK(report.waits == 1 && report.connections == 0 && report.values >= 1);
        CHECK(scene.host.connects == 2 && scene.host.disconnects == 1);
        CHECK(scene.host.live[PingedBinding] == 0 && scene.host.bySubscriber[0] == 1);

        REQUIRE(scene.Post(PingedKey, 0));
        REQUIRE(scene.session.OpenPhase());
        CHECK(scene.Scalar(waiter.Value(), "Woke") == 0);
        const uint64 none = 0;
        REQUIRE(scene.session.PostNative(Replacement, PingedKey, Span<const uint64>(&none, 1),
                                         Span<const uint64>(), Span<VmBuffer* const>()));
        REQUIRE(scene.session.OpenPhase());
        CHECK(scene.Scalar(waiter.Value(), "Woke") == 1);
        CHECK(scene.host.disconnects == 2 && scene.host.bySubscriber[0] == 0);
        REQUIRE(scene.session.CloseSession());
        CHECK(scene.host.connects == scene.host.disconnects);
    }

    CHECK(allocator.Stats().liveAllocations == 0);
}

// 초기값 교체(c2b-D2): Ref 값과 초안 쓰기 중 Ref bank 자리만 바꾸고 Scalar 쓰기 값은 둔다. 검사
// 오류는 아무것도 바꾸지 않는다.
TEST(ScriptSession_RemapInitialRefValues) {
    SystemAllocator allocator;
    {
        Scene scene(allocator);
        REQUIRE(scene.Build(allocator));
        VmInitialValues values(allocator);
        const uint64 refs[] = {Publisher, 0, WatcherA};
        REQUIRE(values.refs.TryAppend(Span<const uint64>(refs)));
        const uint64 written[] = {Publisher, Publisher};
        REQUIRE(values.componentValues.TryAppend(Span<const uint64>(written)));
        VmComponentWrite scalar;
        scalar.bank = static_cast<uint8>(BytecodeBank::Scalar);
        scalar.slots = 1;
        scalar.at = 0;
        VmComponentWrite reference;
        reference.bank = static_cast<uint8>(BytecodeBank::Ref);
        reference.slots = 1;
        reference.at = 1;
        REQUIRE(values.componentWrites.TryPushBack(scalar));
        REQUIRE(values.componentWrites.TryPushBack(reference));

        const VmObjectRemap same[] = {{Publisher, Publisher}};
        CHECK(ErrorOf(scene.session.RemapInitialRefValues(values, same)) ==
              ErrorCode::InvalidArgument);
        CHECK(values.refs[0] == Publisher && values.componentValues[1] == Publisher);

        const VmObjectRemap remaps[] = {{Publisher, Replacement}};
        auto remapped = scene.session.RemapInitialRefValues(values, remaps);
        REQUIRE(remapped);
        CHECK(remapped.Value() == 2);
        CHECK(values.refs[0] == Replacement && values.refs[1] == 0 && values.refs[2] == WatcherA);
        CHECK(values.componentValues[0] == Publisher && values.componentValues[1] == Replacement);
        scene.session.ReleaseInitialValues(values);
    }

    CHECK(allocator.Stats().liveAllocations == 0);
}

} // namespace script_session_event_tests_file
