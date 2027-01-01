#include "ScriptAssetIndexScene.h"
#include "ScriptLevelHooksTestSupport.h"

#include <AssetNugget/NuggetKey.h>
#include <Platform/File.h>
#include <ScriptGame/ScriptProgram.h>
#include <ScriptLevelHooks/ScriptAssetIndexLookup.h>
#include <ScriptLevelHooks/ScriptClassKeys.h>
#include <ScriptRuntime/ScriptModuleReferences.h>
#include <SparksVm/Bytecode.h>
#include <SparksVm/Opcode.h>

// 레벨 cookKey의 Sparks 클래스 입력 시험이다(Docs/Design/ScriptRuntime/38-EI6f3b.ko.md 32.129절
// b2-D3·b2-D7): 모듈 셋(기반 클래스 Lib ← 파생 Main, 관계없는 Other)에서 파생 클래스 키는 두 모듈의
// (경로, contentHash)를 경로 순으로 담고 Other는 없다. Other만 바꾼 프로그램은 키가 같고 Lib을
// 바꾸면 다르다. Sparks 아닌 형은 거짓이고 아무것도 쓰지 않는다. 에셋 리터럴의 경로가 다른 에셋을
// 가리키면 그 모듈을 닫힘에 둔 클래스의 키만 바뀐다(51장 ea-D7).
using namespace rocks;
using namespace rocks::test::script_level_hooks;

namespace script_class_keys_tests_file {

namespace {

constexpr StringView LibV1 = R"(open class Base : CallTarget {
    fn Level(): int {
        return 1;
    }
}
)";

constexpr StringView LibV2 = R"(open class Base : CallTarget {
    fn Level(): int {
        return 2;
    }
}
)";

constexpr StringView MainText = R"(import Lib;

class Derived : Base {
    fn Twice(): int {
        return 2;
    }
}
)";

constexpr StringView PairManifest = R"json({ "schema": 1, "entries": [
{ "kind": "type", "name": "Game/Lib.Base", "id": "00000000000000000000000000001c01", "aliases": [], "retired": false },
{ "kind": "type", "name": "Game/Main.Derived", "id": "00000000000000000000000000001c02", "aliases": [], "retired": false }
] })json";

// Lib에 에셋 리터럴 기본값을 둔 프로그램이다.
constexpr StringView LibLiteral = R"(open class Base : CallTarget {
    var Pack: Soft<ScriptPack>? = Asset("/Game/P1");

    fn Level(): int {
        return 1;
    }
}
)";

constexpr StringView PairLiteralManifest = R"json({ "schema": 1, "entries": [
{ "kind": "type", "name": "Game/Lib.Base", "id": "00000000000000000000000000001c01", "aliases": [], "retired": false },
{ "kind": "type", "name": "Game/Main.Derived", "id": "00000000000000000000000000001c02", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Lib.Base.Pack", "id": "00000000000000000000000000001c11", "aliases": [], "retired": false }
] })json";

constexpr StringView OtherV1 = R"(class Other : CallTarget {
    fn Value(): int {
        return 1;
    }
}
)";

constexpr StringView OtherV2 = R"(class Other : CallTarget {
    fn Value(): int {
        return 5;
    }
}
)";

constexpr StringView OtherManifest = R"json({ "schema": 1, "entries": [
{ "kind": "type", "name": "Game/Other.Other", "id": "00000000000000000000000000001c03", "aliases": [], "retired": false }
] })json";

constexpr TypeId BaseType{0, 0x1c01};
constexpr TypeId DerivedType{0, 0x1c02};
constexpr TypeId OtherType{0, 0x1c03};

// Lib·Main 쌍과 Other를 컴파일해 목록(Lib, Main, Other 순)으로 쓰고 읽은 프로그램이다.
struct KeyProgram {
    KeyProgram(HookTypes& types, const char* tag, StringView lib, StringView other,
               StringView pairManifest = PairManifest) noexcept
        : pair(types.env.allocator), single(types.env.allocator), folder("class-keys", tag),
          reason(types.env.allocator) {
        if (!pair.BuildPair(types.schema.View(), "Lib.spark", lib, "Main.spark", MainText,
                            pairManifest)) {
            loaded = FailWith("compile", pair.FirstDiagnostic());
            return;
        }

        const sparks::BytecodeModule* const otherModule =
            single.Build(types.schema.View(), other, "Other.spark", OtherManifest);
        if (otherModule == nullptr) {
            loaded = FailWith("compile", single.FirstDiagnostic());
            return;
        }

        const sparks::BytecodeModule* const modules[] = {pair.Module(0), pair.Module(1),
                                                         otherModule};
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
        loaded = program->ModuleCount() == 3 || FailWith("load", "module count");
    }

    const sparks::BytecodeModule& Lib() const noexcept {
        return program->Module(0);
    }

    const sparks::BytecodeModule& Main() const noexcept {
        return program->Module(1);
    }

    const sparks::BytecodeModule& Other() const noexcept {
        return program->Module(2);
    }

    Compiled pair;
    Compiled single;
    rocks::test::script_game::ProgramFolderFiles folder;
    StringBuilder<256> reason;
    UniquePtr<ScriptProgram> program;
    bool loaded = false;
};

StringView PathOf(const sparks::BytecodeModule& module) noexcept {
    return module.String(module.path);
}

// 모듈 하나의 (경로, compiler version, contentHash, 에셋 리터럴 답) 기록이다(ScriptClassKeys의 기록
// 모양).
void WriteModule(NuggetKeyWriter& writer, const sparks::BytecodeModule& module,
                 Span<const AssetId> literals = {}) noexcept {
    writer.WriteString(PathOf(module));
    writer.WriteString(module.String(module.compiler));
    writer.WriteBytes(Span<const uint8>(module.contentHash, sparks::BytecodeHashBytes));
    writer.WriteU32(static_cast<uint32>(literals.Size()));
    for (const AssetId& literal : literals) {
        writer.WriteGuid(literal.value);
    }
}

// 모듈 기록 뒤의 상주 에셋 목록이다: 중복 없는 GUID 순이고 빈 GUID로 끝난다.
void WriteResident(NuggetKeyWriter& writer, Span<const AssetId> assets = {}) noexcept {
    for (const AssetId& asset : assets) {
        writer.WriteGuid(asset.value);
    }

    writer.WriteGuid(Guid{});
}

// type의 키 기록을 다 쓴 writer의 digest다. written은 공급의 참·거짓이다.
ContentHash KeyOf(const ScriptClassKeys& keys, TypeId type, bool& written) noexcept {
    NuggetKeyWriter writer;
    auto wrote = keys.WriteClassKey(writer, type);
    written = wrote.IsOk() && wrote.Value();
    CHECK(wrote.IsOk());
    auto finished = writer.Finish();
    CHECK(finished.IsOk());
    return finished ? finished.Value() : ContentHash{};
}

ContentHash Finished(NuggetKeyWriter& writer) noexcept {
    auto finished = writer.Finish();
    CHECK(finished.IsOk());
    return finished ? finished.Value() : ContentHash{};
}

} // namespace

// 다른 모듈 선언 참조는 `<경로>:` 접두로 본다: Main은 Lib을 참조하고 Lib·Other는 아무것도, 자기
// 경로는 참조가 아니며 접두만 같은 짧은 경로(`Game/Li`)도 아니다.
TEST(ScriptModuleReferences_Path) {
    HookTypes types;
    REQUIRE(types.prepared);
    KeyProgram program(types, "refs", LibV1, OtherV1);
    REQUIRE(program.loaded);
    const StringView lib = PathOf(program.Lib());
    const StringView main = PathOf(program.Main());
    CHECK(ScriptModuleReferencesPath(program.Main(), lib));
    CHECK(!ScriptModuleReferencesPath(program.Main(), main));
    CHECK(!ScriptModuleReferencesPath(program.Main(), lib.SliceBytes(0, lib.ByteCount() - 1)));
    CHECK(!ScriptModuleReferencesPath(program.Lib(), main));
    CHECK(!ScriptModuleReferencesPath(program.Other(), lib));
    CHECK(!ScriptModuleReferencesPath(program.Lib(), PathOf(program.Other())));
}

// 키는 bytecode 형식 버전으로 시작한다(형식이 오르면 다시 굽는다). Derived는 U32(2) 뒤 Lib·Main
// 순(경로 순 — 정의 모듈이 먼저가 아니다), Base·Other 키는 자기 모듈 하나다. 모르는 형은 거짓이고
// writer는 빈 것과 같다. Build 전에도 거짓이다.
TEST(ScriptClassKeys_ClosureInPathOrder) {
    HookTypes types;
    REQUIRE(types.prepared);
    KeyProgram program(types, "closure", LibV1, OtherV1);
    REQUIRE(program.loaded);
    REQUIRE(StringView::CompareBytes(PathOf(program.Lib()), PathOf(program.Main())) < 0);
    ScriptClassKeys keys(types.env.allocator);
    bool written = true;
    NuggetKeyWriter empty;
    const ContentHash none = Finished(empty);
    CHECK(KeyOf(keys, DerivedType, written) == none);
    CHECK(!written);
    REQUIRE(keys.Build(*program.program, nullptr));

    NuggetKeyWriter derived;
    derived.WriteU32(sparks::BytecodeFormatVersion);
    derived.WriteU32(2);
    WriteModule(derived, program.Lib());
    WriteModule(derived, program.Main());
    WriteResident(derived);
    CHECK(KeyOf(keys, DerivedType, written) == Finished(derived));
    CHECK(written);

    NuggetKeyWriter base;
    base.WriteU32(sparks::BytecodeFormatVersion);
    base.WriteU32(1);
    WriteModule(base, program.Lib());
    WriteResident(base);
    CHECK(KeyOf(keys, BaseType, written) == Finished(base));
    CHECK(written);

    NuggetKeyWriter other;
    other.WriteU32(sparks::BytecodeFormatVersion);
    other.WriteU32(1);
    WriteModule(other, program.Other());
    WriteResident(other);
    CHECK(KeyOf(keys, OtherType, written) == Finished(other));
    CHECK(written);

    CHECK(KeyOf(keys, TypeId{0, 0x1cff}, written) == none);
    CHECK(!written);
}

// Other만 바꾼 프로그램은 Derived·Base 키가 같고 Other 키가 다르다. Lib을 바꾸면 Derived·Base 키가
// 다르고 Other 키는 같다.
TEST(ScriptClassKeys_ChangesFollowImports) {
    HookTypes types;
    REQUIRE(types.prepared);
    KeyProgram first(types, "first", LibV1, OtherV1);
    KeyProgram otherChanged(types, "other", LibV1, OtherV2);
    KeyProgram libChanged(types, "lib", LibV2, OtherV1);
    REQUIRE(first.loaded);
    REQUIRE(otherChanged.loaded);
    REQUIRE(libChanged.loaded);
    ScriptClassKeys firstKeys(types.env.allocator);
    ScriptClassKeys otherKeys(types.env.allocator);
    ScriptClassKeys libKeys(types.env.allocator);
    REQUIRE(firstKeys.Build(*first.program, nullptr));
    REQUIRE(otherKeys.Build(*otherChanged.program, nullptr));
    REQUIRE(libKeys.Build(*libChanged.program, nullptr));
    bool written = false;
    const ContentHash derived = KeyOf(firstKeys, DerivedType, written);
    const ContentHash base = KeyOf(firstKeys, BaseType, written);
    const ContentHash other = KeyOf(firstKeys, OtherType, written);
    CHECK(KeyOf(otherKeys, DerivedType, written) == derived);
    CHECK(KeyOf(otherKeys, BaseType, written) == base);
    CHECK(KeyOf(otherKeys, OtherType, written) != other);
    CHECK(KeyOf(libKeys, DerivedType, written) != derived);
    CHECK(KeyOf(libKeys, BaseType, written) != base);
    CHECK(KeyOf(libKeys, OtherType, written) == other);
}

// 에셋 리터럴의 답(51장 ea-D7): 같은 프로그램에서 `/Game/P1`이 다른 에셋을 가리키면 Lib을 닫힘에 둔
// Base·Derived 키가 다르고 Other 키는 같다. 기록은 모듈마다 리터럴 수와 AssetId이고, 찾지 못한
// 경로는 빈 id다. 리터럴이 Soft 값이므로 클래스가 상주시킬 에셋에는 들지 않는다.
TEST(ScriptClassKeys_FollowsLiteralAssets) {
    constexpr uint64 FirstAsset = 6301;
    constexpr uint64 SecondAsset = 6302;
    HookTypes types;
    REQUIRE(types.prepared);
    KeyProgram program(types, "literals", LibLiteral, OtherV1, PairLiteralManifest);
    REQUIRE(program.loaded);
    AssetIndexScene firstScene(types.env.allocator);
    AssetIndexScene secondScene(types.env.allocator);
    REQUIRE(firstScene.Add<asset_fixture::ScriptPack>(types.env, "P1.rasset", FirstAsset));
    REQUIRE(secondScene.Add<asset_fixture::ScriptPack>(types.env, "P1.rasset", SecondAsset));
    REQUIRE(firstScene.Rebuild());
    REQUIRE(secondScene.Rebuild());
    const ScriptAssetIndexLookup firstLookup(types.env.allocator, firstScene.Index());
    const ScriptAssetIndexLookup secondLookup(types.env.allocator, secondScene.Index());
    ScriptClassKeys firstKeys(types.env.allocator);
    ScriptClassKeys secondKeys(types.env.allocator);
    ScriptClassKeys blindKeys(types.env.allocator);
    REQUIRE(firstKeys.Build(*program.program, &firstLookup));
    REQUIRE(secondKeys.Build(*program.program, &secondLookup));
    REQUIRE(blindKeys.Build(*program.program, nullptr));
    bool written = false;
    const ContentHash derived = KeyOf(firstKeys, DerivedType, written);
    const ContentHash base = KeyOf(firstKeys, BaseType, written);
    CHECK(KeyOf(secondKeys, DerivedType, written) != derived);
    CHECK(KeyOf(secondKeys, BaseType, written) != base);
    CHECK(KeyOf(secondKeys, OtherType, written) == KeyOf(firstKeys, OtherType, written));

    const AssetId found[] = {asset_test::FixedId(FirstAsset)};
    NuggetKeyWriter expected;
    expected.WriteU32(sparks::BytecodeFormatVersion);
    expected.WriteU32(2);
    WriteModule(expected, program.Lib(), found);
    WriteModule(expected, program.Main());
    WriteResident(expected);
    CHECK(derived == Finished(expected));

    const AssetId missing[] = {AssetId{}};
    NuggetKeyWriter blind;
    blind.WriteU32(sparks::BytecodeFormatVersion);
    blind.WriteU32(1);
    WriteModule(blind, program.Lib(), missing);
    WriteResident(blind);
    CHECK(KeyOf(blindKeys, BaseType, written) == Finished(blind));
}

} // namespace script_class_keys_tests_file
