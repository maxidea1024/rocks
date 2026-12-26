#include <ReflectionTestFixtures/FunctionFixture.generated.h>
#include <Base/InitializerList.h>
#include <Core/Error.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Text/StringBuilder.h>
#include <Object/FunctionCall.h>
#include <Object/ObjectRegistry.h>
#include <Object/TypeRegistry.h>
#include <ScriptRuntime/ScriptHost.h>
#include <SparksVm/Vm.h>
#include <TestSupport/Test.h>

// 외부 모듈의 권한 판정(Docs/Design/SparksRelease.ko.md 7.3절, SR-D15) 시험이다: 참조·선언 표를
// 손으로 만들어 종류마다 허용·거부와 사유 글자를 보고, 분류하지 않은 기능이 모든 권한에서도
// 거부되는지 본다.
using namespace rocks;
using reflection_fixture::CallTarget;
namespace script_access_tests_file {

namespace {

constexpr ScriptPermissions AllPermissions = static_cast<ScriptPermissions>(KnownScriptPermissions);

// 문자열과 참조를 하나씩 더하는 모듈이다.
struct Module {
    explicit Module(Allocator& allocator) noexcept : bytecode(allocator) {
    }

    uint32 Text(StringView text) noexcept {
        const uint32 index = static_cast<uint32>(bytecode.stringOffsets.Size());
        const uint32 offset = static_cast<uint32>(bytecode.stringBytes.Size());
        for (usize at = 0; at < text.ByteCount(); ++at) {
            ok = ok && bytecode.stringBytes.TryPushBack(text.Data()[at]);
        }

        ok = ok && bytecode.stringOffsets.TryPushBack(offset) &&
             bytecode.stringLengths.TryPushBack(static_cast<uint32>(text.ByteCount()));
        return index;
    }

    sparks::BytecodeRef& Ref(sparks::BytecodeRefKind kind, StringView name) noexcept {
        sparks::BytecodeRef ref;
        ref.kind = kind;
        ref.name = Text(name);
        ok = ok && bytecode.refs.TryPushBack(ref);
        return bytecode.refs[bytecode.refs.Size() - 1];
    }

    void Field(Array<sparks::BytecodeTypeField>& fields, StringView name,
               uint32 attributes) noexcept {
        sparks::BytecodeTypeField field;
        field.name = Text(name);
        field.attributes = attributes;
        ok = ok && fields.TryPushBack(field);
    }

    sparks::BytecodeModule bytecode;
    bool ok = true;
};

Result<uint64> BindNothing(void*, StringView, StringView, TypeId, StringBuilderBase&) noexcept {
    return Result<uint64>::Success(0);
}

sparks::VmFaultKind CallNothing(void*, uint64, sparks::VmHostCall&) noexcept {
    return sparks::VmFaultKind::None;
}

Result<uint64> BindEvent(void*, StringView, StringView, StringBuilderBase&) noexcept {
    return Result<uint64>::Success(0);
}

Result<void> ConnectEvent(void*, uint64, uint64, uint64, const sparks::VmEventKey&) noexcept {
    return Result<void>::Success();
}

void DisconnectEvent(void*, uint64, uint64, uint64) noexcept {
}

struct Scene {
    Scene() noexcept
        : types(allocator), registry(allocator, types, {0x5341, 1}),
          host(allocator, registry, registry.OwnerAccess()) {
    }

    // 모듈을 판정하고 오류 코드를 돌려준다(성공은 None). 사유는 reason에 남는다.
    ErrorCode Check(const Module& module, ScriptPermissions permissions) noexcept {
        reason.Clear();
        auto allowed = host.CheckModuleAccess(module.bytecode, permissions, reason);
        return allowed ? ErrorCode::None : allowed.Error();
    }

    SystemAllocator allocator;
    TypeRegistry types;
    ObjectRegistry registry;
    ScriptHost host;
    StringBuilder<512> reason{allocator};
};

} // namespace

// 함수 flag에서 분류를 정한다: 치트·편집기 함수는 열지 않고 io 효과는 Storage다.
TEST(ScriptAccess_FunctionFlagsDecideAccess) {
    const auto flags = [](FunctionFlags left, FunctionFlags right) noexcept {
        return static_cast<uint32>(left) | static_cast<uint32>(right);
    };

    CHECK(ScriptAccessOfFunction(static_cast<uint32>(FunctionFlags::ScriptCallable)) ==
          ScriptAccess::World);
    CHECK(ScriptAccessOfFunction(flags(FunctionFlags::ScriptCallable, FunctionFlags::ScriptIo)) ==
          ScriptAccess::Storage);
    CHECK(ScriptAccessOfFunction(static_cast<uint32>(FunctionFlags::Cheat)) ==
          ScriptAccess::Unspecified);
    CHECK(ScriptAccessOfFunction(flags(FunctionFlags::EditorOnly, FunctionFlags::ScriptIo)) ==
          ScriptAccess::Unspecified);
}

// 권한마다 자기 분류만 연다.
TEST(ScriptAccess_EachPermissionOpensItsOwnAccess) {
    constexpr ScriptAccess Accesses[] = {ScriptAccess::Storage, ScriptAccess::Configuration,
                                         ScriptAccess::Network};
    constexpr ScriptPermissions Permissions[] = {
        ScriptPermissions::Storage, ScriptPermissions::Configuration, ScriptPermissions::Network};
    for (usize permission = 0; permission < 3; ++permission) {
        CHECK(AllowsScriptAccess(Permissions[permission], ScriptAccess::World));
        CHECK(!AllowsScriptAccess(Permissions[permission], ScriptAccess::Unspecified));
        for (usize access = 0; access < 3; ++access) {
            CHECK(AllowsScriptAccess(Permissions[permission], Accesses[access]) ==
                  (permission == access));
        }
    }

    CHECK(AllowsScriptAccess(ScriptPermissions::None, ScriptAccess::World));
    CHECK(!AllowsScriptAccess(AllPermissions, ScriptAccess::Unspecified));
}

// 언어 함수: VM이 맡는 함수와 내장 함수는 언제나, 등록한 함수는 분류대로, 분류가 없거나 등록되지
// 않은 이름은 거부한다. 타입 인자는 떼고 찾는다.
TEST(ScriptAccess_LanguageFunctions) {
    Scene scene;
    const ScriptLanguageFunction functions[] = {
        {"Saves.Load", nullptr, &BindNothing, &CallNothing, ScriptAccess::Storage},
        {"Settings.Get", nullptr, &BindNothing, &CallNothing, ScriptAccess::Configuration},
        {"Time.Delta", nullptr, &BindNothing, &CallNothing, ScriptAccess::World},
        {"Assets.Find", nullptr, &BindNothing, &CallNothing}};
    for (const ScriptLanguageFunction& function : functions) {
        REQUIRE(scene.host.AddLanguageFunction(function));
    }

    const auto check = [&](StringView name, ScriptPermissions permissions) noexcept {
        Module module(scene.allocator);
        module.Ref(sparks::BytecodeRefKind::LanguageFunction, name);
        CHECK(module.ok);
        return scene.Check(module, permissions);
    };

    CHECK(check("Math.Sin", ScriptPermissions::None) == ErrorCode::None);
    CHECK(check("Tag.Find", ScriptPermissions::None) == ErrorCode::None);
    CHECK(check("Time.Delta", ScriptPermissions::None) == ErrorCode::None);
    CHECK(check("Saves.Load<HeroSave>", ScriptPermissions::None) == ErrorCode::PermissionDenied);
    CHECK(scene.reason.View() == "the function 'Saves.Load<HeroSave>' needs the Storage "
                                 "permission, which this code does not have");
    CHECK(check("Saves.Load<HeroSave>", ScriptPermissions::Configuration) ==
          ErrorCode::PermissionDenied);
    CHECK(check("Saves.Load<HeroSave>", ScriptPermissions::Storage) == ErrorCode::None);
    CHECK(check("Settings.Get<Game>", ScriptPermissions::Storage) == ErrorCode::PermissionDenied);
    CHECK(check("Settings.Get<Game>", ScriptPermissions::Configuration) == ErrorCode::None);
    CHECK(check("Assets.Find", AllPermissions) == ErrorCode::PermissionDenied);
    CHECK(scene.reason.View() == "the function 'Assets.Find' is not open to restricted code");
    CHECK(check("Saves.Save", AllPermissions) == ErrorCode::PermissionDenied);
}

// 엔진 함수: reflection 함수는 flag대로, host 정의 함수는 분류대로다. 기반 구현 호출은 host 정의
// 함수를 보지 않고, 없는 함수는 조회 오류다.
TEST(ScriptAccess_EngineFunctions) {
    Scene scene;
    REQUIRE(GeneratedType<reflection_fixture::CallMode>::Register(scene.types));
    REQUIRE(GeneratedType<CallTarget>::Register(scene.types));
    const TypeId owner = TypeIdOf<CallTarget>();
    auto add = scene.types.FindFunctionByName(owner, "Add");
    REQUIRE(add);
    const Guid addId = add.Value().Schema().id;

    const auto check = [&](sparks::BytecodeRefKind kind, Guid id,
                           ScriptPermissions permissions) noexcept {
        Module module(scene.allocator);
        sparks::BytecodeRef& ref = module.Ref(kind, "CallTarget.Add");
        ref.id = {id.high, id.low};
        ref.owner = {owner.high, owner.low};
        CHECK(module.ok);
        return scene.Check(module, permissions);
    };

    constexpr auto Native = sparks::BytecodeRefKind::NativeFunction;
    constexpr auto NativeBase = sparks::BytecodeRefKind::NativeBaseFunction;
    CHECK(check(Native, addId, ScriptPermissions::None) == ErrorCode::None);
    CHECK(check(Native, Guid{1, 2}, AllPermissions) == ErrorCode::NotFound);
    CHECK(scene.reason.View() == "the engine function 'CallTarget.Add' does not exist in this "
                                 "build");

    ScriptHostFunctionDesc desc;
    desc.owner = owner;
    desc.id = addId;
    desc.name = "CallTarget.Add";
    desc.bind = &BindNothing;
    desc.call = &CallNothing;
    desc.access = ScriptAccess::Network;
    REQUIRE(scene.host.DefineHostFunction(desc));
    CHECK(check(Native, addId, ScriptPermissions::None) == ErrorCode::PermissionDenied);
    CHECK(check(Native, addId, ScriptPermissions::Network) == ErrorCode::None);
    CHECK(check(NativeBase, addId, ScriptPermissions::None) == ErrorCode::None);
}

// 이벤트: 언어 이벤트는 분류대로이고, Sparks 선언과 엔진 이벤트는 언제나 듣는다.
TEST(ScriptAccess_Events) {
    Scene scene;
    REQUIRE(scene.host.AddLanguageEvent({"InputAction.Started", nullptr, &BindEvent, &ConnectEvent,
                                         &DisconnectEvent, ScriptAccess::World}));
    REQUIRE(scene.host.AddLanguageEvent(
        {"InputAction.Completed", nullptr, &BindEvent, &ConnectEvent, &DisconnectEvent}));

    const auto check = [&](StringView name, uint64 id, uint64 owner = 0) noexcept {
        Module module(scene.allocator);
        sparks::BytecodeRef& ref = module.Ref(sparks::BytecodeRefKind::Event, name);
        ref.id = {0, id};
        ref.owner = {0, owner};
        CHECK(module.ok);
        return scene.Check(module, ScriptPermissions::None);
    };

    CHECK(check("InputAction.Started", 0) == ErrorCode::None);
    CHECK(check("InputAction.Completed", 0) == ErrorCode::PermissionDenied);
    CHECK(scene.reason.View() ==
          "the event 'InputAction.Completed' is not open to restricted code");
    CHECK(check("Main:Hero.Died", 0) == ErrorCode::None);
    // 둘 다 있어야 엔진 이벤트다. 하나만 있는 참조는 링크가 언어 이벤트로 묶으므로 똑같이 본다.
    CHECK(check("InputAction.Completed", 7, 9) == ErrorCode::None);
    CHECK(check("InputAction.Completed", 7) == ErrorCode::PermissionDenied);
    CHECK(check("InputAction.Completed", 0, 9) == ErrorCode::PermissionDenied);
}

// RPC 송신과 필드 attribute를 본다. struct 멤버는 이 모듈이 선언한 타입만 본다.
TEST(ScriptAccess_RpcAndFieldAttributes) {
    Scene scene;
    {
        Module module(scene.allocator);
        module.Ref(sparks::BytecodeRefKind::RpcFunction, "Hero.Fire");
        REQUIRE(module.ok);
        CHECK(scene.Check(module, ScriptPermissions::Storage) == ErrorCode::PermissionDenied);
        CHECK(scene.reason.View() == "the @rpc function 'Hero.Fire' needs the Network "
                                     "permission, which this code does not have");
        CHECK(scene.Check(module, ScriptPermissions::Network) == ErrorCode::None);
    }

    struct Case {
        uint32 attribute;
        ScriptPermissions permission;
        StringView what;
    };
    const Case cases[] = {{sparks::BytecodeFieldSave, ScriptPermissions::Storage, "@save"},
                          {sparks::BytecodeFieldNet, ScriptPermissions::Network, "@net"},
                          {sparks::BytecodeFieldCVar, ScriptPermissions::Configuration, "@cvar"}};
    for (const Case& entry : cases) {
        Module module(scene.allocator);
        module.Field(module.bytecode.classFields, "Speed", sparks::BytecodeFieldEdit);
        module.Field(module.bytecode.classFields, "Coins",
                     sparks::BytecodeFieldEdit | entry.attribute);
        REQUIRE(module.ok);
        CHECK(scene.Check(module, ScriptPermissions::None) == ErrorCode::PermissionDenied);
        StringBuilder<64> expected(scene.allocator);
        expected.AppendFormat("the {} field 'Coins' needs the ", entry.what);
        CHECK(scene.reason.View().StartsWith(expected.View()));
        CHECK(scene.Check(module, entry.permission) == ErrorCode::None);
    }

    for (const bool declared : {false, true}) {
        Module module(scene.allocator);
        module.Field(module.bytecode.typeFields, "Before", sparks::BytecodeFieldSave);
        module.Field(module.bytecode.typeFields, "Coins", sparks::BytecodeFieldSave);
        sparks::BytecodeType type;
        type.name = module.Text("Purse");
        type.flags = declared ? sparks::BytecodeTypeDeclared : uint8{0};
        type.firstField = 1;
        type.fieldCount = 1;
        REQUIRE(module.ok && module.bytecode.types.TryPushBack(type));
        CHECK(scene.Check(module, ScriptPermissions::None) ==
              (declared ? ErrorCode::PermissionDenied : ErrorCode::None));
    }
}

} // namespace script_access_tests_file
