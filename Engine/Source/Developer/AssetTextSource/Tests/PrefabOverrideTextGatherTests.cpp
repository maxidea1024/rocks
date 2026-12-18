#include "../../../Runtime/Prefab/Tests/PrefabExpandTestScene.h"
#include <AssetTextSource/PrefabArchetypeTexts.h>
#include <AssetTextSource/PrefabOverrideTextGather.h>
#include <Core/Text/StringBuilder.h>
#include <Localization/Text.h>
#include <Localization/TextMemory.h>
#include <LocalizationTools/TextSync.h>
#include <WorldTestFixtures/DuplicateTextFixture.generated.h>

// prefab override 집합 문구 모으기 시험이다(Docs/Design/Localization 7.3절 "LZ5c3d2c 구현 규칙"):
// 집합을 기준 원형에 펼쳐 모으고 기준·nested 원형과 (id, 원문)이 같은 문구를 빼는지, 노드 글자
// (`<site>|<경로>|<NodeGuid>`), 앞 거르기(빈 집합은 펼치지 않음), 부분 그래프 둘 이상인 원형, 입력
// 오류를 본다. 원형별 빼기 열쇠(LZ5c3d2d2 — PrefabArchetypeTexts)를 줘도 결과가 같은지와 열쇠 계약
// 위반도 본다.
using namespace rocks;
using world_fixture::DuplicateTextActor;

namespace prefab_override_text_gather_tests_file {

using namespace rocks::prefab_expand_test_support;

namespace {

constexpr Guid TitleId{0x0f7e0d17, 1};
constexpr Guid OtherId{0x0f7e0d17, 2};
constexpr Guid NewId{0x0f7e0d17, 3};
constexpr Guid InnerTitleId{0x0f7e0d17, 4};
constexpr uint64 TextRevision = 2;
constexpr StringView TitleSource = "Title";
constexpr StringView NewSource = "New title";
constexpr StringView ChangedSource = "Changed title";
// 시험 기준 prefab이다.
constexpr AssetId TextBase{Guid{0x5458544241000000ull, 1}};
// 시험 장면 문맥 번호다(다른 시험 장면과 겹치지 않는다).
constexpr uint64 OverrideTextContext = 71;
constexpr uint64 LayeredTextContext = 72;
constexpr uint64 LargeTextContext = 73;
constexpr uint64 CookedTextContext = 74;
constexpr uint64 ErrorTextContext = 75;
constexpr uint64 NestedTextContext = 76;
constexpr uint64 AddedTextContext = 77;
constexpr uint64 CodeTextContext = 78;
constexpr uint64 CorruptTextContext = 79;
constexpr uint64 KeysTextContext = 80;
constexpr uint64 KeysErrorContext = 81;
constexpr uint64 KeysCookedContext = 82;
// 기준 원형(문구 Actor 둘)의 빼기 열쇠 수다(TitleId·OtherId·두 Actor가 같은 classTitle).
constexpr usize BaseKeyTexts = 3;
// 안쪽 원형(문구 Actor 하나)의 빼기 열쇠 수다(InnerTitleId·classTitle).
constexpr usize InnerKeyTexts = 2;
// 코드 문구 시험의 키다(원형 것 — 빠진다, 집합 것 — 남는다).
constexpr StringView KeptCodeKey = "Test.OverrideText.Kept";
constexpr StringView NewCodeKey = "Test.OverrideText.New";
// 잘린 payload 시험이 떼는 byte 수다.
constexpr usize CutPayloadBytes = 2;
constexpr StringView Site = "Site";
constexpr StringView TownAsset = "/Game/Maps/Town 0d6f0000-0000-0000-0000-000000000001";
constexpr StringView TownFile = "C:/Project/Content/Maps/Town.rasset";
// 앞 내용 유지 시험의 문구 키다.
constexpr StringView KeptKey = "kept";
// 부분 그래프 시험의 안쪽 SaveActor 수다(안쪽 노드 = 이것 + 문구 Actor 하나 — 두 번 중첩하면
// MaxPrefabNodes를 넘는다).
constexpr uint32 LargeInnerSaved = MaxPrefabNodes / 2;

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

// `<site>|<path…>|<node>/<rest>` 자리 글자다.
String OverrideField(Span<const Guid> path, const Guid& node, StringView rest) noexcept {
    String out(TextAllocator());
    CHECK(out.TryAppend(Site));
    for (const Guid& step : path) {
        auto text = TryFormat(TextAllocator(), "|{}", step);
        CHECK(text);
        CHECK(text && out.TryAppend(text.Value().View()));
    }

    auto tail = TryFormat(TextAllocator(), "|{}/{}", node, rest);
    CHECK(tail);
    CHECK(tail && out.TryAppend(tail.Value().View()));
    return out;
}

// 문구 Actor 하나를 저작한다(title만 채운다 — classTitle은 클래스 기본값).
ObjectHandle AuthorTitle(ExpandScene& scene, Text title) noexcept {
    const ObjectHandle actor = scene.Author<DuplicateTextActor>();
    auto filled = scene.source->With<DuplicateTextActor>(
        actor, [&](DuplicateTextActor& value) noexcept { value.title = Move(title); });
    CHECK(filled);
    return actor;
}

ObjectHandle AuthorText(ExpandScene& scene, const Guid& id, StringView source) noexcept {
    return AuthorTitle(scene, Localized(id, source));
}

Text CodeText(StringView key, StringView source) noexcept {
    auto made = Text::CodeLiteral(key, source);
    CHECK(made);
    return made ? Move(made.Value()) : Text();
}

// roots 본문 asset의 평범한 원형이다(실패는 빈 원형).
SharedPtr<const PrefabArchetype> PlainOf(ExpandScene& scene, Span<const ObjectHandle> roots,
                                         AssetId asset) noexcept {
    InputBuilder builder(scene, asset);
    builder.Add(scene.PlainInput(roots, asset));
    PrefabResolveOutput out(scene.allocator);
    AssetDiagnostic failure;
    if (!Resolve(scene, builder, out, failure, scene.configuration)) {
        return {};
    }

    return out.root;
}

// title을 title 값으로 바꾸는 값 항목을 address에 둔다(기증 Actor의 Record에서 뽑는다).
void SetTitleValue(ExpandScene& scene, SetBuilder& builder, uint32 address, Text title) noexcept {
    auto donor = scene.Record(AuthorTitle(scene, Move(title)));
    REQUIRE(donor);
    builder.ValueFrom(donor.Value().View(), address, FieldOf<DuplicateTextActor>("title"));
    builder.Version(VersionOf<DuplicateTextActor>());
}

void SetTitle(ExpandScene& scene, SetBuilder& builder, uint32 address, const Guid& id,
              StringView source) noexcept {
    SetTitleValue(scene, builder, address, Localized(id, source));
}

PrefabOverrideTextInput InputOf(ExpandScene& scene, const SharedPtr<const PrefabArchetype>& base,
                                const PrefabOverrideSet& set) noexcept {
    PrefabOverrideTextInput input;
    input.types = &scene.types;
    input.names = &scene.names;
    input.archetype = base;
    input.set = &set;
    input.site = Site;
    input.asset = TownAsset;
    input.file = TownFile;
    return input;
}

const TextSyncText* FindText(const AssetTextGatherResult& gathered, const Guid& id) noexcept {
    const String key = KeyOf(id);
    for (const TextSyncText& text : gathered.texts) {
        if (text.key.View() == key.View()) {
            return &text;
        }
    }

    return nullptr;
}

bool Gathered(const TextSyncText* text, StringView source, StringView field) noexcept {
    return text != nullptr && text->source.View() == source && text->field.View() == field &&
           text->asset.View() == TownAsset && text->file.View() == TownFile;
}

// out 앞에 남아야 할 문구 하나를 둔다.
void PrefillKept(AssetTextGatherResult& out) noexcept {
    TextSyncText kept;
    REQUIRE(kept.key.TryAppend(KeptKey));
    REQUIRE(out.texts.TryPushBack(Move(kept)));
}

// 기준 원형(문구 Actor 둘 — title TitleId·OtherId)과 그 노드다.
struct TextBaseScene {
    explicit TextBaseScene(uint64 context) noexcept : scene(context) {
    }

    bool Build() noexcept {
        if (!scene.Ready()) {
            return false;
        }

        const ObjectHandle first = AuthorText(scene, TitleId, TitleSource);
        const ObjectHandle second = AuthorText(scene, OtherId, "Other");
        firstNode = scene.NodeOf(first);
        const ObjectHandle roots[] = {first, second};
        base = PlainOf(scene, roots, TextBase);
        return base.Get() != nullptr && base->NodeCount() == 2;
    }

    ExpandScene scene;
    SharedPtr<const PrefabArchetype> base;
    Guid firstNode{};
};

} // namespace

// 값 항목이 바꾼 문구만 모인다: 새 id·새 원문은 남고(자리 `<site>|<NodeGuid>/title`), id가 같고
// 원문이 다르면 남고, id·원문이 같으면 빠진다. 원형 그대로인 문구(다른 Actor title·classTitle)는
// 빠진다. out 앞 내용은 남는다.
TEST(PrefabOverrideTextGather_ChangedTextsOnly) {
    TextBaseScene base(OverrideTextContext);
    REQUIRE(base.Build());
    ExpandScene& scene = base.scene;
    const String titleField = OverrideField({}, base.firstNode, "title");

    {
        SetBuilder builder(scene.allocator);
        SetTitle(scene, builder, builder.Archetype(base.firstNode), NewId, NewSource);
        builder.Sort();
        AssetTextGatherResult out;
        PrefillKept(out);
        REQUIRE(GatherPrefabOverrideTexts(InputOf(scene, base.base, builder.set), out));
        REQUIRE(out.texts.Size() == 2);
        CHECK(out.texts[0].key.View() == KeptKey);
        CHECK(Gathered(FindText(out, NewId), NewSource, titleField.View()));
        CHECK(out.codeTexts.IsEmpty());
    }

    {
        SetBuilder builder(scene.allocator);
        SetTitle(scene, builder, builder.Archetype(base.firstNode), TitleId, ChangedSource);
        builder.Sort();
        AssetTextGatherResult out;
        REQUIRE(GatherPrefabOverrideTexts(InputOf(scene, base.base, builder.set), out));
        REQUIRE(out.texts.Size() == 1);
        CHECK(Gathered(FindText(out, TitleId), ChangedSource, titleField.View()));
    }

    {
        SetBuilder builder(scene.allocator);
        SetTitle(scene, builder, builder.Archetype(base.firstNode), TitleId, TitleSource);
        builder.Sort();
        AssetTextGatherResult out;
        REQUIRE(GatherPrefabOverrideTexts(InputOf(scene, base.base, builder.set), out));
        CHECK(out.texts.IsEmpty());
        CHECK(out.codeTexts.IsEmpty());
    }
}

// 추가 중첩 인스턴스(문구 Actor prefab)의 문구는 nested 원형의 것과 같아 빠진다(바꾼 title만
// 남는다).
TEST(PrefabOverrideTextGather_AddedNestedDropped) {
    TextBaseScene base(NestedTextContext);
    REQUIRE(base.Build());
    ExpandScene& scene = base.scene;
    const ObjectHandle innerRoots[] = {AuthorText(scene, InnerTitleId, "Inner")};
    auto inner = PlainOf(scene, innerRoots, InnerAsset);
    REQUIRE(inner.Get() != nullptr);

    SetBuilder builder(scene.allocator);
    const uint32 first = builder.Archetype(base.firstNode);
    SetTitle(scene, builder, first, NewId, NewSource);
    REQUIRE(builder.AddNested(AddedNestedOuter, InnerAsset) != 0);
    builder.Sort();
    const SharedPtr<const PrefabArchetype> nested[] = {inner};
    PrefabOverrideTextInput input = InputOf(scene, base.base, builder.set);
    input.nested = nested;
    AssetTextGatherResult out;
    REQUIRE(GatherPrefabOverrideTexts(input, out));
    REQUIRE(out.texts.Size() == 1);
    CHECK(Gathered(FindText(out, NewId), NewSource,
                   OverrideField({}, base.firstNode, "title").View()));
    CHECK(FindText(out, InnerTitleId) == nullptr);
}

// 앞 거르기: 문구도 걷지 못한 자리도 새 객체도 없는 집합은 펼치지 않는다. NestedInstance 없는
// 집합에 nested 원형 하나를 주면 펼치기가 InvalidArgument인데, 빈 집합은 성공(아무것도 붙이지
// 않음)이고 문구 집합은 InvalidArgument다. 둘 다 out을 건드리지 않는다.
TEST(PrefabOverrideTextGather_SkipsSetsWithoutTexts) {
    TextBaseScene base(LayeredTextContext);
    REQUIRE(base.Build());
    ExpandScene& scene = base.scene;
    const ObjectHandle innerRoots[] = {AuthorText(scene, InnerTitleId, "Inner")};
    auto inner = PlainOf(scene, innerRoots, InnerAsset);
    REQUIRE(inner.Get() != nullptr);
    const SharedPtr<const PrefabArchetype> stray[] = {inner};

    PrefabOverrideSet empty(scene.allocator);
    PrefabOverrideTextInput input = InputOf(scene, base.base, empty);
    input.nested = stray;
    AssetTextGatherResult out;
    PrefillKept(out);
    REQUIRE(GatherPrefabOverrideTexts(input, out));
    REQUIRE(out.texts.Size() == 1);
    CHECK(out.texts[0].key.View() == KeptKey);

    SetBuilder builder(scene.allocator);
    SetTitle(scene, builder, builder.Archetype(base.firstNode), NewId, NewSource);
    builder.Sort();
    input = InputOf(scene, base.base, builder.set);
    input.nested = stray;
    auto refused = GatherPrefabOverrideTexts(input, out);
    CHECK(!refused && refused.Error() == ErrorCode::InvalidArgument);
    REQUIRE(out.texts.Size() == 1);
    CHECK(out.texts[0].key.View() == KeptKey);
    CHECK(out.codeTexts.IsEmpty());
}

// 빈 record의 추가 Object 노드(문구 Actor)는 record에 Text가 없어도 그 클래스 기본값 문구를
// 만든다 — 앞 거르기가 건너뛰지 않고 `<site>|<추가 NodeGuid>/classTitle`로 모인다(기준은
// SaveActor만).
TEST(PrefabOverrideTextGather_AddedObjectClassDefaults) {
    ExpandScene scene(AddedTextContext);
    REQUIRE(scene.Ready());
    const ObjectHandle roots[] = {scene.Scored(BaseScore)};
    auto saveBase = PlainOf(scene, roots, TextBase);
    REQUIRE(saveBase.Get() != nullptr);

    SetBuilder builder(scene.allocator);
    REQUIRE(builder.Add(PrefabAddedNodeKind::Object, 0, GeneratedType<DuplicateTextActor>::Id(),
                        Name{}, AddedActor,
                        GeneratedType<DuplicateTextActor>::Schema().version) != 0);
    builder.Sort();
    AssetTextGatherResult out;
    REQUIRE(GatherPrefabOverrideTexts(InputOf(scene, saveBase, builder.set), out));
    REQUIRE(out.texts.Size() == 1);
    CHECK(out.texts[0].field.View() == OverrideField({}, AddedActor, "classTitle").View());
    CHECK(out.texts[0].asset.View() == TownAsset);
    CHECK(!out.texts[0].source.IsEmpty());
}

// 코드 문구: 원형에 있는 코드 문구 키는 빠지고 집합이 넣은 새 키 쓰임만 남는다.
TEST(PrefabOverrideTextGather_CodeTexts) {
    ExpandScene scene(CodeTextContext);
    REQUIRE(scene.Ready());
    const ObjectHandle kept = AuthorTitle(scene, CodeText(KeptCodeKey, "Kept"));
    const ObjectHandle other = AuthorText(scene, OtherId, "Other");
    const Guid otherNode = scene.NodeOf(other);
    const ObjectHandle roots[] = {kept, other};
    auto codeBase = PlainOf(scene, roots, TextBase);
    REQUIRE(codeBase.Get() != nullptr);

    SetBuilder builder(scene.allocator);
    SetTitleValue(scene, builder, builder.Archetype(otherNode), CodeText(NewCodeKey, "New"));
    builder.Sort();
    AssetTextGatherResult out;
    REQUIRE(GatherPrefabOverrideTexts(InputOf(scene, codeBase, builder.set), out));
    CHECK(out.texts.IsEmpty());
    REQUIRE(out.codeTexts.Size() == 1);
    CHECK(out.codeTexts[0].key.View() == NewCodeKey);
    CHECK(out.codeTexts[0].field.View() == OverrideField({}, otherNode, "title").View());

    // 미리 센 열쇠를 줘도 같다(코드 문구 키 표로 뺀다).
    PrefabArchetypeTexts codeKeys;
    REQUIRE(GatherPrefabArchetypeTexts(scene.types, scene.names, codeBase, codeKeys));
    CHECK(codeKeys.CodeTextCount() == 1);
    CHECK(codeKeys.CoversCode(KeptCodeKey));
    CHECK(!codeKeys.CoversCode(NewCodeKey));
    const PrefabArchetypeTexts* keys[] = {&codeKeys};
    PrefabOverrideTextInput input = InputOf(scene, codeBase, builder.set);
    input.archetypeTexts = keys;
    AssetTextGatherResult given;
    REQUIRE(GatherPrefabOverrideTexts(input, given));
    CHECK(given.texts.IsEmpty());
    REQUIRE(given.codeTexts.Size() == 1);
    CHECK(given.codeTexts[0].key.View() == NewCodeKey);
}

// 잘린 값 payload는 앞 거르기 걷기가 CorruptData로 멈춘다(펼치지 않는다).
TEST(PrefabOverrideTextGather_CorruptPayload) {
    TextBaseScene base(CorruptTextContext);
    REQUIRE(base.Build());
    ExpandScene& scene = base.scene;
    SetBuilder builder(scene.allocator);
    SetTitle(scene, builder, builder.Archetype(base.firstNode), NewId, NewSource);
    builder.Sort();
    REQUIRE(builder.set.values.Size() == 1);
    Array<uint8>& payload = builder.set.values[0].payload;
    REQUIRE(payload.Size() > CutPayloadBytes);
    REQUIRE(payload.TryResize(payload.Size() - CutPayloadBytes));
    AssetTextGatherResult out;
    auto corrupt = GatherPrefabOverrideTexts(InputOf(scene, base.base, builder.set), out);
    CHECK(!corrupt && corrupt.Error() == ErrorCode::CorruptData);
}

// 부분 그래프 둘 이상인 원형(문구 Actor를 담은 안쪽 prefab 두 번 중첩 — 노드 MaxPrefabNodes 초과):
// 두 번째 중첩의 title을 바꾼 집합은 그 문구 하나만 `<site>|<중첩 Guid>|<NodeGuid>/title`로 모은다.
TEST(PrefabOverrideTextGather_MultiGraphArchetype) {
    ExpandScene scene(LargeTextContext);
    REQUIRE(scene.Ready());
    Array<ObjectHandle> innerRoots(scene.allocator);
    const ObjectHandle innerText = AuthorText(scene, InnerTitleId, "Inner");
    REQUIRE(innerRoots.TryPushBack(innerText));
    for (uint32 index = 0; index < LargeInnerSaved; ++index) {
        REQUIRE(innerRoots.TryPushBack(scene.Scored(static_cast<int32>(index))));
    }

    const Guid innerTextNode = scene.NodeOf(innerText);
    const ObjectHandle bodyRoots[] = {AuthorText(scene, TitleId, TitleSource)};
    auto outerInput = scene.PlainInput(bodyRoots, OuterAsset);
    REQUIRE(outerInput.Get() != nullptr);
    REQUIRE(outerInput->nested.TryPushBack(scene.Nested(NestedFirst, InnerAsset)));
    REQUIRE(outerInput->nested.TryPushBack(scene.Nested(NestedSecond, InnerAsset)));
    InputBuilder resolve(scene, OuterAsset);
    resolve.Add(Move(outerInput));
    resolve.Add(scene.PlainInput(innerRoots.View(), InnerAsset));
    PrefabResolveOutput resolved(scene.allocator);
    AssetDiagnostic failure;
    REQUIRE(Resolve(scene, resolve, resolved, failure));
    const SharedPtr<const PrefabArchetype> outer = resolved.root;
    REQUIRE(outer.Get() != nullptr);
    REQUIRE(outer->NodeCount() > MaxPrefabNodes);
    REQUIRE(outer->Graphs().Size() >= 2);

    const Guid second[] = {NestedSecond};
    SetBuilder builder(scene.allocator);
    const uint32 address = builder.ArchetypeAt(Span<const Guid>(second, 1), innerTextNode);
    SetTitle(scene, builder, address, NewId, NewSource);
    builder.Sort();
    AssetTextGatherResult out;
    REQUIRE(GatherPrefabOverrideTexts(InputOf(scene, outer, builder.set), out));
    REQUIRE(out.texts.Size() == 1);
    CHECK(Gathered(FindText(out, NewId), NewSource,
                   OverrideField(Span<const Guid>(second, 1), innerTextNode, "title").View()));
}

// 입력 위반은 InvalidArgument이고 out을 건드리지 않는다: types·names·archetype·set null, nested
// null 원소, Editor 아닌 기준, 층 원형 기준, 빈 site·`/`·`|`를 담은 site, 빈 asset·file.
TEST(PrefabOverrideTextGather_InvalidInput) {
    TextBaseScene base(ErrorTextContext);
    REQUIRE(base.Build());
    ExpandScene& scene = base.scene;
    SetBuilder builder(scene.allocator);
    SetTitle(scene, builder, builder.Archetype(base.firstNode), NewId, NewSource);
    builder.Sort();

    const auto refused = [&](const PrefabOverrideTextInput& input) noexcept {
        AssetTextGatherResult out;
        PrefillKept(out);
        auto result = GatherPrefabOverrideTexts(input, out);
        return !result && result.Error() == ErrorCode::InvalidArgument && out.texts.Size() == 1;
    };

    PrefabOverrideTextInput input = InputOf(scene, base.base, builder.set);
    input.types = nullptr;
    CHECK(refused(input));
    input = InputOf(scene, base.base, builder.set);
    input.names = nullptr;
    CHECK(refused(input));
    input = InputOf(scene, {}, builder.set);
    CHECK(refused(input));
    input = InputOf(scene, base.base, builder.set);
    input.set = nullptr;
    CHECK(refused(input));
    input = InputOf(scene, base.base, builder.set);
    input.site = "";
    CHECK(refused(input));
    input.site = "a/b";
    CHECK(refused(input));
    input.site = "a|b";
    CHECK(refused(input));
    input = InputOf(scene, base.base, builder.set);
    input.asset = "";
    CHECK(refused(input));
    input = InputOf(scene, base.base, builder.set);
    input.file = "";
    CHECK(refused(input));
    const SharedPtr<const PrefabArchetype> nullNested[] = {SharedPtr<const PrefabArchetype>()};
    input = InputOf(scene, base.base, builder.set);
    input.nested = nullNested;
    CHECK(refused(input));

    // 층 원형 기준은 InvalidArgument다(펼치기가 받지 않는다 — 집합 내용과 무관하게 앞에서 거부).
    const ObjectHandle innerRoots[] = {AuthorText(scene, InnerTitleId, "Inner")};
    auto inner = PlainOf(scene, innerRoots, InnerAsset);
    REQUIRE(inner.Get() != nullptr);
    SetBuilder layers(scene.allocator);
    REQUIRE(layers.AddNested(AddedNestedOuter, InnerAsset) != 0);
    const SharedPtr<const PrefabArchetype> layerArchetypes[] = {inner};
    AssetDiagnostic failure;
    auto layered = MakePrefabLayeredArchetype(scene.allocator, scene.types, &scene.names, base.base,
                                              layers.set, layerArchetypes, nullptr, &failure);
    REQUIRE(layered);
    PrefabOverrideSet empty(scene.allocator);
    CHECK(refused(InputOf(scene, layered.Value(), empty)));

    // Cooked 기준은 InvalidArgument다(편집기 원형만 받는다).
    ExpandScene cooked(CookedTextContext);
    REQUIRE(cooked.Ready(ClassDefaultsConfiguration::Cooked));
    const ObjectHandle roots[] = {AuthorText(cooked, TitleId, TitleSource)};
    auto cookedBase = PlainOf(cooked, roots, TextBase);
    REQUIRE(cookedBase.Get() != nullptr);
    REQUIRE(cookedBase->Configuration() == ClassDefaultsConfiguration::Cooked);
    CHECK(refused(InputOf(cooked, cookedBase, builder.set)));
}

// 미리 센 빼기 열쇠(Docs/Design/Localization 7.3절 "LZ5c3d2d 구현 규칙" d2d2): 원형마다 (id, 원문)
// 쌍·코드 키를 세고(Covers), 같은 집합에 열쇠를 주든 안 주든 결과가 같다. 칸 수 다름·null 원소·
// 다른 원형의 열쇠(차례 바꿈)는 InvalidArgument이고 out을 건드리지 않는다.
TEST(PrefabOverrideTextGather_ArchetypeTexts) {
    TextBaseScene base(KeysTextContext);
    REQUIRE(base.Build());
    ExpandScene& scene = base.scene;
    const ObjectHandle innerRoots[] = {AuthorText(scene, InnerTitleId, "Inner")};
    auto inner = PlainOf(scene, innerRoots, InnerAsset);
    REQUIRE(inner.Get() != nullptr);

    PrefabArchetypeTexts baseKeys;
    PrefabArchetypeTexts innerKeys;
    REQUIRE(GatherPrefabArchetypeTexts(scene.types, scene.names, base.base, baseKeys));
    REQUIRE(GatherPrefabArchetypeTexts(scene.types, scene.names, inner, innerKeys));
    CHECK(baseKeys.Archetype() == base.base.Get());
    CHECK(innerKeys.Archetype() == inner.Get());
    CHECK(baseKeys.TextCount() == BaseKeyTexts);
    CHECK(innerKeys.TextCount() == InnerKeyTexts);
    CHECK(baseKeys.CodeTextCount() == 0);
    TextSyncText probe;
    REQUIRE(probe.key.TryAppend(KeyOf(TitleId).View()));
    REQUIRE(probe.source.TryAppend(TitleSource));
    auto covered = baseKeys.Covers(probe);
    CHECK(covered && covered.Value());
    probe.source.Clear();
    REQUIRE(probe.source.TryAppend(ChangedSource));
    covered = baseKeys.Covers(probe);
    CHECK(covered && !covered.Value());

    // 이동하면 센 원형·표가 옮겨 간다.
    PrefabArchetypeTexts moved = Move(innerKeys);
    CHECK(moved.Archetype() == inner.Get());
    CHECK(moved.TextCount() == InnerKeyTexts);

    SetBuilder builder(scene.allocator);
    SetTitle(scene, builder, builder.Archetype(base.firstNode), NewId, NewSource);
    REQUIRE(builder.AddNested(AddedNestedOuter, InnerAsset) != 0);
    builder.Sort();
    const SharedPtr<const PrefabArchetype> nested[] = {inner};
    PrefabOverrideTextInput input = InputOf(scene, base.base, builder.set);
    input.nested = nested;
    AssetTextGatherResult own;
    REQUIRE(GatherPrefabOverrideTexts(input, own));

    const PrefabArchetypeTexts* keys[] = {&baseKeys, &moved};
    input.archetypeTexts = keys;
    AssetTextGatherResult given;
    REQUIRE(GatherPrefabOverrideTexts(input, given));
    REQUIRE(own.texts.Size() == 1);
    REQUIRE(given.texts.Size() == own.texts.Size());
    CHECK(given.texts[0].key.View() == own.texts[0].key.View());
    CHECK(given.texts[0].source.View() == own.texts[0].source.View());
    CHECK(given.texts[0].field.View() == own.texts[0].field.View());
    CHECK(Gathered(FindText(given, NewId), NewSource,
                   OverrideField({}, base.firstNode, "title").View()));
    CHECK(given.codeTexts.Size() == own.codeTexts.Size());

    const auto refused = [&](Span<const PrefabArchetypeTexts* const> row) noexcept {
        PrefabOverrideTextInput bad = input;
        bad.archetypeTexts = row;
        AssetTextGatherResult out;
        PrefillKept(out);
        auto result = GatherPrefabOverrideTexts(bad, out);
        return !result && result.Error() == ErrorCode::InvalidArgument && out.texts.Size() == 1;
    };

    const PrefabArchetypeTexts* fewer[] = {&baseKeys};
    const PrefabArchetypeTexts* withNull[] = {&baseKeys, nullptr};
    const PrefabArchetypeTexts* swapped[] = {&moved, &baseKeys};
    CHECK(refused(fewer));
    CHECK(refused(withNull));
    CHECK(refused(swapped));

    // 같은 nested 원형이 두 칸이면 같은 열쇠를 거듭 줘도 되고 결과는 스스로 셀 때와 같다(칸 수가
    // 모자라면 InvalidArgument).
    SetBuilder twice(scene.allocator);
    SetTitle(scene, twice, twice.Archetype(base.firstNode), NewId, NewSource);
    REQUIRE(twice.AddNested(AddedNestedOuter, InnerAsset) != 0);
    REQUIRE(twice.AddNested(AddedNestedInner, InnerAsset) != 0);
    twice.Sort();
    const SharedPtr<const PrefabArchetype> nestedTwice[] = {inner, inner};
    PrefabOverrideTextInput twiceInput = InputOf(scene, base.base, twice.set);
    twiceInput.nested = nestedTwice;
    AssetTextGatherResult twiceOwn;
    REQUIRE(GatherPrefabOverrideTexts(twiceInput, twiceOwn));
    const PrefabArchetypeTexts* repeated[] = {&baseKeys, &moved, &moved};
    twiceInput.archetypeTexts = repeated;
    AssetTextGatherResult twiceGiven;
    REQUIRE(GatherPrefabOverrideTexts(twiceInput, twiceGiven));
    REQUIRE(twiceOwn.texts.Size() == 1);
    REQUIRE(twiceGiven.texts.Size() == 1);
    CHECK(twiceGiven.texts[0].field.View() == twiceOwn.texts[0].field.View());
    CHECK(FindText(twiceGiven, InnerTitleId) == nullptr);

    const PrefabArchetypeTexts* shortRow[] = {&baseKeys, &moved};
    twiceInput.archetypeTexts = shortRow;
    AssetTextGatherResult shortOut;
    auto shortResult = GatherPrefabOverrideTexts(twiceInput, shortOut);
    CHECK(!shortResult && shortResult.Error() == ErrorCode::InvalidArgument);
}

// GatherPrefabArchetypeTexts 입력 위반은 InvalidArgument이고 out은 빈 열쇠다: null 원형, 층 원형,
// Cooked 원형.
TEST(PrefabOverrideTextGather_ArchetypeTextsInvalid) {
    TextBaseScene base(KeysErrorContext);
    REQUIRE(base.Build());
    ExpandScene& scene = base.scene;
    // 먼저 채운 열쇠가 실패 뒤 빈 열쇠가 되는지도 본다.
    const auto refused = [&](const SharedPtr<const PrefabArchetype>& archetype) noexcept {
        PrefabArchetypeTexts out;
        if (!GatherPrefabArchetypeTexts(scene.types, scene.names, base.base, out) ||
            out.Archetype() == nullptr) {
            return false;
        }

        auto result = GatherPrefabArchetypeTexts(scene.types, scene.names, archetype, out);
        return !result && result.Error() == ErrorCode::InvalidArgument &&
               out.Archetype() == nullptr && out.TextCount() == 0;
    };

    CHECK(refused({}));

    const ObjectHandle innerRoots[] = {AuthorText(scene, InnerTitleId, "Inner")};
    auto inner = PlainOf(scene, innerRoots, InnerAsset);
    REQUIRE(inner.Get() != nullptr);
    SetBuilder layers(scene.allocator);
    REQUIRE(layers.AddNested(AddedNestedOuter, InnerAsset) != 0);
    const SharedPtr<const PrefabArchetype> layerArchetypes[] = {inner};
    AssetDiagnostic failure;
    auto layered = MakePrefabLayeredArchetype(scene.allocator, scene.types, &scene.names, base.base,
                                              layers.set, layerArchetypes, nullptr, &failure);
    REQUIRE(layered);
    CHECK(refused(layered.Value()));

    ExpandScene cooked(KeysCookedContext);
    REQUIRE(cooked.Ready(ClassDefaultsConfiguration::Cooked));
    const ObjectHandle roots[] = {AuthorText(cooked, TitleId, TitleSource)};
    auto cookedBase = PlainOf(cooked, roots, TextBase);
    REQUIRE(cookedBase.Get() != nullptr);
    PrefabArchetypeTexts out;
    REQUIRE(cookedBase->Configuration() == ClassDefaultsConfiguration::Cooked);
    REQUIRE(GatherPrefabArchetypeTexts(scene.types, scene.names, base.base, out));
    REQUIRE(out.Archetype() != nullptr);
    auto result = GatherPrefabArchetypeTexts(cooked.types, cooked.names, cookedBase, out);
    CHECK(!result && result.Error() == ErrorCode::InvalidArgument);
    CHECK(out.Archetype() == nullptr);
    CHECK(out.TextCount() == 0);
}

} // namespace prefab_override_text_gather_tests_file
