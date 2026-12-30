#include <TestSupport/Test.h>
#include <Base/Compiler.h>
#include <Core/FileRead.h>
#include <Core/Guid.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Text/StringBuilder.h>
#include <Localization/MetadataTextId.h>
#include <Localization/Text.h>
#include <Localization/TextKeyView.h>
#include <Localization/TextMemory.h>
#include <LocalizationTools/MetadataTextGather.h>
#include <LocalizationTools/TextSync.h>
#include <Object/EditorDisplayText.h>
#include <Object/TypeLease.h>
#include <Object/TypeRegistry.h>
#include <Platform/Atomics.h>
#include <Platform/Clock.h>
#include <Platform/File.h>
#include <ReflectionTestFixtures/EditorButtonFixture.generated.h>
#include <ReflectionTestFixtures/EditorMetaFixture.generated.h>
#include <ReflectionTestFixtures/InterfaceFixture.generated.h>
#include <ReflectionTestFixtures/ReflectionFixture.generated.h>
#include <ReflectionTestFixtures/StructInheritanceFixture.generated.h>
#include <ReflectionTestFixtures/TextFixture.generated.h>
#include <stdio.h>

// 리플렉션 등록부에서 메타데이터 문구 모으기(Docs/Design/Localization 7.3절 "LZ5a2d1 구현 규칙",
// 10장 "리플렉션에서 메타데이터 모으기"): 편집 메타 fixture 타입의 문구 golden(원문·문맥·순서),
// 키·원문이 런타임 Text 함수와 같음, 상속 필드는 선언한 타입만(다단 클래스·struct), 범주 경로는
// 모듈 안 한 번, Hidden 열거자·열거자 도움말·음수 값, interface, 등록부에 없는 타입·두 번 귀속된
// 타입은 problem, 빈 모듈, 대소문자만 다른 모듈 이름, 결정적, 두 모듈의 같은 범주를
// SyncTextFiles가 한 번 씀.
using namespace rocks;

namespace metadata_text_gather_tests_file {

namespace {

using reflection_fixture::Bias;
using reflection_fixture::EditorButtonChild;
using reflection_fixture::EditorButtonTarget;
using reflection_fixture::EditorMetaChild;
using reflection_fixture::EditorMetaEntry;
using reflection_fixture::EditorMetaFeatures;
using reflection_fixture::EditorMetaHiding;
using reflection_fixture::EditorMetaHolder;
using reflection_fixture::EditorMetaMode;
using reflection_fixture::EditorMetaShowing;
using reflection_fixture::IFixtureMarked;
using reflection_fixture::InheritBase;
using reflection_fixture::InheritLeaf;
using reflection_fixture::InheritMiddle;
using reflection_fixture::TextQuality;
using reflection_fixture::TextureGroup;

constexpr StringView FixtureIds = "Core/Source/Developer/Fixture/Fixture.rocksids.json";
constexpr StringView OtherIds = "Core/Source/Developer/Other/Other.rocksids.json";
constexpr StringView MissingName = "rocks::reflection_fixture::NotRegistered";
constexpr Guid MissingId{0x4d495353494e4721ull, 0x0000000000000001ull};
constexpr int64 DoubleValue = 3;

// 시험 파일 읽기 한도와 작업 폴더 이름 버퍼 크기다.
constexpr uint64 GatherMaxFileBytes = 1u << 20;
constexpr usize GatherRootBytes = 160;

// 편집 메타 fixture 타입을 등록한 등록부다.
struct GatherRegistry {
    GatherRegistry() : types(allocator) {
        CHECK(GeneratedType<EditorMetaMode>::Register(types));
        CHECK(GeneratedType<EditorButtonTarget>::Register(types));
        CHECK(GeneratedType<EditorButtonChild>::Register(types));
        CHECK(GeneratedType<EditorMetaFeatures>::Register(types));
        CHECK(GeneratedType<EditorMetaEntry>::Register(types));
        CHECK(GeneratedType<EditorMetaHolder>::Register(types));
        CHECK(GeneratedType<EditorMetaChild>::Register(types));
        CHECK(GeneratedType<EditorMetaHiding>::Register(types));
        CHECK(GeneratedType<TextQuality>::Register(types));
        CHECK(GeneratedType<IFixtureMarked>::Register(types));
        CHECK(GeneratedType<EditorMetaShowing>::Register(types));
        CHECK(GeneratedType<InheritBase>::Register(types));
        CHECK(GeneratedType<InheritMiddle>::Register(types));
        CHECK(GeneratedType<InheritLeaf>::Register(types));
        CHECK(GeneratedType<TextureGroup>::Register(types));
        CHECK(GeneratedType<Bias>::Register(types));
    }

    SystemAllocator allocator;
    TypeRegistry types;
};

void AddType(MetadataGatherModule& module, Guid id, StringView name) {
    MetadataGatherType type;
    type.id = id;
    CHECK(type.name.TryAssign(name));
    CHECK(module.types.TryPushBack(Move(type)));
}

template <typename T>
void AddType(MetadataGatherModule& module) {
    AddType(module, GeneratedType<T>::Id(), "fixture");
}

MetadataGatherModule MakeModule(StringView name, StringView ids) {
    MetadataGatherModule module;
    CHECK(module.name.TryAssign(name));
    CHECK(module.idsFile.TryAssign(ids));
    return module;
}

// 편집 메타 클래스 셋·struct·enum을 가진 모듈이다.
MetadataGatherModule MakeFixtureModule() {
    MetadataGatherModule module = MakeModule("Fixture", FixtureIds);
    AddType<EditorMetaHolder>(module);
    AddType<EditorMetaChild>(module);
    AddType<EditorMetaHiding>(module);
    AddType<EditorMetaEntry>(module);
    AddType<EditorMetaMode>(module);
    return module;
}

// domain 문구를 `원문 | 문맥` 줄로 보인다(원문의 줄바꿈은 `\n`으로).
String Dump(const TextSyncDomain& domain) {
    String out(TextAllocator());
    for (const TextSyncText& text : domain.texts) {
        for (usize index = 0; index < text.source.View().ByteCount(); ++index) {
            const char c = text.source.View().Data()[index];
            CHECK(out.TryAppend(c == '\n' ? StringView("\\n") : StringView(&c, 1)));
        }

        CHECK(out.TryAppend(" | "));
        CHECK(out.TryAppend(text.context.View()));
        CHECK(out.TryAppend("\n"));
    }

    return out;
}

void CheckDump(const TextSyncDomain& domain, StringView expected) {
    const String actual = Dump(domain);
    CHECK(actual.View() == expected);
    if (actual.View() != expected) {
        printf("--- gathered %.*s\n%.*s---\n", static_cast<int>(domain.name.View().ByteCount()),
               domain.name.View().Data(), static_cast<int>(actual.View().ByteCount()),
               actual.View().Data());
    }
}

const TextSyncText* FindContext(const TextSyncDomain& domain, StringView context) {
    for (const TextSyncText& text : domain.texts) {
        if (text.context.View() == context) {
            return &text;
        }
    }

    return nullptr;
}

String KeyOf(TextId id) {
    auto key = TryFormat(TextAllocator(), "{}", id);
    CHECK(key);
    return key ? Move(key.Value()) : String(TextAllocator());
}

Guid FieldIdOf(const TypeSchema& schema, StringView name) {
    for (const FieldSchema& field : schema.fields) {
        if (StringView(field.name.Data(), field.name.Size()) == name) {
            return field.id;
        }
    }

    CHECK(false);
    return Guid{};
}

// 작업 폴더 아래 시험 전용 폴더다(소멸 때 지운다).
struct GatherScratch {
    GatherScratch() noexcept {
        static uint32 counter = 0;
        FixedStringBuilder text{Span<char>(root)};
        (void)text.TryAppendFormat(
            "rocks-metadata-gather-{}-{}", platform::MonotonicNanoseconds(),
            platform::AtomicFetchAdd<platform::MemoryOrder::Relaxed>(&counter, 1u));
        length = text.ByteCount();
        (void)platform::PhysicalFileSystem().MakeDirectory(root, length);
    }

    ~GatherScratch() noexcept {
        (void)platform::DeleteDirectoryTree(platform::PhysicalFileSystem(), root, length);
    }

    String Path(StringView relative) const {
        String path(TextAllocator());
        CHECK(path.TryAssign(StringView(root, length)));
        CHECK(path.TryAppend("/"));
        CHECK(path.TryAppend(relative));
        return path;
    }

    // 파일 내용이다. 없으면 "<missing>"이다.
    String Read(StringView relative) const {
        Array<uint8> bytes(TextAllocator());
        bool existed = false;
        CHECK(ReadWholeFile(platform::PhysicalFileSystem(), Path(relative).View(),
                            GatherMaxFileBytes, bytes, existed));
        String text(TextAllocator());
        CHECK(text.TryAssign(
            existed ? StringView(reinterpret_cast<const char*>(bytes.Data()), bytes.Size())
                    : StringView("<missing>")));
        return text;
    }

    char root[GatherRootBytes]{};
    usize length = 0;
};

// 런타임 Text 함수가 만든 문구 하나다(키는 Text의 id 표준형, 원문은 SourcePattern).
struct RuntimeText {
    String key{TextAllocator()};
    String source{TextAllocator()};
};

// text의 id·원문을 out에 더한다(빈 Text — 도움말 없음 — 는 건너뛴다). 같은 키는 한 번이고 원문이
// 같아야 한다.
void AddRuntime(Array<RuntimeText>& out, Result<Text> text) {
    REQUIRE(text);
    if (!text.Value().IsValid()) {
        return;
    }

    TextKeyPartIdentity identity;
    REQUIRE(ReadTextKeyPart(text.Value(), identity));
    CHECK(identity.metadata);
    RuntimeText entry;
    entry.key = KeyOf(identity.id);
    CHECK(entry.source.TryAssign(text.Value().SourcePattern()));
    for (const RuntimeText& seen : out) {
        if (seen.key.View() == entry.key.View()) {
            CHECK(seen.source.View() == entry.source.View());
            return;
        }
    }

    CHECK(out.TryPushBack(Move(entry)));
}

void AddRuntimeCategories(Array<RuntimeText>& out, StringView category) {
    for (usize index = 0; index < category.ByteCount(); ++index) {
        if (category.Data()[index] == '|') {
            AddRuntime(out, CategoryText(category.SliceBytes(0, index)));
        }
    }

    if (!category.IsEmpty()) {
        AddRuntime(out, CategoryText(category));
    }
}

// 필드를 가진 가장 먼 조상 타입의 schema로 field의 런타임 문구를 더한다(EditorDisplayText의
// declaring 규칙).
void AddRuntimeField(TypeRegistry& types, const TypeLease& lease, TypeKind kind,
                     const FieldSchema& field, Array<RuntimeText>& out) {
    TypeLease declaring;
    auto current = lease.Clone();
    REQUIRE(current);
    declaring = Move(current.Value());
    while (declaring.Schema().baseType != TypeId{}) {
        auto base = kind == TypeKind::Class
                        ? types.Acquire(declaring.Schema().baseType)
                        : types.AcquireValueType(declaring.Schema().baseType, kind);
        REQUIRE(base);
        if (base.Value().FieldIndex(field.id) == TypeLease::NoField) {
            break;
        }

        declaring = Move(base.Value());
    }

    AddRuntime(out, FieldDisplayName(declaring.Schema(), field));
    AddRuntime(out, FieldHelp(declaring.Schema(), field));
    AddRuntimeCategories(out, FieldCategorySource(field));
}

// 타입 하나의 모든 런타임 문구다(상속 필드도 — 선언한 타입의 키로 겹쳐 한 번이 된다).
void AddRuntimeType(TypeRegistry& types, Guid id, Array<RuntimeText>& out) {
    Array<TypeVersionEntry> entries(TextAllocator());
    REQUIRE(types.ListTypeVersions(entries));
    TypeKind kind = TypeKind::Class;
    for (const TypeVersionEntry& entry : entries) {
        kind = entry.type == id ? entry.kind : kind;
    }

    auto lease = kind == TypeKind::Class ? types.Acquire(id) : types.AcquireValueType(id, kind);
    REQUIRE(lease);
    if (kind == TypeKind::Enum) {
        const EnumSchema& schema = lease.Value().Enum();
        AddRuntime(out, EnumDisplayName(schema));
        AddRuntime(out, EnumHelp(schema));
        if (schema.editor != nullptr) {
            AddRuntimeCategories(
                out, StringView(schema.editor->category.Data(), schema.editor->category.Size()));
        }

        for (usize index = 0; index < schema.values.Size(); ++index) {
            AddRuntime(out, EnumeratorDisplayName(schema, index));
            AddRuntime(out, EnumeratorHelp(schema, index));
        }

        return;
    }

    const TypeSchema& schema = lease.Value().Schema();
    AddRuntime(out, TypeDisplayName(schema));
    AddRuntime(out, TypeHelp(schema));
    if (schema.editor != nullptr) {
        AddRuntimeCategories(
            out, StringView(schema.editor->category.Data(), schema.editor->category.Size()));
        for (const EditorButtonMeta& button : schema.editor->buttons) {
            AddRuntime(out, EditorButtonDisplayName(schema, button));
            AddRuntime(out, EditorButtonHelp(schema, button));
            AddRuntimeCategories(out, StringView(button.category.Data(), button.category.Size()));
        }
    }

    for (const FieldSchema& field : schema.fields) {
        AddRuntimeField(types, lease.Value(), kind, field, out);
    }
}

bool Contains(StringView text, StringView part) {
    for (usize index = 0; index + part.ByteCount() <= text.ByteCount(); ++index) {
        if (text.SliceBytes(index, part.ByteCount()) == part) {
            return true;
        }
    }

    return false;
}

} // namespace

TEST(TextMetaGather_FixtureGolden) {
    GatherRegistry registry;
    const MetadataGatherModule module = MakeFixtureModule();
    Array<TextSyncDomain> domains(TextAllocator());
    Array<MetadataGatherProblem> problems(TextAllocator());
    REQUIRE(GatherMetadataTexts(registry.types, Span<const MetadataGatherModule>(&module, 1),
                                domains, problems));
    CHECK(problems.IsEmpty());
    REQUIRE(domains.Size() == 1);
    CHECK(domains[0].name.View() == "Fixture");
#if ROCKS_WITH_EDITOR_DATA
    // 필드는 schema 순(FieldId 순 — 선언 순이 아니다)이다. 자식 클래스(EditorMetaChild)는 자기
    // 필드가 없어 타입 항목만, EditorMetaHiding은 자기 필드
    // caption만이다. 범주는 모듈 안 처음 쓰인 자리에서 한 번이다(caption의 Text, Entry의 Fixtures는
    // 이미 있다). 노출 없는 필드(hidden)도 모은다.
    CheckDump(
        domains[0],
        "Editor Meta Holder | rocks::reflection_fixture::EditorMetaHolder DisplayName\n"
        "Holds every editor specifier. | rocks::reflection_fixture::EditorMetaHolder Help\n"
        "Fixtures | Category Fixtures\n"
        "Editor | Category Fixtures|Editor\n"
        "Note | rocks::reflection_fixture::EditorMetaHolder::note DisplayName\n"
        "Text | Category Text\n"
        "Kind | rocks::reflection_fixture::EditorMetaHolder::kind DisplayName\n"
        "Refs | Category Refs\n"
        "Pace | rocks::reflection_fixture::EditorMetaHolder::pace DisplayName\n"
        "Conditions | Category Conditions\n"
        "Bytes | rocks::reflection_fixture::EditorMetaHolder::bytes DisplayName\n"
        "Lists | Category Lists\n"
        "Delay | rocks::reflection_fixture::EditorMetaHolder::delay DisplayName\n"
        "Seconds before respawn.\\nZero disables. | "
        "rocks::reflection_fixture::EditorMetaHolder::delay Help\n"
        "Tuning | Category Tuning\n"
        "Limits | Category Tuning|Limits\n"
        "Hidden | rocks::reflection_fixture::EditorMetaHolder::hidden DisplayName\n"
        "Offset | rocks::reflection_fixture::EditorMetaHolder::offset DisplayName\n"
        "Fallback Pace | rocks::reflection_fixture::EditorMetaHolder::fallbackPace DisplayName\n"
        "Strength | rocks::reflection_fixture::EditorMetaHolder::strength DisplayName\n"
        "Link | rocks::reflection_fixture::EditorMetaHolder::link DisplayName\n"
        "Limit | rocks::reflection_fixture::EditorMetaHolder::limit DisplayName\n"
        "Preset | rocks::reflection_fixture::EditorMetaHolder::preset DisplayName\n"
        "Watch | rocks::reflection_fixture::EditorMetaHolder::watch DisplayName\n"
        "Ratio | rocks::reflection_fixture::EditorMetaHolder::ratio DisplayName\n"
        "Entries | rocks::reflection_fixture::EditorMetaHolder::entries DisplayName\n"
        "Use Limit | rocks::reflection_fixture::EditorMetaHolder::useLimit DisplayName\n"
        "Mode | rocks::reflection_fixture::EditorMetaHolder::mode DisplayName\n"
        "Advanced Mode | rocks::reflection_fixture::EditorMetaHolder::advancedMode DisplayName\n"
        "Fallback | rocks::reflection_fixture::EditorMetaHolder::fallback DisplayName\n"
        "Boost | rocks::reflection_fixture::EditorMetaHolder::boost DisplayName\n"
        "Features | rocks::reflection_fixture::EditorMetaHolder::features DisplayName\n"
        "Editor Meta Child | rocks::reflection_fixture::EditorMetaChild DisplayName\n"
        "Editor Meta Hiding | rocks::reflection_fixture::EditorMetaHiding DisplayName\n"
        "Caption | rocks::reflection_fixture::EditorMetaHiding::caption DisplayName\n"
        "Editor Meta Entry | rocks::reflection_fixture::EditorMetaEntry DisplayName\n"
        "Weight | rocks::reflection_fixture::EditorMetaEntry::weight DisplayName\n"
        "Rank | rocks::reflection_fixture::EditorMetaEntry::rank DisplayName\n"
        "Editor Meta Mode | rocks::reflection_fixture::EditorMetaMode DisplayName\n"
        "How fast the fixture runs. | rocks::reflection_fixture::EditorMetaMode Help\n"
        "Off | rocks::reflection_fixture::EditorMetaMode::Off DisplayName\n"
        "Fast | rocks::reflection_fixture::EditorMetaMode::Fast DisplayName\n"
        "Slow | rocks::reflection_fixture::EditorMetaMode::Slow DisplayName\n"
        "2x | rocks::reflection_fixture::EditorMetaMode::Double DisplayName\n");
#endif

    // 모든 키는 표준형 TextId이고 문구 자리는 귀속 파일·0행이다.
    for (const TextSyncText& text : domains[0].texts) {
        CHECK(TryParseMetadataTextKey(text.key.View()));
        CHECK(text.file.View() == FixtureIds);
        CHECK(text.line == 0);
        CHECK(text.note.View().IsEmpty());
        CHECK(text.maxChars == 0);
    }
}

TEST(TextMetaGather_KeysFollowDeclaringType) {
    GatherRegistry registry;
    const MetadataGatherModule module = MakeFixtureModule();
    Array<TextSyncDomain> domains(TextAllocator());
    Array<MetadataGatherProblem> problems(TextAllocator());
    REQUIRE(GatherMetadataTexts(registry.types, Span<const MetadataGatherModule>(&module, 1),
                                domains, problems));
    REQUIRE(domains.Size() == 1);
    const TextSyncDomain& domain = domains[0];
    auto holder = registry.types.Acquire(GeneratedType<EditorMetaHolder>::Id());
    REQUIRE(holder);
    const TypeSchema& schema = holder.Value().Schema();
    const Guid holderId = GeneratedType<EditorMetaHolder>::Id();
    const Guid delay = FieldIdOf(schema, "delay");

    const TextSyncText* type =
        FindContext(domain, "rocks::reflection_fixture::EditorMetaHolder DisplayName");
    REQUIRE(type != nullptr);
    CHECK(type->key.View() ==
          KeyOf(MetadataTextId(holderId, Guid{}, MetadataTextKind::TypeDisplayName)).View());

    const TextSyncText* name =
        FindContext(domain, "rocks::reflection_fixture::EditorMetaHolder::delay DisplayName");
    REQUIRE(name != nullptr);
    CHECK(name->key.View() ==
          KeyOf(MetadataTextId(holderId, delay, MetadataTextKind::FieldDisplayName)).View());

    const TextSyncText* child =
        FindContext(domain, "rocks::reflection_fixture::EditorMetaChild DisplayName");
    REQUIRE(child != nullptr);
    CHECK(child->key.View() == KeyOf(MetadataTextId(GeneratedType<EditorMetaChild>::Id(), Guid{},
                                                    MetadataTextKind::TypeDisplayName))
                                   .View());

    // 상속 필드는 자식 타입 id로 모으지 않는다(선언한 타입 하나만).
    const String inherited = KeyOf(MetadataTextId(GeneratedType<EditorMetaChild>::Id(), delay,
                                                  MetadataTextKind::FieldDisplayName));
    for (const TextSyncText& text : domain.texts) {
        CHECK(text.key.View() != inherited.View());
    }

    const TextSyncText* doubled =
        FindContext(domain, "rocks::reflection_fixture::EditorMetaMode::Double DisplayName");
    REQUIRE(doubled != nullptr);
    CHECK(doubled->key.View() == KeyOf(MetadataTextId(GeneratedType<EditorMetaMode>::Id(),
                                                      MetadataEnumeratorItem(DoubleValue),
                                                      MetadataTextKind::EnumeratorDisplayName))
                                     .View());
#if ROCKS_WITH_EDITOR_DATA
    const TextSyncText* help =
        FindContext(domain, "rocks::reflection_fixture::EditorMetaHolder::delay Help");
    REQUIRE(help != nullptr);
    CHECK(help->key.View() ==
          KeyOf(MetadataTextId(holderId, delay, MetadataTextKind::FieldHelp)).View());

    const TextSyncText* limits = FindContext(domain, "Category Tuning|Limits");
    REQUIRE(limits != nullptr);
    CHECK(limits->key.View() == KeyOf(CategoryTextId("Tuning|Limits")).View());
    CHECK(limits->source.View() == "Limits");
#endif
}

TEST(TextMetaGather_ProblemsAndOtherKinds) {
    GatherRegistry registry;
    MetadataGatherModule modules[3] = {MakeFixtureModule(), MakeModule("Other", OtherIds),
                                       MakeModule("Empty", OtherIds)};
    AddType(modules[1], MissingId, MissingName);
    AddType<TextQuality>(modules[1]);
    AddType<IFixtureMarked>(modules[1]);
    AddType<EditorMetaFeatures>(modules[1]);
    Array<TextSyncDomain> domains(TextAllocator());
    Array<MetadataGatherProblem> problems(TextAllocator());
    REQUIRE(GatherMetadataTexts(registry.types, Span<const MetadataGatherModule>(modules, 3),
                                domains, problems));

    // 등록부에 없는 타입은 problem이고 나머지는 계속 모은다.
    REQUIRE(problems.Size() == 1);
    CHECK(problems[0].module.View() == "Other");
    CHECK(problems[0].context.View() == MissingName);
    CHECK(problems[0].error == ErrorCode::NotFound);

    // 입력 순서대로 모듈마다 domain이다(빈 모듈도).
    REQUIRE(domains.Size() == 3);
    CHECK(domains[0].name.View() == "Fixture");
    CHECK(!domains[0].texts.IsEmpty());
    CHECK(domains[1].name.View() == "Other");
    CHECK(domains[2].name.View() == "Empty");
    CHECK(domains[2].texts.IsEmpty());

    // Hidden 열거자(Secret)도, interface 타입 항목도, Flags enum의 값마다도 모은다.
    CheckDump(domains[1],
              "Text Quality | rocks::reflection_fixture::TextQuality DisplayName\n"
              "Low | rocks::reflection_fixture::TextQuality::Low DisplayName\n"
              "High | rocks::reflection_fixture::TextQuality::High DisplayName\n"
              "Secret | rocks::reflection_fixture::TextQuality::Secret DisplayName\n"
              "IFixture Marked | rocks::reflection_fixture::IFixtureMarked DisplayName\n"
              "Editor Meta Features | rocks::reflection_fixture::EditorMetaFeatures DisplayName\n"
              "None | rocks::reflection_fixture::EditorMetaFeatures::None DisplayName\n"
              "Shadows | rocks::reflection_fixture::EditorMetaFeatures::Shadows DisplayName\n"
              "Fog | rocks::reflection_fixture::EditorMetaFeatures::Fog DisplayName\n");

    // 같은 입력이면 같은 결과다.
    Array<TextSyncDomain> again(TextAllocator());
    Array<MetadataGatherProblem> againProblems(TextAllocator());
    REQUIRE(GatherMetadataTexts(registry.types, Span<const MetadataGatherModule>(modules, 3), again,
                                againProblems));
    REQUIRE(again.Size() == domains.Size());
    for (usize index = 0; index < domains.Size(); ++index) {
        CHECK(Dump(again[index]).View() == Dump(domains[index]).View());
        REQUIRE(again[index].texts.Size() == domains[index].texts.Size());
        for (usize text = 0; text < domains[index].texts.Size(); ++text) {
            CHECK(again[index].texts[text].key.View() == domains[index].texts[text].key.View());
        }
    }

    CHECK(againProblems.Size() == 1);
}

TEST(TextMetaGather_DuplicateModuleNames) {
    GatherRegistry registry;
    // 대소문자만 다른 이름도 겹친다(원문 언어 파일 이름이 된다).
    MetadataGatherModule modules[2] = {MakeFixtureModule(), MakeModule("fixture", OtherIds)};
    Array<TextSyncDomain> domains(TextAllocator());
    Array<MetadataGatherProblem> problems(TextAllocator());
    CHECK(domains.TryPushBack(TextSyncDomain()));
    CHECK(problems.TryPushBack(MetadataGatherProblem()));
    auto gathered = GatherMetadataTexts(
        registry.types, Span<const MetadataGatherModule>(modules, 2), domains, problems);
    REQUIRE(!gathered);
    CHECK(gathered.Error() == ErrorCode::InvalidArgument);
    CHECK(domains.IsEmpty());
    CHECK(problems.IsEmpty());
}

TEST(TextMetaGather_MatchesRuntimeTexts) {
    // 모은 모든 항목의 키·원문이 표시가 쓰는 런타임 Text 함수의 id·원문과 같고, 런타임 문구 가운데
    // 빠진 것이 없다(다단 클래스 상속 Holder→Hiding→Showing, 다단 struct 상속 Base→Middle→Leaf,
    // 열거자 도움말·Hidden·음수 값, interface).
    GatherRegistry registry;
    MetadataGatherModule module = MakeModule("Wide", FixtureIds);
    AddType<EditorMetaHolder>(module);
    AddType<EditorMetaChild>(module);
    AddType<EditorMetaHiding>(module);
    AddType<EditorMetaShowing>(module);
    AddType<EditorMetaEntry>(module);
    AddType<EditorMetaMode>(module);
    AddType<EditorMetaFeatures>(module);
    AddType<InheritBase>(module);
    AddType<InheritMiddle>(module);
    AddType<InheritLeaf>(module);
    AddType<TextureGroup>(module);
    AddType<Bias>(module);
    AddType<TextQuality>(module);
    AddType<IFixtureMarked>(module);
    AddType<EditorButtonTarget>(module);
    AddType<EditorButtonChild>(module);
    Array<TextSyncDomain> domains(TextAllocator());
    Array<MetadataGatherProblem> problems(TextAllocator());
    REQUIRE(GatherMetadataTexts(registry.types, Span<const MetadataGatherModule>(&module, 1),
                                domains, problems));
    CHECK(problems.IsEmpty());
    REQUIRE(domains.Size() == 1);

    Array<RuntimeText> runtime(TextAllocator());
    for (const MetadataGatherType& type : module.types) {
        AddRuntimeType(registry.types, type.id, runtime);
    }

    CHECK(domains[0].texts.Size() == runtime.Size());
    for (const TextSyncText& text : domains[0].texts) {
        const RuntimeText* found = nullptr;
        for (const RuntimeText& entry : runtime) {
            found = entry.key.View() == text.key.View() ? &entry : found;
        }

        CHECK(found != nullptr);
        if (found != nullptr) {
            CHECK(found->source.View() == text.source.View());
        } else {
            printf("not a runtime text: %.*s\n", static_cast<int>(text.context.View().ByteCount()),
                   text.context.View().Data());
        }
    }

#if ROCKS_WITH_EDITOR_DATA
    // 버튼 함수는 선언한 클래스에만 있고, 도움말은 쓴 것만이다.
    const TextSyncText* rebuild = FindContext(
        domains[0], "rocks::reflection_fixture::EditorButtonTarget::Rebuild DisplayName");
    REQUIRE(rebuild != nullptr);
    CHECK(rebuild->source.View() == "Rebuild Preview");
    CHECK(FindContext(domains[0], "rocks::reflection_fixture::EditorButtonTarget::Rebuild Help") !=
          nullptr);
    CHECK(FindContext(domains[0], "rocks::reflection_fixture::EditorButtonTarget::Clear Help") ==
          nullptr);
    CHECK(FindContext(domains[0], "rocks::reflection_fixture::EditorButtonTarget::Plain "
                                  "DisplayName") == nullptr);
    CHECK(FindContext(domains[0], "rocks::reflection_fixture::EditorButtonChild::Rebuild "
                                  "DisplayName") == nullptr);
#endif

    // 자식 struct는 자기 필드만이다(Middle의 b, Leaf의 c — 기반 a·name은 InheritBase 것).
    const TextSyncDomain& domain = domains[0];
    CHECK(FindContext(domain, "rocks::reflection_fixture::InheritBase::a DisplayName") != nullptr);
    CHECK(FindContext(domain, "rocks::reflection_fixture::InheritMiddle::b DisplayName") !=
          nullptr);
    CHECK(FindContext(domain, "rocks::reflection_fixture::InheritLeaf::c DisplayName") != nullptr);
    CHECK(FindContext(domain, "rocks::reflection_fixture::InheritMiddle::a DisplayName") ==
          nullptr);
    CHECK(FindContext(domain, "rocks::reflection_fixture::InheritLeaf::name DisplayName") ==
          nullptr);
    CHECK(
        FindContext(domain, "rocks::reflection_fixture::EditorMetaShowing::caption DisplayName") ==
        nullptr);

    // 열거자 도움말과 음수 값의 item(2의 보수)이다.
    const TextSyncText* help =
        FindContext(domain, "rocks::reflection_fixture::TextureGroup::EightBitData Help");
    REQUIRE(help != nullptr);
    CHECK(help->source.View() == "Eight-bit data textures");
    const TextSyncText* low =
        FindContext(domain, "rocks::reflection_fixture::Bias::Low DisplayName");
    REQUIRE(low != nullptr);
    CHECK(low->key.View() ==
          KeyOf(MetadataTextId(GeneratedType<Bias>::Id(), MetadataEnumeratorItem(-2),
                               MetadataTextKind::EnumeratorDisplayName))
              .View());
    CHECK(FindContext(domain, "rocks::reflection_fixture::TextureGroup::Reserved13 DisplayName") !=
          nullptr);
}

TEST(TextMetaGather_RepeatedTypeIsProblem) {
    // 같은 타입이 두 모듈(그리고 한 모듈 안 두 자리)에 귀속되면 처음 쓰임만 모으고 나머지는
    // AlreadyExists problem이다.
    GatherRegistry registry;
    MetadataGatherModule modules[2] = {MakeModule("First", FixtureIds),
                                       MakeModule("Second", OtherIds)};
    AddType<EditorMetaEntry>(modules[0]);
    AddType<EditorMetaEntry>(modules[0]);
    AddType<EditorMetaEntry>(modules[1]);
    AddType<EditorMetaMode>(modules[1]);
    Array<TextSyncDomain> domains(TextAllocator());
    Array<MetadataGatherProblem> problems(TextAllocator());
    REQUIRE(GatherMetadataTexts(registry.types, Span<const MetadataGatherModule>(modules, 2),
                                domains, problems));
    REQUIRE(problems.Size() == 2);
    CHECK(problems[0].module.View() == "First");
    CHECK(problems[0].error == ErrorCode::AlreadyExists);
    CHECK(problems[1].module.View() == "Second");
    CHECK(problems[1].error == ErrorCode::AlreadyExists);
    REQUIRE(domains.Size() == 2);
    CHECK(FindContext(domains[0], "rocks::reflection_fixture::EditorMetaEntry DisplayName") !=
          nullptr);
    CHECK(FindContext(domains[1], "rocks::reflection_fixture::EditorMetaEntry DisplayName") ==
          nullptr);
    CHECK(FindContext(domains[1], "rocks::reflection_fixture::EditorMetaMode DisplayName") !=
          nullptr);
    usize entries = 0;
    for (const TextSyncText& text : domains[0].texts) {
        entries +=
            text.context.View() == "rocks::reflection_fixture::EditorMetaEntry DisplayName" ? 1 : 0;
    }

    CHECK(entries == 1);
}

#if ROCKS_WITH_EDITOR_DATA
TEST(TextMetaGather_SharedCategoryWrittenOnce) {
    // Holder 모듈과 Entry 모듈이 같은 범주 Fixtures를 쓴다. 모은 결과를 그대로 SyncTextFiles에
    // 넘기면 이름 순 첫 모듈 파일(Alpha)에만 한 번 쓴다.
    GatherRegistry registry;
    MetadataGatherModule modules[2] = {MakeModule("Beta", OtherIds),
                                       MakeModule("Alpha", FixtureIds)};
    AddType<EditorMetaEntry>(modules[0]);
    AddType<EditorMetaHolder>(modules[1]);
    Array<TextSyncDomain> domains(TextAllocator());
    Array<MetadataGatherProblem> problems(TextAllocator());
    REQUIRE(GatherMetadataTexts(registry.types, Span<const MetadataGatherModule>(modules, 2),
                                domains, problems));
    CHECK(problems.IsEmpty());
    REQUIRE(domains.Size() == 2);
    CHECK(FindContext(domains[0], "Category Fixtures") != nullptr);
    CHECK(FindContext(domains[1], "Category Fixtures") != nullptr);

    GatherScratch scratch;
    TextSyncRoot root;
    CHECK(root.localizationFolder.TryAssign(scratch.Path("Loc").View()));
    root.metadataDomains = Move(domains);
    TextSyncResult result;
    REQUIRE(SyncTextFiles(platform::PhysicalFileSystem(), Span<const TextSyncRoot>(&root, 1),
                          "2026-12-16", result, TextSyncMode::Write, TextSyncMetadata::Sync));
    CHECK(result.errorCount == 0);
    const String alpha = scratch.Read("Loc/en/Meta/Alpha.json5");
    const String beta = scratch.Read("Loc/en/Meta/Beta.json5");
    const String fixtures = KeyOf(CategoryTextId("Fixtures"));
    CHECK(Contains(alpha.View(), fixtures.View()));
    CHECK(Contains(alpha.View(), "Category Fixtures"));
    CHECK(!Contains(beta.View(), fixtures.View()));
    CHECK(Contains(beta.View(), "rocks::reflection_fixture::EditorMetaEntry::rank DisplayName"));
}
#endif

} // namespace metadata_text_gather_tests_file
