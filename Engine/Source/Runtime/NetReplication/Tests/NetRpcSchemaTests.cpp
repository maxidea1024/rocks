#include "NetValueTestSupport.h"

#include <ReflectionTestFixtures/ReplicatedFixture.generated.h>
#include <ReflectionTestFixtures/RpcFixture.generated.h>
#include <Base/InitializerList.h>
#include <CoreTypeBindings/CoreTypeBindings.module.generated.h>
#include <Core/Memory/SystemAllocator.h>
#include <NetBase/NetBitReader.h>
#include <NetBase/NetBitWriter.h>
#include <NetReplication/NetTypeSchema.h>
#include <Object/ContainerValueOps.h>
#include <Object/FunctionCall.h>
#include <Object/NetContainers.h>
#include <Object/ObjectRegistry.h>
#include <Object/TypeRegistry.h>
#include <TestSupport/NFailAllocator.h>

// RPC의 인자 schema와 해시의 시험이다(Docs/Design/GameNetworking 8.13절).
namespace rocks::net::test {
namespace net_rpc_schema_tests_file {

using reflection_fixture::ReplicatedHit;
using reflection_fixture::ReplicatedStance;
using reflection_fixture::RpcModel;
using reflection_fixture::RpcModelChild;

constexpr usize NoRpc = ~usize{0};
constexpr usize ModelRpcs = 3;
constexpr usize MostParameters = 4;

// RpcModel의 등록을 시험이 고칠 수 있게 옮겨 담은 것이다. 등록이 깊게 복사하므로 등록한 뒤 버려도
// 된다.
struct ModelParts {
    ModelParts() noexcept
        : schema(GeneratedType<RpcModel>::Schema()), ops(GeneratedType<RpcModel>::Ops()) {
        REQUIRE((schema.functions.Size() == ModelRpcs && ops.functions.Size() == ModelRpcs));
        for (usize index = 0; index < ModelRpcs; ++index) {
            functions[index] = schema.functions[index];
            functionOps[index] = ops.functions[index];
            REQUIRE(functionOps[index].functionId == functions[index].id);
            nets[index] = *functions[index].net;
            functions[index].net = &nets[index];
            const Span<const ParameterSchema> own = functions[index].parameters;
            REQUIRE(own.Size() <= MostParameters);
            for (usize at = 0; at < own.Size(); ++at) {
                parameters[index][at] = own[at];
                parameterOps[index][at] = functionOps[index].parameters[at];
                if (own[at].net != nullptr) {
                    parameterNets[index][at] = *own[at].net;
                    parameters[index][at].net = &parameterNets[index][at];
                }
            }

            functions[index].parameters =
                Span<const ParameterSchema>(parameters[index], own.Size());
            functionOps[index].parameters =
                Span<const RuntimeParameterOps>(parameterOps[index], own.Size());
        }

        schema.functions = Span<const FunctionSchema>(functions);
        ops.functions = Span<const RuntimeFunctionOps>(functionOps);
    }

    // 안의 표가 서로를 가리킨다.
    ModelParts(const ModelParts&) = delete;
    ModelParts& operator=(const ModelParts&) = delete;

    usize Find(StringView name) const noexcept {
        for (usize index = 0; index < ModelRpcs; ++index) {
            if (StringView(functions[index].name.Data(), functions[index].name.Size()) == name) {
                return index;
            }
        }

        CHECK(false);
        return 0;
    }

    TypeSchema schema;
    RuntimeTypeOps ops;
    FunctionSchema functions[ModelRpcs];
    RuntimeFunctionOps functionOps[ModelRpcs];
    FunctionNetMeta nets[ModelRpcs];
    ParameterSchema parameters[ModelRpcs][MostParameters];
    RuntimeParameterOps parameterOps[ModelRpcs][MostParameters];
    FieldNetMeta parameterNets[ModelRpcs][MostParameters];
};

struct Scene {
    Scene() noexcept : types(allocator), bindings(types, allocator) {
        REQUIRE(generated::CoreTypeBindings::RegisterModuleTypes(bindings));
        REQUIRE(GeneratedType<ReplicatedStance>::Register(types));
    }

    // RpcModel까지 등록한 것이다.
    explicit Scene(const ModelParts& parts) noexcept : Scene() {
        REQUIRE(GeneratedType<ReplicatedHit>::Register(types));
        Register(parts);
    }

    void Register(const ModelParts& parts) noexcept {
        RuntimeTypeOps ops = parts.ops;
        REQUIRE(types.Register(parts.schema, Move(ops)));
    }

    template <class T>
    TypeLease Acquire() noexcept {
        auto lease = types.Acquire(TypeIdOf<T>());
        CHECK(lease);
        return Move(lease.Value());
    }

    SystemAllocator allocator;
    TypeRegistry types;
    ModuleRegistration bindings;
};

usize RpcNamed(const NetTypeSchema& type, StringView name) noexcept {
    for (usize number = 0; number < type.Rpcs().Size(); ++number) {
        if (type.Rpcs()[number].Name() == name) {
            return number;
        }
    }

    return NoRpc;
}

// 고친 등록 하나의 해시다.
struct Hashes {
    template <class Change>
    explicit Hashes(Change&& change) noexcept {
        ModelParts parts;
        change(parts);
        Scene scene(parts);
        auto made = NetTypeSchema::TryMake(scene.Acquire<RpcModel>());
        REQUIRE(made);
        const NetTypeSchema& type = *made.Value();
        whole = type.Hash();
        fields = type.Schema().Hash();
        REQUIRE(type.Rpcs().Size() == ModelRpcs);
        for (uint32 number = 0; number < ModelRpcs; ++number) {
            rpcs[number] = type.RpcHash(number);
        }
    }

    // other와 다른 RPC의 수다.
    usize Changed(const Hashes& other) const noexcept {
        usize changed = 0;
        for (usize number = 0; number < ModelRpcs; ++number) {
            changed += rpcs[number] != other.rpcs[number] ? 1U : 0U;
        }

        return changed;
    }

    ContentHash whole{};
    ContentHash fields{};
    uint32 rpcs[ModelRpcs]{};
};

TEST(NetRpcSchema_DescribesEveryArgument) {
    Scene scene{ModelParts()};
    REQUIRE(GeneratedType<RpcModelChild>::Register(scene.types));
    const TypeLease lease = scene.Acquire<RpcModelChild>();
    auto made = NetTypeSchema::TryMake(lease);
    REQUIRE(made);
    const NetTypeSchema& type = *made.Value();
    // 기반의 것이 앞이고 번호가 등록의 것과 같다.
    REQUIRE((type.Rpcs().Size() == ModelRpcs + 1 && lease.NetRpcCount() == ModelRpcs + 1));
    CHECK(RpcNamed(type, "Boost") == ModelRpcs);
    for (uint32 number = 0; number < lease.NetRpcCount(); ++number) {
        const NetRpcSchema& rpc = type.Rpcs()[number];
        CHECK(rpc.function->id == lease.NetRpcAt(number).id);
        CHECK(rpc.arguments->Fields().Size() == rpc.function->parameters.Size());
        // 칸의 자리와 필드의 순서가 같아야 frame의 칸을 바로 읽는다.
        for (usize index = 0; index < rpc.arguments->Fields().Size(); ++index) {
            CHECK(rpc.arguments->Fields()[index].source == index);
        }
    }

    const NetRpcSchema& aim = type.Rpcs()[RpcNamed(type, "RequestAim")];
    CHECK((aim.Net().target == RpcTarget::Server && aim.Net().reliable));
    CHECK((aim.Net().rateLimit == 10.0 && aim.Net().burst == 4));
    CHECK(aim.arguments->FieldNode(0).math == NetMathType::Vec3);
    CHECK(aim.arguments->FieldNode(0).observed.kind == NetEncodingKind::Step);
    CHECK(aim.arguments->FieldNode(1).form == NetValueForm::RangedInteger);
    CHECK(aim.arguments->FieldNode(1).maxBits == 7);

    const NetRpcSchema& show = type.Rpcs()[RpcNamed(type, "ShowText")];
    CHECK((show.Net().target == RpcTarget::OwnerClient && show.Net().reliable));
    // StringView 매개변수도 String으로 나른다.
    CHECK(show.arguments->FieldNode(0).form == show.arguments->FieldNode(1).form);

    const NetRpcSchema& hit = type.Rpcs()[RpcNamed(type, "PlayHit")];
    CHECK((hit.Net().target == RpcTarget::AllClients && !hit.Net().reliable));
    CHECK(hit.Net().skipOwner);
    CHECK((hit.arguments->FieldNode(0).form == NetValueForm::Struct &&
           hit.arguments->FieldNode(0).childCount == 3)); // EditorOnly 멤버는 없다
    CHECK((hit.arguments->FieldNode(1).form == NetValueForm::Enumeration &&
           hit.arguments->FieldNode(1).maxBits == 2));
    CHECK(hit.arguments->FieldNode(2).maxCount == 4);
    CHECK(hit.arguments->FieldNode(3).form == NetValueForm::Object);

    CHECK(type.Rpcs()[ModelRpcs].arguments->Fields().IsEmpty());
    CHECK(type.Rpcs()[ModelRpcs].arguments->StateSize() == 0);
}

// 보내는 쪽 frame의 값이 양자화와 bit를 거쳐 받는 쪽 frame에 닿는다.
TEST(NetRpcSchema_ArgumentsRoundTripBetweenFrames) {
    Scene scene{ModelParts()};
    auto made = NetTypeSchema::TryMake(scene.Acquire<RpcModel>());
    REQUIRE(made);
    const NetTypeSchema& type = *made.Value();
    PlainReferences references;
    const NetValueContext context{.references = &references, .valueAllocator = &scene.allocator};
    for (uint32 number = 0; number < ModelRpcs; ++number) {
        auto sentFunction = type.AcquireRpc(number);
        auto receivedFunction = type.AcquireRpc(number);
        REQUIRE(sentFunction && receivedFunction);
        FunctionCall sent(scene.allocator, Move(sentFunction.Value()));
        FunctionCall received(scene.allocator, Move(receivedFunction.Value()));
        REQUIRE(sent.Prepare() && received.Prepare());
        const ObjectHandle target{.registry = 5, .slot = 6, .generation = 7};
        const StringView name = type.Rpcs()[number].Name();
        if (name == StringView("RequestAim")) {
            *static_cast<Vec3*>(sent.ArgumentSlot(0)) = Vec3(1.004F, -2.0F, 300.25F);
            *static_cast<int32*>(sent.ArgumentSlot(1)) = 42;
        } else if (name == StringView("ShowText")) {
            REQUIRE(static_cast<String*>(sent.ArgumentSlot(0))->TryAssign("words"));
            REQUIRE(static_cast<String*>(sent.ArgumentSlot(1))->TryAssign("heading"));
        } else {
            auto& hit = *static_cast<ReplicatedHit*>(sent.ArgumentSlot(0));
            hit.damage = 900;
            REQUIRE(hit.bones.TryPushBack(uint8{9}));
            *static_cast<ReplicatedStance*>(sent.ArgumentSlot(1)) = ReplicatedStance::Prone;
            REQUIRE(static_cast<Array<int32>*>(sent.ArgumentSlot(2))->TryPushBack(-70000));
            *static_cast<WeakObjectRef<RpcModel>*>(sent.ArgumentSlot(3)) =
                WeakObjectRef<RpcModel>(target);
        }

        const NetSchema& schema = *type.Rpcs()[number].arguments;
        Array<uint64> states[2] = {Array<uint64>(scene.allocator), Array<uint64>(scene.allocator)};
        Span<uint8> bytes[2];
        for (usize side = 0; side < 2; ++side) {
            REQUIRE(states[side].TryResize(schema.StateSize() / sizeof(uint64)));
            bytes[side] =
                Span<uint8>(reinterpret_cast<uint8*>(states[side].Data()), schema.StateSize());
            schema.InitializeState(bytes[side]);
        }

        uint8 wire[512]{};
        NetBitWriter writer{Span<uint8>(wire)};
        for (usize field = 0; field < schema.Fields().Size(); ++field) {
            CHECK(schema.Quantize(field, sent.ArgumentSlot(field), bytes[0], context));
            const usize before = writer.BitPosition();
            schema.Write(field, bytes[0], writer, NetAudience::Observer, context);
            // 시험의 참조 변환은 실제보다 넓게 쓴다.
            CHECK((schema.FieldNode(field).hasObjects ||
                   writer.BitPosition() - before <= schema.FieldNode(field).maxBits));
        }

        CHECK(!writer.HasOverflowed());
        NetBitReader reader(writer.View());
        for (usize field = 0; field < schema.Fields().Size(); ++field) {
            CHECK(schema.Read(field, reader, bytes[1], NetAudience::Observer, context));
            CHECK(schema.Dequantize(field, bytes[1], received.ArgumentSlot(field), context));
        }

        CHECK((!reader.HasFailed() && reader.BitPosition() == writer.BitPosition()));
        if (name == StringView("RequestAim")) {
            const Vec3& aim = *static_cast<const Vec3*>(received.ArgumentSlot(0));
            CHECK((aim.x > 0.99F && aim.x < 1.01F && aim.y == -2.0F));
            CHECK((aim.z > 300.24F && aim.z < 300.26F));
            CHECK(*static_cast<const int32*>(received.ArgumentSlot(1)) == 42);
        } else if (name == StringView("ShowText")) {
            CHECK(static_cast<const String*>(received.ArgumentSlot(0))->View() ==
                  StringView("words"));
            CHECK(static_cast<const String*>(received.ArgumentSlot(1))->View() ==
                  StringView("heading"));
        } else {
            const auto& hit = *static_cast<const ReplicatedHit*>(received.ArgumentSlot(0));
            CHECK((hit.damage == 900 && hit.bones.Size() == 1 && hit.bones[0] == 9));
            CHECK(*static_cast<const ReplicatedStance*>(received.ArgumentSlot(1)) ==
                  ReplicatedStance::Prone);
            const auto& points = *static_cast<const Array<int32>*>(received.ArgumentSlot(2));
            CHECK((points.Size() == 1 && points[0] == -70000));
            CHECK(static_cast<const WeakObjectRef<RpcModel>*>(received.ArgumentSlot(3))->Handle() ==
                  target);
        }

        schema.ReleaseState(bytes[0]);
        schema.ReleaseState(bytes[1]);
    }
}

// 양쪽 빌드가 다르게 읽을 것이 바뀌면 해시가 다르다. 그 RPC만 다르다고 짚는다.
TEST(NetRpcSchema_HashFollowsWhatIsOnTheWire) {
    const Hashes own([](ModelParts&) noexcept {});
    CHECK(!(own.whole == own.fields));
    struct Case {
        const char* name;
        void (*apply)(ModelParts& parts) noexcept;
    };

    const Case cases[] = {
        {"direction",
         [](ModelParts& parts) noexcept {
             parts.nets[parts.Find("ShowText")].target = RpcTarget::AllClients;
         }},
        {"reliability",
         [](ModelParts& parts) noexcept { parts.nets[parts.Find("ShowText")].reliable = false; }},
        {"argument range",
         [](ModelParts& parts) noexcept {
             parts.parameterNets[parts.Find("RequestAim")][1].integerSpan = 200;
         }},
        {"argument precision",
         [](ModelParts& parts) noexcept {
             parts.parameterNets[parts.Find("RequestAim")][0].precision = 0.5;
         }},
        {"argument count",
         [](ModelParts& parts) noexcept {
             parts.parameterNets[parts.Find("PlayHit")][2].maxCount = 5;
         }},
        {"argument name",
         [](ModelParts& parts) noexcept {
             static constexpr char Name[] = "strength";
             parts.parameters[parts.Find("RequestAim")][1].name =
                 Span<const char>(Name, sizeof(Name) - 1);
         }},
        // 형식이 같은 둘의 자리를 바꿨다. 이름만 옮겨 간 것과 같다.
        {"argument order",
         [](ModelParts& parts) noexcept {
             ParameterSchema* const own = parts.parameters[parts.Find("RequestAim")];
             const Span<const char> first = own[0].name;
             own[0].name = own[1].name;
             own[1].name = first;
         }},
        {"function", [](ModelParts& parts) noexcept {
             const usize index = parts.Find("ShowText");
             parts.functions[index].id.low ^= 1;
             parts.functionOps[index].functionId = parts.functions[index].id;
         }}};
    for (const Case& test : cases) {
        const Hashes changed(test.apply);
        CHECK(!(changed.whole == own.whole));
        CHECK((changed.fields == own.fields && changed.Changed(own) == 1));
    }
}

// 함수의 이름과 서버만 쓰는 값은 배치가 아니다. 함수는 안정 ID로 가린다.
TEST(NetRpcSchema_HashIgnoresNamesAndServerSettings) {
    const Hashes own([](ModelParts&) noexcept {});
    const Hashes changed([](ModelParts& parts) noexcept {
        const usize aim = parts.Find("RequestAim");
        parts.nets[aim].rateLimit = 3.0;
        parts.nets[aim].burst = 0;
        parts.functionOps[aim].validate = nullptr;
        parts.nets[parts.Find("PlayHit")].skipOwner = false;
        static constexpr char Tool[] = "TakeAim";
        parts.functions[aim].toolName = Span<const char>(Tool, sizeof(Tool) - 1);
    });
    CHECK((changed.whole == own.whole && changed.Changed(own) == 0));
}

TEST(NetRpcSchema_SaysWhichParameterCannotBeSent) {
    {
        // 인자의 struct가 등록되어 있지 않다.
        Scene scene;
        scene.Register(ModelParts());
        NetSchemaFailure failure;
        auto made = NetTypeSchema::TryMake(scene.Acquire<RpcModel>(), &failure);
        CHECK(!made && made.Error() == ErrorCode::InvalidArgument);
        CHECK((failure.field == StringView("PlayHit") && failure.member == StringView("received")));
        CHECK(StringView(failure.reason).Contains("not registered"));
    }

    {
        // 원소마다 변경을 싣는 컨테이너는 한 번 부르는 인자가 될 수 없다.
        ModelParts parts;
        parts.parameterOps[parts.Find("PlayHit")][2].container =
            rocks::detail::ContainerOpsOf<NetArray<int32>>();
        Scene scene(parts);
        NetSchemaFailure failure;
        auto made = NetTypeSchema::TryMake(scene.Acquire<RpcModel>(), &failure);
        CHECK(!made && made.Error() == ErrorCode::Unsupported);
        CHECK((failure.field == StringView("PlayHit") && failure.member == StringView("points")));
        CHECK(StringView(failure.reason).Contains("NetArray"));
    }

    // 인자의 컨테이너는 필드의 것보다 크게 잡을 수 있다. 64 KiB까지다.
    for (const uint32 count : {10'000U, 17'000U}) {
        ModelParts parts;
        const usize hit = parts.Find("PlayHit");
        parts.parameterNets[hit][2].maxCount = count;
        Scene scene;
        REQUIRE(GeneratedType<ReplicatedHit>::Register(scene.types));
        scene.Register(parts);
        NetSchemaFailure failure;
        auto made = NetTypeSchema::TryMake(scene.Acquire<RpcModel>(), &failure);
        if (count == 10'000) {
            CHECK(made);
            continue;
        }

        CHECK((!made && made.Error() == ErrorCode::CapacityExceeded));
        CHECK((failure.field == StringView("PlayHit") && failure.member == StringView("points")));
        CHECK(StringView(failure.reason).Contains("524288"));
    }
}

TEST(NetRpcSchema_TextShowsEveryRpc) {
    Scene scene{ModelParts()};
    auto made = NetTypeSchema::TryMake(scene.Acquire<RpcModel>());
    REQUIRE(made);
    StringBuilder<> text(scene.allocator);
    REQUIRE(DescribeSchema(*made.Value(), text));
    const StringView view = text.View();
    CHECK(view.StartsWith("RpcModel: 1 fields, 3 RPCs, "));
    CHECK(view.Contains("RequestAim: Server, reliable, at most "));
    CHECK(view.Contains(" bits, 10 per second, 4 at once\n  direction: "));
    CHECK(view.Contains("\n  power: ranged integer, at most 7 bits\n"));
    CHECK(view.Contains("ShowText: OwnerClient, reliable, at most "));
    CHECK(view.Contains("PlayHit: AllClients, unreliable, at most "));
    CHECK(view.Contains(" bits, SkipOwner\n  received: "));
}

TEST(NetRpcSchema_AllocationFailuresLeaveNothingBehind) {
    Scene scene{ModelParts()};
    const TypeLease lease = scene.Acquire<RpcModel>();
    SystemAllocator system;
    rocks::test::NFailAllocator failing(system);
    ScopedNetAllocatorOverride scope(failing);
    bool succeeded = false;
    for (uint32 attempt = 1; attempt < 2000 && !succeeded; ++attempt) {
        failing.FailOnAttempt(attempt);
        auto made = NetTypeSchema::TryMake(lease);
        failing.DisableFailure();
        succeeded = static_cast<bool>(made);
        CHECK(made || made.Error() == ErrorCode::OutOfMemory);
    }

    CHECK(succeeded);
    CHECK(system.Stats().liveAllocations == 0);
}

// 인자로 쓰는 struct는 schema가 사는 동안 등록을 풀 수 없다.
TEST(NetRpcSchema_HoldsTheTypesOfItsArguments) {
    Scene scene;
    auto hit = GeneratedType<ReplicatedHit>::Register(scene.types);
    REQUIRE(hit);
    scene.Register(ModelParts());
    {
        auto made = NetTypeSchema::TryMake(scene.Acquire<RpcModel>());
        REQUIRE(made);
        CHECK(scene.types.Unregister(hit.Value()).Error() == ErrorCode::Busy);
    }
}

} // namespace net_rpc_schema_tests_file
} // namespace rocks::net::test
