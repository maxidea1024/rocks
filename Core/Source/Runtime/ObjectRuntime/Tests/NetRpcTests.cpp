#include <ReflectionTestFixtures/ReplicatedFixture.generated.h>
#include <ReflectionTestFixtures/RpcFixture.generated.h>
#include <CoreTypeBindings/CoreTypeBindings.module.generated.h>
#include <Base/InitializerList.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Text/StringBuilder.h>
#include <Object/FunctionCall.h>
#include <Object/NetRpcSink.h>
#include <Object/ObjectRegistry.h>
#include <Object/RpcSend.h>
#include <Object/TypeRegistry.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>

#include <stdio.h>

// RPC의 등록, 보내는 함수의 갈래와 실행 문맥의 시험이다(Docs/Design/GameNetworking 8.10–8.12절).
using namespace rocks;
using reflection_fixture::ReplicatedHit;
using reflection_fixture::ReplicatedStance;
using reflection_fixture::RpcModel;
using reflection_fixture::RpcModelChild;

namespace net_rpc_tests_file {
namespace {

StringView NameOf(const FunctionSchema& function) noexcept {
    return StringView(function.name.Data(), function.name.Size());
}

// 받은 호출을 적어 두는 sink다.
class RecordingSink final : public NetRpcSink {
public:
    explicit RecordingSink(Allocator& allocator) noexcept : text(allocator), title(allocator) {
    }

    RpcRoute Route(ObjectHandle object, uint32 rpc) noexcept override {
        ++routed;
        lastObject = object;
        lastRpc = rpc;
        if (leaves != nullptr) {
            CHECK(leaves->SetNetRpcSink(leaves->OwnerAccess(), nullptr));
        }

        return route;
    }

    void Submit(ObjectHandle object, uint32 rpc,
                Span<const void* const> arguments) noexcept override {
        ++submitted;
        CHECK((object == lastObject && rpc == lastRpc));
        argumentCount = arguments.Size();
        for (usize index = 0; index < arguments.Size() && index < 4; ++index) {
            addresses[index] = arguments[index];
        }

        if (readsText) {
            CHECK(text.TryAssign(static_cast<const String*>(arguments[0])->View()));
            CHECK(title.TryAssign(static_cast<const String*>(arguments[1])->View()));
        }
    }

    void Fail(ObjectHandle object, uint32 rpc, ErrorCode error) noexcept override {
        ++failed;
        CHECK((object == lastObject && rpc == lastRpc));
        lastError = error;
    }

    uint64 ServerTick() const noexcept override {
        return tick;
    }

    RpcRoute route = RpcRoute::Remote;
    // null이 아니면 갈래를 정하는 동안 여기에서 떨어진다.
    ObjectRegistry* leaves = nullptr;
    uint64 tick = 0;
    bool readsText = false;
    uint32 routed = 0;
    uint32 submitted = 0;
    uint32 failed = 0;
    ObjectHandle lastObject{};
    uint32 lastRpc = 0;
    ErrorCode lastError = ErrorCode::None;
    usize argumentCount = 0;
    const void* addresses[4]{};
    String text;
    String title;
};

struct Scene {
    explicit Scene(Allocator& allocator) noexcept
        : sink(allocator), types(allocator), bindings(types, allocator),
          registry(allocator, types, {0x4e525043, 1}) {
        REQUIRE(generated::CoreTypeBindings::RegisterModuleTypes(bindings));
        REQUIRE(GeneratedType<ReplicatedStance>::Register(types));
        REQUIRE(GeneratedType<ReplicatedHit>::Register(types));
        REQUIRE(GeneratedType<RpcModel>::Register(types));
        auto child = GeneratedType<RpcModelChild>::Register(types);
        REQUIRE(child);
        childToken = child.Value();
        root = Make<RpcModelChild>();
        model = &Get(root);
    }

    ~Scene() {
        root.Reset();
        CHECK(registry.SetNetRpcSink(access, nullptr));
        CHECK(registry.Shutdown(access));
    }

    template <class T>
    RootRef<T> Make() noexcept {
        auto created = registry.NewObject<T>(access, TypeIdOf<T>(), {}, {});
        CHECK(created);
        return created ? Move(created.Value()) : RootRef<T>();
    }

    // 시험은 한 스레드이고 root가 객체를 붙들므로 빌린 뒤에도 주소를 쓴다.
    template <class T>
    T& Get(const RootRef<T>& object) noexcept {
        auto borrow = registry.Resolve<T>(access, object.Handle());
        CHECK(borrow);
        return *borrow.Value().Get().Value();
    }

    uint32 Number(StringView name) noexcept {
        auto lease = types.Acquire(TypeIdOf<RpcModelChild>());
        CHECK(lease);
        for (uint32 number = 0; number < lease.Value().NetRpcCount(); ++number) {
            if (NameOf(lease.Value().NetRpcAt(number)) == name) {
                return number;
            }
        }

        CHECK(false);
        return NetRpcIndexNone;
    }

    void Attach() noexcept {
        REQUIRE(registry.SetNetRpcSink(access, &sink));
    }

    // 방향마다 하나씩 부르고 본문이 돈 것을 bit로 준다: Server, OwnerClient, AllClients.
    uint32 SendEach() noexcept {
        uint32 ran = 0;
        const auto send = [&](uint32 bit, auto&& call) noexcept {
            const uint32 before = model->calls;
            call();
            ran |= model->calls != before ? 1U << bit : 0U;
        };
        send(0, [&]() noexcept { model->SendRequestAim(Vec3(1.0F, 0.0F, 0.0F), 5); });
        send(1, [&]() noexcept { model->SendShowText("words", model->title); });
        send(2, [&]() noexcept {
            model->SendPlayHit(model->hit, ReplicatedStance::Prone, model->marks, {});
        });
        return ran;
    }

    RecordingSink sink;
    TypeRegistry types;
    ModuleRegistration bindings;
    ObjectRegistry registry;
    ObjectAccessContext access = registry.OwnerAccess();
    RootRef<RpcModelChild> root;
    RpcModelChild* model = nullptr;
    TypeRegistrationToken childToken{};
};

// 본문 안에서 본 문맥이다.
struct SeenCall {
    void Look() noexcept {
        const detail::RpcCall* current = detail::RpcScope::Current();
        found = current != nullptr;
        if (found) {
            call = *current;
        }
    }

    static void Hook(RpcModel&, void* user) noexcept {
        static_cast<SeenCall*>(user)->Look();
    }

    bool found = false;
    detail::RpcCall call;
};

} // namespace

TEST(NetRpc_NumbersAndSpecifiersFollowTheDeclaration) {
    SystemAllocator allocator;
    Scene scene(allocator);
    auto base = scene.types.Acquire(TypeIdOf<RpcModel>());
    auto child = scene.types.Acquire(TypeIdOf<RpcModelChild>());
    REQUIRE(base && child);
    REQUIRE((base.Value().NetRpcCount() == 3 && child.Value().NetRpcCount() == 4));
    constexpr StringView Names[] = {"RequestAim", "ShowText", "PlayHit", "Boost"};
    for (uint32 number = 0; number < 4; ++number) {
        const FunctionSchema& function = child.Value().NetRpcAt(number);
        CHECK(NameOf(function) == Names[number]);
        CHECK(child.Value().NetRpcIndex(function.id) == number);
        CHECK(child.Value().NetRpcOps(number).functionId == function.id);
        // 기반에서도 같은 번호이고 같은 서술이다.
        CHECK(base.Value().NetRpcIndex(function.id) == (number < 3 ? number : NetRpcIndexNone));
        CHECK((number == 3 || &base.Value().NetRpcAt(number) == &function));
    }

    CHECK(child.Value().NetRpcIndex(Guid{1, 1}) == NetRpcIndexNone);
    const FunctionSchema& aim = child.Value().NetRpcAt(0);
    CHECK((aim.net->target == RpcTarget::Server && aim.net->reliable && !aim.net->skipOwner));
    CHECK((aim.net->rateLimit == 10.0 && aim.net->burst == 4));
    REQUIRE((aim.parameters.Size() == 2 && aim.parameters[0].net != nullptr));
    CHECK((aim.parameters[0].net->precision == 0.01 && aim.parameters[1].net->hasRange));
    CHECK(child.Value().NetRpcOps(0).validate != nullptr);
    const FunctionSchema& text = child.Value().NetRpcAt(1);
    CHECK((text.net->target == RpcTarget::OwnerClient && text.net->reliable));
    CHECK((text.parameters[0].net == nullptr && child.Value().NetRpcOps(1).validate == nullptr));
    const FunctionSchema& hit = child.Value().NetRpcAt(2);
    CHECK((hit.net->target == RpcTarget::AllClients && !hit.net->reliable && hit.net->skipOwner));
    CHECK(hit.parameters[2].net->maxCount == 4);
    CHECK(child.Value().NetRpcOps(2).parameters[2].container != nullptr);
    CHECK(child.Value().NetRpcOps(2).parameters[0].container == nullptr);

    // 등록이 깊게 복사한다.
    for (const FunctionSchema& source : GeneratedType<RpcModel>::Schema().functions) {
        const uint32 number = child.Value().NetRpcIndex(source.id);
        REQUIRE(number != NetRpcIndexNone);
        const FunctionSchema& copied = child.Value().NetRpcAt(number);
        CHECK((copied.net != source.net && copied.name.Data() != source.name.Data()));
        for (usize index = 0; index < source.parameters.Size(); ++index) {
            CHECK((source.parameters[index].net == nullptr ||
                   source.parameters[index].net != copied.parameters[index].net));
        }
    }

    // 값 타입에는 RPC가 없고, 서술에 ID로 적힌 타입은 같은 등록에서 연다.
    auto value = child.Value().AcquireValueType(hit.parameters[0].value.type, TypeKind::Struct);
    REQUIRE(value);
    CHECK((value.Value().NetRpcCount() == 0 && value.Value().Id() == TypeIdOf<ReplicatedHit>()));
    CHECK(child.Value().AcquireValueType(TypeIdOf<ReplicatedHit>(), TypeKind::Enum).Error() ==
          ErrorCode::TypeMismatch);
    CHECK(TypeLease().AcquireValueType(TypeIdOf<ReplicatedHit>(), TypeKind::Struct).Error() ==
          ErrorCode::InvalidArgument);
}

// 받는 쪽이 없을 때의 답은 World의 역할이 정한다.
TEST(NetRpc_WithoutASinkTheWorldDecides) {
    SystemAllocator allocator;
    Scene scene(allocator);
    CHECK((scene.registry.RpcWorld() == nullptr && scene.SendEach() == 0b111));
    int world = 0;
    REQUIRE(scene.registry.SetRpcWorld(scene.access, RpcWorldKind::Server, &world));
    CHECK((scene.registry.RpcWorld() == &world && scene.registry.DroppedRpcs() == 0));
    CHECK((scene.SendEach() == 0b001 && scene.registry.DroppedRpcs() == 2));
    REQUIRE(scene.registry.SetRpcWorld(scene.access, RpcWorldKind::Client, &world));
    CHECK((scene.SendEach() == 0 && scene.registry.DroppedRpcs() == 5));
    REQUIRE(scene.registry.SetRpcWorld(scene.access, RpcWorldKind::Standalone, nullptr));
    CHECK((scene.SendEach() == 0b111 && scene.registry.DroppedRpcs() == 5));
}

TEST(NetRpc_LocalBodiesReceiveTheArguments) {
    SystemAllocator allocator;
    Scene scene(allocator);
    RpcModelChild& model = *scene.model;
    model.SendRequestAim(Vec3(1.0F, 2.0F, 3.0F), 7);
    CHECK((model.aim == Vec3(1.0F, 2.0F, 3.0F) && model.lastPower == 7));
    String heading(allocator);
    REQUIRE(heading.TryAssign("Heading"));
    model.SendShowText("words", heading);
    CHECK((model.text.View() == StringView("words") && model.title.View() == heading.View()));
    ReplicatedHit hit(allocator);
    hit.damage = 12;
    Array<int32> marks(allocator);
    REQUIRE(marks.TryPushBack(3));
    WeakObjectRef<RpcModel> self;
    self = WeakObjectRef<RpcModel>(scene.root.Handle());
    model.SendPlayHit(hit, ReplicatedStance::Crouch, marks, self);
    CHECK((model.hit.damage == 12 && model.stance == ReplicatedStance::Crouch));
    CHECK((model.marks.Size() == 1 && model.marks[0] == 3 && !model.failed));
    CHECK((model.target == scene.root.Handle() && model.calls == 3));
    // private RPC다.
    model.SendBoost();
    CHECK(model.calls == 4);
}

TEST(NetRpc_ASinkDecidesEveryCall) {
    SystemAllocator allocator;
    Scene scene(allocator);
    scene.Attach();
    // 역할은 보지 않는다.
    REQUIRE(scene.registry.SetRpcWorld(scene.access, RpcWorldKind::Client, nullptr));
    scene.sink.route = RpcRoute::Local;
    CHECK((scene.SendEach() == 0b111 && scene.sink.routed == 3 && scene.sink.submitted == 0));
    scene.sink.route = RpcRoute::Dropped;
    CHECK((scene.SendEach() == 0 && scene.sink.routed == 6 && scene.sink.submitted == 0));
    scene.sink.route = RpcRoute::Remote;
    CHECK((scene.SendEach() == 0 && scene.sink.routed == 9 && scene.sink.submitted == 3));
    CHECK((scene.registry.DroppedRpcs() == 0 && scene.sink.failed == 0));

    CHECK(scene.sink.lastObject == scene.root.Handle());
    CHECK((scene.sink.lastRpc == scene.Number("PlayHit") && scene.sink.argumentCount == 4));
    // 큰 인자는 복사하지 않고 주소를 그대로 준다.
    CHECK((scene.sink.addresses[0] == &scene.model->hit &&
           scene.sink.addresses[2] == &scene.model->marks));
    // 매개변수가 없는 RPC다.
    scene.model->SendBoost();
    CHECK((scene.sink.lastRpc == scene.Number("Boost") && scene.sink.argumentCount == 0));

    // StringView는 String으로 옮겨 준다.
    scene.sink.readsText = true;
    REQUIRE(scene.model->title.TryAssign("Title"));
    const char words[] = {'o', 'n', 'e', 't', 'w', 'o'};
    scene.model->SendShowText(StringView(words, 3), scene.model->title);
    CHECK((scene.sink.text.View() == StringView("one") &&
           scene.sink.title.View() == StringView("Title")));
}

// 옮길 메모리가 없으면 받는 쪽이 안다. 신뢰 RPC가 조용히 사라지지 않는다.
TEST(NetRpc_LostArgumentsAreReported) {
    SystemAllocator allocator;
    rocks::test::NFailAllocator failing(allocator);
    Scene scene(failing);
    scene.Attach();
    const StringView words = "words long enough that they cannot stay inside the string itself";
    failing.FailOnAttempt(1);
    scene.model->SendShowText(words, scene.model->title);
    CHECK(failing.Attempts() == 1);
    failing.DisableFailure();
    CHECK((scene.sink.routed == 1 && scene.sink.failed == 1 && scene.sink.submitted == 0));
    CHECK(scene.sink.lastError == ErrorCode::OutOfMemory);
    // 로컬로 도는 본문에는 옮기지 않고 그대로 준다.
    scene.sink.route = RpcRoute::Local;
    failing.FailFromAttempt(1);
    scene.model->SendRequestAim(Vec3(1.0F, 0.0F, 0.0F), 1);
    CHECK((failing.Attempts() == 0 && scene.model->calls == 1));
    failing.DisableFailure();
}

TEST(NetRpc_SinksAttachOneAtATime) {
    SystemAllocator allocator;
    Scene scene(allocator);
    RecordingSink other(allocator);
    CHECK(scene.registry.SetNetRpcSink(scene.access, nullptr));
    scene.Attach();
    CHECK(scene.registry.SetNetRpcSink(scene.access, &scene.sink));
    CHECK(scene.registry.SetNetRpcSink(scene.access, &other).Error() == ErrorCode::Busy);
    {
        ObjectRegistry second(allocator, scene.types, {0x4e525044, 1});
        CHECK(second.SetNetRpcSink(second.OwnerAccess(), &scene.sink).Error() ==
              ErrorCode::InvalidArgument);
        CHECK(second.SetNetRpcSink(second.OwnerAccess(), &other));
        // Registry가 먼저 없어지면 sink를 놓는다.
        CHECK(second.Shutdown(second.OwnerAccess()));
    }

    CHECK(scene.registry.SetNetRpcSink(scene.access, nullptr));
    CHECK(scene.registry.SetNetRpcSink(scene.access, &other));
    scene.model->SendBoost();
    CHECK((other.routed == 1 && scene.sink.routed == 0));
    CHECK(scene.registry.SetNetRpcSink(scene.access, nullptr));
}

// 접속을 끝내는 일은 갈래를 정하는 동안에도, 본문 안에서도 일어난다.
TEST(NetRpc_SinksMayLeaveDuringACall) {
    SystemAllocator allocator;
    Scene scene(allocator);
    scene.Attach();
    scene.sink.leaves = &scene.registry;
    // 인자를 받을 쪽이 없어졌으므로 버리고 센다. 문자열을 옮기지도 않는다.
    scene.model->SendShowText("words", scene.model->title);
    CHECK((scene.sink.routed == 1 && scene.sink.submitted == 0 && scene.sink.failed == 0));
    CHECK((scene.registry.DroppedRpcs() == 1 && scene.model->calls == 0));
    {
        // 묻지 않은 sink가 인자를 받지 않는다.
        RecordingSink other(allocator);
        struct Swap final : NetRpcSink {
            RpcRoute Route(ObjectHandle, uint32) noexcept override {
                ObjectRegistry& owner = *registry;
                CHECK(owner.SetNetRpcSink(owner.OwnerAccess(), nullptr));
                CHECK(owner.SetNetRpcSink(owner.OwnerAccess(), next));
                return RpcRoute::Remote;
            }

            void Submit(ObjectHandle, uint32, Span<const void* const>) noexcept override {
                CHECK(false);
            }

            void Fail(ObjectHandle, uint32, ErrorCode) noexcept override {
                CHECK(false);
            }

            uint64 ServerTick() const noexcept override {
                return 0;
            }

            ObjectRegistry* registry = nullptr;
            NetRpcSink* next = nullptr;
        } swap;
        swap.registry = &scene.registry;
        swap.next = &other;
        CHECK(scene.registry.SetNetRpcSink(scene.access, &swap));
        scene.model->SendBoost();
        CHECK((other.routed == 0 && other.submitted == 0 && scene.registry.DroppedRpcs() == 2));
        CHECK(scene.registry.SetNetRpcSink(scene.access, nullptr));
    }

    // 로컬로 정한 뒤에 떨어지면 본문은 그대로 돈다. tick을 물을 곳만 없다.
    SeenCall seen;
    scene.model->hook = &SeenCall::Hook;
    scene.model->hookUser = &seen;
    scene.Attach();
    scene.sink.leaves = &scene.registry;
    scene.sink.route = RpcRoute::Local;
    scene.sink.tick = 5;
    scene.model->SendBoost();
    CHECK((seen.found && seen.call.serverTick == 0 && scene.registry.DroppedRpcs() == 2));
    // 본문이 떼어 낸다.
    scene.sink.leaves = nullptr;
    scene.Attach();
    scene.model->hookUser = &scene;
    scene.model->hook = [](RpcModel&, void* user) noexcept {
        auto& state = *static_cast<Scene*>(user);
        CHECK(state.registry.SetNetRpcSink(state.access, nullptr));
    };
    const uint32 before = scene.model->calls;
    scene.model->SendRequestAim(Vec3(1.0F, 0.0F, 0.0F), 1);
    CHECK((scene.model->calls == before + 1 && detail::RpcScope::Current() == nullptr));
}

// 핫 리로드가 번호를 바꾸면 살아 있는 객체의 보내는 함수도 새 번호로 묻는다. 없앤 RPC는 버린다.
TEST(NetRpc_SendersFollowTheRevisionOfTheObject) {
    SystemAllocator allocator;
    Scene scene(allocator);
    scene.Attach();
    scene.model->SendBoost();
    CHECK((scene.sink.lastRpc == 3 && scene.sink.submitted == 1));
    const auto replace = [&](Span<const FunctionSchema> functions,
                             Span<const RuntimeFunctionOps> functionOps) noexcept {
        TypeSchema schema = GeneratedType<RpcModelChild>::Schema();
        RuntimeTypeOps ops = GeneratedType<RpcModelChild>::Ops();
        schema.functions = functions;
        ops.functions = functionOps;
        auto token = scene.types.RegisterRevision(scene.childToken, schema, Move(ops));
        REQUIRE(token);
        scene.childToken = token.Value();
        auto next = scene.types.Acquire(TypeIdOf<RpcModelChild>());
        REQUIRE(next);
        REQUIRE(scene.registry.ReplaceRevision(scene.access, scene.root.Handle(), next.Value()));
    };
    FunctionSchema functions[2] = {GeneratedType<RpcModelChild>::Schema().functions[0],
                                   GeneratedType<RpcModelChild>::Schema().functions[0]};
    RuntimeFunctionOps functionOps[2] = {GeneratedType<RpcModelChild>::Ops().functions[0],
                                         GeneratedType<RpcModelChild>::Ops().functions[0]};
    static constexpr char Added[] = "Added";
    functions[0].id = Guid{0x5250430000000001ull, 9};
    functions[0].name = Span<const char>(Added, sizeof(Added) - 1);
    functionOps[0].functionId = functions[0].id;
    replace(functions, functionOps);
    scene.model->SendBoost();
    CHECK((scene.sink.lastRpc == 4 && scene.sink.submitted == 2));

    replace(Span<const FunctionSchema>(functions, 1),
            Span<const RuntimeFunctionOps>(functionOps, 1));
    scene.model->SendBoost();
    CHECK((scene.sink.routed == 2 && scene.sink.submitted == 2 && scene.model->calls == 0));
    // 기반의 것은 그대로다.
    scene.model->SendRequestAim(Vec3(1.0F, 0.0F, 0.0F), 1);
    CHECK((scene.sink.lastRpc == 0 && scene.sink.submitted == 3));
}

// 로컬로 도는 본문은 자기 호출의 문맥을 본다.
TEST(NetRpc_LocalBodiesRunInsideTheirContext) {
    SystemAllocator allocator;
    Scene scene(allocator);
    SeenCall seen;
    scene.model->hook = &SeenCall::Hook;
    scene.model->hookUser = &seen;
    CHECK(detail::RpcScope::Current() == nullptr);
    scene.model->SendRequestAim(Vec3(1.0F, 0.0F, 0.0F), 1);
    REQUIRE(seen.found);
    CHECK((seen.call.registry == &scene.registry && seen.call.object == scene.root.Handle()));
    CHECK((seen.call.target == RpcTarget::Server && !seen.call.fromNetwork));
    CHECK((seen.call.connection == 0 && seen.call.serverTick == 0 && seen.call.caller.IsNull()));
    CHECK(detail::RpcScope::Current() == nullptr);

    // 세션이 있으면 지금 tick을 안다.
    scene.Attach();
    scene.sink.route = RpcRoute::Local;
    scene.sink.tick = 77;
    scene.model->SendPlayHit(scene.model->hit, ReplicatedStance::Stand, scene.model->marks, {});
    CHECK((seen.call.target == RpcTarget::AllClients && seen.call.serverTick == 77));
    // 직접 부르면 보통의 함수 호출이다.
    scene.model->RequestAim(Vec3(1.0F, 0.0F, 0.0F), 1);
    CHECK(!seen.found);
}

TEST(NetRpc_NestedCallsRestoreTheOuterContext) {
    SystemAllocator allocator;
    Scene scene(allocator);
    struct Nest {
        SeenCall before;
        SeenCall inside;
        SeenCall after;
        uint32 depth = 0;
    } nest;
    scene.model->hookUser = &nest;
    scene.model->hook = [](RpcModel& model, void* user) noexcept {
        Nest& state = *static_cast<Nest*>(user);
        if (state.depth++ != 0) {
            state.inside.Look();
            return;
        }

        state.before.Look();
        static_cast<RpcModelChild&>(model).SendShowText("inner", model.title);
        state.after.Look();
    };
    // 네트워크로 온 호출의 본문이 다른 RPC를 부른다.
    detail::RpcCall received;
    received.registry = &scene.registry;
    received.object = scene.root.Handle();
    received.fromNetwork = true;
    received.connection = 9;
    received.serverTick = 41;
    {
        const detail::RpcScope scope(received);
        scene.model->RequestAim(Vec3(1.0F, 0.0F, 0.0F), 1);
    }

    REQUIRE(nest.depth == 2);
    CHECK((nest.before.call.fromNetwork && nest.before.call.connection == 9));
    CHECK((!nest.inside.call.fromNetwork && nest.inside.call.connection == 0));
    CHECK(nest.inside.call.target == RpcTarget::OwnerClient);
    CHECK((nest.after.call.fromNetwork && nest.after.call.serverTick == 41));
    CHECK(detail::RpcScope::Current() == nullptr);
}

// 본문이 자기 객체를 없애도 보내는 함수는 돌아온다.
TEST(NetRpc_BodiesMayDestroyTheirObject) {
    SystemAllocator allocator;
    Scene scene(allocator);
    struct Ending {
        Scene* scene = nullptr;
        bool requested = false;
    } ending{&scene};
    scene.model->hookUser = &ending;
    scene.model->hook = [](RpcModel&, void* user) noexcept {
        Ending& state = *static_cast<Ending*>(user);
        state.requested =
            state.scene->registry.RequestDestroy(state.scene->access, state.scene->root.Handle())
                .IsOk();
    };
    scene.model->SendBoost();
    CHECK((ending.requested && detail::RpcScope::Current() == nullptr));
    // 파괴를 요청한 객체의 호출도 갈래를 묻는다. 버릴지는 받는 쪽이 정한다.
    scene.model->hook = nullptr;
    scene.Attach();
    scene.sink.route = RpcRoute::Dropped;
    scene.model->SendBoost();
    CHECK(scene.sink.routed == 1);
}

// 생성자 안처럼 아직 Registry에 없는 객체의 호출은 버린다.
TEST(NetRpc_ObjectsOutsideARegistryDropTheirCalls) {
    SystemAllocator allocator;
    Scene scene(allocator);
    scene.Attach();
    RpcModel loose(allocator);
    loose.SendRequestAim(Vec3(1.0F, 0.0F, 0.0F), 1);
    loose.SendShowText("words", loose.title);
    CHECK((loose.calls == 0 && scene.sink.routed == 0 && scene.registry.DroppedRpcs() == 0));
}

TEST(NetRpc_ValidatorsSeeTheFrame) {
    SystemAllocator allocator;
    Scene scene(allocator);
    auto lease = scene.types.Acquire(TypeIdOf<RpcModelChild>());
    REQUIRE(lease);
    const uint32 number = scene.Number("RequestAim");
    FunctionCall call(allocator, FunctionHandle(Move(lease.Value().Clone().Value()),
                                                lease.Value().NetRpcAt(number),
                                                lease.Value().NetRpcOps(number)));
    CHECK(call.Validate(scene.registry, scene.access, scene.root.Handle()).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(call.ArgumentSlot(0) == nullptr);
    REQUIRE(call.Prepare());
    auto* direction = static_cast<Vec3*>(call.ArgumentSlot(0));
    auto* power = static_cast<int32*>(call.ArgumentSlot(1));
    REQUIRE((direction != nullptr && power != nullptr && call.ArgumentSlot(2) == nullptr));
    *direction = Vec3(1.0F, 0.0F, 0.0F);
    *power = 50;
    const auto allows = [&]() noexcept {
        auto answer = call.Validate(scene.registry, scene.access, scene.root.Handle());
        CHECK(answer);
        return answer && answer.Value();
    };
    CHECK(allows());
    *power = 51;
    CHECK(!allows());
    *power = 50;
    direction->x = -1.0F;
    CHECK(!allows());
    direction->x = 0.0F;
    scene.model->allowed = false;
    CHECK(!allows());
    // 검증은 본문을 돌리지 않고, 본문은 검증을 묻지 않는다.
    CHECK(scene.model->calls == 0);
    REQUIRE(call.Invoke(scene.registry, scene.access, scene.root.Handle()));
    CHECK((scene.model->calls == 1 && scene.model->lastPower == 50));
    CHECK(call.Validate(scene.registry, scene.access, {}).Error() == ErrorCode::InvalidArgument);

    // 검증 함수가 없으면 참이다.
    const uint32 plain = scene.Number("Boost");
    FunctionCall boost(allocator, FunctionHandle(Move(lease.Value().Clone().Value()),
                                                 lease.Value().NetRpcAt(plain),
                                                 lease.Value().NetRpcOps(plain)));
    REQUIRE(boost.Prepare());
    auto answer = boost.Validate(scene.registry, scene.access, scene.root.Handle());
    CHECK((answer && answer.Value()));
}

// 메타 컴파일러를 거치지 않는 등록도 같은 규칙을 지킨다.
TEST(NetRpc_RegistrationRejectsBrokenTables) {
    struct Case {
        const char* name;
        void (*apply)(FunctionSchema& function, FunctionNetMeta& net, FieldNetMeta& parameter,
                      RuntimeFunctionOps& ops) noexcept;
    };

    const Case cases[] = {
        {"unknown target",
         [](FunctionSchema&, FunctionNetMeta& net, FieldNetMeta&, RuntimeFunctionOps&) noexcept {
             net.target = static_cast<RpcTarget>(9);
         }},
        {"skip owner on a server RPC", [](FunctionSchema&, FunctionNetMeta& net, FieldNetMeta&,
                                          RuntimeFunctionOps&) noexcept { net.skipOwner = true; }},
        {"rate limit on a client RPC",
         [](FunctionSchema&, FunctionNetMeta& net, FieldNetMeta&,
            RuntimeFunctionOps& ops) noexcept {
             net.target = RpcTarget::OwnerClient;
             ops.validate = nullptr;
         }},
        {"validator on a client RPC",
         [](FunctionSchema&, FunctionNetMeta& net, FieldNetMeta&, RuntimeFunctionOps&) noexcept {
             net.target = RpcTarget::OwnerClient;
             net.rateLimit = 0.0;
             net.burst = 0;
         }},
        {"negative rate", [](FunctionSchema&, FunctionNetMeta& net, FieldNetMeta&,
                             RuntimeFunctionOps&) noexcept { net.rateLimit = -1.0; }},
        {"burst without a rate", [](FunctionSchema&, FunctionNetMeta& net, FieldNetMeta&,
                                    RuntimeFunctionOps&) noexcept { net.rateLimit = 0.0; }},
        {"const function",
         [](FunctionSchema& function, FunctionNetMeta&, FieldNetMeta&,
            RuntimeFunctionOps&) noexcept {
             function.flags = static_cast<uint32>(FunctionFlags::Const);
         }},
        {"specifiers on the result",
         [](FunctionSchema& function, FunctionNetMeta&, FieldNetMeta& parameter,
            RuntimeFunctionOps&) noexcept { function.result.net = &parameter; }},
        {"replicated parameter", [](FunctionSchema&, FunctionNetMeta&, FieldNetMeta& parameter,
                                    RuntimeFunctionOps&) noexcept { parameter.predicted = true; }},
        {"broken parameter", [](FunctionSchema&, FunctionNetMeta&, FieldNetMeta& parameter,
                                RuntimeFunctionOps&) noexcept { parameter.precision = -1.0; }},
        {"parameter specifiers without an RPC",
         [](FunctionSchema& function, FunctionNetMeta&, FieldNetMeta&,
            RuntimeFunctionOps& ops) noexcept {
             function.net = nullptr;
             ops.validate = nullptr;
         }},
        {"validator without an RPC",
         [](FunctionSchema& function, FunctionNetMeta&, FieldNetMeta&,
            RuntimeFunctionOps&) noexcept {
             function.net = nullptr;
             function.parameters = {};
         }},
        {"nothing wrong",
         [](FunctionSchema&, FunctionNetMeta&, FieldNetMeta&, RuntimeFunctionOps&) noexcept {}}};
    // RpcModel의 RequestAim만 남긴 등록이다.
    const FunctionSchema& aim = GeneratedType<RpcModel>::Schema().functions[0];
    REQUIRE((NameOf(aim) == StringView("RequestAim") && aim.parameters.Size() == 2));
    for (const Case& test : cases) {
        SystemAllocator allocator;
        TypeRegistry types(allocator);
        FunctionSchema function = aim;
        FunctionNetMeta net = *aim.net;
        FieldNetMeta parameterNet = *aim.parameters[0].net;
        ParameterSchema parameters[] = {aim.parameters[0], aim.parameters[1]};
        parameters[0].net = &parameterNet;
        function.net = &net;
        function.parameters = Span<const ParameterSchema>(parameters);
        RuntimeTypeOps ops = GeneratedType<RpcModel>::Ops();
        RuntimeFunctionOps functionOps = ops.functions[0];
        REQUIRE(functionOps.functionId == aim.id);
        test.apply(function, net, parameterNet, functionOps);
        functionOps.parameters = functionOps.parameters.Slice(0, function.parameters.Size());
        TypeSchema schema = GeneratedType<RpcModel>::Schema();
        schema.functions = Span<const FunctionSchema>(&function, 1);
        ops.functions = Span<const RuntimeFunctionOps>(&functionOps, 1);
        auto token = types.Register(schema, Move(ops));
        const bool expected = StringView(test.name) == StringView("nothing wrong");
        if (static_cast<bool>(token) != expected) {
            printf("  case: %s\n", test.name);
        }

        CHECK(static_cast<bool>(token) == expected);
        CHECK((token || token.Error() == ErrorCode::InvalidArgument));
    }
}

// 상한은 물려받은 것까지 센다. 번호는 많아도 ID로 찾는다.
TEST(NetRpc_ATypeHoldsALimitedNumber) {
    SystemAllocator allocator;
    const FunctionSchema& boost = GeneratedType<RpcModelChild>::Schema().functions[0];
    REQUIRE(NameOf(boost) == StringView("Boost"));
    const RuntimeFunctionOps boostOps = GeneratedType<RpcModelChild>::Ops().functions[0];
    constexpr uint32 Inherited = 3;
    for (const uint32 added : {MaxTypeRpcs - Inherited, MaxTypeRpcs - Inherited + 1}) {
        TypeRegistry types(allocator);
        REQUIRE(GeneratedType<RpcModel>::Register(types));
        Array<String> names(allocator);
        Array<FunctionSchema> functions(allocator);
        Array<RuntimeFunctionOps> functionOps(allocator);
        REQUIRE(names.TryReserve(added));
        for (uint32 index = 0; index < added; ++index) {
            StringBuilder<32> name(allocator);
            name.AppendFormat("Boost{}", index);
            REQUIRE(names.TryPushBack(String(allocator)));
            REQUIRE(names[index].TryAssign(name.View()));
            FunctionSchema function = boost;
            // 뒤의 것이 작은 ID를 갖는다.
            function.id = Guid{0x5250430000000000ull + added - index, 7};
            function.name =
                Span<const char>(names[index].View().Data(), names[index].View().ByteCount());
            RuntimeFunctionOps ops = boostOps;
            ops.functionId = function.id;
            REQUIRE((functions.TryPushBack(function) && functionOps.TryPushBack(ops)));
        }

        TypeSchema schema = GeneratedType<RpcModelChild>::Schema();
        schema.functions = functions.View();
        RuntimeTypeOps ops = GeneratedType<RpcModelChild>::Ops();
        ops.functions = functionOps.View();
        auto token = types.Register(schema, Move(ops));
        if (added + Inherited > MaxTypeRpcs) {
            CHECK((!token && token.Error() == ErrorCode::InvalidArgument));
            continue;
        }

        REQUIRE(token);
        auto lease = types.Acquire(schema.id);
        REQUIRE(lease);
        REQUIRE(lease.Value().NetRpcCount() == MaxTypeRpcs);
        for (uint32 number = 0; number < MaxTypeRpcs; ++number) {
            const FunctionSchema& function = lease.Value().NetRpcAt(number);
            CHECK(lease.Value().NetRpcIndex(function.id) == number);
            CHECK((number < Inherited || NameOf(function) == names[number - Inherited].View()));
        }
    }
}

} // namespace net_rpc_tests_file
