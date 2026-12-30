#include <Localization/Text.h>
#include <Platform/Fatal.h>
#include <PrefabEditor/PrefabInheritedText.h>
#include <PrefabEditor/PrefabOverrideCollect.h>
#include <WorldTestFixtures/DuplicateTextFixture.generated.h>
#include "PrefabSessionOneLevelTestScene.h"

// 물려받은 에셋 문구 질의 시험이다(Docs/Design/Prefab/10-Pf4Override.ko.md 13.8.3절 LZ5c2b2):
// FindPrefabInheritedTextId가 인스턴스 노드 자리의 원형 값(본문 → 클래스 기본값, variant·중첩 층
// 포함) Localized id를 돌려주고, 물려받지 않거나 읽지 않는 자리는 null인지 본다.
namespace rocks::prefab_placement_test::inherited_text_file {

namespace {

using namespace session_one_level_test;
using world_fixture::DuplicateTextActor;
using world_fixture::InheritedTextBlock;
using world_fixture::InheritedTextComponent;
using world_fixture::InheritedTextHolder;

constexpr uint64 InheritedVariantId = 5861;
constexpr const char* InheritedVariantPath = "/Game/Prefabs/InheritedVariant";
constexpr uint64 InheritedLeafId = 5862;
constexpr const char* InheritedLeafPath = "/Game/Prefabs/InheritedLeaf";
// 인스턴스 배치와 Outer 안 중첩 배치다.
constexpr Guid InheritedPlaced{0x494e4854ull, 1};
constexpr Guid InheritedNestedSlot{0x494e4854ull, 2};
constexpr TextId TitleTextId{0x7e59, 1};
constexpr TextId LineTextId{0x7e59, 2};
constexpr TextId ChangedTextId{0x7e59, 3};
constexpr TextId VariantTextId{0x7e59, 4};
constexpr TextId NestedTextId{0x7e59, 5};
constexpr TextId BlockTextId{0x7e59, 6};
constexpr TextId ExtraTextId{0x7e59, 8};
constexpr TextId LabelTextId{0x7e59, 9};
// 수집한 override로 다시 놓는 배치다.
constexpr Guid InheritedAgainPlaced{0x494e4854ull, 3};
constexpr uint64 TextRevision = 2;
// lines 범위 밖 원소 번호다.
constexpr uint32 OutOfRangeLine = 5;

Text MakeTestText(TextId id, StringView source) noexcept {
    auto made = Text::Localized(id, TextRevision, source);
    if (!made) {
        platform::Fatal("prefab inherited text test text creation failed");
    }

    return Move(made.Value());
}

// actor 필드 field 하나짜리 경로의 질의다(오류면 실패 — CHECK가 본다).
Result<Guid> QueryField(SaveScene& save, ObjectHandle target, const char* field) noexcept {
    const PathStep steps[] = {{FieldOf<DuplicateTextActor>(field), 0, PathSelector::None}};
    return FindPrefabInheritedTextId(*save.side.prefabs, target, PropertyPath{steps});
}

// lines 원소 index 경로의 질의다.
Result<Guid> QueryLine(SaveScene& save, ObjectHandle target, uint32 index) noexcept {
    const PathStep steps[] = {{FieldOf<DuplicateTextActor>("lines"), index, PathSelector::Index}};
    return FindPrefabInheritedTextId(*save.side.prefabs, target, PropertyPath{steps});
}

// 질의 결과가 성공이고 id인지다.
bool Answers(const Result<Guid>& result, const Guid& id) noexcept {
    return result && result.Value() == id;
}

// title(title id)과 lines [Localized line, Invariant]를 가진 DuplicateTextActor 하나를 본문으로
// id에 저장한다. node는 그 NodeGuid다. 저작 Actor는 지운다.
bool AuthorTextPrefab(SaveScene& save, uint64 id, TextId title, Guid& node) noexcept {
    World& world = *save.side.world;
    const ObjectHandle body = save.Spawn<DuplicateTextActor>();
    if (body.IsNull() ||
        !world.With<DuplicateTextActor>(body, [&](DuplicateTextActor& actor) noexcept {
            actor.title = MakeTestText(title, "Title");
            return actor.lines.TryPushBack(MakeTestText(LineTextId, "Line")).IsOk() &&
                   actor.lines.TryPushBack(Text::FromValue("fixed")).IsOk();
        })) {
        return false;
    }

    node = EntityOf(world, body);
    const ObjectHandle roots[] = {body};
    return save.Save(save.Input({}, roots), id).IsOk() && world.DestroyActor(body) &&
           world.Settle().IsOk();
}

} // namespace

// 본문(13.8.3절): title·lines[0]은 원형 id, Invariant 원소·범위 밖 원소는 null, 본문에 없는
// classTitle은 클래스 기본값 id다. 인스턴스에서 title을 바꿔도 질의는 원형 id다.
TEST(PrefabInheritedText_BodyValues) {
    SaveScene save("prefab-inherited-text-body");
    REQUIRE(save.ready);
    Guid node{};
    REQUIRE(AuthorTextPrefab(save, OuterId, TitleTextId, node));
    auto placed = save.Place(InheritedPlaced, OuterId, At(0.0, 0.0, 0.0));
    REQUIRE(placed);
    auto actor = FindPrefabNode(*save.side.prefabs, placed.Value(), node);
    REQUIRE(actor);

    CHECK(Answers(QueryField(save, actor.Value(), "title"), TitleTextId));
    CHECK(Answers(QueryLine(save, actor.Value(), 0), LineTextId));
    CHECK(Answers(QueryLine(save, actor.Value(), 1), Guid{}));
    CHECK(Answers(QueryLine(save, actor.Value(), OutOfRangeLine), Guid{}));
    CHECK(Answers(QueryField(save, actor.Value(), "classTitle"),
                  world_fixture::DuplicateTextClassId));

    World& world = *save.side.world;
    REQUIRE(world.With<DuplicateTextActor>(actor.Value(), [&](DuplicateTextActor& value) noexcept {
        value.title = MakeTestText(ChangedTextId, "Changed");
        return true;
    }));
    CHECK(Answers(QueryField(save, actor.Value(), "title"), TitleTextId));
}

// variant 층(13.8.3절): variant가 바꾼 title은 variant 값 id, 바꾸지 않은 lines[0]은 기반 id다.
TEST(PrefabInheritedText_VariantLayer) {
    SaveScene save("prefab-inherited-text-variant");
    REQUIRE(save.ready);
    World& world = *save.side.world;
    Guid node{};
    REQUIRE(AuthorTextPrefab(save, OuterId, TitleTextId, node));
    REQUIRE(save.NewPrefab(InheritedVariantId, InheritedVariantPath));
    auto edit = PlaceVariantEdit(save, OuterId, InheritedVariantId);
    REQUIRE(edit);
    auto edited = FindPrefabNode(*save.side.prefabs, edit.Value(), node);
    REQUIRE(edited);
    REQUIRE(world.With<DuplicateTextActor>(edited.Value(), [&](DuplicateTextActor& value) noexcept {
        value.title = MakeTestText(VariantTextId, "Variant");
        return true;
    }));
    REQUIRE(save.Save(VariantInput(save, edit.Value()), InheritedVariantId));
    REQUIRE(OneLevelDestroyInstance(save, edit.Value()));

    auto placed = save.Place(InheritedPlaced, InheritedVariantId, At(0.0, 0.0, 0.0));
    REQUIRE(placed);
    auto actor = FindPrefabNode(*save.side.prefabs, placed.Value(), node);
    REQUIRE(actor);
    CHECK(Answers(QueryField(save, actor.Value(), "title"), VariantTextId));
    CHECK(Answers(QueryLine(save, actor.Value(), 0), LineTextId));
}

// 물려받지 않음(13.8.3절): 추적 인스턴스가 아닌 Actor·Key 단계·중간 원소 단계는 null, null
// target·빈 경로는 InvalidArgument, 다른 Registry handle은 WrongContext다.
TEST(PrefabInheritedText_NotInherited) {
    SaveScene save("prefab-inherited-text-none");
    REQUIRE(save.ready);
    Guid node{};
    REQUIRE(AuthorTextPrefab(save, OuterId, TitleTextId, node));
    auto placed = save.Place(InheritedPlaced, OuterId, At(0.0, 0.0, 0.0));
    REQUIRE(placed);
    auto actor = FindPrefabNode(*save.side.prefabs, placed.Value(), node);
    REQUIRE(actor);

    const ObjectHandle loose = save.Spawn<DuplicateTextActor>();
    REQUIRE(!loose.IsNull());
    CHECK(Answers(QueryField(save, loose, "classTitle"), Guid{}));

    const PathStep keyed[] = {{FieldOf<DuplicateTextActor>("title"), 0, PathSelector::Key}};
    const PathKey keys[] = {PathKey{}};
    CHECK(Answers(
        FindPrefabInheritedTextId(*save.side.prefabs, actor.Value(), PropertyPath{keyed, keys}),
        Guid{}));
    const PathStep middle[] = {{FieldOf<DuplicateTextActor>("lines"), 0, PathSelector::Index},
                               {FieldOf<DuplicateTextActor>("title"), 0, PathSelector::None}};
    CHECK(
        Answers(FindPrefabInheritedTextId(*save.side.prefabs, actor.Value(), PropertyPath{middle}),
                Guid{}));

    const PathStep title[] = {{FieldOf<DuplicateTextActor>("title"), 0, PathSelector::None}};
    auto nullTarget =
        FindPrefabInheritedTextId(*save.side.prefabs, ObjectHandle{}, PropertyPath{title});
    CHECK(!nullTarget && nullTarget.Error() == ErrorCode::InvalidArgument);
    auto emptyPath = FindPrefabInheritedTextId(*save.side.prefabs, actor.Value(), PropertyPath{});
    CHECK(!emptyPath && emptyPath.Error() == ErrorCode::InvalidArgument);
    ObjectHandle foreign = actor.Value();
    ++foreign.registry;
    auto wrong = FindPrefabInheritedTextId(*save.side.prefabs, foreign, PropertyPath{title});
    CHECK(!wrong && wrong.Error() == ErrorCode::WrongContext);
}

// 중첩 층(13.8.3절): Outer 안 Leaf 배치가 바꾼 title은 Outer 원형의 값이라 그 id, 바꾸지 않은
// lines[0]은 Leaf id다.
TEST(PrefabInheritedText_NestedNode) {
    SaveScene save("prefab-inherited-text-nested");
    REQUIRE(save.ready);
    World& world = *save.side.world;
    REQUIRE(save.NewPrefab(InheritedLeafId, InheritedLeafPath));
    Guid node{};
    REQUIRE(AuthorTextPrefab(save, InheritedLeafId, TitleTextId, node));
    auto nested = save.Place(InheritedNestedSlot, InheritedLeafId, At(0.0, 0.0, 0.0));
    REQUIRE(nested);
    auto leaf = FindPrefabNode(*save.side.prefabs, nested.Value(), node);
    REQUIRE(leaf);
    REQUIRE(world.With<DuplicateTextActor>(leaf.Value(), [&](DuplicateTextActor& value) noexcept {
        value.title = MakeTestText(NestedTextId, "Nested");
        return true;
    }));
    const PrefabInstanceId ids[] = {nested.Value()};
    REQUIRE(save.Save(save.Input(ids), OuterId));
    REQUIRE(OneLevelDestroyInstance(save, nested.Value()));

    auto placed = save.Place(InheritedPlaced, OuterId, At(0.0, 0.0, 0.0));
    REQUIRE(placed);
    const Guid slot[] = {InheritedNestedSlot};
    const ObjectHandle actor = SessionLevelNodeAt(*save.side.prefabs, placed.Value(), slot, node);
    REQUIRE(!actor.IsNull());
    CHECK(Answers(QueryField(save, actor, "title"), NestedTextId));
    CHECK(Answers(QueryLine(save, actor, 0), LineTextId));
}

// 자기 override(13.8.3절): 바꾼 title을 수집한 override 집합으로 다시 spawn한 인스턴스(추적 항목
// overrides가 비지 않음)도 질의는 원형 id다 — 인스턴스 값은 바뀐 id다.
TEST(PrefabInheritedText_IgnoresInstanceOverrides) {
    SaveScene save("prefab-inherited-text-overrides");
    REQUIRE(save.ready);
    World& world = *save.side.world;
    Guid node{};
    REQUIRE(AuthorTextPrefab(save, OuterId, TitleTextId, node));
    auto first = save.Place(InheritedPlaced, OuterId, At(0.0, 0.0, 0.0));
    REQUIRE(first);
    auto changed = FindPrefabNode(*save.side.prefabs, first.Value(), node);
    REQUIRE(changed);
    REQUIRE(
        world.With<DuplicateTextActor>(changed.Value(), [&](DuplicateTextActor& value) noexcept {
            value.title = MakeTestText(ChangedTextId, "Changed");
            return true;
        }));

    PrefabOverrideSet set(save.scene.env.allocator);
    {
        const PrefabInstanceRecord* record = save.side.prefabs->FindInstance(first.Value());
        REQUIRE(record != nullptr);
        PrefabCollectInput input;
        input.instanceGuid = record->instanceGuid;
        input.entityFrame = record->entityFrame.View();
        input.nodes = record->nodes.View();
        input.added = record->added.View();
        REQUIRE(CollectPrefabOverrides(*save.side.prefabs, *record->archetype, input, set));
    }

    REQUIRE(!set.values.IsEmpty());
    REQUIRE(OneLevelDestroyInstance(save, first.Value()));
    auto again = save.Place(InheritedAgainPlaced, OuterId, At(0.0, 0.0, 0.0), &set);
    REQUIRE(again);
    const PrefabInstanceRecord* record = save.side.prefabs->FindInstance(again.Value());
    REQUIRE(record != nullptr && !record->overrides.values.IsEmpty());
    auto actor = FindPrefabNode(*save.side.prefabs, again.Value(), node);
    REQUIRE(actor);
    TextPersistentView view;
    CHECK(world.With<DuplicateTextActor>(actor.Value(), [&](DuplicateTextActor& value) noexcept {
        return value.title.TryGetPersistentForm(view) && view.id == ChangedTextId;
    }));
    CHECK(Answers(QueryField(save, actor.Value(), "title"), TitleTextId));
}

// 자리 모양(13.8.3절): struct 멤버 사슬(block.caption)은 그 id, Optional struct 멤버(extra.caption
// — 중간 단계가 Record가 아님)는 null, 선언 subobject Component(part.label)는 Outer 사슬로
// 인스턴스를 찾아 그 id다.
TEST(PrefabInheritedText_HolderPositions) {
    SaveScene save("prefab-inherited-text-holder");
    REQUIRE(save.ready);
    World& world = *save.side.world;
    const ObjectHandle body = save.Spawn<InheritedTextHolder>();
    REQUIRE(!body.IsNull());
    ObjectHandle part;
    REQUIRE(world.With<InheritedTextHolder>(body, [&](InheritedTextHolder& holder) noexcept {
        holder.block.caption = MakeTestText(BlockTextId, "Block");
        InheritedTextBlock extra;
        extra.caption = MakeTestText(ExtraTextId, "Extra");
        holder.extra = Move(extra);
        part = holder.part.Handle();
        return !part.IsNull();
    }));
    REQUIRE(
        world.With<InheritedTextComponent>(part, [&](InheritedTextComponent& component) noexcept {
            component.label = MakeTestText(LabelTextId, "Label");
            return true;
        }));
    const Guid node = EntityOf(world, body);
    const ObjectHandle roots[] = {body};
    REQUIRE(save.Save(save.Input({}, roots)));
    REQUIRE(world.DestroyActor(body));
    REQUIRE(world.Settle());

    auto placed = save.Place(InheritedPlaced, OuterId, At(0.0, 0.0, 0.0));
    REQUIRE(placed);
    auto actor = FindPrefabNode(*save.side.prefabs, placed.Value(), node);
    REQUIRE(actor);
    const Guid blockId = FieldOf<InheritedTextHolder>("block");
    const Guid captionId = FieldOf<InheritedTextBlock>("caption");
    const PathStep block[] = {{blockId, 0, PathSelector::None}, {captionId, 0, PathSelector::None}};
    CHECK(Answers(FindPrefabInheritedTextId(*save.side.prefabs, actor.Value(), PropertyPath{block}),
                  BlockTextId));
    const PathStep extra[] = {{FieldOf<InheritedTextHolder>("extra"), 0, PathSelector::None},
                              {captionId, 0, PathSelector::None}};
    CHECK(Answers(FindPrefabInheritedTextId(*save.side.prefabs, actor.Value(), PropertyPath{extra}),
                  Guid{}));

    ObjectHandle placedPart;
    REQUIRE(
        world.With<InheritedTextHolder>(actor.Value(), [&](InheritedTextHolder& holder) noexcept {
            placedPart = holder.part.Handle();
            return !placedPart.IsNull();
        }));
    const PathStep label[] = {{FieldOf<InheritedTextComponent>("label"), 0, PathSelector::None}};
    CHECK(Answers(FindPrefabInheritedTextId(*save.side.prefabs, placedPart, PropertyPath{label}),
                  LabelTextId));
}

} // namespace rocks::prefab_placement_test::inherited_text_file
