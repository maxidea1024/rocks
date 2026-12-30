#include <ReflectionTestFixtures/InterfaceFixture.generated.h>
#include <Core/Memory/SystemAllocator.h>
#include <Object/FunctionCall.h>
#include <Object/Interface.h>
#include <Object/ObjectRegistry.h>
#include <Object/TypeRegistry.h>
#include <TestSupport/Test.h>

// interface 함수 시험이다(Docs/Design/InterfaceReflection.ko.md IF1c — IR-D3·IR-D7·8절): 생성
// 코드의 slot(interface 사슬의 펼친 함수 ID — 파생이 override를 리플렉션해도 같다), 조회 순서
// (클래스 override가 interface 함수를 가림·구현 표·interface 타입 직접), interface FunctionId
// 호출이 C++ 구현·기반 클래스 구현·파생 override·기본 본문에 닿음, Result 실패 코드, 미구현
// TypeMismatch, 파괴 요청 뒤 오류. 수동 스키마로 interface 함수 등록 거부(금지
// flag·EditorOnly·ScriptOverridable·사슬 겹침)와 slot 거부를 본다.
using namespace rocks;
using reflection_fixture::IFixtureRanked;
using reflection_fixture::IFixtureScored;
using reflection_fixture::InterfaceFree;
using reflection_fixture::ScoreKeeper;
using reflection_fixture::ScoreKeeperChild;

namespace interface_function_tests_file {

namespace {

// 시험 하나의 Registry와 fixture 등록이다.
struct Fixture {
    explicit Fixture(Allocator& allocator) noexcept
        : types(allocator), registry(allocator, types, {0x49465543, 1}) {
    }

    bool Start() noexcept {
        return GeneratedType<IFixtureScored>::Register(types) &&
               GeneratedType<IFixtureRanked>::Register(types) &&
               GeneratedType<ScoreKeeper>::Register(types) &&
               GeneratedType<ScoreKeeperChild>::Register(types) &&
               GeneratedType<InterfaceFree>::Register(types);
    }

    template <class T>
    RootRef<T> Make() noexcept {
        auto created = registry.NewObject<T>(access, TypeIdOf<T>(), {}, {});
        return created ? Move(created.Value()) : RootRef<T>();
    }

    // type에서 이름으로 찾은 함수를 target에 부르고 int32 결과를 돌려준다(호출 오류는 그 코드).
    Result<int32> Call(TypeId type, const char* name, ObjectHandle target, Allocator& allocator,
                       const int32* argument = nullptr) noexcept {
        auto function = types.FindFunctionByName(type, name);
        if (!function) {
            return Result<int32>::Failure(function.Error());
        }

        FunctionCall call(allocator, Move(function.Value()));
        if (auto prepared = call.Prepare(); !prepared) {
            return Result<int32>::Failure(prepared.Error());
        }

        if (argument != nullptr) {
            if (auto set = call.SetArgumentValue<int32>(0, *argument); !set) {
                return Result<int32>::Failure(set.Error());
            }
        }

        if (auto invoked = call.Invoke(registry, access, target); !invoked) {
            return Result<int32>::Failure(invoked.Error());
        }

        if (call.FunctionError() != ErrorCode::None) {
            return Result<int32>::Failure(call.FunctionError());
        }

        const int32* value = call.ResultValue<int32>();
        return value ? Result<int32>::Success(*value)
                     : Result<int32>::Failure(ErrorCode::InvalidArgument);
    }

    TypeRegistry types;
    ObjectRegistry registry;
    ObjectAccessContext access = registry.OwnerAccess();
};

Guid FunctionIdOf(TypeRegistry& types, TypeId type, const char* name) noexcept {
    auto function = types.FindFunctionByName(type, name);
    return function ? function.Value().Schema().id : Guid{};
}

} // namespace

// slot은 interface 사슬의 펼친 함수 ID다(뿌리부터 선언 순서). 파생이 override를 리플렉션해도 base
// 표와 같다. 조회: interface 타입은 interface 사슬, 클래스는 클래스 함수(리플렉션 override) 먼저,
// 그 뒤 구현 표.
TEST(InterfaceFunction_SlotsAndLookup) {
    SystemAllocator allocator;
    {
        Fixture fixture(allocator);
        REQUIRE(fixture.Start());
        TypeRegistry& types = fixture.types;
        const Guid score = FunctionIdOf(types, TypeIdOf<IFixtureScored>(), "Score");
        const Guid peek = FunctionIdOf(types, TypeIdOf<IFixtureScored>(), "Peek");
        const Guid spend = FunctionIdOf(types, TypeIdOf<IFixtureScored>(), "Spend");
        const Guid rank = FunctionIdOf(types, TypeIdOf<IFixtureRanked>(), "Rank");
        REQUIRE(score != Guid{});
        REQUIRE(peek != Guid{});
        REQUIRE(spend != Guid{});
        REQUIRE(rank != Guid{});
        // interface 타입 조회는 base interface 사슬도 걷는다.
        CHECK(FunctionIdOf(types, TypeIdOf<IFixtureRanked>(), "Peek") == peek);

        auto keeper = types.Acquire(TypeIdOf<ScoreKeeper>());
        REQUIRE(keeper);
        const Span<const InterfaceImplSchema> table = keeper.Value().Schema().interfaces;
        REQUIRE(table.Size() == 2);
        CHECK(table[0].interfaceType == TypeIdOf<IFixtureScored>());
        REQUIRE(table[0].slots.Size() == 3);
        CHECK(table[0].slots[0] == score);
        CHECK(table[0].slots[1] == peek);
        CHECK(table[0].slots[2] == spend);
        REQUIRE(table[1].slots.Size() == 4);
        CHECK(table[1].slots[3] == rank);

        auto child = types.Acquire(TypeIdOf<ScoreKeeperChild>());
        REQUIRE(child);
        const Span<const InterfaceImplSchema> derived = child.Value().Schema().interfaces;
        REQUIRE(derived.Size() == 2);
        for (usize slot = 0; slot < 3; ++slot) {
            CHECK(derived[0].slots[slot] == table[0].slots[slot]);
        }

        // 클래스의 리플렉션 override가 같은 이름 interface 함수를 가린다(ScoreKeeper::Score).
        auto keeperScore = types.FindFunctionByName(TypeIdOf<ScoreKeeper>(), "Score");
        REQUIRE(keeperScore);
        CHECK(keeperScore.Value().Schema().id != score);
        CHECK(keeperScore.Value().Owner().Id() == TypeIdOf<ScoreKeeper>());
        // 리플렉션하지 않은 override는 interface 함수가 잡힌다(소유 lease는 interface).
        auto keeperRank = types.FindFunctionByName(TypeIdOf<ScoreKeeper>(), "rank");
        REQUIRE(keeperRank);
        CHECK(keeperRank.Value().Schema().id == rank);
        CHECK(keeperRank.Value().Owner().Id() == TypeIdOf<IFixtureRanked>());
        CHECK(keeperRank.Value().Owner().Kind() == TypeKind::Interface);
        auto byId = types.FindFunction(TypeIdOf<ScoreKeeperChild>(), peek);
        REQUIRE(byId);
        CHECK(byId.Value().Owner().Id() == TypeIdOf<IFixtureScored>());
        CHECK(types.FindFunctionByName(TypeIdOf<InterfaceFree>(), "Peek").Error() ==
              ErrorCode::NotFound);
    }
    CHECK(allocator.Stats().liveAllocations == 0);
}

// interface FunctionId 호출은 실제 객체의 구현에 닿는다: 리플렉션 override(Score), 기본
// 본문(Peek), 기반 클래스 구현(child의 Score), 파생 override(child의 Rank·Spend). Result 실패는
// FunctionError, 미구현 객체는 TypeMismatch, 파괴 요청 뒤는 대상 해석 오류다.
TEST(InterfaceFunction_CallsDispatchToImplementations) {
    SystemAllocator allocator;
    {
        Fixture fixture(allocator);
        REQUIRE(fixture.Start());
        RootRef<ScoreKeeper> keeper = fixture.Make<ScoreKeeper>();
        RootRef<ScoreKeeperChild> child = fixture.Make<ScoreKeeperChild>();
        RootRef<InterfaceFree> free = fixture.Make<InterfaceFree>();
        REQUIRE(keeper.Handle() != ObjectHandle{});
        REQUIRE(child.Handle() != ObjectHandle{});
        REQUIRE(free.Handle() != ObjectHandle{});
        const TypeId scored = TypeIdOf<IFixtureScored>();
        const TypeId ranked = TypeIdOf<IFixtureRanked>();

        const int32 ten = 10;
        auto scoredKeeper = fixture.Call(scored, "Score", keeper.Handle(), allocator, &ten);
        REQUIRE(scoredKeeper);
        CHECK(scoredKeeper.Value() == 10);
        auto peek = fixture.Call(scored, "Peek", keeper.Handle(), allocator);
        REQUIRE(peek);
        CHECK(peek.Value() == -1);
        auto rank = fixture.Call(ranked, "Rank", keeper.Handle(), allocator);
        REQUIRE(rank);
        CHECK(rank.Value() == 1);
        const int32 three = 3;
        auto spent = fixture.Call(scored, "Spend", keeper.Handle(), allocator, &three);
        REQUIRE(spent);
        CHECK(spent.Value() == 7);
        const int32 hundred = 100;
        CHECK(fixture.Call(scored, "Spend", keeper.Handle(), allocator, &hundred).Error() ==
              ErrorCode::Overflow);

        // 기반 클래스가 구현한 객체(child)에도 같은 interface 함수가 닿고, 파생 override가 이긴다.
        auto childScore = fixture.Call(scored, "Score", child.Handle(), allocator, &ten);
        REQUIRE(childScore);
        CHECK(childScore.Value() == 10);
        auto childRank = fixture.Call(ranked, "Rank", child.Handle(), allocator);
        REQUIRE(childRank);
        CHECK(childRank.Value() == 99);
        auto childSpend = fixture.Call(scored, "Spend", child.Handle(), allocator, &three);
        REQUIRE(childSpend);
        CHECK(childSpend.Value() == 4);

        // 구현하지 않은 객체는 TypeMismatch다. 쓰기 함수도 읽기로 먼저 확인하므로 미구현 객체의
        // 변경 표지가 오르지 않는다.
        CHECK(fixture.Call(scored, "Peek", free.Handle(), allocator).Error() ==
              ErrorCode::TypeMismatch);
        auto before = fixture.registry.MutationStamp(fixture.access, free.Handle());
        REQUIRE(before);
        CHECK(fixture.Call(scored, "Score", free.Handle(), allocator, &ten).Error() ==
              ErrorCode::TypeMismatch);
        auto after = fixture.registry.MutationStamp(fixture.access, free.Handle());
        REQUIRE(after);
        CHECK(after.Value() == before.Value());

        // encode 고정 중에는 쓰기 함수가 Busy이고 Const 함수는 부를 수 있다(클래스 함수와 같은 대상
        // 해석 오류).
        {
            auto pin = fixture.registry.PinForEncode(fixture.access, child.Handle());
            REQUIRE(pin);
            CHECK(fixture.Call(scored, "Score", child.Handle(), allocator, &ten).Error() ==
                  ErrorCode::Busy);
            auto pinnedRank = fixture.Call(ranked, "Rank", child.Handle(), allocator);
            REQUIRE(pinnedRank);
            CHECK(pinnedRank.Value() == 99);
        }

        // 파괴 요청 뒤는 대상 해석 오류다.
        REQUIRE(fixture.registry.RequestDestroy(fixture.access, keeper.Handle()));
        CHECK(!fixture.Call(scored, "Peek", keeper.Handle(), allocator));
    }
    CHECK(allocator.Stats().liveAllocations == 0);
}

namespace {

struct IManual {
    virtual void Act() noexcept = 0;

protected:
    ~IManual() = default;
};

struct IManualChild : IManual {
protected:
    ~IManualChild() = default;
};

constexpr uint64 Domain = 0x49464e43ULL;
constexpr TypeId ManualId{Domain, 1};
constexpr TypeId ManualChildId{Domain, 2};
constexpr TypeId ManualUserId{Domain, 3};
constexpr Guid ActId{Domain, 10};
constexpr Guid OtherId{Domain, 11};
constexpr char ManualName[] = "IManual";
constexpr char ActName[] = "Act";

struct ManualUser final : Object, IManualChild {
    void Act() noexcept override {
    }

    void Trace(TraceVisitor&) const noexcept {
    }
};

Result<void> ConstructNothing(void*, Allocator&) noexcept {
    return Result<void>::Success();
}

void DestroyNothing(void*) noexcept {
}

Result<void> InvokeNothing(ObjectRegistry&, const ObjectAccessContext&, ObjectHandle,
                           void*) noexcept {
    return Result<void>::Success();
}

FunctionSchema ManualFunction(Guid id, uint32 flags = 0) noexcept {
    FunctionSchema function;
    function.id = id;
    function.name = {ActName, sizeof(ActName) - 1};
    function.flags = flags;
    function.frameSize = 1;
    function.frameAlignment = 1;
    return function;
}

RuntimeFunctionOps ManualOps(Guid id) noexcept {
    RuntimeFunctionOps ops;
    ops.functionId = id;
    ops.construct = &ConstructNothing;
    ops.destroy = &DestroyNothing;
    ops.invoke = &InvokeNothing;
    return ops;
}

TypeSchema ManualInterface(TypeId id, Span<const FunctionSchema> functions, TypeId base = {},
                           uint32 flags = 0) noexcept {
    TypeSchema schema;
    schema.id = id;
    schema.name = {ManualName, sizeof(ManualName) - 1};
    schema.baseType = base;
    schema.flags = flags;
    schema.functions = functions;
    return schema;
}

template <class I>
RuntimeInterfaceOps ManualInterfaceOps(Span<const RuntimeFunctionOps> functions,
                                       const void* base = nullptr) noexcept {
    RuntimeInterfaceOps ops;
    ops.nativeType = NativeTypeKey<I>();
    ops.nativeBaseType = base;
    ops.functions = functions;
    return ops;
}

} // namespace

// 수동 interface 함수 등록의 거부: Static·Notify·ScriptOverridable·ScriptAbstract flag(스크립트
// 구현은 IF3 slot 표 — ScriptRuntime 40-EI10-Plan e10-D1), EditorOnly가 아닌 interface의 EditorOnly
// 함수, 연산 수 불일치는 InvalidArgument, base interface 사슬과 ID·이름이 겹치면
// AlreadyExists. 구현 항목의 slot이 interface 함수 ID가 아니면 InvalidArgument다.
TEST(InterfaceFunction_RegistrationRejections) {
    SystemAllocator allocator;
    {
        TypeRegistry types(allocator);
        const RuntimeFunctionOps ops[] = {ManualOps(ActId)};
        const auto reject = [&](const FunctionSchema& function, const RuntimeFunctionOps& op,
                                uint32 interfaceFlags = 0) noexcept {
            const FunctionSchema functions[] = {function};
            const RuntimeFunctionOps functionOps[] = {op};
            auto registered =
                types.RegisterInterface(ManualInterface(ManualId, functions, {}, interfaceFlags),
                                        ManualInterfaceOps<IManual>(functionOps));
            return registered ? ErrorCode::None : registered.Error();
        };

        CHECK(reject(ManualFunction(ActId, static_cast<uint32>(FunctionFlags::Static)), ops[0]) ==
              ErrorCode::InvalidArgument);
        CHECK(reject(ManualFunction(ActId, static_cast<uint32>(FunctionFlags::Notify)), ops[0]) ==
              ErrorCode::InvalidArgument);
        CHECK(reject(ManualFunction(ActId, static_cast<uint32>(FunctionFlags::EditorOnly)),
                     ops[0]) == ErrorCode::InvalidArgument);
        CHECK(reject(ManualFunction(ActId, static_cast<uint32>(FunctionFlags::ScriptOverridable)),
                     ops[0]) == ErrorCode::InvalidArgument);
        CHECK(reject(ManualFunction(ActId, static_cast<uint32>(FunctionFlags::ScriptOverridable) |
                                               static_cast<uint32>(FunctionFlags::ScriptAbstract)),
                     ops[0]) == ErrorCode::InvalidArgument);
        // interface의 함수는 RPC가 될 수 없다(Docs/Design/GameNetworking 8.10절).
        const FunctionNetMeta net{.target = RpcTarget::Server, .reliable = true};
        FunctionSchema rpc = ManualFunction(ActId);
        rpc.net = &net;
        CHECK(reject(rpc, ops[0]) == ErrorCode::InvalidArgument);
        {
            const FunctionSchema functions[] = {ManualFunction(ActId)};
            CHECK(types
                      .RegisterInterface(ManualInterface(ManualId, functions),
                                         ManualInterfaceOps<IManual>({}))
                      .Error() == ErrorCode::InvalidArgument);
        }

        // EditorOnly interface는 EditorOnly 함수를 가질 수 있다.
        {
            TypeRegistry editor(allocator);
            const FunctionSchema functions[] = {
                ManualFunction(ActId, static_cast<uint32>(FunctionFlags::EditorOnly))};
            REQUIRE(editor.RegisterInterface(
                ManualInterface(ManualId, functions, {},
                                static_cast<uint32>(TypeFlags::EditorOnly)),
                ManualInterfaceOps<IManual>(ops)));
            REQUIRE(editor.Shutdown());
        }

        const FunctionSchema functions[] = {ManualFunction(ActId)};
        auto base = types.RegisterInterface(ManualInterface(ManualId, functions),
                                            ManualInterfaceOps<IManual>(ops));
        REQUIRE(base);
        // base interface의 함수를 다시 리플렉션할 수 없다(같은 이름 — 다른 ID).
        {
            const FunctionSchema again[] = {ManualFunction(OtherId)};
            const RuntimeFunctionOps againOps[] = {ManualOps(OtherId)};
            CHECK(types
                      .RegisterInterface(
                          ManualInterface(ManualChildId, again, ManualId),
                          ManualInterfaceOps<IManualChild>(againOps, NativeTypeKey<IManual>()))
                      .Error() == ErrorCode::AlreadyExists);
        }

        auto child =
            types.RegisterInterface(ManualInterface(ManualChildId, {}, ManualId),
                                    ManualInterfaceOps<IManualChild>({}, NativeTypeKey<IManual>()));
        REQUIRE(child);

        // 구현 항목의 slot은 interface 사슬의 펼친 함수 ID다(IManual::Act 하나).
        const int32 manualOffset = detail::InterfaceThisOffset<ManualUser, IManual>();
        const int32 childOffset = detail::InterfaceThisOffset<ManualUser, IManualChild>();
        const Guid wrong[] = {OtherId};
        const Guid right[] = {ActId};
        const auto implement = [&](Span<const Guid> slots) noexcept {
            const InterfaceImplSchema table[] = {{ManualId, manualOffset, slots, 0},
                                                 {ManualChildId, childOffset, slots, 0}};
            TypeSchema schema;
            schema.id = ManualUserId;
            schema.interfaces = table;
            auto registered = types.Register(schema, MakeRuntimeTypeOps<ManualUser>());
            return registered ? ErrorCode::None : registered.Error();
        };

        CHECK(implement(wrong) == ErrorCode::InvalidArgument);
        CHECK(implement({}) == ErrorCode::InvalidArgument);
        CHECK(implement(right) == ErrorCode::None);
        REQUIRE(types.Shutdown());
    }
    CHECK(allocator.Stats().liveAllocations == 0);
}

} // namespace interface_function_tests_file
