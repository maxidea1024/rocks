#include "ScriptLevelHooksTestSupport.h"

#include <Base/InitializerList.h>
#include <LevelAssetsEditor/LevelScriptHooks.h>
#include <Platform/File.h>
#include <ScriptAssets/ScriptAssetLookup.h>
#include <ScriptGame/ScriptProgram.h>
#include <ScriptGame/ScriptAssetUses.h>
#include <ScriptLevelHooks/ScriptClassKeys.h>
#include <ScriptRuntime/ScriptHost.h>
#include <SparksVm/Bytecode.h>

// 클래스가 함수에서 쓰는 하드 에셋의 시험이다(Docs/Design/SparksRelease.ko.md 4.1절):
// 초기화·메서드· 기반 클래스·최상위 함수(재귀)·struct 메서드의 리터럴은 들고, 다른 클래스의
// 메서드·부르지 않는 함수·Soft·찾지 못한 경로는 들지 않는다. 다른 모듈로 건너가고, 더한 프로그램의
// 것과 합친다.
using namespace rocks;
using namespace rocks::test::script_level_hooks;
using asset_test::FixedId;

namespace script_asset_uses_tests_file {

namespace {

constexpr StringView UsesLib = R"(struct Kit {
    var Size: int = 1;

    fn Pick(): ScriptPack {
        return Asset("/Game/Kit");
    }
}

open class Base : CallTarget {
    fn Common(): ScriptPack {
        return Asset("/Game/Base");
    }
}

class Loose : CallTarget {
    fn Own(): ScriptPack {
        return Asset("/Game/Loose");
    }
}

fn Shared(depth: int): ScriptPack {
    if (depth > 0) {
        return Shared(depth - 1);
    }

    return Asset("/Game/Shared");
}

fn Unused(): ScriptPack {
    return Asset("/Game/Unused");
}
)";

constexpr StringView UsesMain = R"(import Lib;

class Door : Base {
    var Held: ScriptPack = Asset("/Game/Init");
    var Later: Soft<ScriptPack>? = null;

    fn Open(size: int): ScriptPack {
        if (size > 1) {
            return Shared(size);
        }

        let kit = Kit(Size: size);
        return kit.Pick();
    }

    fn Defer() {
        Later = Asset("/Game/Soft");
    }

    fn Near(other: Loose): ScriptPack {
        return other.Own();
    }

    fn Lost(): ScriptPack {
        return Asset("/Game/Gone");
    }
}
)";

// 같은 소스에서 다른 코드를 뺀 프로그램 대신, Loose가 다른 에셋을 쓰는 Lib이다.
constexpr StringView UsesLibServer = R"(open class Base : CallTarget {
}

class Loose : CallTarget {
    fn Own(): ScriptPack {
        return Asset("/Game/Unused");
    }
}
)";

constexpr StringView UsesMainServer = R"(import Lib;

class Door : Base {
    fn Open(): ScriptPack {
        return Asset("/Game/Kit");
    }
}
)";

constexpr StringView UsesManifest = R"json({ "schema": 1, "entries": [
{ "kind": "type", "name": "Game/Lib.Base", "id": "00000000000000000000000000001e01", "aliases": [], "retired": false },
{ "kind": "type", "name": "Game/Lib.Loose", "id": "00000000000000000000000000001e02", "aliases": [], "retired": false },
{ "kind": "type", "name": "Game/Main.Door", "id": "00000000000000000000000000001e03", "aliases": [], "retired": false },
{ "kind": "type", "name": "Game/Lib.Kit", "id": "00000000000000000000000000001e04", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Lib.Kit.Size", "id": "00000000000000000000000000001e11", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Door.Held", "id": "00000000000000000000000000001e12", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Door.Later", "id": "00000000000000000000000000001e13", "aliases": [], "retired": false }
] })json";

constexpr StringView UsesServerManifest = R"json({ "schema": 1, "entries": [
{ "kind": "type", "name": "Game/Lib.Base", "id": "00000000000000000000000000001e01", "aliases": [], "retired": false },
{ "kind": "type", "name": "Game/Lib.Loose", "id": "00000000000000000000000000001e02", "aliases": [], "retired": false },
{ "kind": "type", "name": "Game/Main.Door", "id": "00000000000000000000000000001e03", "aliases": [], "retired": false }
] })json";

// Guard가 Sparks Component를 소유한다. 레벨에는 Guard만 적힌다.
constexpr StringView OwnerSchema =
    R"({ "format": 1, "package": "Rocks", "module": "Fixture", "types": [
{ "name": "Actor", "id": @{Actor}, "kind": "object", "scriptExtensible": true },
{ "name": "Component", "id": @{Component}, "kind": "object" },
{ "name": "ScriptableComponent", "id": @{ScriptableComponent}, "kind": "object", "base": "Component", "scriptExtensible": true },
{ "name": "ScriptPack", "id": @{ScriptPack}, "kind": "asset" }
] })";

constexpr StringView OwnerLib = R"(open class Tool : ScriptableComponent {
    fn Idle(): ScriptPack {
        return Asset("/Game/Base");
    }
}
)";

constexpr StringView OwnerMain = R"(import Lib;

class Weapon : Tool {
    fn Fire(): ScriptPack {
        return Asset("/Game/Kit");
    }
}

class Sight : ScriptableComponent {
    fn Aim(): ScriptPack {
        return Asset("/Game/Loose");
    }
}

class Guard : Actor {
    let Arm = Weapon();
}
)";

constexpr StringView OwnerManifest = R"json({ "schema": 1, "entries": [
{ "kind": "type", "name": "Game/Lib.Tool", "id": "00000000000000000000000000001e01", "aliases": [], "retired": false },
{ "kind": "type", "name": "Game/Main.Sight", "id": "00000000000000000000000000001e02", "aliases": [], "retired": false },
{ "kind": "type", "name": "Game/Main.Guard", "id": "00000000000000000000000000001e03", "aliases": [], "retired": false },
{ "kind": "type", "name": "Game/Main.Weapon", "id": "00000000000000000000000000001e05", "aliases": [], "retired": false },
{ "kind": "subobject", "name": "Game/Main.Guard.Arm", "id": "00000000000000000000000000001e14", "aliases": [], "retired": false }
] })json";

constexpr TypeId BaseType{0, 0x1e01};
constexpr TypeId LooseType{0, 0x1e02};
constexpr TypeId DoorType{0, 0x1e03};

constexpr uint64 KitAsset = 6501;
constexpr uint64 BaseAsset = 6502;
constexpr uint64 LooseAsset = 6503;
constexpr uint64 SharedAsset = 6504;
constexpr uint64 UnusedAsset = 6505;
constexpr uint64 InitAsset = 6506;
constexpr uint64 SoftAsset = 6507;

// 이름 표로 답하는 조회다(`/Game/Gone`은 없다). failure가 있으면 그 오류를 돌려준다.
class UsesLookup final : public ScriptAssetLookup {
public:
    Result<AssetId> FindByPath(StringView path) const noexcept override {
        struct Row {
            StringView path;
            uint64 id;
        };
        const Row rows[] = {{"/Game/Kit", KitAsset},       {"/Game/Base", BaseAsset},
                            {"/Game/Loose", LooseAsset},   {"/Game/Shared", SharedAsset},
                            {"/Game/Unused", UnusedAsset}, {"/Game/Init", InitAsset},
                            {"/Game/Soft", SoftAsset}};
        if (failure != ErrorCode::None) {
            return Result<AssetId>::Failure(failure);
        }

        for (const Row& row : rows) {
            if (row.path == path) {
                return Result<AssetId>::Success(FixedId(row.id));
            }
        }

        return Result<AssetId>::Failure(ErrorCode::NotFound);
    }

    Result<TypeId> AssetType(AssetId) const noexcept override {
        return Result<TypeId>::Failure(ErrorCode::NotFound);
    }

    ErrorCode failure = ErrorCode::None;
};

// Lib·Main 두 모듈을 컴파일해 목록 폴더로 쓰고 읽은 프로그램이다.
struct UsesProgram {
    UsesProgram(HookTypes& types, const char* tag, StringView lib, StringView main,
                StringView manifest, StringView schema = {}) noexcept
        : pair(types.env.allocator), folder("asset-uses", tag), reason(types.env.allocator) {
        if (!pair.BuildPair(schema.IsEmpty() ? types.schema.View() : schema, "Lib.spark", lib,
                            "Main.spark", main, manifest)) {
            loaded = FailWith("compile", pair.FirstDiagnostic());
            return;
        }

        const sparks::BytecodeModule* const modules[] = {pair.Module(0), pair.Module(1)};
        if (!folder.made || !folder.WriteProgram(modules, {})) {
            loaded = FailWith("folder", folder.listPath.View());
            return;
        }

        auto read =
            ScriptProgram::Load(platform::PhysicalFileSystem(), folder.listPath.View(), reason);
        if (!read) {
            loaded = FailWith("load", reason.View());
            return;
        }

        program = Move(read.Value());
        loaded = true;
    }

    Compiled pair;
    rocks::test::script_game::ProgramFolderFiles folder;
    StringBuilder<256> reason;
    UniquePtr<ScriptProgram> program;
    bool loaded = false;
};

// assets가 순서와 무관하게 ids와 같은지다(중복은 하나로 본다).
bool SameAssets(const Array<AssetId>& assets, Span<const uint64> ids) noexcept {
    for (const AssetId& asset : assets) {
        bool expected = false;
        for (const uint64 id : ids) {
            expected = expected || asset == FixedId(id);
        }

        if (!expected) {
            return FailWith("assets", "unexpected asset");
        }
    }

    for (const uint64 id : ids) {
        bool found = false;
        for (const AssetId& asset : assets) {
            found = found || asset == FixedId(id);
        }

        if (!found) {
            return FailWith("assets", "missing asset");
        }
    }

    return true;
}

// source가 type 클래스에 답한 에셋이 ids인지다.
template <class Source>
bool ClassUses(const Source& source, Allocator& allocator, TypeId type,
               Span<const uint64> ids) noexcept {
    Array<AssetId> assets(allocator);
    return source.AppendClassAssets(type, assets).IsOk() && SameAssets(assets, ids);
}

} // namespace

// 표시 이름과 대상 타입으로 하드 리터럴을 가른다(host의 링크와 같은 규칙).
TEST(ScriptAssetUses_HardLiteralRule) {
    const TypeId target{1, 2};
    CHECK(IsHardAssetLiteral("ScriptPack", target));
    CHECK(!IsHardAssetLiteral("Soft<ScriptPack>", target));
    CHECK(!IsHardAssetLiteral("ScriptPack", TypeId{}));
}

// 클래스마다 자기·기반·부른 함수의 하드 리터럴이다.
TEST(ScriptAssetUses_FollowsCalls) {
    HookTypes types;
    REQUIRE(types.prepared);
    UsesProgram program(types, "calls", UsesLib, UsesMain, UsesManifest);
    REQUIRE(program.loaded);
    Allocator& allocator = types.env.allocator;
    ScriptAssetUses uses(allocator);
    CHECK(uses.Program() == nullptr && ClassUses(uses, allocator, DoorType, {}));
    const UsesLookup lookup;
    REQUIRE(uses.Build(*program.program, &lookup));
    CHECK(uses.Program() == program.program.Get());
    const uint64 door[] = {InitAsset, BaseAsset, SharedAsset, KitAsset};
    const uint64 base[] = {BaseAsset};
    const uint64 loose[] = {LooseAsset};
    CHECK(ClassUses(uses, allocator, DoorType, door));
    CHECK(ClassUses(uses, allocator, BaseType, base));
    CHECK(ClassUses(uses, allocator, LooseType, loose));
    CHECK(ClassUses(uses, allocator, TypeId{0, 0x1eff}, {}));

    // 이 프로그램에는 WorldService가 없다.
    Array<AssetId> services(allocator);
    CHECK(uses.AppendServiceAssets(services).IsOk() && services.IsEmpty());

    // 있던 원소는 두고 끝에 더한다.
    Array<AssetId> assets(allocator);
    REQUIRE(assets.TryPushBack(FixedId(1)));
    REQUIRE(uses.AppendClassAssets(BaseType, assets));
    CHECK(assets.Size() == 2 && assets[0] == FixedId(1) && assets[1] == FixedId(BaseAsset));
}

// 소유 Component는 주인과 함께 생기므로 주인이 그 클래스(기반 포함)가 쓰는 에셋도 쓴다. 만들지 않는
// Component의 것은 들지 않는다.
TEST(ScriptAssetUses_FollowsOwnedComponents) {
    HookTypes types;
    REQUIRE(types.prepared);
    Allocator& allocator = types.env.allocator;
    StringBuilder<1024> schema(allocator);
    REQUIRE(test::script_runtime::ExpandSchema(
        types.env.types, Span<const test::script_runtime::NamedTypeId>(), OwnerSchema, schema));
    UsesProgram program(types, "owned", OwnerLib, OwnerMain, OwnerManifest, schema.View());
    REQUIRE(program.loaded);
    ScriptAssetUses uses(allocator);
    const UsesLookup lookup;
    REQUIRE(uses.Build(*program.program, &lookup));
    const uint64 guard[] = {BaseAsset, KitAsset};
    const uint64 sight[] = {LooseAsset};
    CHECK(ClassUses(uses, allocator, TypeId{0, 0x1e03}, guard));
    CHECK(ClassUses(uses, allocator, TypeId{0, 0x1e02}, sight));
}

// 모듈의 리터럴 표는 쓰는 곳과 무관하게 모두이고, 찾지 못한 경로는 빈 id, Soft는 hard가 거짓이다.
// 조회가 없으면 모두 빈 id이고, 조회의 할당 실패는 Build의 실패이며 프로그램이 남지 않는다.
TEST(ScriptAssetUses_ListsLiterals) {
    HookTypes types;
    REQUIRE(types.prepared);
    UsesProgram program(types, "literals", UsesLib, UsesMain, UsesManifest);
    REQUIRE(program.loaded);
    ScriptAssetUses uses(types.env.allocator);
    UsesLookup lookup;
    REQUIRE(uses.Build(*program.program, &lookup));
    CHECK(uses.Literals(0).Size() == 5);
    const Span<const ScriptAssetLiteral> main = uses.Literals(1);
    REQUIRE(main.Size() == 3);
    uint32 missing = 0;
    uint32 soft = 0;
    for (const ScriptAssetLiteral& literal : main) {
        missing += literal.asset.IsNull() ? 1 : 0;
        soft += literal.hard ? 0 : 1;
        CHECK(literal.hard == (literal.asset != FixedId(SoftAsset)));
    }

    CHECK(missing == 1 && soft == 1);
    REQUIRE(uses.Build(*program.program, nullptr));
    for (const ScriptAssetLiteral& literal : uses.Literals(0)) {
        CHECK(literal.asset.IsNull());
    }

    CHECK(ClassUses(uses, types.env.allocator, DoorType, {}));
    lookup.failure = ErrorCode::OutOfMemory;
    CHECK(uses.Build(*program.program, &lookup).Error() == ErrorCode::OutOfMemory);
    CHECK(uses.Program() == nullptr && ClassUses(uses, types.env.allocator, DoorType, {}));
}

// 클래스 키 공급은 자기 프로그램과 더한 프로그램의 쓰임을 합친다. 다시 Build하면 더한 것이 빠진다.
TEST(ScriptAssetUses_KeysMergePrograms) {
    HookTypes types;
    REQUIRE(types.prepared);
    UsesProgram client(types, "client", UsesLib, UsesMain, UsesManifest);
    UsesProgram server(types, "server", UsesLibServer, UsesMainServer, UsesServerManifest);
    REQUIRE(client.loaded && server.loaded);
    Allocator& allocator = types.env.allocator;
    const UsesLookup lookup;
    ScriptAssetUses serverUses(allocator);
    REQUIRE(serverUses.Build(*server.program, &lookup));
    ScriptClassKeys keys(allocator);
    REQUIRE(keys.Build(*client.program, &lookup));
    const uint64 loose[] = {LooseAsset};
    const uint64 both[] = {LooseAsset, UnusedAsset};
    CHECK(ClassUses(keys, allocator, LooseType, loose));
    REQUIRE(keys.AddUses(serverUses));
    CHECK(ClassUses(keys, allocator, LooseType, both));
    REQUIRE(keys.Build(*client.program, &lookup));
    CHECK(ClassUses(keys, allocator, LooseType, loose));
}

} // namespace script_asset_uses_tests_file
