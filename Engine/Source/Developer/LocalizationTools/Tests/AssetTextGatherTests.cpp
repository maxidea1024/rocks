#include <TestSupport/Test.h>
#include <Base/Compiler.h>
#include <Core/FileRead.h>
#include <Core/Guid.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Text/StringBuilder.h>
#include <Localization/Loc.h>
#include <Localization/Text.h>
#include <Localization/TextMemory.h>
#include <LocalizationTools/AssetTextGather.h>
#include <LocalizationTools/TextSync.h>
#include <Meta/GeneratedType.h>
#include <Object/ModuleRegistration.h>
#include <Object/ObjectRegistry.h>
#include <Object/TypeRegistry.h>
#include <Platform/Atomics.h>
#include <Platform/Clock.h>
#include <Platform/File.h>
#include <ReflectionTestFixtures/AssetTextGatherFixture.generated.h>
#include <ReflectionTestFixtures/ClassFlagFixture.generated.h>
#include <ReflectionTestFixtures/ReflectionTestFixtures.module.generated.h>
#include <stdio.h>

// 열린 패키지에서 에셋 문구 모으기(Docs/Design/Localization 7.3절 "LZ5c3c 구현 규칙", 10장 "열린
// 패키지에서 에셋 문구 모으기"): fixture GatherTextHolder의 자리마다 Localized·CodeLiteral을 가르고
// 자리 글자(필드·원소·Map 키·struct 멤버·Optional<struct>·InstancedStruct·inner 객체 경로)를
// 짓는지, EditorOnly·Transient 제외, 순서·결정성, SyncTextFiles 연결, 입력 오류.
using namespace rocks;

namespace asset_text_gather_tests_file {

namespace {

using reflection_fixture::EditorOnlyThing;
using reflection_fixture::GatherCaption;
using reflection_fixture::GatherSide;
using reflection_fixture::GatherTextHolder;
using reflection_fixture::TransientThing;

constexpr StringView ShopAsset = "/Game/UI/Shop 0a000000-0000-0000-0000-000000000005";
constexpr StringView ShopFile = "Content/UI/Shop.rasset";
constexpr StringView Today = "2026-12-17";

constexpr TextId TitleId{0x6741, 1};
constexpr TextId LineId{0x6741, 2};
constexpr TextId FixedId{0x6741, 3};
constexpr TextId QuotedId{0x6741, 4};
constexpr TextId SideId{0x6741, 5};
constexpr TextId EntryId{0x6741, 6};
constexpr TextId MaybeId{0x6741, 7};
constexpr TextId SlotId{0x6741, 8};
#if ROCKS_WITH_EDITOR_DATA
constexpr TextId EditorId{0x6741, 9};
#endif
constexpr TextId ScratchId{0x6741, 10};
constexpr TextId BodyId{0x6741, 11};
constexpr TextId SocketId{0x6741, 12};
constexpr TextId LaterId{0x6741, 13};
constexpr TextId HiddenId{0x6741, 14};

// GatherTextHolder 객체 Registry다(소멸: Registry → 등록 → 타입).
struct GatherObjects {
    GatherObjects() noexcept
        : types(system), registration(types, system), objects(system, types, {0x6741, 1}),
          access(objects.OwnerAccess()) {
        REQUIRE(generated::ReflectionTestFixtures::RegisterModuleTypes(registration));
    }

    ~GatherObjects() noexcept {
        REQUIRE(objects.Shutdown(objects.OwnerAccess()));
        CHECK(registration.Unregister());
        CHECK(types.Shutdown());
    }

    RootRef<GatherTextHolder> Make(ObjectHandle outer = {}, StringView name = {}) noexcept {
        auto created = objects.NewObject<GatherTextHolder>(
            access, GeneratedType<GatherTextHolder>::Schema().id, outer, name);
        CHECK(created);
        return created ? Move(created.Value()) : RootRef<GatherTextHolder>{};
    }

    template <class Edit>
    void With(ObjectHandle object, Edit&& edit) noexcept {
        auto borrowed = objects.Resolve<GatherTextHolder>(access, object);
        REQUIRE(borrowed);
        auto value = borrowed.Value().Get();
        REQUIRE(value);
        edit(*value.Value());
    }

    AssetTextGatherInput Input(ObjectHandle package) noexcept {
        AssetTextGatherInput input;
        input.registry = &objects;
        input.access = &access;
        input.package = package;
        input.asset = ShopAsset;
        input.file = ShopFile;
        return input;
    }

    SystemAllocator system;
    TypeRegistry types;
    ModuleRegistration registration;
    ObjectRegistry objects;
    ObjectAccessContext access;
};

Text Localized(TextId id, StringView source) noexcept {
    auto made = Text::Localized(id, 1, source);
    CHECK(made);
    return made ? Move(made.Value()) : Text();
}

String KeyOf(TextId id) noexcept {
    auto key = TryFormat(TextAllocator(), "{}", id);
    CHECK(key);
    return key ? Move(key.Value()) : String(TextAllocator());
}

String Owned(StringView text) noexcept {
    String value(TextAllocator());
    CHECK(value.TryAssign(text));
    return value;
}

// 에셋 문구 하나가 기대와 같은지다(입력의 asset·file, 행·열 0, 번역자 칸은 빔).
bool IsGathered(const TextSyncText& text, TextId id, StringView source, StringView field) {
    const String key = KeyOf(id);
    const bool same = text.key.View() == key.View() && text.key.View().ByteCount() == 36 &&
                      text.source.View() == source && text.field.View() == field &&
                      text.asset.View() == ShopAsset && text.file.View() == ShopFile &&
                      text.line == 0 && text.column == 0 && text.note.IsEmpty() &&
                      text.maxChars == 0 && text.context.IsEmpty();
    if (!same) {
        // 실패한 항목의 실제 값을 남긴다(어느 칸이 다른지 보이게).
        fprintf(stderr, "gathered key=%.*s source=%.*s field=%.*s\n",
                static_cast<int>(text.key.View().ByteCount()), text.key.View().Data(),
                static_cast<int>(text.source.View().ByteCount()), text.source.View().Data(),
                static_cast<int>(text.field.View().ByteCount()), text.field.View().Data());
    }

    return same;
}

// 모든 자리에 값을 둔 holder다(Invariant·빈 Text·EditorOnly·Transient는 모이지 않는다).
void FillEverySite(GatherObjects& fixture, ObjectHandle object) noexcept {
    fixture.With(object, [&](GatherTextHolder& value) noexcept {
        value.title = Localized(TitleId, "Title");
        CHECK(value.lines.TryPushBack(Text::FromValue("plain")));
        CHECK(value.lines.TryPushBack(Localized(LineId, "Line one")));
        value.fixed[1] = Localized(FixedId, "Fixed");
        CHECK(value.byName.Insert(Owned("a \"b\""), Localized(QuotedId, "Quoted")));
        CHECK(value.byName.Insert(Owned("code"), Loc("Gather.Code", "Code caption")));
        GatherCaption side;
        side.caption = Localized(SideId, "Right side");
        CHECK(value.bySide.Insert(GatherSide::Right, Move(side)));
        CHECK(value.entries.TryPushBack(GatherCaption{}));
        GatherCaption entry;
        entry.caption = Localized(EntryId, "Entry");
        CHECK(value.entries.TryPushBack(Move(entry)));
        GatherCaption maybe;
        maybe.caption = Localized(MaybeId, "Maybe");
        value.maybe.Emplace(Move(maybe));
        REQUIRE(
            value.slot.Emplace<GatherCaption>(fixture.types, fixture.objects.ObjectAllocator()));
        GatherCaption* slot = value.slot.Get<GatherCaption>();
        REQUIRE(slot != nullptr);
        slot->caption = Localized(SlotId, "Slot");
#if ROCKS_WITH_EDITOR_DATA
        // EditorOnly는 필드 바로 위만이 아니라 그 안 struct 멤버·원소까지 전파된다.
        value.editorNote = Localized(EditorId, "Editor only");
        value.editorCaption.caption = Localized(EditorId, "Editor only");
        CHECK(value.editorLines.TryPushBack(Localized(EditorId, "Editor only")));
        CHECK(value.editorLines.TryPushBack(Loc("Gather.Editor", "Editor code")));
#endif
        value.scratch = Localized(ScratchId, "Scratch");
    });
}

// 작업 폴더 아래 시험 전용 폴더다(소멸 때 지운다).
struct GatherScratch {
    GatherScratch() noexcept {
        static uint32 counter = 0;
        FixedStringBuilder text{Span<char>(root)};
        (void)text.TryAppendFormat(
            "rocks-asset-text-gather-{}-{}", platform::MonotonicNanoseconds(),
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
        CHECK(ReadWholeFile(platform::PhysicalFileSystem(), Path(relative).View(), 1u << 20, bytes,
                            existed));
        String text(TextAllocator());
        CHECK(text.TryAssign(
            existed ? StringView(reinterpret_cast<const char*>(bytes.Data()), bytes.Size())
                    : StringView("<missing>")));
        return text;
    }

    char root[160]{};
    usize length = 0;
};

} // namespace

// 자리 글자가 field인 모은 문구다(없으면 nullptr).
const TextSyncText* FindField(const AssetTextGatherResult& gathered, StringView field) {
    for (const TextSyncText& text : gathered.texts) {
        if (text.field.View() == field) {
            return &text;
        }
    }

    return nullptr;
}

// 자리 글자 맨 앞 필드 이름의 schema 위치다(필드는 schema 순 — FieldId 순, 선언 순이 아니다).
usize SchemaPosition(StringView field) {
    usize end = 0;
    while (end < field.ByteCount() && field.Data()[end] != '[' && field.Data()[end] != '.') {
        ++end;
    }

    const StringView name(field.Data(), end);
    const auto& fields = GeneratedType<GatherTextHolder>::Schema().fields;
    for (usize index = 0; index < fields.Size(); ++index) {
        if (StringView(fields[index].name.Data(), fields[index].name.Size()) == name) {
            return index;
        }
    }

    CHECK(false);
    return 0;
}

// 자리마다: Localized는 texts(순회 순서 — 필드 schema 순), CodeLiteral은 codeTexts, 빈 Text·
// Invariant·EditorOnly·Transient는 없다. 자리 글자는 FormatPropertyPath의 정규 글자다(따옴표 key의
// escape 포함).
TEST(AssetTextGather_SitesAndForms) {
    GatherObjects fixture;
    auto root = fixture.Make();
    const ObjectHandle package = root.Handle();
    FillEverySite(fixture, package);

    AssetTextGatherResult gathered;
    REQUIRE(GatherAssetTexts(fixture.Input(package), gathered));
    REQUIRE(gathered.texts.Size() == 8);
    struct Expected {
        TextId id;
        StringView source;
        StringView field;
    };
    const Expected expected[] = {
        {TitleId, "Title", "title"},
        {LineId, "Line one", "lines[1]"},
        {FixedId, "Fixed", "fixed[1]"},
        {QuotedId, "Quoted", "byName[\"a \\\"b\\\"\"]"},
        {SideId, "Right side", "bySide[Right].caption"},
        {EntryId, "Entry", "entries[1].caption"},
        {MaybeId, "Maybe", "maybe.caption"},
        {SlotId, "Slot", "slot.caption"},
    };
    for (const Expected& site : expected) {
        const TextSyncText* text = FindField(gathered, site.field);
        REQUIRE(text != nullptr);
        CHECK(IsGathered(*text, site.id, site.source, site.field));
    }

    for (usize index = 1; index < gathered.texts.Size(); ++index) {
        CHECK(SchemaPosition(gathered.texts[index - 1].field.View()) <
              SchemaPosition(gathered.texts[index].field.View()));
    }

    REQUIRE(gathered.codeTexts.Size() == 1);
    CHECK(gathered.codeTexts[0].key.View() == "Gather.Code");
    CHECK(gathered.codeTexts[0].field.View() == "byName[code]");
}

// inner 객체의 자리 글자는 `<객체 경로>:<속성 경로>`이고 객체 순서는 DepthFirst다. 두 번 불러도
// 같은 결과이고 앞 결과는 지운다.
TEST(AssetTextGather_InnerObjects) {
    GatherObjects fixture;
    auto root = fixture.Make();
    const ObjectHandle package = root.Handle();
    auto body = fixture.Make(package, "Body");
    auto socket = fixture.Make(body.Handle(), "Socket");
    auto later = fixture.Make(package, "Later");
    fixture.With(package, [](GatherTextHolder& value) noexcept {
        value.title = Localized(TitleId, "Package title");
    });
    fixture.With(body.Handle(), [](GatherTextHolder& value) noexcept {
        value.title = Localized(BodyId, "Body title");
    });
    fixture.With(socket.Handle(), [](GatherTextHolder& value) noexcept {
        CHECK(value.lines.TryPushBack(Localized(SocketId, "Socket line")));
    });
    fixture.With(later.Handle(), [](GatherTextHolder& value) noexcept {
        value.title = Localized(LaterId, "Later title");
        CHECK(value.lines.TryPushBack(Loc("Gather.Later", "Later caption")));
    });

    // DepthFirst: Body 아래 Socket이 Later보다 앞이다(BreadthFirst면 Later가 앞).
    AssetTextGatherResult gathered;
    for (uint32 round = 0; round < 2; ++round) {
        REQUIRE(GatherAssetTexts(fixture.Input(package), gathered));
        REQUIRE(gathered.texts.Size() == 4);
        CHECK(IsGathered(gathered.texts[0], TitleId, "Package title", "title"));
        CHECK(IsGathered(gathered.texts[1], BodyId, "Body title", "Body:title"));
        CHECK(IsGathered(gathered.texts[2], SocketId, "Socket line", "Body.Socket:lines[0]"));
        CHECK(IsGathered(gathered.texts[3], LaterId, "Later title", "Later:title"));
        REQUIRE(gathered.codeTexts.Size() == 1);
        CHECK(gathered.codeTexts[0].key.View() == "Gather.Later");
        CHECK(gathered.codeTexts[0].field.View() == "Later:lines[0]");
    }

    // inner를 package로 주면 그 아래만 훑는다(객체 경로는 outermost 기준 그대로다).
    REQUIRE(GatherAssetTexts(fixture.Input(body.Handle()), gathered));
    REQUIRE(gathered.texts.Size() == 2);
    CHECK(IsGathered(gathered.texts[0], BodyId, "Body title", "Body:title"));
    CHECK(IsGathered(gathered.texts[1], SocketId, "Socket line", "Body.Socket:lines[0]"));
    CHECK(gathered.codeTexts.IsEmpty());
}

// 저장 불가 객체(Transient 클래스·EditorOnly 클래스)와 그 부분 트리는 모으지 않는다(쿠킹된
// 패키지의 export 집합과 같다). package 자체가 저장 불가면 아무것도 모으지 않는다.
TEST(AssetTextGather_SkipsUnsaveableObjects) {
    GatherObjects fixture;
    auto root = fixture.Make();
    const ObjectHandle package = root.Handle();
    auto temp = fixture.objects.NewObject<TransientThing>(
        fixture.access, GeneratedType<TransientThing>::Schema().id, package, "Temp");
    REQUIRE(temp);
    auto tools = fixture.objects.NewObject<EditorOnlyThing>(
        fixture.access, GeneratedType<EditorOnlyThing>::Schema().id, package, "Tools");
    REQUIRE(tools);
    auto tempChild = fixture.Make(temp.Value().Handle(), "Child");
    auto toolsChild = fixture.Make(tools.Value().Handle(), "Child");
    auto kept = fixture.Make(package, "Kept");
    const ObjectHandle hidden[] = {tempChild.Handle(), toolsChild.Handle()};
    for (const ObjectHandle object : hidden) {
        fixture.With(object, [](GatherTextHolder& value) noexcept {
            value.title = Localized(HiddenId, "Hidden");
            CHECK(value.lines.TryPushBack(Loc("Gather.Hidden", "Hidden code")));
        });
    }

    fixture.With(kept.Handle(), [](GatherTextHolder& value) noexcept {
        value.title = Localized(LaterId, "Kept title");
    });

    AssetTextGatherResult gathered;
    REQUIRE(GatherAssetTexts(fixture.Input(package), gathered));
    REQUIRE(gathered.texts.Size() == 1);
    CHECK(IsGathered(gathered.texts[0], LaterId, "Kept title", "Kept:title"));
    CHECK(gathered.codeTexts.IsEmpty());

    REQUIRE(GatherAssetTexts(fixture.Input(temp.Value().Handle()), gathered));
    CHECK(gathered.texts.IsEmpty());
    CHECK(gathered.codeTexts.IsEmpty());
}

// 모은 결과를 에셋 domain에 넣어 SyncTextFiles(Assets Sync)에 넘기면 en/Assets 파일이 된다.
TEST(AssetTextGather_FeedsTextSync) {
    GatherObjects fixture;
    auto root = fixture.Make();
    const ObjectHandle package = root.Handle();
    fixture.With(package, [](GatherTextHolder& value) noexcept {
        value.title = Localized(TitleId, "Buy {Count} items");
        GatherCaption entry;
        entry.caption = Localized(EntryId, "Entry");
        CHECK(value.entries.TryPushBack(Move(entry)));
    });

    AssetTextGatherResult gathered;
    REQUIRE(GatherAssetTexts(fixture.Input(package), gathered));
    REQUIRE(gathered.texts.Size() == 2);

    GatherScratch scratch;
    TextSyncRoot syncRoot;
    CHECK(syncRoot.localizationFolder.TryAssign(scratch.Path("Loc").View()));
    TextSyncDomain domain;
    CHECK(domain.name.TryAssign("UI"));
    for (TextSyncText& text : gathered.texts) {
        CHECK(domain.texts.TryPushBack(Move(text)));
    }

    CHECK(syncRoot.assetDomains.TryPushBack(Move(domain)));
    TextSyncResult result;
    REQUIRE(SyncTextFiles(platform::PhysicalFileSystem(), Span<const TextSyncRoot>(&syncRoot, 1),
                          Today, result, TextSyncMode::Write, TextSyncMetadata::Keep,
                          TextSyncAssets::Sync));
    CHECK(result.errorCount == 0);

    StringBuilder<1024> expected(TextAllocator());
    CHECK(expected.TryAppendFormat(
        "// Generated by text-sync from the asset texts. Do not edit: change the texts in the "
        "editor and run text-sync again.\n"
        "{{\n"
        "  \"format\": 1,\n"
        "  \"culture\": \"en\",\n"
        "  \"domain\": \"UI\",\n"
        "  \"texts\": {{\n"
        "    \"{}\": {{\n"
        "      \"source\": \"Buy {{Count}} items\",\n"
        "      \"asset\": \"{}\",\n"
        "      \"field\": \"title\"\n"
        "    }},\n"
        "    \"{}\": {{\n"
        "      \"source\": \"Entry\",\n"
        "      \"asset\": \"{}\",\n"
        "      \"field\": \"entries[0].caption\"\n"
        "    }}\n"
        "  }}\n"
        "}}\n",
        TitleId, ShopAsset, EntryId, ShopAsset));
    CHECK(scratch.Read("Loc/en/Assets/UI.json5").View() == expected.View());
}

// 본문 노드 글자(LZ5c3d2b): node가 있으면 모든 자리 글자(에셋 문구·코드 문구, outermost와 inner)
// 앞에 `<node>/`가 붙는다.
TEST(AssetTextGather_NodePrefix) {
    GatherObjects fixture;
    auto root = fixture.Make();
    const ObjectHandle package = root.Handle();
    auto body = fixture.Make(package, "Body");
    fixture.With(package, [](GatherTextHolder& value) noexcept {
        value.title = Localized(TitleId, "Package title");
        CHECK(value.lines.TryPushBack(Loc("Gather.Code", "Code caption")));
    });
    fixture.With(body.Handle(), [](GatherTextHolder& value) noexcept {
        value.title = Localized(BodyId, "Body title");
    });

    AssetTextGatherInput input = fixture.Input(package);
    input.node = "Level";
    AssetTextGatherResult gathered;
    REQUIRE(GatherAssetTexts(input, gathered));
    REQUIRE(gathered.texts.Size() == 2);
    CHECK(IsGathered(gathered.texts[0], TitleId, "Package title", "Level/title"));
    CHECK(IsGathered(gathered.texts[1], BodyId, "Body title", "Level/Body:title"));
    REQUIRE(gathered.codeTexts.Size() == 1);
    CHECK(gathered.codeTexts[0].field.View() == "Level/lines[0]");
}

// 입력 오류: null registry·access, 빈 asset·file, `/`를 담은 node는 InvalidArgument이고 out의 앞
// 내용은 지운다.
TEST(AssetTextGather_InvalidInput) {
    GatherObjects fixture;
    auto root = fixture.Make();
    const ObjectHandle package = root.Handle();
    fixture.With(package, [](GatherTextHolder& value) noexcept {
        value.title = Localized(TitleId, "Title");
        CHECK(value.lines.TryPushBack(Loc("Gather.Code", "Code caption")));
    });

    AssetTextGatherInput inputs[5] = {fixture.Input(package), fixture.Input(package),
                                      fixture.Input(package), fixture.Input(package),
                                      fixture.Input(package)};
    inputs[0].registry = nullptr;
    inputs[1].access = nullptr;
    inputs[2].asset = StringView();
    inputs[3].file = StringView();
    inputs[4].node = "Level/Actor";
    for (const AssetTextGatherInput& input : inputs) {
        AssetTextGatherResult gathered;
        REQUIRE(GatherAssetTexts(fixture.Input(package), gathered));
        CHECK(gathered.texts.Size() == 1);
        CHECK(gathered.codeTexts.Size() == 1);

        auto failed = GatherAssetTexts(input, gathered);
        REQUIRE(!failed);
        CHECK(failed.Error() == ErrorCode::InvalidArgument);
        CHECK(gathered.texts.IsEmpty());
        CHECK(gathered.codeTexts.IsEmpty());
    }
}

} // namespace asset_text_gather_tests_file
