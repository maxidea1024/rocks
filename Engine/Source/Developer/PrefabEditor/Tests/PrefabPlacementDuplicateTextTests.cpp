#include "PrefabLayeredTestScene.h"

#include <AssetRuntime/DuplicatedTextId.h>
#include <ContentHashing/DeriveGuid.h>
#include <Localization/Text.h>
#include <Object/ConstructionContext.h>
#include <Platform/Fatal.h>
#include <Prefab/PrefabOverride.h>
#include <WorldTestFixtures/DuplicateTextFixture.generated.h>

// 레벨 복제의 프리팹 배치 override payload 에셋 문구 재발급 시험이다(Docs/Design/LevelPackage/
// 04-CookDuplicateReferences.ko.md 4.2절 LZ5c2a2 — 배치 hook이 EntityRemapAssets::textCopy로
// RewritePrefabOverrideTextIds를 부른다): 원형 DuplicateTextActor의 title을 배치에서 바꿔 저장한
// 레벨을 복제하면 사본 배치의 펼친 Actor title이 DeriveDuplicatedTextId(사본 id, 옛 id)이고 원본
// 배치는 옛 id 그대로다. 제자리 재발급(Docs/Design/Localization 7.3절 "LZ5c3e2b1 구현 규칙")은 레벨
// hook이 배치 payload와 본문의 고른 id를 같은 새 id로 바꾼다.

namespace rocks::prefab_placement_duplicate_text_tests_file {

using namespace prefab_placement_test;
using world_fixture::DuplicateTextActor;

namespace {

constexpr uint64 TextLevelCopyId = 5723;
constexpr const char* TextLevelCopyPath = "/Game/Maps/PlacedTextCopy";
constexpr TextId PlacedTextId{0x7e5a, 1};
constexpr uint64 PlacedTextRevision = 2;
// 배치·열기 World의 salt다.
constexpr uint64 PlaceSalt = 31;
constexpr uint64 ReopenSalt = 32;
constexpr uint64 ReissueSalt = 33;
// 제자리 재발급 시험의 고르지 않은 id와 본문에 없는 id다.
constexpr TextId PlacedLineTextId{0x7e5a, 2};
constexpr TextId AbsentTextId{0x7e5a, 9};

// actor title의 Localized id다(Localized가 아니면 빈 Guid).
TextId TitleIdOf(World& world, ObjectHandle actor) noexcept {
    auto id = world.With<DuplicateTextActor>(actor, [](DuplicateTextActor& value) noexcept {
        TextPersistentView view;
        return value.title.TryGetPersistentForm(view) && view.form == TextPersistentForm::Localized
                   ? view.id
                   : TextId{};
    });
    return id ? id.Value() : TextId{};
}

Text PlacedText(TextId id, StringView source) noexcept {
    auto made = Text::Localized(id, PlacedTextRevision, source);
    if (!made) {
        platform::Fatal("placement text test text creation failed");
    }

    return Move(made.Value());
}

// 재발급 hook 결과를 담는 sink다(ReplaceBulk byte만 받는다).
class CaptureReissue final : public AssetDuplicateSink {
public:
    CaptureReissue(Allocator& allocator, PackageBulkSource& source) noexcept
        : source_(source), bytes(allocator) {
    }

    Result<Span<const uint8>> ReadBulk(const BulkDataRef& ref) noexcept override {
        return source_.ReadBulk(ref);
    }

    Result<void> ReplaceBulk(const BulkDataRef&, Array<uint8>&& raw) noexcept override {
        bytes = Move(raw);
        return Result<void>::Success();
    }

    Result<void> ReplaceFields(UniquePtr<AssetDuplicateFields>&&) noexcept override {
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    Result<void> Warn(AssetDiagnosticCode, uint64) noexcept override {
        return Result<void>::Success();
    }

private:
    PackageBulkSource& source_;

public:
    Array<uint8> bytes;
};

// 해석한 레벨 본문의 배치·Actor 문구 id다.
struct DecodedPlacementTexts {
    explicit DecodedPlacementTexts(Allocator& allocator) noexcept
        : overrideTexts(allocator), bodyTitles(allocator) {
    }

    Array<Guid> overrideTexts;
    Array<Guid> bodyTitles;
    Guid instance{};
    usize placements = 0;
};

Result<void> CollectOverrideTextId(void* user, const PrefabOverrideTextSite&,
                                   const TextWireValue& value) noexcept {
    if (value.form != TextWireForm::Localized) {
        return Result<void>::Success();
    }

    return static_cast<Array<Guid>*>(user)->TryPushBack(value.textId);
}

// level의 배치 override 문구 id와 DuplicateTextActor title id를 모은다.
bool CollectPlacementTexts(Allocator& allocator, ObjectRegistry& registry, ObjectHandle level,
                           DecodedPlacementTexts& out) noexcept {
    const ObjectAccessContext access = registry.OwnerAccess();
    auto resolved = registry.Resolve<Level>(access, level);
    if (!resolved) {
        return false;
    }

    auto pointer = resolved.Value().Get();
    if (!pointer) {
        return false;
    }

    for (const InstancedStruct<>& element : pointer.Value()->Placements()) {
        const PrefabPlacement* placement = element.Get<PrefabPlacement>();
        if (placement == nullptr) {
            return false;
        }

        ++out.placements;
        out.instance = placement->instanceGuid;
        auto scan = ScanPrefabOverrideTexts(allocator, placement->overrides, &CollectOverrideTextId,
                                            &out.overrideTexts);
        if (!scan) {
            return false;
        }
    }

    for (const ObjectHandle handle : pointer.Value()->Actors()) {
        auto actor = registry.Resolve<DuplicateTextActor>(access, handle);
        if (!actor) {
            if (actor.Error() == ErrorCode::TypeMismatch) {
                continue;
            }

            return false;
        }

        auto value = actor.Value().Get();
        TextPersistentView view;
        if (!value || !value.Value()->title.TryGetPersistentForm(view) ||
            !out.bodyTitles.TryPushBack(view.id)) {
            return false;
        }
    }

    return true;
}

// 레벨 본문 bytes를 새 Registry로 해석해 배치·Actor 문구 id를 모은다(재발급 결과 확인).
bool DecodePlacementTexts(PlacementScene& scene, const LevelAsset& asset, Span<const uint8> bytes,
                          DecodedPlacementTexts& out) noexcept {
    ObjectRegistry target(scene.env.allocator, scene.env.types, {0x5052544cull, 3});
    bool decoded = false;
    {
        WorldBodyLoadOptions options;
        options.configuration = ClassDefaultsConfiguration::Editor;
        auto stage = BeginLevelBody(
            scene.env.allocator, target, scene.env.types, target.OwnerAccess(), bytes,
            WorldBodyTables{asset.bodyTypes.View(), asset.bodySubobjects.View()}, options);
        if (stage && ValidateWorldBody(*stage.Value())) {
            ConstructionContext transaction(target, target.OwnerAccess());
            auto level = CommitLevelBody(*stage.Value(), transaction, {});
            decoded = level && CollectPlacementTexts(scene.env.allocator, target,
                                                     level.Value().Handle(), out);
        }
    }

    const bool closed = target.Shutdown(target.OwnerAccess()).IsOk();
    return decoded && closed;
}

bool Contains(Span<const Guid> values, Guid value) noexcept {
    for (const Guid& each : values) {
        if (each == value) {
            return true;
        }
    }

    return false;
}

} // namespace

TEST(PrefabPlacement_DuplicateReissuesOverrideTextIds) {
    PlacementScene scene("prefab-placement-duplicate-text");
    REQUIRE(scene.ready);
    // 원형을 SubobjectActor·DuplicateTextActor 두 root로 다시 저장한다.
    Guid node;
    {
        auto level = scene.author->GetActorLevel(scene.authored);
        REQUIRE(level);
        SpawnParams params;
        params.level = level.Value();
        auto actor = scene.author->SpawnActor<DuplicateTextActor>(params);
        REQUIRE(actor);
        node = scene.author->GetEntityId(actor.Value());
        const ObjectHandle roots[] = {scene.authored, actor.Value()};
        REQUIRE(SavePrefab(scene.env.allocator, *scene.set, scene.lock, *scene.author,
                           MakePrefabBodySaveInput(roots), FixedId(PrefabId)));
    }

    {
        EditorSide side(scene);
        REQUIRE(side.Start(PlaceSalt));
        REQUIRE(side.Open());
        auto placed = side.Place(FirstInstance, At(FirstX, 0.0, 0.0));
        REQUIRE(placed);
        auto actor = FindPrefabNode(*side.prefabs, placed.Value(), node);
        REQUIRE(actor);
        REQUIRE(side.world->With<DuplicateTextActor>(
            actor.Value(), [&](DuplicateTextActor& value) noexcept {
                auto made = Text::Localized(PlacedTextId, PlacedTextRevision, "Placed");
                if (!made) {
                    return false;
                }

                value.title = Move(made.Value());
                return true;
            }));
        REQUIRE(side.Save());
    }

    auto copyPath = ParseLogicalPath(scene.env.allocator, TextLevelCopyPath);
    REQUIRE(copyPath);
    REQUIRE(scene.set->Duplicate(FixedId(LevelId), copyPath.Value(), FixedId(TextLevelCopyId),
                                 scene.lock));

    EditorSide side(scene);
    REQUIRE(side.Start(ReopenSalt));
    auto original = side.Open();
    auto copy = OpenLevel(scene.env.allocator, *scene.set, *side.world, FixedId(TextLevelCopyId),
                          nullptr, false);
    REQUIRE(original && copy);
    CHECK(copy.Value().failedPlacements == 0);
    const Guid copyInstance =
        DeriveGuid(World::DuplicatedPlacementDomain, FixedId(TextLevelCopyId).value, FirstInstance);
    auto copied =
        FindPrefabNode(*side.prefabs, side.prefabs->FindInstanceByGuid(copyInstance), node);
    auto kept =
        FindPrefabNode(*side.prefabs, side.prefabs->FindInstanceByGuid(FirstInstance), node);
    REQUIRE(copied && kept);
    CHECK(TitleIdOf(*side.world, copied.Value()) ==
          DeriveDuplicatedTextId(FixedId(TextLevelCopyId), PlacedTextId));
    CHECK(TitleIdOf(*side.world, kept.Value()) == PlacedTextId);
}

// 제자리 문구 재발급(Docs/Design/Localization 7.3절 "LZ5c3e2b1 구현 규칙"): 배치 override의
// title과 레벨 본문 Actor title이 같은 옛 id면 레벨 hook이 둘 다 DeriveDuplicatedTextId(레벨 id, 옛
// id)로 바꾼다(본문 인코딩과 배치 payload 두 길이 같은 값). 고르지 않은 lines id와 배치
// instanceGuid는 그대로다. 본문에 없는 id만 고르면 byte를 주지 않는다(배치가 있는 본문도 해석·
// 인코딩을 거친 byte가 원본과 같다).
TEST(PrefabPlacement_ReissueChosenOverrideTextIds) {
    PlacementScene scene("prefab-placement-reissue-text");
    REQUIRE(scene.ready);
    Guid node;
    {
        auto level = scene.author->GetActorLevel(scene.authored);
        REQUIRE(level);
        SpawnParams params;
        params.level = level.Value();
        auto actor = scene.author->SpawnActor<DuplicateTextActor>(params);
        REQUIRE(actor);
        node = scene.author->GetEntityId(actor.Value());
        const ObjectHandle roots[] = {scene.authored, actor.Value()};
        REQUIRE(SavePrefab(scene.env.allocator, *scene.set, scene.lock, *scene.author,
                           MakePrefabBodySaveInput(roots), FixedId(PrefabId)));
    }

    {
        EditorSide side(scene);
        REQUIRE(side.Start(ReissueSalt));
        REQUIRE(side.Open());
        auto placed = side.Place(FirstInstance, At(FirstX, 0.0, 0.0));
        REQUIRE(placed);
        auto expanded = FindPrefabNode(*side.prefabs, placed.Value(), node);
        REQUIRE(expanded);
        REQUIRE(side.world->With<DuplicateTextActor>(
            expanded.Value(), [&](DuplicateTextActor& value) noexcept {
                value.title = PlacedText(PlacedTextId, "Placed");
                return value.lines.TryPushBack(PlacedText(PlacedLineTextId, "Line")).IsOk();
            }));
        SpawnParams params;
        params.level = side.level;
        auto own = side.world->SpawnActor<DuplicateTextActor>(params);
        REQUIRE(own);
        REQUIRE(side.world->With<DuplicateTextActor>(
            own.Value(), [&](DuplicateTextActor& value) noexcept {
                value.title = PlacedText(PlacedTextId, "Placed");
                return true;
            }));
        REQUIRE(side.Save());
    }

    ObjectRegistry& registry = scene.set->Registry();
    const ObjectAccessContext access = scene.set->Access();
    auto package = scene.set->Open(FixedId(LevelId));
    REQUIRE(package);
    auto representative = registry.FindChild(access, package.Value(), StringView());
    REQUIRE(representative);
    const LevelAsset* asset = Pointer<LevelAsset>(registry, representative.Value());
    REQUIRE(asset != nullptr);
    const EditorPackageInfo* info = scene.set->Find(FixedId(LevelId));
    REQUIRE(info != nullptr && info->store != nullptr);
    auto type = registry.AcquireType(access, representative.Value());
    REQUIRE(type);

    const Guid chosen[] = {PlacedTextId};
    CaptureReissue capture(scene.env.allocator, *info->store);
    REQUIRE(scene.hooks.PrepareTextReissue(registry, access, representative.Value(),
                                           type.Value().Id(), FixedId(LevelId),
                                           Span<const Guid>(chosen), capture));
    REQUIRE(!capture.bytes.IsEmpty());
    DecodedPlacementTexts decoded(scene.env.allocator);
    REQUIRE(DecodePlacementTexts(scene, *asset, capture.bytes.View(), decoded));
    const TextId fresh = DeriveDuplicatedTextId(FixedId(LevelId), PlacedTextId);
    CHECK(decoded.placements == 1);
    CHECK(decoded.instance == FirstInstance);
    CHECK(Contains(decoded.overrideTexts.View(), fresh));
    CHECK(Contains(decoded.overrideTexts.View(), PlacedLineTextId));
    CHECK(!Contains(decoded.overrideTexts.View(), PlacedTextId));
    // 본문 Actor title(레벨 자기 Actor)도 같은 새 id다.
    REQUIRE(!decoded.bodyTitles.IsEmpty());
    for (const Guid& title : decoded.bodyTitles) {
        CHECK(title == fresh);
    }

    // 본문에 없는 id만 고르면 바꾸지 않는다.
    const Guid absent[] = {AbsentTextId};
    CaptureReissue none(scene.env.allocator, *info->store);
    REQUIRE(scene.hooks.PrepareTextReissue(registry, access, representative.Value(),
                                           type.Value().Id(), FixedId(LevelId),
                                           Span<const Guid>(absent), none));
    CHECK(none.bytes.IsEmpty());
}

} // namespace rocks::prefab_placement_duplicate_text_tests_file
