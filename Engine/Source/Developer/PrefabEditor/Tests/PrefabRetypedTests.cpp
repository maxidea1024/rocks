#include <AssetRuntime/AssetDiagnosticCode.h>
#include <Prefab/PrefabArchetypeCache.h>
#include <PrefabEditor/PrefabMakeVariant.h>
#include <Serialization/Archive.h>
#include <Serialization/Record.h>
#include <TestSupport/Test.h>
#include <string.h>
#include "PrefabAppliedTestScene.h"

// 형이 바뀐 저장 필드의 prefab 처리 시험이다(Docs/Design/Prefab/33-Pf7hRetypedFields.ko.md 16.41절
// PF7h). 형 바꿈은 패키지 본문 bulk의 SaveActor::score 저장 wire tag를 같은 폭의 F64로 바꿔 다시
// staging해 만든다(스키마는 그대로 int — WorldBodyRetypedTests와 같은 방법). 바꾼 본문은 메모리에만
// 있다 — 패키지를 닫았다 다시 열면 디스크의 옛 본문이다.
namespace rocks::prefab_placement_test::prefab_retyped_file {

using namespace applied_test;

namespace {

// 형을 바꿀 SaveActor 하나인 prefab과 그 저장 값이다(score는 기본값 0과 달라 본문에 남는다).
constexpr uint64 RetypedId = 5791;
constexpr const char* RetypedPath = "/Game/Prefabs/Retyped";
// 세션 저장을 다른 asset에 시도할 빈 prefab이다.
constexpr uint64 ElsewhereId = 5792;
constexpr const char* ElsewherePath = "/Game/Prefabs/Elsewhere";
// 원 World 거부 시험(16.41.5절)의 새 variant V로 쓰는 빈 prefab이다.
constexpr uint64 RetypedMadeId = 5793;
constexpr const char* RetypedMadePath = "/Game/Prefabs/RetypedMade";
constexpr int32 StoredScore = 7;
constexpr const char* StoredCaption = "Kept";
// 저장 Record 필드 머리(FieldId 16 byte 뒤 u32 wire tag)에서 wire tag가 있는 위치다.
constexpr usize RetypedFieldIdBytes = 16;
// 중첩 배치의 instanceGuid다.
constexpr Guid NestedRetyped{0x52455459ull, 1};
// spawn 거부 시험의 비추적·추적 instanceGuid다.
constexpr Guid UntrackedSpawn{0x53504157ull, 1};
constexpr Guid TrackedSpawn{0x53504157ull, 2};
// 16.41절 문구 조각이다.
constexpr const char* ReadOnlyWarning = "stored field values changed type";
constexpr const char* CauseError = "changed type (stored wire";
constexpr const char* NestedError = "could not be opened: its nested prefab";
constexpr const char* BaseError = "could not be opened: its variant base";
constexpr const char* SessionError = "cannot be saved from a session that opened";
constexpr const char* SourceError =
    "stored field values with a changed type; restore the old field types before";

// 16.41절 로그 문구마다 수를 센다(LogSystem 하나 — 설치는 전역이라 하나만 둔다. World보다 먼저
// 만든다).
struct RetypedLogs {
    RetypedLogs() noexcept
        : warnings(ReadOnlyWarning), causes(CauseError), nested(NestedError), base(BaseError),
          refusals(SessionError), sources(SourceError), logs(logAllocator, LogCount::Config()),
          installed(logs) {
        started = logs.Start().IsOk() && logs.AddSink(warnings).IsOk() &&
                  logs.AddSink(causes).IsOk() && logs.AddSink(nested).IsOk() &&
                  logs.AddSink(base).IsOk() && logs.AddSink(refusals).IsOk() &&
                  logs.AddSink(sources).IsOk();
    }

    uint32 Count(NeedleCounter& counter) noexcept {
        (void)logs.Pump();
        return counter.count;
    }

    NeedleCounter warnings;
    NeedleCounter causes;
    NeedleCounter nested;
    NeedleCounter base;
    NeedleCounter refusals;
    NeedleCounter sources;
    SystemAllocator logAllocator;
    LogSystem logs;
    LogInstallScope installed;
    bool started = false;
};

// bytes에서 pattern이 놓인 유일한 위치다(없거나 여럿이면 bytes.Size()).
usize FindOnce(Span<const uint8> bytes, Span<const uint8> pattern) noexcept {
    usize found = bytes.Size();
    for (usize start = 0; start + pattern.Size() <= bytes.Size(); ++start) {
        if (memcmp(bytes.Data() + start, pattern.Data(), pattern.Size()) == 0) {
            if (found != bytes.Size()) {
                return bytes.Size();
            }

            found = start;
        }
    }

    return found;
}

// id 패키지 본문에서 SaveActor::score 저장 wire를 I64 → F64로 바꿔 다시 staging한다.
bool RetypeScore(SaveScene& save, uint64 id) noexcept {
    Allocator& allocator = save.scene.env.allocator;
    PrefabAsset* asset = save.Asset(id);
    const EditorPackageInfo* info = save.scene.set->Find(FixedId(id));
    if (asset == nullptr || info == nullptr || info->store == nullptr) {
        return false;
    }

    auto bytes = info->store->ReadBulk(asset->body);
    Array<uint8> patched(allocator);
    if (!bytes || !patched.TryAppend(bytes.Value())) {
        return false;
    }

    ArchiveWriter field(allocator);
    if (!field.WriteGuid(open_test::FieldOf<SaveActor>("score"))) {
        return false;
    }

    const usize at = FindOnce(patched.View(), field.View());
    if (at + RetypedFieldIdBytes + sizeof(uint32) > patched.Size()) {
        return false;
    }

    uint8* const wire = patched.Data() + at + RetypedFieldIdBytes;
    if (wire[0] != static_cast<uint8>(WireType::I64) || wire[1] != 0 || wire[2] != 0 ||
        wire[3] != 0) {
        return false;
    }

    wire[0] = static_cast<uint8>(WireType::F64);
    auto staged = save.scene.set->StageBulk(FixedId(id), Move(patched));
    if (!staged) {
        return false;
    }

    asset->body = staged.Value();
    return true;
}

// 저장 값(score·caption)을 가진 SaveActor를 놓는다(실패하면 null).
ObjectHandle SpawnStored(SaveScene& save) noexcept {
    const ObjectHandle actor = save.Spawn<SaveActor>();
    auto set = save.side.world->With<SaveActor>(actor, [](SaveActor& value) noexcept {
        value.score = StoredScore;
        return value.caption.TryAssign(StringView(StoredCaption)).IsOk();
    });
    return set && set.Value() ? actor : ObjectHandle{};
}

// SaveActor 하나(score·caption)인 Retyped prefab을 저장한다.
bool AuthorRetyped(SaveScene& save) noexcept {
    if (!save.NewPrefab(RetypedId, RetypedPath)) {
        return false;
    }

    const ObjectHandle actor = SpawnStored(save);
    if (actor.IsNull()) {
        return false;
    }

    const ObjectHandle roots[] = {actor};
    return save.Save(save.Input({}, roots), RetypedId).IsOk();
}

// 본문 SaveActor(score·caption)와 P(OuterId) 중첩 HolderNested 하나인 Holder를 저장하고 치운다.
bool AuthorRetypedHolder(SaveScene& save) noexcept {
    if (!save.NewPrefab(HolderId, HolderPath)) {
        return false;
    }

    auto nested = save.Place(HolderNested, OuterId, Transform{});
    const ObjectHandle actor = SpawnStored(save);
    if (!nested || actor.IsNull()) {
        return false;
    }

    const PrefabInstanceId ids[] = {nested.Value()};
    const ObjectHandle roots[] = {actor};
    return save.Save(save.Input(ids, roots), HolderId).IsOk() &&
           AppliedDestroy(*save.side.world, *save.side.prefabs, nested.Value(), roots);
}

bool ScoreIs(World& world, ObjectHandle actor, int32 score) noexcept {
    auto read = world.With<SaveActor>(actor, [&](SaveActor& value) noexcept {
        return value.score == score && value.caption.View() == StringView(StoredCaption);
    });
    return read && read.Value();
}

Result<void> OpenWith(OpenWorld& open, PrefabEditSession& session, uint64 asset,
                      RetypedFieldPolicy policy, AssetDiagnostic* failure) noexcept {
    PrefabEditOpenInput input;
    input.set = open.save.scene.set.Get();
    input.placements = open.side.placements.Get();
    input.asset = FixedId(asset);
    input.level = open.side.level;
    input.retypedField = policy;
    return OpenPrefabAssetForEditing(input, session, failure);
}

bool ReadOnly(SaveScene& save, uint64 id) noexcept {
    const EditorPackageInfo* info = save.scene.set->Find(FixedId(id));
    return info != nullptr && info->readOnly;
}

// 세션 Actor를 파괴하고 Settle한다(같은 World에서 다시 열기 전).
bool CloseSession(OpenWorld& open, const PrefabEditSession& session) noexcept {
    for (const ObjectHandle actor : session.Actors()) {
        if (!open.side.world->DestroyActor(actor)) {
            return false;
        }
    }

    return open.side.world->Settle().IsOk();
}

} // namespace

// 사용자 편집 열기(16.41절 H1·H2·H8·H9): Reject면 TypeMismatch와 원인 Error이고 읽기 전용이 아니다.
// SkipAndReport면 열리고 score는 클래스 기본값, caption은 저장 값이며 패키지는 읽기 전용이고
// Warning이 하나다. 세션 저장은 그 asset에도 다른 asset에도 Unsupported·NewerVersion이고 두 패키지
// 모두 그대로다. 패키지를 닫고 다시 열면(디스크 본문) 읽기 전용이 풀리고 저장 값이다.
TEST(PrefabRetyped_EditOpenReadOnlyAndSaveRefused) {
    RetypedLogs logs;
    REQUIRE(logs.started);
    SaveScene save("prefab-retyped-open");
    REQUIRE(save.ready);
    REQUIRE(AuthorRetyped(save));
    REQUIRE(save.NewPrefab(ElsewhereId, ElsewherePath));
    REQUIRE(RetypeScore(save, RetypedId));
    const Snapshot retypedBefore = save.Take(RetypedId);
    const Snapshot elsewhereBefore = save.Take(ElsewhereId);

    OpenWorld open(save);
    REQUIRE(open.ready);
    PrefabEditSession rejected(save.scene.env.allocator);
    AssetDiagnostic failure;
    CHECK(save_test::SaveErrorOf(OpenWith(open, rejected, RetypedId, RetypedFieldPolicy::Reject,
                                          &failure)) == ErrorCode::TypeMismatch);
    CHECK(failure.asset == FixedId(RetypedId));
    CHECK(rejected.Actors().IsEmpty() && rejected.RetypedFields() == 0);
    CHECK(!ReadOnly(save, RetypedId));
    CHECK(logs.Count(logs.causes) == 1);
    CHECK(logs.Count(logs.warnings) == 0);

    PrefabEditSession session(save.scene.env.allocator);
    REQUIRE(OpenWith(open, session, RetypedId, RetypedFieldPolicy::SkipAndReport, &failure));
    CHECK(session.RetypedFields() == 1);
    CHECK(ReadOnly(save, RetypedId));
    REQUIRE(session.Actors().Size() == 1);
    CHECK(ScoreIs(*open.side.world, session.Actors()[0], 0));
    CHECK(logs.Count(logs.warnings) == 1);
    CHECK(logs.Count(logs.causes) == 1);

    // 세션 저장 거부(H8): 같은 asset·다른 asset 모두 패키지를 열기 전에 거부한다.
    REQUIRE(open.side.world->Settle());
    const PrefabSaveInput input = session.SaveInput(*open.side.prefabs);
    CHECK(input.retypedFields == 1);
    const uint64 targets[] = {RetypedId, ElsewhereId};
    for (const uint64 target : targets) {
        AssetDiagnostic refused;
        CHECK(save_test::SaveErrorOf(SavePrefab(
                  save.scene.env.allocator, *save.scene.set, save.scene.lock, *open.side.world,
                  input, FixedId(target), &refused)) == ErrorCode::Unsupported);
        CHECK(refused.code == AssetDiagnosticCode::NewerVersion);
        CHECK(refused.asset == FixedId(target));
    }

    CHECK(logs.Count(logs.refusals) == 2);
    CHECK(save.Take(RetypedId) == retypedBefore);
    CHECK(save.Take(ElsewhereId) == elsewhereBefore);
    CHECK(!ReadOnly(save, ElsewhereId));

    // 풀림(H9): 닫으면 다음 열기는 디스크 본문(옛 wire)이라 읽기 전용이 아니고 저장 값이다.
    // 닫지 않고 다시 열면 같은 메모리 본문이라 읽기 전용이 남는다(H9).
    REQUIRE(CloseSession(open, session));
    PrefabEditSession still(save.scene.env.allocator);
    REQUIRE(OpenWith(open, still, RetypedId, RetypedFieldPolicy::SkipAndReport, &failure));
    CHECK(still.RetypedFields() == 1);
    CHECK(ReadOnly(save, RetypedId));
    CHECK(logs.Count(logs.warnings) == 2);
    REQUIRE(CloseSession(open, still));

    // Apply·Make variant 조합은 SkipAndReport를 받지 않는다(H1 가드).
    PrefabEditSession guarded(save.scene.env.allocator);
    PrefabEditOpenInput variantOpen;
    variantOpen.set = save.scene.set.Get();
    variantOpen.placements = open.side.placements.Get();
    variantOpen.asset = FixedId(ElsewhereId);
    variantOpen.level = open.side.level;
    variantOpen.variantBase = FixedId(RetypedId);
    variantOpen.retypedField = RetypedFieldPolicy::SkipAndReport;
    CHECK(save_test::SaveErrorOf(OpenPrefabAssetForEditing(variantOpen, guarded, &failure)) ==
          ErrorCode::InvalidArgument);
    CHECK(guarded.Asset() == AssetId{});

    REQUIRE(save.scene.set->Close(FixedId(RetypedId)));
    PrefabEditSession again(save.scene.env.allocator);
    REQUIRE(OpenWith(open, again, RetypedId, RetypedFieldPolicy::SkipAndReport, &failure));
    CHECK(again.RetypedFields() == 0);
    CHECK(!ReadOnly(save, RetypedId));
    REQUIRE(again.Actors().Size() == 1);
    CHECK(ScoreIs(*open.side.world, again.Actors()[0], StoredScore));
    CHECK(logs.Count(logs.warnings) == 2);
}

// 집합 없는 열기(H6·H8): OpenPrefabForEditing은 Reject면 TypeMismatch, SkipAndReport면 수가 1이고
// 패키지를 읽기 전용으로 두지 않는다. 그 세션 저장은 SavePrefab이 거부한다.
TEST(PrefabRetyped_OpenForEditingSessionRefusesSave) {
    SaveScene save("prefab-retyped-archetype");
    REQUIRE(save.ready);
    REQUIRE(AuthorRetyped(save));
    REQUIRE(RetypeScore(save, RetypedId));
    const Snapshot before = save.Take(RetypedId);

    OpenWorld open(save);
    REQUIRE(open.ready);
    auto package = save.scene.set->Open(FixedId(RetypedId));
    REQUIRE(package);
    const Package* owner = Pointer<Package>(save.scene.set->Registry(), package.Value());
    const PrefabAsset* asset = save.Asset(RetypedId);
    REQUIRE(owner != nullptr && asset != nullptr);
    PrefabArchetypeCache cache(save.scene.env.allocator);
    auto archetype =
        GetPrefabArchetype(cache, save.scene.env.allocator, save.scene.env.types,
                           ClassDefaultsConfiguration::Editor, *owner, *asset, FixedId(RetypedId));
    REQUIRE(archetype);

    PrefabEditSession rejected(save.scene.env.allocator);
    CHECK(save_test::SaveErrorOf(OpenPrefabForEditing(*open.side.prefabs, archetype.Value(),
                                                      open.side.level, RetypedFieldPolicy::Reject,
                                                      rejected)) == ErrorCode::TypeMismatch);
    CHECK(rejected.Actors().IsEmpty() && rejected.Asset() == AssetId{});

    PrefabEditSession session(save.scene.env.allocator);
    REQUIRE(OpenPrefabForEditing(*open.side.prefabs, archetype.Value(), open.side.level,
                                 RetypedFieldPolicy::SkipAndReport, session));
    CHECK(session.RetypedFields() == 1);
    CHECK(!ReadOnly(save, RetypedId));
    REQUIRE(session.Actors().Size() == 1);
    CHECK(ScoreIs(*open.side.world, session.Actors()[0], 0));
    REQUIRE(open.side.world->Settle());
    AssetDiagnostic refused;
    CHECK(save_test::SaveErrorOf(
              SavePrefab(save.scene.env.allocator, *save.scene.set, save.scene.lock,
                         *open.side.world, session.SaveInput(*open.side.prefabs),
                         FixedId(RetypedId), &refused)) == ErrorCode::Unsupported);
    CHECK(refused.code == AssetDiagnosticCode::NewerVersion);
    CHECK(save.Take(RetypedId) == before);

    // Clear는 수를 0으로 둔다.
    session.Clear();
    CHECK(session.RetypedFields() == 0);
}

// 그 밖의 spawn은 Reject다(H1·H3): 추적·비추적 SpawnPrefabArchetype과 레벨 배치 spawn이 모두
// TypeMismatch이고 남은 Actor가 없다.
TEST(PrefabRetyped_SpawnAndPlacementReject) {
    RetypedLogs logs;
    REQUIRE(logs.started);
    SaveScene save("prefab-retyped-spawn");
    REQUIRE(save.ready);
    REQUIRE(AuthorRetyped(save));
    REQUIRE(RetypeScore(save, RetypedId));

    OpenWorld open(save);
    REQUIRE(open.ready);
    const PrefabPlacementArchetypes archetypes = MakePrefabPlacementArchetypes(open.side.source);
    auto archetype = archetypes.resolve(FixedId(RetypedId), nullptr, archetypes.user);
    REQUIRE(archetype);
    const bool kinds[] = {false, true};
    for (const bool tracked : kinds) {
        SpawnPrefabParams params;
        params.level = open.side.level;
        params.tracked = tracked;
        params.instanceGuid = tracked ? TrackedSpawn : UntrackedSpawn;
        CHECK(save_test::SaveErrorOf(
                  SpawnPrefabArchetype(*open.side.prefabs, archetype.Value().archetype, params)) ==
              ErrorCode::TypeMismatch);
    }

    PrefabPlacement placement(save.scene.env.allocator);
    placement.instanceGuid = NestedRetyped;
    REQUIRE(placement.prefab.TryAssign(FixedId(RetypedId), StringView()));
    CHECK(save_test::SaveErrorOf(SpawnPrefabPlacement(*open.side.placements, open.side.level,
                                                      placement)) == ErrorCode::TypeMismatch);
    REQUIRE(open.side.world->Settle());
    CHECK(open.side.prefabs->LiveActors(FixedId(RetypedId)) == 0);
    // 세 실패 모두 형이 바뀐 필드가 원인이다(spawn 둘 + 배치 하나).
    CHECK(logs.Count(logs.causes) == 3);
    CHECK(logs.Count(logs.warnings) == 0);
}

// 남의 본문은 Reject다(H5): Retyped를 중첩한 Outer와 Retyped를 기준으로 한 variant를
// SkipAndReport로 열어도 실패하고, failure.asset은 Retyped이며 어느 prefab인지 Error가 하나씩이다.
// Settle 뒤 남은 Actor가 없고 Outer·variant는 읽기 전용이 아니다. Retyped 자체는 읽기 전용으로
// 열린다(고칠 대상).
TEST(PrefabRetyped_NestedAndVariantBaseFailOpen) {
    RetypedLogs logs;
    REQUIRE(logs.started);
    SaveScene save("prefab-retyped-nested");
    REQUIRE(save.ready);
    REQUIRE(AuthorRetyped(save));
    auto placed = save.Place(NestedRetyped, RetypedId, Transform{});
    REQUIRE(placed);
    const PrefabInstanceId ids[] = {placed.Value()};
    REQUIRE(save.Save(save.Input(ids), OuterId));
    REQUIRE(save.NewPrefab(open_test::VariantId, open_test::VariantPath));
    auto edit = open_test::PlaceVariantEdit(save, RetypedId, open_test::VariantId);
    REQUIRE(edit);
    REQUIRE(save.Save(open_test::VariantInput(save, edit.Value()), open_test::VariantId));
    {
        // 형을 바꾸기 전 variant 세션은 성공하고 수가 0이다(기준은 Reject, 자기 본문 없음 — H5).
        OpenWorld early(save);
        REQUIRE(early.ready);
        PrefabEditSession session(save.scene.env.allocator);
        REQUIRE(OpenWith(early, session, open_test::VariantId, RetypedFieldPolicy::SkipAndReport,
                         nullptr));
        CHECK(session.Variant().IsValid());
        CHECK(session.RetypedFields() == 0);
        CHECK(!ReadOnly(save, open_test::VariantId));
    }

    REQUIRE(RetypeScore(save, RetypedId));

    OpenWorld open(save);
    REQUIRE(open.ready);
    PrefabEditSession outer(save.scene.env.allocator);
    AssetDiagnostic failure;
    CHECK(save_test::SaveErrorOf(OpenWith(open, outer, OuterId, RetypedFieldPolicy::SkipAndReport,
                                          &failure)) == ErrorCode::TypeMismatch);
    CHECK(failure.asset == FixedId(RetypedId));
    CHECK(outer.Nested().IsEmpty() && outer.RetypedFields() == 0);
    CHECK(logs.Count(logs.nested) == 1);
    CHECK(logs.Count(logs.causes) == 1);

    PrefabEditSession variant(save.scene.env.allocator);
    CHECK(save_test::SaveErrorOf(OpenWith(open, variant, open_test::VariantId,
                                          RetypedFieldPolicy::SkipAndReport, &failure)) ==
          ErrorCode::TypeMismatch);
    CHECK(failure.asset == FixedId(RetypedId));
    CHECK(!variant.Variant().IsValid() && variant.RetypedFields() == 0);
    CHECK(logs.Count(logs.base) == 1);
    CHECK(logs.Count(logs.causes) == 2);
    REQUIRE(open.side.world->Settle());
    CHECK(open.side.prefabs->LiveActors(FixedId(RetypedId)) == 0);
    CHECK(!ReadOnly(save, OuterId));
    CHECK(!ReadOnly(save, open_test::VariantId));

    PrefabEditSession fixing(save.scene.env.allocator);
    REQUIRE(OpenWith(open, fixing, RetypedId, RetypedFieldPolicy::SkipAndReport, &failure));
    CHECK(fixing.RetypedFields() == 1);
    CHECK(ReadOnly(save, RetypedId));
}

// Apply to source는 Reject다(H1·H10 — 리뷰 M1): P 본문의 형이 바뀌면 Apply는 TypeMismatch와 원인
// Error이고, P는 읽기 전용이 아니며 바뀌지 않는다. I는 그대로 살아 있다.
TEST(PrefabRetyped_ApplyRejected) {
    RetypedLogs logs;
    REQUIRE(logs.started);
    AppliedScene scene("prefab-retyped-apply");
    scene.doomedScore = StoredScore;
    REQUIRE(scene.Build());
    World& world = *scene.save.side.world;
    REQUIRE(AppliedSetValue(world, scene.Node(scene.instance, scene.keeper), EditedValue));
    REQUIRE(scene.Plan());
    REQUIRE(RetypeScore(scene.save, OuterId));
    const Snapshot before = scene.save.Take(OuterId);
    PrefabApplyResult result(scene.save.scene.env.allocator);
    CHECK(save_test::SaveErrorOf(scene.Apply(result)) == ErrorCode::TypeMismatch);
    CheckAppliedUnchanged(scene, before, result);
    CHECK(!ReadOnly(scene.save, OuterId));
    CHECK(logs.Count(logs.causes) == 1);
    CHECK(logs.Count(logs.warnings) == 0);
}

// 형이 바뀐 값을 읽은 원 World의 Apply·Make variant 거부(16.41.5절 PF7h2 J1–J3): 레벨 I는
// sourceRetypedFields가 0이 아니면, 세션 중첩 N과 레벨 I는 원 World에 형 바뀐 값을 읽은 Holder
// 세션이 열려 있으면 둘 다 Unsupported·NewerVersion(failure.asset은 Apply면 P, Make variant면
// V)이고 P·V·I·N은 그대로다. 세션도 수도 없으면 I의 Make variant는 성공한다.
TEST(PrefabRetyped_ApplyAndMakeVariantRefuseRetypedSource) {
    RetypedLogs logs;
    REQUIRE(logs.started);
    AppliedScene scene("prefab-retyped-source");
    REQUIRE(scene.Build());
    SaveScene& save = scene.save;
    World& world = *save.side.world;
    Allocator& allocator = save.scene.env.allocator;
    REQUIRE(AuthorRetypedHolder(save));
    REQUIRE(save.NewPrefab(RetypedMadeId, RetypedMadePath));
    REQUIRE(RetypeScore(save, HolderId));
    PrefabEditSession holder(allocator);
    PrefabEditOpenInput opening;
    opening.set = save.scene.set.Get();
    opening.placements = save.side.placements.Get();
    opening.asset = FixedId(HolderId);
    opening.level = save.side.level;
    opening.retypedField = RetypedFieldPolicy::SkipAndReport;
    REQUIRE(OpenPrefabAssetForEditing(opening, holder));
    REQUIRE(holder.RetypedFields() == 1);
    REQUIRE(holder.Nested().Size() == 1);
    const PrefabInstanceId nested = holder.Nested()[0];
    PrefabEditSession* sessions[] = {&holder};

    // 레벨 I(J1): sourceRetypedFields 1이면 Apply·Make variant 모두 거부한다.
    REQUIRE(AppliedSetValue(world, scene.Node(scene.instance, scene.keeper), EditedValue));
    REQUIRE(scene.Plan());
    const Snapshot outerBefore = save.Take(OuterId);
    const Snapshot madeBefore = save.Take(RetypedMadeId);
    PrefabApplyInput apply = scene.Input();
    apply.sourceRetypedFields = 1;
    PrefabApplyResult applied(allocator);
    AssetDiagnostic failure;
    CHECK(save_test::SaveErrorOf(ApplyPrefabInstance(allocator, apply, applied, &failure)) ==
          ErrorCode::Unsupported);
    CHECK(failure.code == AssetDiagnosticCode::NewerVersion);
    CHECK(failure.asset == FixedId(OuterId));
    CheckAppliedUnchanged(scene, outerBefore, applied);
    CHECK(logs.Count(logs.sources) == 1);

    PrefabMakeVariantInput made;
    made.source = save.side.placements.Get();
    made.sync = save.side.sync.Get();
    made.instance = scene.instance;
    made.variant = FixedId(RetypedMadeId);
    made.scratch = scene.scratch.placements.Get();
    made.scratchLevel = scene.scratch.level;
    made.set = save.scene.set.Get();
    made.lock = &save.scene.lock;
    made.explicitOverrides = &scene.marks;
    made.sourceRetypedFields = 1;
    PrefabMakeVariantResult variant(allocator);
    CHECK(save_test::SaveErrorOf(MakePrefabVariant(allocator, made, variant, &failure)) ==
          ErrorCode::Unsupported);
    CHECK(failure.code == AssetDiagnosticCode::NewerVersion);
    CHECK(failure.asset == FixedId(RetypedMadeId));
    CHECK(save.Take(RetypedMadeId) == madeBefore);
    CHECK(!variant.save.written);
    CHECK(variant.current == scene.instance);
    CHECK(logs.Count(logs.sources) == 2);

    // 세션 N(J2): sourceRetypedFields 0이어도 원 World에 열린 Holder의 수로 거부한다.
    REQUIRE(AppliedSetValue(world, scene.Node(nested, scene.keeper), EditedValue));
    PrefabApplyPlanInput nestedPrepare;
    nestedPrepare.capture.guids = holder.Guids();
    PrefabApplyPlan nestedPlan(allocator);
    REQUIRE(PlanPrefabApply(*save.side.prefabs, nested, nestedPrepare, nestedPlan));
    apply = scene.Input();
    apply.instance = nested;
    apply.prepare = &nestedPrepare;
    apply.plan = &nestedPlan;
    apply.sessions = sessions;
    apply.explicitOverrides = nullptr;
    CHECK(save_test::SaveErrorOf(ApplyPrefabInstance(allocator, apply, applied, &failure)) ==
          ErrorCode::Unsupported);
    CHECK(failure.code == AssetDiagnosticCode::NewerVersion);
    CHECK(failure.asset == FixedId(OuterId));
    CHECK(save.Take(OuterId) == outerBefore);
    CHECK(applied.saves.IsEmpty());
    CHECK(logs.Count(logs.sources) == 3);

    made.instance = nested;
    made.sessions = sessions;
    made.explicitOverrides = nullptr;
    made.sourceRetypedFields = 0;
    CHECK(save_test::SaveErrorOf(MakePrefabVariant(allocator, made, variant, &failure)) ==
          ErrorCode::Unsupported);
    CHECK(failure.code == AssetDiagnosticCode::NewerVersion);
    CHECK(save.Take(RetypedMadeId) == madeBefore);
    CHECK(variant.current == nested);
    REQUIRE(holder.Nested().Size() == 1);
    CHECK(holder.Nested()[0] == nested);
    CHECK(logs.Count(logs.sources) == 4);

    // 레벨 I(J2): Holder가 I를 담지 않아도 원 World에 열려 있으면 센다(그 본문 Actor가 I의 추가
    // 노드로 모일 수 있다 — 리뷰 S1).
    made.instance = scene.instance;
    made.explicitOverrides = &scene.marks;
    CHECK(save_test::SaveErrorOf(MakePrefabVariant(allocator, made, variant, &failure)) ==
          ErrorCode::Unsupported);
    CHECK(save.Take(RetypedMadeId) == madeBefore);
    CHECK(variant.current == scene.instance);
    CHECK(logs.Count(logs.sources) == 5);

    // 대조: 세션도 수도 없으면 I의 Make variant는 성공한다(거부 원인은 Holder의 수뿐이다).
    made.sessions = {};
    REQUIRE(MakePrefabVariant(allocator, made, variant));
    CHECK(variant.save.written);
    const PrefabInstanceRecord* record = save.side.prefabs->FindInstance(variant.current);
    REQUIRE(record != nullptr);
    CHECK(record->asset == FixedId(RetypedMadeId));
    CHECK(logs.Count(logs.sources) == 5);
    CHECK(ReadOnly(save, HolderId));
}

} // namespace rocks::prefab_placement_test::prefab_retyped_file
