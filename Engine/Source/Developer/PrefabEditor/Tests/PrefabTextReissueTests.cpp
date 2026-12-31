#include "../../LevelAssetsEditor/Tests/LevelRecordTagsTestHook.h"

#include <AssetRuntime/DuplicatedTextId.h>
#include <Localization/Text.h>
#include <Object/ConstructionContext.h>
#include <Platform/Fatal.h>
#include <Platform/Memory.h>
#include <Prefab/PrefabBody.h>
#include <WorldTestFixtures/CommandContainerFixture.generated.h>
#include <WorldTestFixtures/DuplicateTextFixture.generated.h>
#include <WorldTestFixtures/PrefabOverrideFixture.generated.h>
#include "PrefabSessionOneLevelTestScene.h"

// Prefab 제자리 문구 재발급 hook 시험이다(Docs/Design/Localization/07-TranslationFiles/
// 07.03-TextSync.ko.md "LZ5c3e2b1 구현 규칙" e2b1b2): 고른 옛 id만 DeriveDuplicatedTextId(자기 id,
// 옛 id)로 바뀌고(본문 노드·자기 override 집합·중첩 배치 집합), 다른 문구·클래스 기본값 문구는
// 그대로이며, 준 contentRevision이 바뀐 값으로 다시 센 값과 같다. 고른 id가 어디에도 없으면
// 아무것도 주지 않는다.
namespace rocks::prefab_placement_test::text_reissue_file {

namespace {

using namespace session_one_level_test;
using world_fixture::DuplicateTextActor;

constexpr uint64 ReissueVariantId = 5861;
constexpr const char* ReissueVariantPath = "/Game/Prefabs/ReissueVariant";
constexpr uint64 ReissueLeafId = 5862;
constexpr const char* ReissueLeafPath = "/Game/Prefabs/ReissueLeaf";
constexpr Guid ReissueNestedSlot{0x52495353ull, 1};
// 본문과 중첩 구성이 함께 있는 시험의 Leaf 배치다.
constexpr Guid ReissueSharedSlot{0x52495353ull, 2};
// 본문 Actor에 더한 컴포넌트의 NodeGuid다.
constexpr Guid ReissueEntriesNode{0x52495353ull, 3};
// hook 문맥에 넘길 남의 id다(대표 id와 다름).
constexpr uint64 ReissueStrangerId = 5863;
// 묶음 전 형식으로 저장한 본문의 사본이다.
constexpr uint64 ReissueLegacyCopyId = 5864;
constexpr const char* ReissueLegacyCopyPath = "/Game/Prefabs/ReissueLegacyCopy";
constexpr TextId ReissueTitleId{0x7e5b, 1};
constexpr TextId ReissueLineId{0x7e5b, 2};
constexpr TextId ReissueOverrideId{0x7e5b, 3};
constexpr TextId ReissueAbsentId{0x7e5b, 9};
constexpr uint64 ReissueTextRevision = 2;
// 결과 본문을 해석하는 Registry 문맥이다.
constexpr ContextId ReissueDecodeContext{0x5052524953ull, 1};

Text ReissueText(TextId id, StringView source) noexcept {
    auto made = Text::Localized(id, ReissueTextRevision, source);
    if (!made) {
        platform::Fatal("prefab text reissue test text creation failed");
    }

    return Move(made.Value());
}

// Localized 문구의 id다(Localized가 아니면 빈 Guid).
TextId ReissueLocalizedId(const Text& text) noexcept {
    TextPersistentView view;
    return text.TryGetPersistentForm(view) && view.form == TextPersistentForm::Localized ? view.id
                                                                                         : TextId{};
}

// override 집합에서 Text 값 항목의 Localized id다(없으면 빈 Guid).
Guid ReissueOverrideTextId(const PrefabOverrideSet& set) noexcept {
    for (const PrefabValueOverride& value : set.values) {
        if (value.wireType != static_cast<uint32>(WireType::Text)) {
            continue;
        }

        auto reader = ArchiveReader::Create(value.payload.View());
        if (!reader) {
            return Guid{};
        }

        auto read = ReadTextWire(reader.Value());
        return read && read.Value().form == TextWireForm::Localized ? read.Value().textId : Guid{};
    }

    return Guid{};
}

// 재발급 hook 결과를 담는 sink다(본문 byte와 칸 값).
class ReissueCapture final : public AssetDuplicateSink {
public:
    ReissueCapture(Allocator& allocator, PackageBulkSource& source) noexcept
        : source_(source), bytes(allocator) {
    }

    Result<Span<const uint8>> ReadBulk(const BulkDataRef& ref) noexcept override {
        return source_.ReadBulk(ref);
    }

    Result<void> ReplaceBulk(const BulkDataRef&, Array<uint8>&& raw) noexcept override {
        bytes = Move(raw);
        ++bulkCalls;
        return Result<void>::Success();
    }

    Result<void> ReplaceFields(UniquePtr<AssetDuplicateFields>&& made) noexcept override {
        fields = Move(made);
        return Result<void>::Success();
    }

    Result<void> Warn(AssetDiagnosticCode, uint64) noexcept override {
        return Result<void>::Success();
    }

private:
    PackageBulkSource& source_;

public:
    Array<uint8> bytes;
    usize bulkCalls = 0;
    UniquePtr<AssetDuplicateFields> fields;
};

// id 패키지의 대표 객체다(없으면 null).
ObjectHandle ReissueRepresentative(SaveScene& save, uint64 id) noexcept {
    auto package = save.scene.set->Open(FixedId(id));
    if (!package) {
        return ObjectHandle{};
    }

    auto representative = save.scene.set->Registry().FindChild(save.scene.set->Access(),
                                                               package.Value(), StringView());
    return representative ? representative.Value() : ObjectHandle{};
}

// id 패키지의 bulk 저장소다(없으면 null).
PackageBulkSource* ReissueStore(SaveScene& save, uint64 id) noexcept {
    const EditorPackageInfo* info = save.scene.set->Find(FixedId(id));
    return info != nullptr ? info->store : nullptr;
}

// hook 테이블로 id 패키지의 고른 문구 id를 재발급해 capture에 받는다(hook 문맥 id는 asset).
Result<void> ReissueAs(SaveScene& save, uint64 id, AssetId asset, Span<const Guid> chosen,
                       ReissueCapture& capture) noexcept {
    ObjectRegistry& registry = save.scene.set->Registry();
    const ObjectAccessContext access = save.scene.set->Access();
    const ObjectHandle representative = ReissueRepresentative(save, id);
    if (representative.IsNull()) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    auto type = registry.AcquireType(access, representative);
    if (!type) {
        return Result<void>::Failure(type.Error());
    }

    return save.scene.hooks.PrepareTextReissue(registry, access, representative, type.Value().Id(),
                                               asset, chosen, capture);
}

// hook 테이블로 id 패키지의 고른 문구 id를 재발급해 capture에 받는다.
Result<void> ReissueIn(SaveScene& save, uint64 id, Span<const Guid> chosen,
                       ReissueCapture& capture) noexcept {
    return ReissueAs(save, id, FixedId(id), chosen, capture);
}

// chosen 두 id를 GuidLess 오름차순으로 둔다.
void SortReissuePair(Guid (&chosen)[2]) noexcept {
    if (GuidLess(chosen[1], chosen[0])) {
        const Guid held = chosen[0];
        chosen[0] = chosen[1];
        chosen[1] = held;
    }
}

// 해석한 본문 Actor 문구 id다.
struct ReissueBodyTexts {
    explicit ReissueBodyTexts(Allocator& allocator) noexcept
        : titles(allocator), lines(allocator), classTitles(allocator), entities(allocator) {
    }

    Array<TextId> titles;
    Array<TextId> lines;
    Array<TextId> classTitles;
    Array<Guid> entities;
};

// 본문 root Actor의 문구 id를 모은다(root는 모두 DuplicateTextActor다).
bool CollectReissueBodyTexts(ObjectRegistry& target, Span<RootRef<Object>> held,
                             ReissueBodyTexts& out) noexcept {
    for (RootRef<Object>& root : held) {
        auto actor = target.Resolve<DuplicateTextActor>(target.OwnerAccess(), root.Handle());
        if (!actor) {
            return false;
        }

        auto value = actor.Value().Get();
        if (!value) {
            return false;
        }

        const DuplicateTextActor& made = *value.Value();
        if (!out.titles.TryPushBack(ReissueLocalizedId(made.title)) ||
            !out.classTitles.TryPushBack(ReissueLocalizedId(made.classTitle)) ||
            !out.entities.TryPushBack(made.GetEntityGuid())) {
            return false;
        }

        for (const Text& line : made.lines) {
            const TextId id = ReissueLocalizedId(line);
            if (!(id == TextId{}) && !out.lines.TryPushBack(id)) {
                return false;
            }
        }
    }

    return true;
}

// prefab 본문 bytes를 새 Registry로 해석해 root Actor 문구 id를 모은다(재발급 결과 확인).
bool DecodeReissueBody(SaveScene& save, const PrefabAsset& asset, Span<const uint8> bytes,
                       ReissueBodyTexts& out) noexcept {
    Allocator& allocator = save.scene.env.allocator;
    Array<GraphNodeTableEntry> table(allocator);
    if (!ReadGraphNodeTable(allocator, bytes, MakePrefabGraphLimits(), table)) {
        return false;
    }

    Array<uint32> rootNodes(allocator);
    for (usize index = 0; index < table.Size(); ++index) {
        if (table[index].outer == 0 && !rootNodes.TryPushBack(static_cast<uint32>(index))) {
            return false;
        }
    }

    Array<RootRef<Object>> held(allocator);
    if (!held.TryResize(rootNodes.Size())) {
        return false;
    }

    RegistryOptions options;
    options.names = &save.scene.env.names;
    ObjectRegistry target(allocator, save.scene.env.types, ReissueDecodeContext, options);
    bool decoded = false;
    {
        WorldBodyLoadOptions load;
        load.limits = MakePrefabGraphLimits();
        load.configuration = ClassDefaultsConfiguration::Editor;
        load.keepUnresolvedEventBindings = true;
        load.label = "Prefab body";
        auto stage = BeginWorldBody(
            allocator, target, save.scene.env.types, target.OwnerAccess(), bytes,
            WorldBodyTables{asset.bodyTypes.View(), asset.bodySubobjects.View()}, load);
        if (stage && ValidateWorldBody(*stage.Value())) {
            ConstructionContext transaction(target, target.OwnerAccess());
            if (CommitWorldBody(*stage.Value(), transaction, rootNodes.View(), held.View(), {})) {
                decoded = CollectReissueBodyTexts(target, held.View(), out);
            } else {
                transaction.Rollback();
            }
        }

        for (RootRef<Object>& root : held) {
            root.Reset();
        }
    }

    const bool closed = target.Shutdown(target.OwnerAccess()).IsOk();
    return decoded && closed;
}

bool ReissueContains(Span<const Guid> values, Guid value) noexcept {
    for (const TextId& each : values) {
        if (each == value) {
            return true;
        }
    }

    return false;
}

} // namespace

// 본문: 두 본문 Actor가 나눠 쓰는 고른 id(title)는 둘 다 같은 새 id, 고르지 않은 id(lines)는
// 그대로이고, 클래스 기본값 문구는 그 id를 골라도 그대로다(본문에 쓰지 않는 기본값 — 클래스 소유).
// Entity는 그대로다. 준 contentRevision은 새 본문의 해시와 같고 쓰기 전 메모리 칸은 그대로다.
// 본문에 없는 id만 고르면 아무것도 주지 않는다. hook 문맥 id가 대표 id와 다르면 InvalidArgument,
// 저장한 contentRevision이 본문과 어긋나면(낡음) Unsupported이고 아무것도 주지 않는다. 저장한 값의
// 색인 태그(Docs/Design/Prefab 16.44절)는 그대로다.
TEST(PrefabAsset_ReissueChosenBodyTextIds) {
    SaveScene save("prefab-text-reissue-body");
    REQUIRE(save.ready);
    auto numbers = record_tags_test::RegisterNumberTags<world_fixture::CommandContainerEntry>(
        save.scene.hooks);
    REQUIRE(numbers);
    World& world = *save.side.world;
    const ObjectHandle first = save.Spawn<DuplicateTextActor>();
    const ObjectHandle second = save.Spawn<DuplicateTextActor>();
    REQUIRE(!first.IsNull() && !second.IsNull());
    auto entries = world.AddComponent<world_fixture::CommandContainerProbeComponent>(first);
    REQUIRE(
        (entries &&
         world.With<world_fixture::CommandContainerProbeComponent>(
             entries.Value(), [](world_fixture::CommandContainerProbeComponent& value) noexcept {
                 return value.entries.TryPushBack(world_fixture::CommandContainerEntry{});
             })));
    REQUIRE(world.With<DuplicateTextActor>(first, [&](DuplicateTextActor& actor) noexcept {
        actor.title = ReissueText(ReissueTitleId, "Title");
        return actor.lines.TryPushBack(ReissueText(ReissueLineId, "Line")).IsOk();
    }));
    REQUIRE(world.With<DuplicateTextActor>(second, [&](DuplicateTextActor& actor) noexcept {
        actor.title = ReissueText(ReissueTitleId, "Title");
        return true;
    }));
    const Guid firstEntity = EntityOf(world, first);
    const Guid secondEntity = EntityOf(world, second);
    const ObjectHandle roots[] = {first, second};
    PrefabSaveInput input = save.Input({}, roots);
    input.guids.nodeGuid = [](ObjectHandle, void*) noexcept {
        return Result<Guid>::Success(ReissueEntriesNode);
    };
    REQUIRE(save.Save(input));
    REQUIRE(world.DestroyActor(first) && world.DestroyActor(second));
    REQUIRE(world.Settle());
    const PrefabAsset* asset = save.Asset(OuterId);
    REQUIRE(asset != nullptr);
    const ContentHash revision = asset->contentRevision;
    PackageBulkSource* store = ReissueStore(save, OuterId);
    REQUIRE(store != nullptr);

    Guid chosen[] = {ReissueTitleId, world_fixture::DuplicateTextClassId};
    SortReissuePair(chosen);
    ReissueCapture capture(save.scene.env.allocator, *store);
    REQUIRE(ReissueIn(save, OuterId, Span<const Guid>(chosen), capture));
    REQUIRE(capture.bulkCalls == 1);
    REQUIRE(capture.fields.Get() != nullptr);
    CHECK(save.Asset(OuterId)->contentRevision == revision);

    ReissueBodyTexts decoded(save.scene.env.allocator);
    REQUIRE(DecodeReissueBody(save, *asset, capture.bytes.View(), decoded));
    const TextId fresh = DeriveDuplicatedTextId(FixedId(OuterId), ReissueTitleId);
    REQUIRE(decoded.titles.Size() == 2);
    for (const TextId& title : decoded.titles) {
        CHECK(title == fresh);
    }

    CHECK(decoded.lines.Size() == 1);
    CHECK(ReissueContains(Span<const Guid>(decoded.lines.View()), ReissueLineId));
    for (const TextId& owned : decoded.classTitles) {
        CHECK(owned == world_fixture::DuplicateTextClassId);
    }

    REQUIRE(decoded.entities.Size() == 2);
    CHECK(ReissueContains(decoded.entities.View(), firstEntity));
    CHECK(ReissueContains(decoded.entities.View(), secondEntity));

    // 준 칸을 쓰는 동안 contentRevision은 새 본문의 해시다(본문만 바뀐 prefab — 구성 없음).
    ObjectRegistry& registry = save.scene.set->Registry();
    const ObjectAccessContext access = save.scene.set->Access();
    const ObjectHandle representative = ReissueRepresentative(save, OuterId);
    REQUIRE(capture.fields->Write(registry, access, representative));
    const PrefabAsset* written = save.Asset(OuterId);
    CHECK(written->contentRevision ==
          ComputePrefabContentRevision(capture.bytes.View(), written->nodeInfo.View()));
    CHECK(!(written->contentRevision == revision));
    CHECK(written->recordTags.Size() == 1 && written->recordTags[0].value.View() == "1");
    capture.fields->Restore(registry, access, representative);
    CHECK(save.Asset(OuterId)->contentRevision == revision);

    const Guid absent[] = {ReissueAbsentId};
    ReissueCapture none(save.scene.env.allocator, *store);
    REQUIRE(ReissueIn(save, OuterId, Span<const Guid>(absent), none));
    CHECK(none.bulkCalls == 0);
    CHECK(none.fields.Get() == nullptr);

    // 남의 id로 부르면 문맥 오류다.
    ReissueCapture stranger(save.scene.env.allocator, *store);
    auto wrong =
        ReissueAs(save, OuterId, FixedId(ReissueStrangerId), Span<const Guid>(chosen), stranger);
    REQUIRE(!wrong);
    CHECK(wrong.Error() == ErrorCode::InvalidArgument);
    CHECK(stranger.bulkCalls == 0 && stranger.fields.Get() == nullptr);

    // 낡음: 저장한 contentRevision이 본문과 어긋나면 먼저 다시 저장해야 한다.
    save.Asset(OuterId)->contentRevision.bytes[0] ^= 1;
    ReissueCapture stale(save.scene.env.allocator, *store);
    auto refused = ReissueIn(save, OuterId, Span<const Guid>(chosen), stale);
    REQUIRE(!refused);
    CHECK(refused.Error() == ErrorCode::Unsupported);
    CHECK(stale.bulkCalls == 0 && stale.fields.Get() == nullptr);
    save.Asset(OuterId)->contentRevision.bytes[0] ^= 1;
}

// 묶음 전에 저장한 본문(Docs/Design/PackedStructArray.ko.md 6.2절): 숫자 struct 배열이 태그형인
// 옛 본문도 낡은 것이 아니다. 확인은 태그형으로 인코딩해 저장된 contentRevision과 견준다. 재발급은
// 태그형을 지켜 고른 id가 없으면 아무것도 바꾸지 않고, 복제가 새로 쓰는 본문은 묶음이며 그
// revision은 묶음 본문의 해시다. revision이 정말 어긋난 옛 본문은 그대로 Unsupported다.
TEST(PrefabAsset_BodySavedBeforePackedArraysIsNotStale) {
    SaveScene save("prefab-body-before-packed");
    REQUIRE(save.ready);
    Allocator& allocator = save.scene.env.allocator;
    World& world = *save.side.world;
    const ObjectHandle texts = save.Spawn<DuplicateTextActor>();
    const ObjectHandle points = save.Spawn<world_fixture::PrefabOverrideActor>();
    REQUIRE((!texts.IsNull() && !points.IsNull()));
    REQUIRE(world.With<DuplicateTextActor>(texts, [&](DuplicateTextActor& actor) noexcept {
        actor.title = ReissueText(ReissueTitleId, "Title");
    }));
    auto filled = world.With<world_fixture::PrefabOverrideActor>(
        points, [](world_fixture::PrefabOverrideActor& actor) noexcept {
            return actor.points.TryPushBack(world_fixture::PrefabOverridePoint{1, 2}).IsOk() &&
                   actor.points.TryPushBack(world_fixture::PrefabOverridePoint{3, 4}).IsOk();
        });
    REQUIRE((filled && filled.Value()));
    const ObjectHandle roots[] = {texts, points};
    REQUIRE(save.Save(save.Input({}, roots)));
    PrefabBodyEncodeResult legacy(allocator);
    REQUIRE(EncodePrefabBody(allocator, world.Objects(), save.scene.env.types, world.Access(),
                             roots, {}, legacy, nullptr, {}, nullptr, false));
    REQUIRE((world.DestroyActor(texts) && world.DestroyActor(points)));
    REQUIRE(world.Settle());

    PrefabAsset* asset = save.Asset(OuterId);
    REQUIRE(asset != nullptr);
    PackageBulkSource* store = ReissueStore(save, OuterId);
    REQUIRE(store != nullptr);
    {
        auto saved = store->ReadBulk(asset->body);
        REQUIRE(saved);
        auto packs = PrefabBodyPacksArrays(saved.Value());
        REQUIRE(packs);
        CHECK(packs.Value());
    }

    auto old = PrefabBodyPacksArrays(legacy.bytes.View());
    REQUIRE(old);
    CHECK(!old.Value());
    const ContentHash revision =
        ComputePrefabContentRevision(legacy.bytes.View(), asset->nodeInfo.View());
    CHECK(!(revision == asset->contentRevision));
    auto staged = save.scene.set->StageBulk(FixedId(OuterId), Move(legacy.bytes));
    REQUIRE(staged);
    asset->body = staged.Value();
    asset->contentRevision = revision;

    const Guid missing[] = {Guid{0x7e57, 9}};
    ReissueCapture untouched(allocator, *store);
    REQUIRE(ReissueIn(save, OuterId, Span<const Guid>(missing), untouched));
    CHECK((untouched.bulkCalls == 0 && untouched.fields.Get() == nullptr));

    const Guid chosen[] = {ReissueTitleId};
    ReissueCapture capture(allocator, *store);
    REQUIRE(ReissueIn(save, OuterId, Span<const Guid>(chosen), capture));
    REQUIRE((capture.bulkCalls == 1 && capture.fields.Get() != nullptr));
    auto reissued = PrefabBodyPacksArrays(capture.bytes.View());
    REQUIRE(reissued);
    CHECK(!reissued.Value());
    ObjectRegistry& registry = save.scene.set->Registry();
    const ObjectAccessContext access = save.scene.set->Access();
    const ObjectHandle representative = ReissueRepresentative(save, OuterId);
    REQUIRE(capture.fields->Write(registry, access, representative));
    CHECK(save.Asset(OuterId)->contentRevision ==
          ComputePrefabContentRevision(capture.bytes.View(), asset->nodeInfo.View()));
    capture.fields->Restore(registry, access, representative);
    CHECK(save.Asset(OuterId)->contentRevision == revision);

    auto path = ParseLogicalPath(allocator, ReissueLegacyCopyPath);
    REQUIRE(path);
    save.Asset(OuterId)->contentRevision.bytes[0] ^= 1;
    auto refused = save.scene.set->Duplicate(FixedId(OuterId), path.Value(),
                                             FixedId(ReissueLegacyCopyId), save.scene.lock);
    REQUIRE(!refused);
    CHECK(refused.Error() == ErrorCode::Unsupported);
    save.Asset(OuterId)->contentRevision.bytes[0] ^= 1;
    REQUIRE(save.scene.set->Duplicate(FixedId(OuterId), path.Value(), FixedId(ReissueLegacyCopyId),
                                      save.scene.lock));
    const PrefabAsset* copy = save.Asset(ReissueLegacyCopyId);
    PackageBulkSource* copyStore = ReissueStore(save, ReissueLegacyCopyId);
    REQUIRE((copy != nullptr && copyStore != nullptr));
    auto copied = copyStore->ReadBulk(copy->body);
    REQUIRE(copied);
    auto copyPacks = PrefabBodyPacksArrays(copied.Value());
    REQUIRE(copyPacks);
    CHECK(copyPacks.Value());
    CHECK(copy->contentRevision ==
          ComputePrefabContentRevision(copied.Value(), copy->nodeInfo.View()));
}

// variant(본문 없음): 자기 override 집합 payload의 고른 id가 새 id이고 본문 bulk는 주지 않는다. 준
// contentRevision은 새 구성으로 다시 센 값이다. 되돌리면 옛 값이다.
TEST(PrefabAsset_ReissueChosenVariantOverrideTextIds) {
    SaveScene save("prefab-text-reissue-variant");
    REQUIRE(save.ready);
    World& world = *save.side.world;
    const ObjectHandle body = save.Spawn<DuplicateTextActor>();
    REQUIRE(!body.IsNull());
    const Guid node = EntityOf(world, body);
    const ObjectHandle roots[] = {body};
    REQUIRE(save.Save(save.Input({}, roots)));
    REQUIRE(world.DestroyActor(body));
    REQUIRE(world.Settle());

    REQUIRE(save.NewPrefab(ReissueVariantId, ReissueVariantPath));
    auto edit = PlaceVariantEdit(save, OuterId, ReissueVariantId);
    REQUIRE(edit);
    auto actor = FindPrefabNode(*save.side.prefabs, edit.Value(), node);
    REQUIRE(actor);
    REQUIRE(world.With<DuplicateTextActor>(actor.Value(), [&](DuplicateTextActor& value) noexcept {
        value.title = ReissueText(ReissueOverrideId, "Variant");
        return true;
    }));
    REQUIRE(save.Save(VariantInput(save, edit.Value()), ReissueVariantId));
    REQUIRE(OneLevelDestroyInstance(save, edit.Value()));
    const PrefabAsset* variant = save.Asset(ReissueVariantId);
    REQUIRE(variant != nullptr);
    REQUIRE(ReissueOverrideTextId(variant->overrides) == ReissueOverrideId);
    const ContentHash revision = variant->contentRevision;
    PackageBulkSource* store = ReissueStore(save, ReissueVariantId);
    REQUIRE(store != nullptr);

    const Guid chosen[] = {ReissueOverrideId};
    ReissueCapture capture(save.scene.env.allocator, *store);
    REQUIRE(ReissueIn(save, ReissueVariantId, Span<const Guid>(chosen), capture));
    CHECK(capture.bulkCalls == 0);
    REQUIRE(capture.fields.Get() != nullptr);

    ObjectRegistry& registry = save.scene.set->Registry();
    const ObjectAccessContext access = save.scene.set->Access();
    const ObjectHandle representative = ReissueRepresentative(save, ReissueVariantId);
    REQUIRE(capture.fields->Write(registry, access, representative));
    const PrefabAsset* written = save.Asset(ReissueVariantId);
    CHECK(ReissueOverrideTextId(written->overrides) ==
          DeriveDuplicatedTextId(FixedId(ReissueVariantId), ReissueOverrideId));
    auto recount = ComputePrefabContentRevision(save.scene.env.names, Span<const uint8>(),
                                                Span<const PrefabNodeInfo>(),
                                                MakePrefabCompositionView(*written));
    REQUIRE(recount);
    CHECK(written->contentRevision == recount.Value());
    CHECK(!(written->contentRevision == revision));
    capture.fields->Restore(registry, access, representative);
    CHECK(ReissueOverrideTextId(save.Asset(ReissueVariantId)->overrides) == ReissueOverrideId);
    CHECK(save.Asset(ReissueVariantId)->contentRevision == revision);

    // 낡음(본문 없는 길 — 빈 본문과 구성으로 대조): Unsupported이고 아무것도 주지 않는다.
    save.Asset(ReissueVariantId)->contentRevision.bytes[0] ^= 1;
    ReissueCapture stale(save.scene.env.allocator, *store);
    auto refused = ReissueIn(save, ReissueVariantId, Span<const Guid>(chosen), stale);
    REQUIRE(!refused);
    CHECK(refused.Error() == ErrorCode::Unsupported);
    CHECK(stale.bulkCalls == 0 && stale.fields.Get() == nullptr);
    save.Asset(ReissueVariantId)->contentRevision.bytes[0] ^= 1;
}

// 중첩 배치: Outer 안 Leaf 배치 override payload의 고른 id가 Outer id에서 파생한 새 id다(Leaf 본문
// 문구는 Outer 몫이 아니다 — Leaf 본문 id만 고르면 아무것도 주지 않는다).
TEST(PrefabAsset_ReissueChosenNestedOverrideTextIds) {
    SaveScene save("prefab-text-reissue-nested");
    REQUIRE(save.ready);
    World& world = *save.side.world;
    REQUIRE(save.NewPrefab(ReissueLeafId, ReissueLeafPath));
    const ObjectHandle body = save.Spawn<DuplicateTextActor>();
    REQUIRE(!body.IsNull());
    REQUIRE(world.With<DuplicateTextActor>(body, [&](DuplicateTextActor& actor) noexcept {
        actor.title = ReissueText(ReissueTitleId, "Title");
        return true;
    }));
    const Guid node = EntityOf(world, body);
    const ObjectHandle roots[] = {body};
    REQUIRE(save.Save(save.Input({}, roots), ReissueLeafId));
    REQUIRE(world.DestroyActor(body));
    REQUIRE(world.Settle());

    auto placed = save.Place(ReissueNestedSlot, ReissueLeafId, At(0.0, 0.0, 0.0));
    REQUIRE(placed);
    auto leaf = FindPrefabNode(*save.side.prefabs, placed.Value(), node);
    REQUIRE(leaf);
    REQUIRE(world.With<DuplicateTextActor>(leaf.Value(), [&](DuplicateTextActor& actor) noexcept {
        actor.title = ReissueText(ReissueOverrideId, "Nested");
        return true;
    }));
    const PrefabInstanceId ids[] = {placed.Value()};
    REQUIRE(save.Save(save.Input(ids), OuterId));
    REQUIRE(OneLevelDestroyInstance(save, placed.Value()));
    const PrefabAsset* outer = save.Asset(OuterId);
    REQUIRE(outer != nullptr && outer->nested.Size() == 1);
    REQUIRE(ReissueOverrideTextId(outer->nested[0].overrides) == ReissueOverrideId);
    const ContentHash revision = outer->contentRevision;
    PackageBulkSource* store = ReissueStore(save, OuterId);
    REQUIRE(store != nullptr);

    const Guid chosen[] = {ReissueOverrideId};
    ReissueCapture capture(save.scene.env.allocator, *store);
    REQUIRE(ReissueIn(save, OuterId, Span<const Guid>(chosen), capture));
    CHECK(capture.bulkCalls == 0);
    REQUIRE(capture.fields.Get() != nullptr);

    ObjectRegistry& registry = save.scene.set->Registry();
    const ObjectAccessContext access = save.scene.set->Access();
    const ObjectHandle representative = ReissueRepresentative(save, OuterId);
    REQUIRE(capture.fields->Write(registry, access, representative));
    const PrefabAsset* written = save.Asset(OuterId);
    REQUIRE(written->nested.Size() == 1);
    CHECK(ReissueOverrideTextId(written->nested[0].overrides) ==
          DeriveDuplicatedTextId(FixedId(OuterId), ReissueOverrideId));
    auto recount = ComputePrefabContentRevision(save.scene.env.names, Span<const uint8>(),
                                                Span<const PrefabNodeInfo>(),
                                                MakePrefabCompositionView(*written));
    REQUIRE(recount);
    CHECK(written->contentRevision == recount.Value());
    CHECK(!(written->contentRevision == revision));
    capture.fields->Restore(registry, access, representative);
    CHECK(save.Asset(OuterId)->contentRevision == revision);
    CHECK(ReissueOverrideTextId(save.Asset(OuterId)->nested[0].overrides) == ReissueOverrideId);

    // Leaf 본문 문구 id는 Outer에 없다.
    const Guid leafOnly[] = {ReissueTitleId};
    ReissueCapture none(save.scene.env.allocator, *store);
    REQUIRE(ReissueIn(save, OuterId, Span<const Guid>(leafOnly), none));
    CHECK(none.bulkCalls == 0);
    CHECK(none.fields.Get() == nullptr);
}

// 본문과 중첩 구성이 함께인 prefab: 본문 Actor와 중첩 배치 override payload가 나눠 쓰는 같은 옛
// id는 둘 다 같은 새 id다. 준 contentRevision은 새 본문과 새 구성으로 센 값이다.
TEST(PrefabAsset_ReissueChosenBodyAndNestedTextIds) {
    SaveScene save("prefab-text-reissue-shared");
    REQUIRE(save.ready);
    World& world = *save.side.world;
    REQUIRE(save.NewPrefab(ReissueLeafId, ReissueLeafPath));
    const ObjectHandle leafBody = save.Spawn<DuplicateTextActor>();
    REQUIRE(!leafBody.IsNull());
    const Guid node = EntityOf(world, leafBody);
    const ObjectHandle leafRoots[] = {leafBody};
    REQUIRE(save.Save(save.Input({}, leafRoots), ReissueLeafId));
    REQUIRE(world.DestroyActor(leafBody));
    REQUIRE(world.Settle());

    auto placed = save.Place(ReissueSharedSlot, ReissueLeafId, At(0.0, 0.0, 0.0));
    REQUIRE(placed);
    auto leaf = FindPrefabNode(*save.side.prefabs, placed.Value(), node);
    REQUIRE(leaf);
    REQUIRE(world.With<DuplicateTextActor>(leaf.Value(), [&](DuplicateTextActor& actor) noexcept {
        actor.title = ReissueText(ReissueOverrideId, "Shared");
        return true;
    }));
    const ObjectHandle body = save.Spawn<DuplicateTextActor>();
    REQUIRE(!body.IsNull());
    REQUIRE(world.With<DuplicateTextActor>(body, [&](DuplicateTextActor& actor) noexcept {
        actor.title = ReissueText(ReissueOverrideId, "Shared");
        return true;
    }));
    const PrefabInstanceId ids[] = {placed.Value()};
    const ObjectHandle roots[] = {body};
    REQUIRE(save.Save(save.Input(ids, roots), OuterId));
    REQUIRE(OneLevelDestroyInstance(save, placed.Value()));
    REQUIRE(world.DestroyActor(body));
    REQUIRE(world.Settle());
    const PrefabAsset* outer = save.Asset(OuterId);
    REQUIRE(outer != nullptr && outer->nested.Size() == 1 && !outer->body.IsEmpty());
    REQUIRE(ReissueOverrideTextId(outer->nested[0].overrides) == ReissueOverrideId);
    const ContentHash revision = outer->contentRevision;
    PackageBulkSource* store = ReissueStore(save, OuterId);
    REQUIRE(store != nullptr);

    const Guid chosen[] = {ReissueOverrideId};
    ReissueCapture capture(save.scene.env.allocator, *store);
    REQUIRE(ReissueIn(save, OuterId, Span<const Guid>(chosen), capture));
    REQUIRE(capture.bulkCalls == 1);
    REQUIRE(capture.fields.Get() != nullptr);

    const TextId fresh = DeriveDuplicatedTextId(FixedId(OuterId), ReissueOverrideId);
    ReissueBodyTexts decoded(save.scene.env.allocator);
    REQUIRE(DecodeReissueBody(save, *outer, capture.bytes.View(), decoded));
    REQUIRE(decoded.titles.Size() == 1);
    CHECK(decoded.titles[0] == fresh);

    ObjectRegistry& registry = save.scene.set->Registry();
    const ObjectAccessContext access = save.scene.set->Access();
    const ObjectHandle representative = ReissueRepresentative(save, OuterId);
    REQUIRE(capture.fields->Write(registry, access, representative));
    const PrefabAsset* written = save.Asset(OuterId);
    REQUIRE(written->nested.Size() == 1);
    CHECK(ReissueOverrideTextId(written->nested[0].overrides) == fresh);
    auto recount =
        ComputePrefabContentRevision(save.scene.env.names, capture.bytes.View(),
                                     written->nodeInfo.View(), MakePrefabCompositionView(*written));
    REQUIRE(recount);
    CHECK(written->contentRevision == recount.Value());
    CHECK(!(written->contentRevision == revision));
    capture.fields->Restore(registry, access, representative);
    CHECK(save.Asset(OuterId)->contentRevision == revision);
}

// 집합 연산(Localization 7.3절 e2b1c): 닫힌 prefab 패키지를 EditorPackageSet::ReissueTextIds로
// 고쳐 쓰면 hook이 바꾼 본문 bulk와 칸 값이 writer를 지나 파일에 남는다(다시 열면 본문 title이 새
// id이고 contentRevision이 새 본문의 해시 — 다시 고칠 수 있다). 같은 id를 다시 고르면 NotFound다.
TEST(PrefabAsset_ReissueTextIdsThroughPackageSet) {
    SaveScene save("prefab-text-reissue-set");
    REQUIRE(save.ready);
    World& world = *save.side.world;
    const ObjectHandle body = save.Spawn<DuplicateTextActor>();
    REQUIRE(!body.IsNull());
    REQUIRE(world.With<DuplicateTextActor>(body, [&](DuplicateTextActor& actor) noexcept {
        actor.title = ReissueText(ReissueTitleId, "Title");
        return actor.lines.TryPushBack(ReissueText(ReissueLineId, "Line")).IsOk();
    }));
    const ObjectHandle roots[] = {body};
    REQUIRE(save.Save(save.Input({}, roots)));
    REQUIRE(world.DestroyActor(body));
    REQUIRE(world.Settle());
    const ContentHash revision = save.Asset(OuterId)->contentRevision;
    REQUIRE(save.scene.set->Close(FixedId(OuterId)));

    const Guid chosen[] = {ReissueTitleId};
    AssetDiagnostic failure;
    REQUIRE(save.scene.set->ReissueTextIds(FixedId(OuterId), Span<const Guid>(chosen),
                                           save.scene.lock, nullptr, &failure));
    CHECK(save.scene.set->Find(FixedId(OuterId)) == nullptr);

    const PrefabAsset* asset = save.Asset(OuterId);
    REQUIRE(asset != nullptr);
    PackageBulkSource* store = ReissueStore(save, OuterId);
    REQUIRE(store != nullptr);
    auto bytes = store->ReadBulk(asset->body);
    REQUIRE(bytes);
    ReissueBodyTexts decoded(save.scene.env.allocator);
    REQUIRE(DecodeReissueBody(save, *asset, bytes.Value(), decoded));
    REQUIRE(decoded.titles.Size() == 1);
    CHECK(decoded.titles[0] == DeriveDuplicatedTextId(FixedId(OuterId), ReissueTitleId));
    CHECK(ReissueContains(Span<const Guid>(decoded.lines.View()), ReissueLineId));
    CHECK(asset->contentRevision ==
          ComputePrefabContentRevision(bytes.Value(), asset->nodeInfo.View()));
    CHECK(!(asset->contentRevision == revision));

    REQUIRE(save.scene.set->Close(FixedId(OuterId)));
    constexpr StringView OuterFile = "Prefabs/Outer.rasset";
    Array<uint8> written(save.scene.env.allocator);
    REQUIRE(written.TryAppend(save.scene.project.files.Bytes(OuterFile)));
    REQUIRE(!written.IsEmpty());
    AssetDiagnostic missing;
    auto again = save.scene.set->ReissueTextIds(FixedId(OuterId), Span<const Guid>(chosen),
                                                save.scene.lock, nullptr, &missing);
    REQUIRE(!again);
    CHECK(again.Error() == ErrorCode::NotFound);
    CHECK(save.scene.set->Find(FixedId(OuterId)) == nullptr);
    const Span<const uint8> after = save.scene.project.files.Bytes(OuterFile);
    CHECK(after.Size() == written.Size() &&
          platform::MemoryEquals(after.Data(), written.Data(), after.Size()));
}

} // namespace rocks::prefab_placement_test::text_reissue_file
