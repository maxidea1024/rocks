#include <Core/Memory/SystemAllocator.h>
#include <Core/Text/String.h>
#include <Core/Text/StringBuilder.h>
#include <Platform/Fatal.h>
#include <SparksCompiler/Compilation.h>
#include <SparksCompiler/Diagnostic.h>
#include <SparksCompiler/LiteralDictionary.h>
#include <SparksCompiler/Source.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>

// 리터럴 사전 `assets` 절 시험이다(Docs/Design/ScriptRuntime/25-EI4-Plan.ko.md 29.34절 c5-D3·c5-D4
// — S1121·S0433·S0434). 시험 사전은 1줄 '{', 2줄 "format", 3줄부터 절을 쓴다.
using namespace rocks;
using namespace rocks::sparks;
namespace sparks_literal_dictionary_asset_tests_file {

namespace {

constexpr StringView AssetFix = "Export the dictionary again; do not edit it by hand.";

struct AssetRead {
    explicit AssetRead(Allocator& allocator) noexcept
        : sources(allocator), diagnostics(allocator), dictionary(allocator) {
    }

    SourceSet sources;
    DiagnosticList diagnostics;
    LiteralDictionary dictionary;
    bool valid = false;
};

bool ReadAssetText(AssetRead& read, StringView text) noexcept {
    auto id = read.sources.TryAdd("Schema/Game.sparkdict.json", text, read.diagnostics);
    if (!id) {
        return false;
    }

    auto result =
        ReadLiteralDictionary(read.sources, id.Value(), read.diagnostics, read.dictionary);
    if (!result) {
        return false;
    }

    read.valid = result.Value();
    read.diagnostics.Sort(read.sources);
    return true;
}

void PrintAssetRead(Allocator& allocator, StringView text, const AssetRead& read) noexcept {
    platform::WriteDiagnostic(text.Data(), text.ByteCount());
    platform::WriteDiagnostic("\n", 1);
    StringBuilder<512> out(allocator);
    static_cast<void>(AppendDiagnostics(out, read.sources, read.diagnostics));
    platform::WriteDiagnostic(out.View().Data(), out.ByteCount());
}

// 3줄부터 lines를 둔 사전이 (line, column)의 S1121 하나(message)로 거부된다.
bool AssetSectionRejects(StringView lines, uint32 line, uint32 column,
                         StringView message) noexcept {
    SystemAllocator allocator;
    bool same = false;
    {
        StringBuilder<512> text(allocator);
        text.Append("{\n\"format\": 1,\n").Append(lines).Append("\n}\n");
        AssetRead read(allocator);
        if (!text.HasFailed() && ReadAssetText(read, text.View())) {
            same = !read.valid && read.diagnostics.Count() == 1;
            if (same) {
                const Diagnostic& diagnostic = read.diagnostics[0];
                const sparks::SourceLocation location =
                    read.sources.Get(SourceId{0}).Locate(diagnostic.Span().begin);
                same = diagnostic.Code() == DiagnosticCode::InvalidLiteralDictionary &&
                       location.line == line && location.column == column &&
                       diagnostic.Message() == message && diagnostic.Fix() == AssetFix;
            }

            if (!same) {
                PrintAssetRead(allocator, text.View(), read);
            }
        }
    }

    return same && allocator.Stats().liveAllocations == 0;
}

constexpr StringView AssetDictionary = R"({
"format": 1,
"assets": [{ "path": "/Game/Wall", "type": "Texture2D" },
           { "path": "/Game/Crate", "type": "PrefabAsset" },
           { "path": "/Game/Hidden", "type": "HiddenAsset" },
           { "path": "/Game/Props/Ångel", "type": "PrefabAsset" }]
}
)";

// 키의 고정 버퍼(128 byte)보다 긴 경로를 만드는 구성 요소의 수와, 그 경로가 들어가는 크기다.
constexpr usize LongAssetPathParts = 14;
constexpr usize LongAssetPathBytes = 256;

} // namespace

// 읽기와 질의: 경로는 byte 순, 타입 이름, 대소문자 무시 키로 찾기(비ASCII 포함), 경로 규칙에 맞지
// 않는 경로는 없음이다.
TEST(SparksLiteralDictionary_AssetsReadAndFind) {
    SystemAllocator allocator;
    {
        AssetRead read(allocator);
        REQUIRE(ReadAssetText(read, AssetDictionary));
        CHECK(read.valid);
        CHECK(read.diagnostics.IsEmpty());
        const LiteralDictionary& dictionary = read.dictionary;
        CHECK(dictionary.HasSection(LiteralKind::Asset));
        REQUIRE(dictionary.Count(LiteralKind::Asset) == 4);
        CHECK(dictionary.NameAt(LiteralKind::Asset, 0) == "/Game/Crate");
        CHECK(dictionary.NameAt(LiteralKind::Asset, 1) == "/Game/Hidden");
        CHECK(dictionary.NameAt(LiteralKind::Asset, 2) == "/Game/Props/\xC3\x85ngel");
        CHECK(dictionary.NameAt(LiteralKind::Asset, 3) == "/Game/Wall");
        CHECK(dictionary.AssetTypeAt(0) == "PrefabAsset");
        CHECK(dictionary.AssetTypeAt(3) == "Texture2D");

        const struct {
            StringView path;
            bool found;
            usize index;
        } finds[] = {
            {"/Game/Crate", true, 0},
            {"/game/CRATE", true, 0},
            {"/GAME/props/\xC3\xA5NGEL", true, 2},
            {"/Game/Wall", true, 3},
            {"/Game/Crat", false, 0},
            {"/Game", false, 0},
            {"Game/Crate", false, 0},
            {"/Game//Crate", false, 0},
            {"/Game/a b", false, 0},
            {"", false, 0},
        };
        for (const auto& find : finds) {
            usize index = 99;
            auto found = dictionary.FindAsset(find.path, index);
            REQUIRE(found);
            CHECK(found.Value() == find.found);
            if (find.found) {
                CHECK(index == find.index);
            }
        }

        // 가까운 경로는 대소문자 무시 편집 거리다.
        CHECK(dictionary.Nearest(LiteralKind::Asset, "/game/crat", 2) == "/Game/Crate");
        CHECK(dictionary.Nearest(LiteralKind::Asset, "/Game/Nothing", 2).IsEmpty());
        // 다른 종류의 절은 없다.
        CHECK(!dictionary.HasSection(LiteralKind::Tag));
        CHECK(dictionary.Count(LiteralKind::Tag) == 0);
    }
    CHECK(allocator.Stats().liveAllocations == 0);
}

// `assets` 절의 S1121 사유마다 위치와 메시지다.
TEST(SparksLiteralDictionary_AssetsS1121) {
    CHECK(AssetSectionRejects("\"assets\": {}", 3, 11, "'assets' must be an array."));
    CHECK(AssetSectionRejects("\"assets\": [1]", 3, 12,
                              "An asset entry must be an object with 'path' and 'type'."));
    CHECK(AssetSectionRejects("\"assets\": [{\"path\": \"/Game/A\"}]", 3, 12,
                              "Key 'type' is missing from an asset entry."));
    CHECK(AssetSectionRejects("\"assets\": [{\"type\": \"T\"}]", 3, 12,
                              "Key 'path' is missing from an asset entry."));
    CHECK(AssetSectionRejects("\"assets\": [{\"path\": \"/Game/A\", \"type\": \"T\", \"id\": 1}]",
                              3, 51, "Key 'id' is not a key of an asset entry."));
    CHECK(AssetSectionRejects("\"assets\": [{\"path\": \"\", \"type\": \"T\"}]", 3, 21,
                              "An asset path must be a non-empty string."));
    CHECK(AssetSectionRejects("\"assets\": [{\"path\": 1, \"type\": \"T\"}]", 3, 21,
                              "An asset path must be a non-empty string."));
    CHECK(AssetSectionRejects("\"assets\": [{\"path\": \"/Game/A\", \"type\": \"\"}]", 3, 40,
                              "An asset type must be a non-empty string."));

    constexpr StringView PathRule =
        "An asset path is '/'-separated name components, as in '/Game/Props/Door'.";
    const StringView badPaths[] = {
        "\"assets\": [{\"path\": \"Game/A\", \"type\": \"T\"}]",
        "\"assets\": [{\"path\": \"/Game\", \"type\": \"T\"}]",
        "\"assets\": [{\"path\": \"/Game//A\", \"type\": \"T\"}]",
        "\"assets\": [{\"path\": \"/Game/a b\", \"type\": \"T\"}]",
        "\"assets\": [{\"path\": \"/Game/CON\", \"type\": \"T\"}]",
    };
    for (const StringView lines : badPaths) {
        CHECK(AssetSectionRejects(lines, 3, 21, PathRule));
    }

    // 같은 키의 경로(대소문자만 다른 경로 포함)는 뒤쪽 자리에 한 번이다.
    CHECK(AssetSectionRejects("\"assets\": [{\"path\": \"/Game/A\", \"type\": \"T\"},\n"
                              "{\"path\": \"/Game/A\", \"type\": \"U\"}]",
                              4, 10, "The asset path '/Game/A' appears twice."));
    CHECK(AssetSectionRejects("\"assets\": [{\"path\": \"/Game/A\", \"type\": \"T\"},\n"
                              "{\"path\": \"/game/a\", \"type\": \"T\"}]",
                              4, 10, "The asset path '/game/a' appears twice."));
}

namespace {

// letter 뒤에 결합 문자(U+0304)를 이어 붙인 경로다. 정규화기는 한 조각이 32글자를 넘을 때만
// 할당한다: 이름 구성 요소의 상한 64 byte를 채우고, letter(U+00C5·U+00E5)가 둘로 분해되어 33글자다.
bool AppendMarkedPath(StringBuilderBase& out, StringView letter) noexcept {
    constexpr uint32 MarkCount = 31;
    if (!out.TryAppend("/Game/Props/") || !out.TryAppend(letter)) {
        return false;
    }

    for (uint32 index = 0; index < MarkCount; ++index) {
        if (!out.TryAppend("\xCC\x84")) {
            return false;
        }
    }

    return true;
}

} // namespace

// 할당 실패 전수: 정규화기가 할당하는 비ASCII 경로의 키를 포함한다.
TEST(SparksLiteralDictionary_AssetsAllocationFailure) {
    SystemAllocator backing;
    StringBuilder<256> text(backing);
    REQUIRE(text.TryAppend("{\n\"format\": 1,\n\"assets\": [{ \"path\": \"/Game/Wall\", "
                           "\"type\": \"Texture2D\" },\n{ \"path\": \""));
    REQUIRE(AppendMarkedPath(text, "\xC3\x85"));
    REQUIRE(text.TryAppend("\", \"type\": \"PrefabAsset\" }]\n}\n"));
    StringBuilder<128> lowerPath(backing);
    REQUIRE(AppendMarkedPath(lowerPath, "\xC3\xA5"));
    const uint64 held = backing.Stats().liveAllocations;
    bool succeeded = false;
    uint64 failures = 0;
    for (uint64 failAt = 1; !succeeded && failAt < 10000; ++failAt) {
        test::NFailAllocator allocator(backing);
        {
            SourceSet sources(allocator);
            DiagnosticList diagnostics(allocator);
            allocator.DisableFailure();
            auto id = sources.TryAdd("Schema/A.sparkdict.json", text.View(), diagnostics);
            REQUIRE(id);
            LiteralDictionary dictionary(allocator);
            allocator.FailOnAttempt(failAt);
            auto read = ReadLiteralDictionary(sources, id.Value(), diagnostics, dictionary);
            if (read) {
                succeeded = true;
                CHECK(read.Value());
                usize index = 0;
                allocator.DisableFailure();
                auto found = dictionary.FindAsset(lowerPath.View(), index);
                CHECK(found && found.Value() && index == 0);
            } else {
                ++failures;
                CHECK(read.Error() == ErrorCode::OutOfMemory);
            }
        }
        CHECK(backing.Stats().liveAllocations == held);
    }

    CHECK(succeeded);
    CHECK(failures >= 5);

    // 찾기의 키 할당 실패는 오류다(없음이 아니다).
    test::NFailAllocator allocator(backing);
    {
        SourceSet sources(allocator);
        DiagnosticList diagnostics(allocator);
        auto id = sources.TryAdd("Schema/A.sparkdict.json", text.View(), diagnostics);
        REQUIRE(id);
        LiteralDictionary dictionary(allocator);
        REQUIRE(ReadLiteralDictionary(sources, id.Value(), diagnostics, dictionary));
        bool found = false;
        uint64 findFailures = 0;
        for (uint64 failAt = 1; !found && failAt < 10000; ++failAt) {
            allocator.FailOnAttempt(failAt);
            usize index = 1;
            auto looked = dictionary.FindAsset(lowerPath.View(), index);
            if (looked) {
                found = true;
                CHECK(looked.Value() && index == 0);
            } else {
                ++findFailures;
                CHECK(looked.Error() == ErrorCode::OutOfMemory);
            }
        }

        CHECK(found);
        // 할당 실패를 실제로 겪었는지다(횟수는 구현에 달려 있어 못박지 않는다).
        CHECK(findFailures > 0);
        allocator.DisableFailure();

        // 키의 고정 버퍼보다 긴 경로도 할당한다.
        StringBuilder<LongAssetPathBytes> longPath(backing);
        REQUIRE(longPath.TryAppend("/Game/Props/\xC3\x85ngel"));
        for (usize part = 0; part < LongAssetPathParts; ++part) {
            REQUIRE(longPath.TryAppend("/Props\xC3\x85ngel"));
        }

        allocator.FailOnAttempt(1);
        usize longIndex = 0;
        auto failed = dictionary.FindAsset(longPath.View(), longIndex);
        CHECK(!failed && failed.Error() == ErrorCode::OutOfMemory);
        allocator.DisableFailure();
    }
    CHECK(backing.Stats().liveAllocations == held);
}

namespace {

// 에셋 타입 셋(Texture2D : Texture, PrefabAsset)과 HiddenAsset이 없는 schema다.
constexpr StringView AssetSchema =
    R"({ "format": 1, "package": "Rocks", "module": "Engine", "types": [
  { "name": "Texture", "id": "5a7e00000000000000000000000000a1", "kind": "asset" },
  { "name": "Texture2D", "id": "5a7e00000000000000000000000000a2", "kind": "asset",
    "base": "Texture" },
  { "name": "PrefabAsset", "id": "5a7e00000000000000000000000000a3", "kind": "asset" } ] })";

struct AssetChecked {
    explicit AssetChecked(Allocator& allocator) noexcept
        : sources(allocator), diagnostics(allocator), compilation(allocator, sources) {
    }

    SourceSet sources;
    DiagnosticList diagnostics;
    Compilation compilation;
    SourceId main;
};

bool CheckAssets(AssetChecked& checked, StringView dictionary, StringView source) noexcept {
    auto schema =
        checked.sources.TryAdd("Schema/Engine.sparkbind.json", AssetSchema, checked.diagnostics);
    if (!schema || !checked.compilation.AddBindingSchema(schema.Value())) {
        return false;
    }

    if (!dictionary.IsEmpty()) {
        auto id =
            checked.sources.TryAdd("Schema/Game.sparkdict.json", dictionary, checked.diagnostics);
        if (!id || !checked.compilation.AddLiteralDictionary(id.Value())) {
            return false;
        }
    }

    auto manifest = checked.sources.TryAdd("Game/SparksPackage.json5",
                                           "{ name: \"Game\", sparks: 1, profile: \"full\" }",
                                           checked.diagnostics);
    auto package = manifest ? checked.compilation.AddPackage(manifest.Value())
                            : Result<uint32>::Failure(manifest.Error());
    auto module = checked.sources.TryAdd("Game/Main.spark", source, checked.diagnostics);
    if (!package || !module ||
        !checked.compilation.AddModule(package.Value(), module.Value(), "Main.spark")) {
        return false;
    }

    checked.main = module.Value();
    if (!checked.compilation.Check(checked.diagnostics)) {
        return false;
    }

    checked.diagnostics.Sort(checked.sources);
    return true;
}

void PrintAssetChecked(Allocator& allocator, const AssetChecked& checked) noexcept {
    StringBuilder<1024> out(allocator);
    static_cast<void>(AppendDiagnostics(out, checked.sources, checked.diagnostics));
    platform::WriteDiagnostic(out.View().Data(), out.ByteCount());
}

// 줄 line(1부터)의 `Asset("` 뒤 따옴표 열(1부터)이다.
uint32 AssetStringColumn(StringView source, uint32 line) noexcept {
    uint32 at = 1;
    usize begin = 0;
    for (usize index = 0; index < source.ByteCount() && at < line; ++index) {
        if (source.Data()[index] == '\n') {
            ++at;
            begin = index + 1;
        }
    }

    constexpr StringView Call = "Asset(";
    for (usize index = begin; index + Call.ByteCount() <= source.ByteCount(); ++index) {
        if (StringView(source.Data() + index, Call.ByteCount()) == Call) {
            return static_cast<uint32>(index - begin + Call.ByteCount() + 1);
        }
    }

    return 0;
}

constexpr StringView AssetSource = R"(fn F() {
    let a: PrefabAsset = Asset("/Game/Crate");
    let b: PrefabAsset? = Asset("/game/CRATE");
    let c: Soft<PrefabAsset> = Asset("/Game/Crat");
    let d: Soft<PrefabAsset>? = Asset("/Game/Nothing/Here");
    let e: Texture = Asset("/Game/Wall");
    let f: Soft<Texture2D> = Asset("/Game/Wall");
    let g: PrefabAsset = Asset("/Game/Wall");
    let h: Soft<Texture> = Asset("/Game/Hidden");
    let i: Texture2D = Asset("/Game/a b");
    _ = a; _ = b; _ = c; _ = d; _ = e; _ = f; _ = g; _ = h; _ = i;
}
)";

} // namespace

// 대조: 있음·대소문자만 다름은 통과, 없는 경로는 S0433(가까운 경로·제시 없음·경로 규칙 위반),
// 기대 타입의 파생이 아니면 S0434(다른 타입·schema에 없는 타입). 하드·소프트·Optional 모두 같다.
TEST(SparksLiteralDictionary_AssetsChecked) {
    SystemAllocator allocator;
    {
        AssetChecked checked(allocator);
        REQUIRE(CheckAssets(checked, AssetDictionary, AssetSource));
        struct Want {
            DiagnosticCode code;
            uint32 line;
            StringView message;
            StringView fix;
        };
        const Want wants[] = {
            {DiagnosticCode::UnknownLiteralName, 4, "Unknown asset '/Game/Crat'.",
             "Write '/Game/Crate'."},
            {DiagnosticCode::UnknownLiteralName, 5, "Unknown asset '/Game/Nothing/Here'.",
             "Cook the asset and export the dictionary again, or use 'Assets.Find<T>(path)' at "
             "run time."},
            {DiagnosticCode::LiteralTypeMismatch, 8,
             "Asset '/Game/Wall' has type 'Texture2D', not 'PrefabAsset'.",
             "Use the path of an asset of type 'PrefabAsset', or change the expected type."},
            {DiagnosticCode::LiteralTypeMismatch, 9,
             "Asset '/Game/Hidden' has type 'HiddenAsset', not 'Texture'.",
             "Use the path of an asset of type 'Texture', or change the expected type."},
            {DiagnosticCode::UnknownLiteralName, 10, "Unknown asset '/Game/a b'.",
             "Cook the asset and export the dictionary again, or use 'Assets.Find<T>(path)' at "
             "run time."},
        };
        bool same = checked.diagnostics.Count() == sizeof(wants) / sizeof(wants[0]);
        const SourceFile& file = checked.sources.Get(checked.main);
        for (usize at = 0; same && at < checked.diagnostics.Count(); ++at) {
            const Diagnostic& diagnostic = checked.diagnostics[at];
            const sparks::SourceLocation location = file.Locate(diagnostic.Span().begin);
            same = diagnostic.Code() == wants[at].code && diagnostic.Source() == checked.main &&
                   location.line == wants[at].line &&
                   location.column == AssetStringColumn(AssetSource, wants[at].line) &&
                   diagnostic.Message() == wants[at].message && diagnostic.Fix() == wants[at].fix;
        }

        if (!same) {
            PrintAssetChecked(allocator, checked);
        }

        CHECK(same);
    }
    CHECK(allocator.Stats().liveAllocations == 0);
}

// 사전이 없거나 `assets` 절이 없으면 경로를 대조하지 않는다(링크가 관문 — c-D7).
TEST(SparksLiteralDictionary_AssetsUnchecked) {
    SystemAllocator allocator;
    const StringView dictionaries[] = {StringView(),
                                       "{ \"format\": 1, \"tags\": { \"names\": [\"A\"] } }"};
    for (const StringView dictionary : dictionaries) {
        AssetChecked checked(allocator);
        REQUIRE(CheckAssets(checked, dictionary, AssetSource));
        CHECK(checked.diagnostics.IsEmpty());
        if (!checked.diagnostics.IsEmpty()) {
            PrintAssetChecked(allocator, checked);
        }
    }

    CHECK(allocator.Stats().liveAllocations == 0);
}

} // namespace sparks_literal_dictionary_asset_tests_file
