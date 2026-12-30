#include <AssetRuntime/CookedManifest.h>
#include <Config/ConfigContext.h>
#include <Config/Tests/ConfigTestSupport.h>
#include <Core/Containers/Array.h>
#include <Core/FileRead.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Text/Path.h>
#include <Core/Text/StringBuilder.h>
#include <InputActions/ActionNameDictionary.h>
#include <InputActions/ActionNameDictionaryBuilder.h>
#include <Platform/Clock.h>
#include <Platform/Fatal.h>
#include <Platform/File.h>
#include <Platform/Process.h>
#include <SparksCompiler/Diagnostic.h>
#include <SparksCompiler/LiteralDictionary.h>
#include <SparksCompiler/Source.h>
#include <SparksDictionaryExport/SparksDictionaryExport.h>
#include <Tags/TagDictionary.h>
#include <Tags/TagDictionaryBuilder.h>
#include <TestSupport/Test.h>

// 리터럴 사전 내보내기 시험이다(Docs/Design/ScriptRuntime/24-EI5h.ko.md 28.6절 h2-D3): golden(정렬·
// 자동 부모·redirect 최종 대상·CVar 타입 대응·Name 제외·없는 원천의 절 생략·같은 원천 같은 byte),
// 에셋 절(25-EI4-Plan.ko.md 29.34절 c5-D5 — 경로 byte 순·노출 타입만·빈 경로 제외), 컴파일러 reader
// 왕복, 파일 내보내기(같은 byte면 다시 쓰지 않는다).
using namespace rocks;
using namespace rocks::sparks;
namespace sparks_dictionary_export_tests_file {

namespace {

// 태그 원천이다. 자동 부모(Character·Damage)와 소문자 이름(byte 순으로 대문자 뒤)이 있고 redirect는
// 사슬(Damage.Burn → Damage.Scorch → Damage.Fire)이다 — 파일에는 최종 대상만 쓴다.
constexpr StringView TagSource = R"json5({
  tags: [
    { name: "Damage.Fire" },
    { name: "zone.safe" },
    { name: "Character.Player" },
    { name: "DamageX" },
  ],
  redirects: [
    { from: "Damage.Scorch", to: "Damage.Fire" },
    { from: "Damage.Burn", to: "Damage.Scorch" },
  ],
})json5";

constexpr StringView ActionSource = R"json5({
  actions: [
    { name: "Gameplay.Reload", id: "6f1c0a3e-9b2d-4c58-a7e1-f0d2c3b4a596" },
    { name: "Gameplay.Jump", id: "0b8f2c1d-3e4a-4b5c-8d6e-7f8091a2b3c4" },
    { name: "Debug.Toggle", id: "9a8b7c6d-5e4f-4a3b-9c2d-1e0f2a3b4c5d" },
  ],
})json5";

// 태그·액션만 있는 사전이다(cvars 절은 없다 — 원천이 없으면 쓰지 않는다).
constexpr StringView TagsAndActionsGolden = R"json({
  "format": 1,
  "tags": {
    "names": [
      "Character",
      "Character.Player",
      "Damage",
      "Damage.Fire",
      "DamageX",
      "zone",
      "zone.safe"
    ],
    "redirects": [
      {
        "from": "Damage.Burn",
        "to": "Damage.Fire"
      },
      {
        "from": "Damage.Scorch",
        "to": "Damage.Fire"
      }
    ]
  },
  "actions": {
    "names": [
      "Debug.Toggle",
      "Gameplay.Jump",
      "Gameplay.Reload"
    ]
  }
}
)json";

constexpr StringView EmptyGolden = "{\n  \"format\": 1\n}\n";

tags::TagDictionary BuildTags(Allocator& allocator) noexcept {
    tags::TagDictionaryBuilder builder(allocator);
    CHECK(builder.TryAddText(TagSource, "Tags.json5"));
    tags::TagDictionary dictionary(allocator);
    StringBuilder<256> report(allocator);
    CHECK(builder.TryBuild(dictionary, report));
    CHECK(report.IsEmpty());
    return dictionary;
}

input::ActionNameDictionary BuildActions(Allocator& allocator) noexcept {
    input::ActionNameDictionaryBuilder builder(allocator);
    CHECK(builder.TryAddText(ActionSource, "Actions.json5"));
    input::ActionNameDictionary dictionary(allocator);
    StringBuilder<256> report(allocator);
    CHECK(builder.TryBuild(dictionary, report));
    CHECK(report.IsEmpty());
    return dictionary;
}

// 시험 CVar 하나다.
struct ExportVariable {
    StringView name;
    config::ConsoleValueType type;
    StringView defaultValue;
};

// 등록 순서와 byte 순이 다르다. Name 변수는 사전에 쓰지 않는다.
constexpr ExportVariable ExportVariables[] = {
    {"game.export.speed", config::ConsoleValueType::Float, "1.5"},
    {"game.export.count", config::ConsoleValueType::Int32, "3"},
    {"game.export.big", config::ConsoleValueType::Int64, "7"},
    {"game.export.ratio", config::ConsoleValueType::Double, "0.5"},
    {"game.export.enabled", config::ConsoleValueType::Bool, "true"},
    {"game.export.label", config::ConsoleValueType::String, "door"},
    {"game.export.level", config::ConsoleValueType::Name, "Start"},
};

bool RegisterExportVariables(config::ConfigContext& context) noexcept {
    for (const ExportVariable& variable : ExportVariables) {
        config::DynamicVarDefinition definition;
        definition.name = variable.name;
        definition.help = "export test";
        definition.type = variable.type;
        definition.defaultValue = variable.defaultValue;
        if (!context.RegisterDynamic(definition)) {
            return false;
        }
    }

    return true;
}

// text에서 needle의 위치다(없으면 ByteCount()).
usize OffsetOf(StringView text, StringView needle) noexcept {
    for (usize at = 0; at + needle.ByteCount() <= text.ByteCount(); ++at) {
        if (StringView(text.Data() + at, needle.ByteCount()) == needle) {
            return at;
        }
    }

    return text.ByteCount();
}

bool SameText(StringView actual, StringView expected) noexcept {
    if (actual == expected) {
        return true;
    }

    platform::WriteDiagnostic(actual.Data(), actual.ByteCount());
    return false;
}

// 시험 에셋 타입이다. Texture2D는 노출 표에 없다(대표 타입이 그것인 에셋은 빠진다).
constexpr TypeId PrefabTypeId{0x5a7e, 0xa3};
constexpr TypeId SoundTypeId{0x5a7e, 0xa4};
constexpr TypeId HiddenTypeId{0x5a7e, 0xa5};

struct ManifestAsset {
    uint64 id;
    TypeId type;
    StringView path;
};

// 매니페스트 순서(AssetId 순)와 경로 byte 순이 다르다. 대소문자는 byte 순(대문자 앞)이다.
constexpr ManifestAsset ManifestAssets[] = {
    {1, PrefabTypeId, "/Game/Props/Crate"},  {2, SoundTypeId, "/Game/Audio/Door"},
    {3, HiddenTypeId, "/Game/Hidden/Thing"}, {4, PrefabTypeId, ""},
    {5, PrefabTypeId, "/Game/props/barrel"},
};

bool BuildManifest(CookedManifest& manifest, Allocator& allocator) noexcept {
    for (const ManifestAsset& asset : ManifestAssets) {
        auto entry = manifest.entries.TryEmplaceBack(allocator);
        if (!entry) {
            return false;
        }

        CookedManifestEntry& made = *entry.Value();
        made.asset = AssetId{Guid{0, asset.id}};
        made.type = asset.type;
        if (!made.pathHint.TryAssign(asset.path)) {
            return false;
        }
    }

    return true;
}

constexpr SparksDictionaryAssetType ExposedAssetTypes[] = {
    {PrefabTypeId, "PrefabAsset"},
    {SoundTypeId, "SoundAsset"},
};

constexpr StringView AssetsGolden = R"json({
  "format": 1,
  "assets": [
    {
      "path": "/Game/Audio/Door",
      "type": "SoundAsset"
    },
    {
      "path": "/Game/Props/Crate",
      "type": "PrefabAsset"
    },
    {
      "path": "/Game/props/barrel",
      "type": "PrefabAsset"
    }
  ]
}
)json";

// 시험마다 쓰는 임시 폴더다(끝에 지운다).
class ExportTempFolder final {
public:
    explicit ExportTempFolder(Allocator& allocator) noexcept : root_(allocator) {
        CHECK(root_.TryAppendFormat("rocks-sparks-dictionary-export-{}-{}",
                                    platform::CurrentProcessId(), platform::MonotonicTicks()));
    }

    ~ExportTempFolder() noexcept {
        static_cast<void>(platform::DeleteDirectoryTree(platform::PhysicalFileSystem(),
                                                        root_.View().Data(), root_.ByteCount()));
    }

    StringView Root() const noexcept {
        return root_.View();
    }

private:
    StringBuilder<128> root_;
};

} // namespace

TEST(SparksDictionaryExport_TagsAndActionsGolden) {
    SystemAllocator allocator;
    const tags::TagDictionary tagDictionary = BuildTags(allocator);
    const input::ActionNameDictionary actionDictionary = BuildActions(allocator);
    SparksDictionarySources sources;
    sources.tags = &tagDictionary;
    sources.actions = &actionDictionary;

    StringBuilder<1024> first(allocator);
    REQUIRE(WriteSparksDictionary(sources, first));
    CHECK(SameText(first.View(), TagsAndActionsGolden));
    StringBuilder<1024> second(allocator);
    REQUIRE(WriteSparksDictionary(sources, second));
    CHECK(second.View() == first.View());

    // 원천이 없으면 그 절을 쓰지 않는다.
    StringBuilder<64> empty(allocator);
    REQUIRE(WriteSparksDictionary(SparksDictionarySources{}, empty));
    CHECK(SameText(empty.View(), EmptyGolden));

    // redirect가 없는 태그 사전도 빈 redirects 배열을 쓴다.
    tags::TagDictionaryBuilder plainBuilder(allocator);
    REQUIRE(plainBuilder.TryAddText(R"({ tags: [ { name: "A" } ] })", "Plain.json5"));
    tags::TagDictionary plain(allocator);
    StringBuilder<64> report(allocator);
    REQUIRE(plainBuilder.TryBuild(plain, report));
    SparksDictionarySources plainSources;
    plainSources.tags = &plain;
    StringBuilder<128> plainText(allocator);
    REQUIRE(WriteSparksDictionary(plainSources, plainText));
    CHECK(SameText(plainText.View(), "{\n  \"format\": 1,\n  \"tags\": {\n    \"names\": [\n      "
                                     "\"A\"\n    ],\n    \"redirects\": []\n  }\n}\n"));
}

TEST(SparksDictionaryExport_CVarTypes) {
    test::config::ConfigFixture fixture(test::config::DevelopmentRules());
    config::ConfigContext& context = fixture.Context();
    REQUIRE(RegisterExportVariables(context));
    SparksDictionarySources sources;
    sources.settings = &context;

    StringBuilder<2048> text(fixture.system);
    REQUIRE(WriteSparksDictionary(sources, text));
    const StringView view = text.View();
    // 타입 대응(바인딩 d-D4): Int32·Int64는 int, Float·Double은 float.
    const StringView entries[] = {
        "{\n      \"name\": \"game.export.big\",\n      \"type\": \"int\"\n    }",
        "{\n      \"name\": \"game.export.count\",\n      \"type\": \"int\"\n    }",
        "{\n      \"name\": \"game.export.enabled\",\n      \"type\": \"bool\"\n    }",
        "{\n      \"name\": \"game.export.label\",\n      \"type\": \"string\"\n    }",
        "{\n      \"name\": \"game.export.ratio\",\n      \"type\": \"float\"\n    }",
        "{\n      \"name\": \"game.export.speed\",\n      \"type\": \"float\"\n    }",
    };

    usize previous = 0;
    for (const StringView entry : entries) {
        const usize at = OffsetOf(view, entry);
        CHECK(at < view.ByteCount());
        CHECK(at >= previous); // byte 순
        previous = at;
    }

    CHECK(OffsetOf(view, "game.export.level") == view.ByteCount());
    CHECK(OffsetOf(view, "\"tags\"") == view.ByteCount());
    CHECK(OffsetOf(view, "\"actions\"") == view.ByteCount());
    if (previous >= view.ByteCount()) {
        platform::WriteDiagnostic(view.Data(), view.ByteCount());
    }
}

TEST(SparksDictionaryExport_CompilerReadsIt) {
    test::config::ConfigFixture fixture(test::config::DevelopmentRules());
    Allocator& allocator = fixture.system;
    REQUIRE(RegisterExportVariables(fixture.Context()));
    const tags::TagDictionary tagDictionary = BuildTags(allocator);
    const input::ActionNameDictionary actionDictionary = BuildActions(allocator);
    SparksDictionarySources sources;
    sources.tags = &tagDictionary;
    sources.actions = &actionDictionary;
    sources.settings = &fixture.Context();
    StringBuilder<2048> text(allocator);
    REQUIRE(WriteSparksDictionary(sources, text));

    SourceSet sourceSet(allocator);
    DiagnosticList diagnostics(allocator);
    LiteralDictionary dictionary(allocator);
    auto id = sourceSet.TryAdd("Schema/Engine.sparkdict.json", text.View(), diagnostics);
    REQUIRE(id);
    auto read = ReadLiteralDictionary(sourceSet, id.Value(), diagnostics, dictionary);
    REQUIRE(read);
    CHECK(read.Value());
    CHECK(diagnostics.Count() == 0);

    CHECK(dictionary.HasSection(LiteralKind::Tag));
    CHECK(dictionary.Count(LiteralKind::Tag) == 7);
    CHECK(dictionary.Contains(LiteralKind::Tag, "Damage"));
    CHECK(dictionary.Contains(LiteralKind::Tag, "zone.safe"));
    CHECK(!dictionary.Contains(LiteralKind::Tag, "Damage.Burn"));
    CHECK(dictionary.RedirectOf("Damage.Burn") == "Damage.Fire");
    CHECK(dictionary.RedirectOf("Damage.Scorch") == "Damage.Fire");
    CHECK(dictionary.Count(LiteralKind::Action) == 3);
    CHECK(dictionary.Contains(LiteralKind::Action, "Gameplay.Jump"));
    CHECK(dictionary.HasSection(LiteralKind::CVar));
    CHECK(dictionary.CVarType("game.export.speed") == LiteralValueType::Float);
    CHECK(dictionary.CVarType("game.export.ratio") == LiteralValueType::Float);
    CHECK(dictionary.CVarType("game.export.count") == LiteralValueType::Int);
    CHECK(dictionary.CVarType("game.export.big") == LiteralValueType::Int);
    CHECK(dictionary.CVarType("game.export.enabled") == LiteralValueType::Bool);
    CHECK(dictionary.CVarType("game.export.label") == LiteralValueType::String);
    CHECK(dictionary.CVarType("game.export.level") == LiteralValueType::None);
}

// 에셋 절(c5-D5): 경로 byte 순, 노출 표에 없는 대표 타입·빈 경로 제외, 같은 원천 같은 byte,
// 컴파일러 reader 왕복(대소문자 무시 찾기·타입). 노출 표가 비면 빈 절이다.
TEST(SparksDictionaryExport_AssetsGoldenAndRoundTrip) {
    SystemAllocator allocator;
    {
        CookedManifest manifest(allocator);
        REQUIRE(BuildManifest(manifest, allocator));
        SparksDictionarySources sources;
        sources.assets.manifest = &manifest;
        sources.assets.types = ExposedAssetTypes;
        StringBuilder<1024> first(allocator);
        REQUIRE(WriteSparksDictionary(sources, first));
        CHECK(SameText(first.View(), AssetsGolden));
        StringBuilder<1024> second(allocator);
        REQUIRE(WriteSparksDictionary(sources, second));
        CHECK(second.View() == first.View());

        SourceSet sourceSet(allocator);
        DiagnosticList diagnostics(allocator);
        LiteralDictionary dictionary(allocator);
        auto id = sourceSet.TryAdd("Schema/Engine.sparkdict.json", first.View(), diagnostics);
        REQUIRE(id);
        auto read = ReadLiteralDictionary(sourceSet, id.Value(), diagnostics, dictionary);
        REQUIRE(read);
        CHECK(read.Value());
        CHECK(diagnostics.Count() == 0);
        REQUIRE(dictionary.Count(LiteralKind::Asset) == 3);
        usize index = 0;
        auto found = dictionary.FindAsset("/game/PROPS/crate", index);
        REQUIRE(found);
        CHECK(found.Value());
        CHECK(dictionary.NameAt(LiteralKind::Asset, index) == "/Game/Props/Crate");
        CHECK(dictionary.AssetTypeAt(index) == "PrefabAsset");
        auto hidden = dictionary.FindAsset("/Game/Hidden/Thing", index);
        CHECK(hidden && !hidden.Value());

        // 노출 표가 비면 절은 있되 비어 있다(대조하는 사전에 노출 에셋이 없다).
        SparksDictionarySources none;
        none.assets.manifest = &manifest;
        StringBuilder<128> empty(allocator);
        REQUIRE(WriteSparksDictionary(none, empty));
        CHECK(SameText(empty.View(), "{\n  \"format\": 1,\n  \"assets\": []\n}\n"));
    }
    CHECK(allocator.Stats().liveAllocations == 0);
}

TEST(SparksDictionaryExport_WritesOnlyWhenChanged) {
    SystemAllocator allocator;
    const tags::TagDictionary tagDictionary = BuildTags(allocator);
    const input::ActionNameDictionary actionDictionary = BuildActions(allocator);
    SparksDictionarySources sources;
    sources.tags = &tagDictionary;
    ExportTempFolder folder(allocator);
    auto directory = Path::Combine(allocator, folder.Root(), "Intermediate/Sparks");
    REQUIRE(directory);
    platform::FileSystem& files = platform::PhysicalFileSystem();

    // 폴더가 없으면 만들어 쓴다.
    auto first = ExportSparksDictionary(files, allocator, directory.Value().View(),
                                        "Engine.sparkdict.json", sources);
    REQUIRE(first);
    CHECK(first.Value().written);
    // 같은 byte면 다시 쓰지 않는다.
    auto same = ExportSparksDictionary(files, allocator, directory.Value().View(),
                                       "Engine.sparkdict.json", sources);
    REQUIRE(same);
    CHECK(!same.Value().written);
    // 원천이 바뀌면(절이 늘어 크기가 다르다) 다시 쓴다.
    sources.actions = &actionDictionary;
    auto changed = ExportSparksDictionary(files, allocator, directory.Value().View(),
                                          "Engine.sparkdict.json", sources);
    REQUIRE(changed);
    CHECK(changed.Value().written);

    auto path = Path::Combine(allocator, directory.Value().View(), "Engine.sparkdict.json");
    REQUIRE(path);
    Array<uint8> bytes(allocator);
    bool existed = false;
    REQUIRE(ReadWholeFile(files, path.Value().View(), 4096, bytes, existed));
    CHECK(existed);
    CHECK(SameText(StringView(reinterpret_cast<const char*>(bytes.Data()), bytes.Size()),
                   TagsAndActionsGolden));
}

} // namespace sparks_dictionary_export_tests_file
