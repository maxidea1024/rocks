#include <AssetTextSource/WorldBodyTextGather.h>
#include <Core/Guid.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Text/StringBuilder.h>
#include <LevelAssets/LevelBody.h>
#include <Localization/Text.h>
#include <Localization/TextMemory.h>
#include <LocalizationTools/TextSync.h>
#include <Object/ModuleRegistration.h>
#include <Object/ObjectAccessContext.h>
#include <Object/TemporaryRegistryBinder.h>
#include <Object/TypeRegistry.h>
#include <Prefab/PrefabBody.h>
#include <Prefab/PrefabModule.h>
#include <Prefab/PrefabPlacement.generated.h>
#include <TestSupport/Test.h>
#include <World/Actor.generated.h>
#include <World/Level.generated.h>
#include <World/Level.h>
#include <World/World.h>
#include <World/WorldTypes.generated.h>
#include <WorldTestFixtures/DuplicateTextFixture.generated.h>
#include <WorldTestFixtures/SaveFixture.generated.h>
#include <WorldTestFixtures/WorldTestFixtures.module.generated.h>

// 레벨·Prefab 본문 문구 모으기 시험이다(Docs/Design/Localization 7.3절 "LZ5c3d2b 구현 규칙"): World
// Level을 레벨 본문으로 인코딩해 임시 Registry로 풀어 모으고, 노드 글자(entity Guid·NodeGuid)가
// 자리 글자 앞에 붙는지, out 앞 내용을 지우지 않는지, binder 묶음·풀기와 오류를 본다.
using namespace rocks;
using world_fixture::DuplicateTextActor;
using world_fixture::InheritedTextComponent;
using world_fixture::InheritedTextHolder;

namespace world_body_text_gather_tests_file {

namespace {

constexpr Guid TitleId{0x7b0d7e57, 1};
constexpr Guid LineId{0x7b0d7e57, 2};
constexpr Guid CaptionId{0x7b0d7e57, 3};
constexpr Guid LabelId{0x7b0d7e57, 4};
constexpr uint64 TextRevision = 2;
constexpr StringView TownAsset = "/Game/Maps/Town 0d6f0000-0000-0000-0000-000000000001";
constexpr StringView TownFile = "C:/Project/Content/Maps/Town.rasset";
// 종류와 맞지 않는 prefabNodes 시험의 NodeGuid다.
constexpr Guid StrayNode{0x9f0d, 1};
// 시험 World의 문맥과 시간 간격이다.
constexpr ContextId SceneContext{0x57425458ull, 1};
constexpr double SceneStep = 1.0 / 60.0;
constexpr double SceneMaxDelta = 0.25;
constexpr uint32 SceneMaxSteps = 8;
// 앞 내용 유지 시험의 문구 키다.
constexpr StringView KeptKey = "kept";
// 잘린 본문 시험이 떼는 byte 수다.
constexpr usize CutBytes = 3;
// 배치 꺼내기 시험의 배치 값이다.
constexpr Guid PlacedInstance{0x9f1a, 1};
constexpr Guid SavedInstance{0x9f1a, 2};
constexpr int32 SavedValue = 7;
constexpr Guid PlacedOuterFrame{0x9f1a, 3};
constexpr uint8 PlacedRevisionByte = 0x5a;

Text Localized(const Guid& id, StringView source) noexcept {
    auto made = Text::Localized(id, TextRevision, source);
    CHECK(made);
    return made ? Move(made.Value()) : Text();
}

String KeyOf(const Guid& id) noexcept {
    auto key = TryFormat(TextAllocator(), "{}", id);
    CHECK(key);
    return key ? Move(key.Value()) : String(TextAllocator());
}

// World::With 결과가 성공이고 콜백도 참인지다.
bool Succeeded(const Result<bool>& result) noexcept {
    return result && result.Value();
}

// 시험 World다: Level 하나에 DuplicateTextActor(title·lines·classTitle 기본값)와
// InheritedTextHolder(block.caption, 선언 subobject 컴포넌트 part.label)를 두고 레벨 본문으로
// 인코딩한다.
struct BodyScene {
    BodyScene() noexcept
        : types(allocator), modules(types, allocator), body(allocator), prefab(allocator),
          prefabNodes(allocator), partPath(allocator) {
        registered = RegisterWorldTypes(modules).IsOk() && RegisterPrefabTypes(modules).IsOk() &&
                     generated::WorldTestFixtures::RegisterModuleTypes(modules).IsOk();
        WorldDesc desc;
        desc.name = "WorldBodyText";
        desc.context = SceneContext;
        desc.timeStep = {SceneStep, SceneMaxDelta, SceneMaxSteps};
        auto created = UniquePtr<World>::TryMake(allocator, allocator, types, desc);
        if (created) {
            world = Move(created.Value());
        }

        ready = registered && world.Get() != nullptr && Build();
    }

    ~BodyScene() {
        if (world.Get() != nullptr) {
            CHECK(world->Shutdown());
        }

        world.Reset();
        CHECK(modules.Unregister().IsOk());
    }

    bool Build() noexcept {
        if (!world->Initialize()) {
            return false;
        }

        auto level = world->CreateLevel("Town");
        if (!level) {
            return false;
        }

        SpawnParams params;
        params.level = level.Value();
        auto texts = world->SpawnActorDeferred<DuplicateTextActor>(params);
        auto holder = world->SpawnActorDeferred<InheritedTextHolder>(params);
        if (!texts || !holder) {
            return false;
        }

        const bool filled = Succeeded(
            world->With<DuplicateTextActor>(texts.Value(), [&](DuplicateTextActor& value) noexcept {
                value.title = Localized(TitleId, "Title");
                textsEntity = value.GetEntityGuid();
                return value.lines.TryPushBack(Localized(LineId, "Line")).IsOk() &&
                       value.lines.TryPushBack(Text::FromValue("fixed")).IsOk();
            }));
        textsActor = texts.Value();
        holderActor = holder.Value();
        ObjectHandle part;
        const bool held = Succeeded(world->With<InheritedTextHolder>(
            holder.Value(), [&](InheritedTextHolder& value) noexcept {
                value.block.caption = Localized(CaptionId, "Caption");
                holderEntity = value.GetEntityGuid();
                part = value.part.Handle();
                return !part.IsNull();
            }));
        if (!filled || !held) {
            return false;
        }

        const bool labeled = Succeeded(world->With<InheritedTextComponent>(
            part, [&](InheritedTextComponent& component) noexcept {
                component.label = Localized(LabelId, "Label");
                return true;
            }));
        if (!labeled || !world->Objects().GetObjectPath(world->Access(), part, partPath)) {
            return false;
        }

        if (!EncodeLevelBody(allocator, world->Objects(), types, world->Access(), level.Value(),
                             LevelSaveConfig::Editor, body)) {
            return false;
        }

        // 같은 Actor 둘을 Prefab 본문으로도 인코딩한다(NodeGuid — Actor는 entityGuid, 선언
        // subobject는 파생 식이라 콜백은 불리지 않는다).
        const ObjectHandle roots[] = {textsActor, holderActor};
        const PrefabNodeGuids guids{&NoOtherNodes, nullptr};
        if (!EncodePrefabBody(allocator, world->Objects(), types, world->Access(), roots, guids,
                              prefab)) {
            return false;
        }

        for (const PrefabNodeInfo& info : prefab.nodeInfo) {
            if (!prefabNodes.TryPushBack(info.node)) {
                return false;
            }
        }

        return true;
    }

    // Prefab 인코딩의 그 밖 노드 NodeGuid 콜백이다(이 장면에는 그런 노드가 없다).
    static Result<Guid> NoOtherNodes(ObjectHandle, void*) noexcept {
        return Result<Guid>::Failure(ErrorCode::Unsupported);
    }

    WorldBodyTextInput Input() noexcept {
        WorldBodyTextInput input;
        input.kind = WorldBodyTextKind::Level;
        input.types = &types;
        input.names = world->Objects().Names();
        input.bytes = body.bytes.View();
        input.tables =
            WorldBodyTables{body.description.types.View(), body.description.subobjects.View()};
        input.asset = TownAsset;
        input.file = TownFile;
        return input;
    }

    WorldBodyTextInput PrefabInput() noexcept {
        WorldBodyTextInput input = Input();
        input.kind = WorldBodyTextKind::Prefab;
        input.bytes = prefab.bytes.View();
        input.tables =
            WorldBodyTables{prefab.description.types.View(), prefab.description.subobjects.View()};
        input.prefabNodes = prefabNodes.View();
        return input;
    }

    SystemAllocator allocator;
    TypeRegistry types;
    ModuleRegistration modules;
    LevelBodyEncodeResult body;
    PrefabBodyEncodeResult prefab;
    Array<Guid> prefabNodes;
    // 선언 subobject 컴포넌트 part의 객체 경로다(outermost 기준 — 임시 Registry에서도 같다).
    String partPath;
    ObjectHandle textsActor;
    ObjectHandle holderActor;
    bool registered = false;
    bool ready = false;
    UniquePtr<World> world;
    Guid textsEntity;
    Guid holderEntity;
};

// key가 id인 문구를 찾는다(없으면 null).
const TextSyncText* FindText(const AssetTextGatherResult& gathered, const Guid& id) noexcept {
    const String key = KeyOf(id);
    for (const TextSyncText& text : gathered.texts) {
        if (text.key.View() == key.View()) {
            return &text;
        }
    }

    return nullptr;
}

// 두 글자를 이은 글자다.
String Joined(StringView first, StringView second) noexcept {
    String out(TextAllocator());
    CHECK(out.TryAppend(first));
    CHECK(out.TryAppend(second));
    return out;
}

// 노드 글자 접두가 붙은 자리 글자다(`<node>/<rest>`).
String Field(const Guid& node, StringView rest) noexcept {
    auto text = TryFormat(TextAllocator(), "{}/{}", node, rest);
    CHECK(text);
    return text ? Move(text.Value()) : String(TextAllocator());
}

bool Gathered(const TextSyncText* text, StringView source, StringView field) noexcept {
    return text != nullptr && text->source.View() == source && text->field.View() == field &&
           text->asset.View() == TownAsset && text->file.View() == TownFile;
}

// binder 묶음·풀기를 센다(failure가 있으면 Bind가 그 오류다).
class CountingBinder final : public TemporaryRegistryBinder {
public:
    Result<void> Bind(ObjectRegistry&) const noexcept override {
        ++binds;
        if (failure != ErrorCode::None) {
            return Result<void>::Failure(failure);
        }

        return Result<void>::Success();
    }

    void Release(ObjectRegistry&) const noexcept override {
        ++releases;
    }

    ErrorCode failure = ErrorCode::None;
    mutable uint32 binds = 0;
    mutable uint32 releases = 0;
};

// 장면 World에 새 Level을 만들어 배치 둘(PrefabPlacement·SavePlacement)을 넣고 레벨 본문으로
// 인코딩한다.
bool EncodePlacedLevel(BodyScene& scene, LevelBodyEncodeResult& out) noexcept {
    auto level = scene.world->CreateLevel("Placed");
    if (!level) {
        return false;
    }

    InstancedStruct<> prefab;
    InstancedStruct<> saved;
    if (!prefab.Emplace<PrefabPlacement>(scene.types, scene.allocator) ||
        !saved.Emplace<world_fixture::SavePlacement>(scene.types, scene.allocator)) {
        return false;
    }

    // heap을 쓰는 필드(entityFrame·layerRevisions)도 채워 깊은 복사를 본다.
    PrefabPlacement* placement = prefab.Get<PrefabPlacement>();
    placement->instanceGuid = PlacedInstance;
    ContentHash revision;
    revision.bytes[0] = PlacedRevisionByte;
    if (!placement->entityFrame.TryPushBack(PlacedOuterFrame) ||
        !placement->entityFrame.TryPushBack(PlacedInstance) ||
        !placement->layerRevisions.TryPushBack(revision)) {
        return false;
    }

    world_fixture::SavePlacement* save = saved.Get<world_fixture::SavePlacement>();
    save->instance = SavedInstance;
    save->value = SavedValue;
    Array<InstancedStruct<>> placements(scene.allocator);
    if (!placements.TryPushBack(Move(prefab)) || !placements.TryPushBack(Move(saved)) ||
        !scene.world->SetLevelPlacements(level.Value(), Move(placements))) {
        return false;
    }

    return EncodeLevelBody(scene.allocator, scene.world->Objects(), scene.types,
                           scene.world->Access(), level.Value(), LevelSaveConfig::Editor, out)
        .IsOk();
}

} // namespace

// 레벨 본문: Actor마다 entity Guid 접두로 모으고(필드·배열 원소·클래스 기본값 문구), 선언 subobject
// 컴포넌트의 문구는 그 Actor 접두와 객체 경로로 모인다. Invariant는 모으지 않는다. out 앞 내용은
// 그대로이고 결과는 그 뒤에 붙는다. binder는 한 번 묶고 닫은 뒤 한 번 푼다.
TEST(WorldBodyTextGather_LevelBody) {
    BodyScene scene;
    REQUIRE(scene.ready);
    AssetTextGatherResult gathered;
    TextSyncText kept;
    REQUIRE(kept.key.TryAssign(KeptKey));
    REQUIRE(gathered.texts.TryPushBack(Move(kept)));

    CountingBinder binder;
    REQUIRE(scene.types.SetTemporaryRegistryBinder(&binder));
    const WorldBodyTextInput input = scene.Input();
    REQUIRE(GatherWorldBodyTexts(input, gathered));
    REQUIRE(scene.types.SetTemporaryRegistryBinder(nullptr));
    CHECK(binder.binds == 1);
    CHECK(binder.releases == 1);

    // 앞 내용 1 + title·lines[0]·classTitle + block.caption·part.label.
    constexpr usize Expected = 6;
    REQUIRE(gathered.texts.Size() == Expected);
    CHECK(gathered.texts[0].key.View() == KeptKey);
    CHECK(Gathered(FindText(gathered, TitleId), "Title", Field(scene.textsEntity, "title").View()));
    CHECK(
        Gathered(FindText(gathered, LineId), "Line", Field(scene.textsEntity, "lines[0]").View()));
    CHECK(Gathered(FindText(gathered, world_fixture::DuplicateTextClassId), "Class title",
                   Field(scene.textsEntity, "classTitle").View()));
    CHECK(Gathered(FindText(gathered, CaptionId), "Caption",
                   Field(scene.holderEntity, "block.caption").View()));
    REQUIRE(!scene.partPath.IsEmpty());
    const String labelRest = Joined(scene.partPath.View(), ":label");
    CHECK(Gathered(FindText(gathered, LabelId), "Label",
                   Field(scene.holderEntity, labelRest.View()).View()));
    CHECK(gathered.codeTexts.IsEmpty());

    // 다른 Registry(편집 World)의 접근 scope 안에서 불러도 같다.
    {
        ObjectAccessScope outer(scene.world->Access());
        AssetTextGatherResult again;
        REQUIRE(GatherWorldBodyTexts(scene.Input(), again));
        CHECK(again.texts.Size() == Expected - 1);
    }
}

// Prefab 본문(EncodePrefabBody — Actor 둘): Outer 없는 노드마다 nodeInfo의 NodeGuid가 접두다
// (Actor는 entityGuid). 선언 subobject 컴포넌트 문구도 그 Actor 노드 접두로 모인다. 노드 수가
// 본문과 다르면 CorruptData, 본문 없는 Prefab은 성공·빈 결과, 본문 byte 없이 표만 있으면
// CorruptData다.
TEST(WorldBodyTextGather_PrefabBody) {
    BodyScene scene;
    REQUIRE(scene.ready);
    AssetTextGatherResult gathered;
    REQUIRE(GatherWorldBodyTexts(scene.PrefabInput(), gathered));
    // title·lines[0]·classTitle + block.caption·part.label.
    constexpr usize Expected = 5;
    REQUIRE(gathered.texts.Size() == Expected);
    CHECK(Gathered(FindText(gathered, TitleId), "Title", Field(scene.textsEntity, "title").View()));
    CHECK(
        Gathered(FindText(gathered, LineId), "Line", Field(scene.textsEntity, "lines[0]").View()));
    CHECK(Gathered(FindText(gathered, CaptionId), "Caption",
                   Field(scene.holderEntity, "block.caption").View()));
    const String labelRest = Joined(scene.partPath.View(), ":label");
    CHECK(Gathered(FindText(gathered, LabelId), "Label",
                   Field(scene.holderEntity, labelRest.View()).View()));

    WorldBodyTextInput fewer = scene.PrefabInput();
    fewer.prefabNodes = Span<const Guid>(scene.prefabNodes.Data(), scene.prefabNodes.Size() - 1);
    auto trimmed = GatherWorldBodyTexts(fewer, gathered);
    REQUIRE(!trimmed);
    CHECK(trimmed.Error() == ErrorCode::CorruptData);

    WorldBodyTextInput bare = scene.PrefabInput();
    bare.bytes = Span<const uint8>();
    bare.tables = WorldBodyTables{};
    bare.prefabNodes = Span<const Guid>();
    AssetTextGatherResult none;
    REQUIRE(GatherWorldBodyTexts(bare, none));
    CHECK(none.texts.IsEmpty());
    CHECK(none.codeTexts.IsEmpty());

    WorldBodyTextInput tablesOnly = scene.PrefabInput();
    tablesOnly.bytes = Span<const uint8>();
    auto stray = GatherWorldBodyTexts(tablesOnly, none);
    REQUIRE(!stray);
    CHECK(stray.Error() == ErrorCode::CorruptData);
}

// 오류: types null·asset·file 빔·레벨의 prefabNodes는 InvalidArgument(걸린 binder를
// 부르지 않는다), Prefab 본문을 레벨로 넘기면(노드 0이 Level 아님) InvalidArgument, binder 실패는
// 그 오류(풀기를 부르지 않는다), 잘린 본문 CorruptData, 모르는 형 NotFound(Fixture 형을 등록하지
// 않은 등록부 — 건너뛰지 않고 실패한다).
TEST(WorldBodyTextGather_Errors) {
    BodyScene scene;
    REQUIRE(scene.ready);
    const Guid oneNode[] = {StrayNode};
    CountingBinder binder;
    REQUIRE(scene.types.SetTemporaryRegistryBinder(&binder));
    WorldBodyTextInput inputs[4] = {scene.Input(), scene.Input(), scene.Input(), scene.Input()};
    inputs[0].types = nullptr;
    inputs[1].asset = StringView();
    inputs[2].file = StringView();
    inputs[3].prefabNodes = Span<const Guid>(oneNode);
    for (const WorldBodyTextInput& input : inputs) {
        AssetTextGatherResult gathered;
        auto failed = GatherWorldBodyTexts(input, gathered);
        REQUIRE(!failed);
        CHECK(failed.Error() == ErrorCode::InvalidArgument);
    }

    CHECK(binder.binds == 0);
    REQUIRE(scene.types.SetTemporaryRegistryBinder(nullptr));

    WorldBodyTextInput prefabAsLevel = scene.PrefabInput();
    prefabAsLevel.kind = WorldBodyTextKind::Level;
    prefabAsLevel.prefabNodes = Span<const Guid>();
    AssetTextGatherResult misread;
    auto notLevel = GatherWorldBodyTexts(prefabAsLevel, misread);
    REQUIRE(!notLevel);
    CHECK(notLevel.Error() == ErrorCode::InvalidArgument);

    CountingBinder refusing;
    refusing.failure = ErrorCode::Unsupported;
    REQUIRE(scene.types.SetTemporaryRegistryBinder(&refusing));
    AssetTextGatherResult gathered;
    auto refused = GatherWorldBodyTexts(scene.Input(), gathered);
    REQUIRE(scene.types.SetTemporaryRegistryBinder(nullptr));
    REQUIRE(!refused);
    CHECK(refused.Error() == ErrorCode::Unsupported);
    CHECK(refusing.binds == 1);
    CHECK(refusing.releases == 0);
    CHECK(gathered.texts.IsEmpty());

    WorldBodyTextInput cut = scene.Input();
    cut.bytes = Span<const uint8>(scene.body.bytes.Data(), scene.body.bytes.Size() - CutBytes);
    auto truncated = GatherWorldBodyTexts(cut, gathered);
    REQUIRE(!truncated);
    CHECK(truncated.Error() == ErrorCode::CorruptData);

    // Fixture 형이 없는 등록부: 본문의 DuplicateTextActor·InheritedTextHolder를 모른다.
    TypeRegistry bare(scene.allocator);
    ModuleRegistration bareModules(bare, scene.allocator);
    REQUIRE(RegisterWorldTypes(bareModules));
    WorldBodyTextInput unknown = scene.Input();
    unknown.types = &bare;
    AssetTextGatherResult none;
    auto missing = GatherWorldBodyTexts(unknown, none);
    REQUIRE(!missing);
    CHECK(missing.Error() == ErrorCode::NotFound);
    CHECK(none.texts.IsEmpty());
    CHECK(bareModules.Unregister().IsOk());
}

// 레벨 배치 꺼내기(Docs/Design/Localization 7.3절 "LZ5c3d2d 구현 규칙" d2d1): levelPlacements를
// 주면 Level 배치 둘(PrefabPlacement·SavePlacement)이 같은 차례·값으로 깊은 복사되고(앞 내용은
// 지워진다) 임시 Registry가 닫힌 뒤에도 산다. 배치 없는 레벨은 빈 배열, null이면 손대지 않음,
// Prefab 종류에 주면 InvalidArgument(바꾸지 않는다).
TEST(WorldBodyTextGather_LevelPlacements) {
    BodyScene scene;
    REQUIRE(scene.ready);
    LevelBodyEncodeResult placed(scene.allocator);
    REQUIRE(EncodePlacedLevel(scene, placed));

    // 시험 끝에 scene보다 먼저 사라진다(원소가 scene.types의 TypeLease를 쥔다).
    Array<InstancedStruct<>> placements(scene.allocator);
    InstancedStruct<> stale;
    REQUIRE(stale.Emplace<world_fixture::SavePlacement>(scene.types, scene.allocator));
    REQUIRE(placements.TryPushBack(Move(stale)));

    WorldBodyTextInput input = scene.Input();
    input.bytes = placed.bytes.View();
    input.tables =
        WorldBodyTables{placed.description.types.View(), placed.description.subobjects.View()};
    input.levelPlacements = &placements;
    AssetTextGatherResult gathered;
    REQUIRE(GatherWorldBodyTexts(input, gathered));
    CHECK(gathered.texts.IsEmpty());
    REQUIRE(placements.Size() == 2);
    const PrefabPlacement* prefab = placements[0].Get<PrefabPlacement>();
    REQUIRE(prefab != nullptr);
    CHECK(prefab->instanceGuid == PlacedInstance);
    REQUIRE(prefab->entityFrame.Size() == 2);
    CHECK(prefab->entityFrame[0] == PlacedOuterFrame);
    CHECK(prefab->entityFrame[1] == PlacedInstance);
    REQUIRE(prefab->layerRevisions.Size() == 1);
    CHECK(prefab->layerRevisions[0].bytes[0] == PlacedRevisionByte);
    // 원소와 그 안의 heap 내용은 배열의 allocator에 있다(임시 Registry가 닫힌 뒤에도 산다).
    CHECK(placements[0].GetAllocator() == &scene.allocator);
    CHECK(placements[1].GetAllocator() == &scene.allocator);
    const world_fixture::SavePlacement* save = placements[1].Get<world_fixture::SavePlacement>();
    REQUIRE(save != nullptr);
    CHECK(save->instance == SavedInstance);
    CHECK(save->value == SavedValue);

    // 배치 없는 레벨(장면 본문): 앞 내용이 지워진 빈 배열이고 문구는 그대로 모인다.
    WorldBodyTextInput empty = scene.Input();
    empty.levelPlacements = &placements;
    AssetTextGatherResult texts;
    REQUIRE(GatherWorldBodyTexts(empty, texts));
    CHECK(placements.IsEmpty());
    CHECK(!texts.texts.IsEmpty());

    // null이면 손대지 않는다(배치 있는 레벨이어도).
    InstancedStruct<> kept;
    REQUIRE(kept.Emplace<world_fixture::SavePlacement>(scene.types, scene.allocator));
    REQUIRE(placements.TryPushBack(Move(kept)));
    WorldBodyTextInput untouched = input;
    untouched.levelPlacements = nullptr;
    AssetTextGatherResult again;
    REQUIRE(GatherWorldBodyTexts(untouched, again));
    REQUIRE(placements.Size() == 1);
    CHECK(placements[0].Get<world_fixture::SavePlacement>() != nullptr);

    WorldBodyTextInput prefabKind = scene.PrefabInput();
    prefabKind.levelPlacements = &placements;
    AssetTextGatherResult none;
    auto refused = GatherWorldBodyTexts(prefabKind, none);
    REQUIRE(!refused);
    CHECK(refused.Error() == ErrorCode::InvalidArgument);
    CHECK(placements.Size() == 1);
}

} // namespace world_body_text_gather_tests_file
