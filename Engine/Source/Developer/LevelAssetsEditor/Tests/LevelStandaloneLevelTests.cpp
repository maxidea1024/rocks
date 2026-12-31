#include "CookedStreamingLevelTestSupport.h"
#include "LevelCellCookTestSupport.h"
#include "LevelEmbedTestSupport.h"
#include "LevelStreamingTestSupport.h"

#include <AssetRuntime/AssetDiagnosticCode.h>
#include <Core/Math/MathUtility.h>
#include <LevelAssets/LevelAsset.generated.h>
#include <LevelAssets/LevelInstanceActor.generated.h>
#include <LevelAssets/LevelInstanceActor.h>
#include <WorldTestFixtures/SaveFixture.generated.h>
#include <math.h>

// 따로 읽는 레벨 인스턴스의 행·태그와 스트리밍 행 상자 시험이다(Docs/Design/WorldStreaming 3.10절).
// 쿠킹 대상과 키는 LevelEmbeddedLevelTests가 본다. 셀의 내용 상자는 그 셀에 든 행 상자의 합이라,
// 인스턴스가 홀로 든 셀로 인스턴스 행의 상자를 본다.
namespace rocks::level_standalone_level_tests_file {

using namespace cooked_streaming_level_test;
using namespace level_cell_cook_test;
using namespace level_embed_test;
using namespace level_streaming_test;

namespace {

constexpr uint64 OtherId = 5703;
constexpr uint64 MainCopyId = 5704;
constexpr double PlaceTolerance = 1.0e-6;
constexpr Vec3d BoxCenter{100.0, -200.0, 30.0};
constexpr Vec3d BoxExtent{10.0, 20.0, 30.0};
// 위 상자를 TurnedPlace로 옮긴 상자다.
constexpr Vec3d TurnedLow{5180.0, 90.0, 0.0};
constexpr Vec3d TurnedHigh{5220.0, 110.0, 60.0};
// 크기를 세지 않는 인스턴스를 두는 x다.
constexpr double PointPlaces[] = {1100.0, 3100.0, 5100.0};

Transform MoveTo(double x, double y) noexcept {
    Transform at;
    at.translation = Vec3d(x, y, 0.0);
    return at;
}

Transform TurnedPlace() noexcept {
    Transform at = MoveTo(5000.0, 0.0);
    at.rotation = Quatd::FromUnitAxisAngle(Vec3d::Up(), math::HalfPi<double>);
    return at;
}

bool Near(const Vec3d& left, const Vec3d& right) noexcept {
    return fabs(left.x - right.x) <= PlaceTolerance && fabs(left.y - right.y) <= PlaceTolerance &&
           fabs(left.z - right.z) <= PlaceTolerance;
}

// level에 상자가 center ± extent인 Actor를 둔다.
bool BoxIn(DescriptorScene& scene, ObjectHandle level, const Vec3d& center,
           const Vec3d& extent) noexcept {
    const ObjectHandle actor = SpawnIn<Actor>(scene, level);
    return !actor.IsNull() && !scene.AddBox(actor, center, extent, true).IsNull();
}

bool HasTag(DescriptorScene& scene, uint64 id, StringView key, uint64 target) noexcept {
    auto entry = scene.project.index.FindById(FixedId(id));
    auto text = TryFormat(scene.env.allocator, "{}", FixedId(target));
    if (!entry || !text) {
        return false;
    }

    usize count = 0;
    for (const PackageTag& tag : entry.Value()->tags) {
        count += tag.key.View() == key && tag.value.View() == text.Value().View() ? 1 : 0;
    }

    return count == 1;
}

// Main을 쿠킹하고 셀 표를 연 것이다.
struct BoundsCook {
    BoundsCook(DescriptorScene& scene, uint64 serial) noexcept
        : cooked(scene.env.allocator), ok(CookMain(scene, cooked, {}).IsOk()),
          level(scene, cooked, serial) {
    }

    // 내용 상자가 low부터 high까지인 셀이 있는지다.
    bool HasBox(const Vec3d& low, const Vec3d& high) const noexcept {
        if (!ok || level.asset == nullptr) {
            return false;
        }

        for (const StreamingCellRecord& cell : level.asset->streamingCells) {
            if (Near(cell.contentMin, low) && Near(cell.contentMax, high)) {
                return true;
            }
        }

        return false;
    }

    CellCook cooked;
    bool ok = false;
    CookedStreamingLevel level;
};

LevelAsset* EditLevel(DescriptorScene& scene, uint64 id) noexcept {
    auto borrowed = scene.set.Registry().ResolveForWrite<LevelAsset>(
        scene.set.Access(), RepresentativeOf(scene.set, id));
    if (!borrowed) {
        return nullptr;
    }

    auto value = borrowed.Value().Get();
    return value ? value.Value() : nullptr;
}

} // namespace

// 저장: Standalone 인스턴스마다 행 하나이고 레벨마다 태그 하나다. Embedded와 빈 참조는 없다. 사본
// 저장은 열린 패키지의 행을 되돌리고, 복제는 entity를 사본 값으로 바꾼다.
TEST(LevelStandalone_SaveWritesRows) {
    DescriptorScene scene("level-standalone-rows");
    REQUIRE(scene.ready);
    REQUIRE(!NewInner(scene, InnerId, "/Game/Maps/Inner").level.IsNull() &&
            !NewInner(scene, NestedId, "/Game/Maps/Nested").level.IsNull());
    const ObjectHandle first = StandaloneAt(scene, scene.level, InnerId, MoveTo(100.0, 20.0));
    const ObjectHandle second = StandaloneAt(scene, scene.level, InnerId, TurnedPlace());
    REQUIRE(!first.IsNull() && !second.IsNull() && Embed(scene, scene.level, NestedId));
    REQUIRE(PlaceInstance(scene, scene.level, 0, LevelInstanceRuntimeBehavior::Standalone));
    REQUIRE(scene.Save());
    const LevelAsset* asset = scene.Asset();
    REQUIRE(asset != nullptr && asset->standaloneLevels.Size() == 2);
    CHECK(asset->embeddedLevels.Size() == 1);
    for (const LevelInstanceRow& row : asset->standaloneLevels) {
        const bool isFirst = row.entity == scene.world->GetEntityId(first);
        CHECK(isFirst || row.entity == scene.world->GetEntityId(second));
        CHECK(row.level == FixedId(InnerId));
        CHECK(Near(row.transform.translation,
                   isFirst ? Vec3d(100.0, 20.0, 0.0) : Vec3d(5000.0, 0.0, 0.0)));
    }

    CHECK(HasTag(scene, MainId, LevelStandaloneLevelTagKey, InnerId));
    CHECK(!HasTag(scene, MainId, LevelStandaloneLevelTagKey, NestedId));
    CHECK(!HasTag(scene, MainId, LevelEmbeddedLevelTagKey, InnerId));

    auto copyPath = ParseLogicalPath(scene.env.allocator, "/Game/Maps/MainCopy");
    REQUIRE(copyPath);
    REQUIRE(
        scene.set.Duplicate(FixedId(MainId), copyPath.Value(), FixedId(MainCopyId), scene.lock));
    CHECK(HasTag(scene, MainCopyId, LevelStandaloneLevelTagKey, InnerId));
    auto opened = OpenLevel(scene.env.allocator, scene.set, *scene.world, FixedId(MainCopyId),
                            nullptr, false);
    REQUIRE(opened);
    const LevelAsset* copy = scene.Asset(MainCopyId);
    REQUIRE(copy != nullptr && copy->standaloneLevels.Size() == 2);
    const LevelInstanceRow duplicated[] = {copy->standaloneLevels[0], copy->standaloneLevels[1]};
    REQUIRE(SaveLevel(scene.env.allocator, scene.set, scene.lock, *scene.world,
                      opened.Value().level, FixedId(MainCopyId)));
    // 다시 저장해도 같은 행이다(본문의 Actor와 같은 변환이다).
    copy = scene.Asset(MainCopyId);
    REQUIRE(copy != nullptr && copy->standaloneLevels.Size() == 2);
    CHECK(copy->standaloneLevels[0].entity == duplicated[0].entity);
    CHECK(copy->standaloneLevels[1].entity == duplicated[1].entity);
}

TEST(LevelStandalone_SaveCopyRestoresRows) {
    DescriptorScene scene("level-standalone-copy");
    REQUIRE(scene.ready);
    REQUIRE(!NewInner(scene, InnerId, "/Game/Maps/Inner").level.IsNull());
    REQUIRE(scene.Save());
    REQUIRE(!StandaloneAt(scene, scene.level, InnerId, MoveTo(0.0, 0.0)).IsNull());
    String copyPath(scene.env.allocator);
    REQUIRE(copyPath.TryAssign(scene.project.layout.SavedDirectory()) &&
            copyPath.TryAppend("/Autosaves/Game/Maps/Main.rasset"));
    REQUIRE(SaveLevelCopy(scene.env.allocator, scene.set, *scene.world, scene.level,
                          FixedId(MainId), copyPath.View()));
    const LevelAsset* asset = scene.Asset();
    REQUIRE(asset != nullptr);
    CHECK(asset->standaloneLevels.IsEmpty());

    EditorPackageSet other(scene.env.allocator, SaveConfig(scene.env, scene.project, scene.hooks));
    REQUIRE(other.Initialize());
    auto mainPath = ParseLogicalPath(scene.env.allocator, "/Game/Maps/Main");
    REQUIRE(mainPath);
    const PackageFingerprint original = scene.set.Find(FixedId(MainId))->fingerprint;
    REQUIRE(other.OpenFromCopy(FixedId(MainId), copyPath.View(), mainPath.Value(), &original));
    const LevelAsset* copied =
        Pointer<LevelAsset>(other.Registry(), RepresentativeOf(other, MainId));
    REQUIRE(copied != nullptr && copied->standaloneLevels.Size() == 1);
    CHECK(copied->standaloneLevels[0].level == FixedId(InnerId));
}

// 인스턴스 행의 상자는 안쪽 레벨의 내용을 그 자리로 옮긴 것이다. 구운 레벨 안의 인스턴스도 같다.
TEST(LevelStandalone_BoundsCoverInnerLevel) {
    DescriptorScene scene("level-standalone-bounds");
    REQUIRE(scene.ready);
    REQUIRE(EnableStreaming(scene));
    const InnerLevel nested = NewInner(scene, NestedId, "/Game/Maps/Nested");
    const InnerLevel inner = NewInner(scene, InnerId, "/Game/Maps/Inner");
    const InnerLevel other = NewInner(scene, OtherId, "/Game/Maps/Other");
    REQUIRE(!nested.level.IsNull() && !inner.level.IsNull() && !other.level.IsNull());
    REQUIRE(BoxIn(scene, inner.level, BoxCenter, BoxExtent) && SaveInner(scene, inner));
    REQUIRE(!StandaloneAt(scene, scene.level, InnerId, TurnedPlace()).IsNull());
    REQUIRE(scene.Save());
    {
        const BoundsCook cook(scene, 21);
        REQUIRE(cook.ok);
        CHECK(cook.HasBox(TurnedLow, TurnedHigh));
    }

    // Other가 같은 자리에 Nested를 따로 읽는 인스턴스로 담고, Main이 Other를 굽는다.
    REQUIRE(BoxIn(scene, nested.level, Vec3d(0.0, 0.0, 0.0), BoxExtent) &&
            SaveInner(scene, nested));
    Transform at;
    at.translation = BoxCenter;
    REQUIRE(!StandaloneAt(scene, other.level, NestedId, at).IsNull() && SaveInner(scene, other));
    Transform outer = TurnedPlace();
    outer.translation.x += 5000.0;
    REQUIRE(!EmbedAt(scene, scene.level, OtherId, outer).IsNull());
    REQUIRE(scene.Save());
    const BoundsCook cook(scene, 22);
    REQUIRE(cook.ok);
    CHECK(cook.HasBox(TurnedLow, TurnedHigh));
    CHECK(cook.HasBox(TurnedLow + Vec3d(5000.0, 0.0, 0.0), TurnedHigh + Vec3d(5000.0, 0.0, 0.0)));
}

// 안쪽 레벨이 담은 레벨도 센다. 굽는 것과 따로 읽는 것이 같다.
TEST(LevelStandalone_BoundsCountNestedLevels) {
    DescriptorScene scene("level-standalone-nested");
    REQUIRE(scene.ready);
    REQUIRE(EnableStreaming(scene));
    const InnerLevel nested = NewInner(scene, NestedId, "/Game/Maps/Nested");
    const InnerLevel inner = NewInner(scene, InnerId, "/Game/Maps/Inner");
    REQUIRE(!nested.level.IsNull() && !inner.level.IsNull());
    REQUIRE(BoxIn(scene, nested.level, Vec3d(0.0, 0.0, 0.0), Vec3d(10.0, 10.0, 10.0)) &&
            SaveInner(scene, nested));
    REQUIRE(!EmbedAt(scene, inner.level, NestedId, MoveTo(100.0, 0.0)).IsNull() &&
            !StandaloneAt(scene, inner.level, NestedId, MoveTo(200.0, 0.0)).IsNull() &&
            SaveInner(scene, inner));
    REQUIRE(!StandaloneAt(scene, scene.level, InnerId, MoveTo(3100.0, 100.0)).IsNull());
    REQUIRE(scene.Save());
    const BoundsCook cook(scene, 23);
    REQUIRE(cook.ok);
    CHECK(cook.HasBox(Vec3d(3190.0, 90.0, -10.0), Vec3d(3310.0, 110.0, 10.0)));
}

// 셀 내용이 없는 레벨은 인스턴스의 점을 그대로 둔다: 빈 레벨, 색인에서 사라진 레벨, 바깥 레벨로
// 돌아오는 고리(실행 때 읽지 않는다 — Prefab 34장 I5).
TEST(LevelStandalone_BoundsKeepPoint) {
    DescriptorScene scene("level-standalone-point");
    REQUIRE(scene.ready);
    REQUIRE(EnableStreaming(scene));
    const InnerLevel empty = NewInner(scene, InnerId, "/Game/Maps/Inner");
    const InnerLevel gone = NewInner(scene, NestedId, "/Game/Maps/Nested");
    REQUIRE(!empty.level.IsNull() && !gone.level.IsNull());
    REQUIRE(SaveInner(scene, empty) && SaveInner(scene, gone));
    REQUIRE(!StandaloneAt(scene, scene.level, InnerId, MoveTo(PointPlaces[0], 100.0)).IsNull() &&
            !StandaloneAt(scene, scene.level, NestedId, MoveTo(PointPlaces[1], 100.0)).IsNull() &&
            !StandaloneAt(scene, scene.level, MainId, MoveTo(PointPlaces[2], 100.0)).IsNull());
    REQUIRE(scene.Save());
    scene.project.files.Remove("Maps/Nested.rasset");
    REQUIRE(scene.project.Rebuild());
    const BoundsCook cook(scene, 24);
    REQUIRE(cook.ok);
    for (const double x : PointPlaces) {
        CHECK(cook.HasBox(Vec3d(x, 100.0, 0.0), Vec3d(x, 100.0, 0.0)));
    }
}

// 스트리밍 행이 없는 안쪽 레벨(이 형식 앞에 저장)은 크기를 알 수 없어 다시 저장하라고 멈춘다.
TEST(LevelStandalone_BoundsNeedSavedRows) {
    DescriptorScene scene("level-standalone-stale");
    REQUIRE(scene.ready);
    REQUIRE(EnableStreaming(scene));
    const InnerLevel inner = NewInner(scene, InnerId, "/Game/Maps/Inner");
    REQUIRE(!inner.level.IsNull() && SaveInner(scene, inner));
    REQUIRE(!StandaloneAt(scene, scene.level, InnerId, MoveTo(0.0, 0.0)).IsNull());
    REQUIRE(scene.Save());
    LevelAsset* level = EditLevel(scene, InnerId);
    REQUIRE(level != nullptr);
    level->streamingDescriptors.Clear();
    CellCook cooked(scene.env.allocator);
    CHECK(CookMain(scene, cooked, {}).Error() == ErrorCode::CorruptData);
    CHECK(cooked.failure.code == AssetDiagnosticCode::StreamingDescriptorsStale);
    CHECK(cooked.failure.asset == FixedId(MainId) && cooked.failure.related == FixedId(InnerId));
}

// 배율은 안쪽 상자에 곱한다. 거울은 뒤집은 자리이고, 비균등은 가장 큰 배율로 넓힌다. scale이 0이면
// 실행 때 읽지 못하므로 점이다.
TEST(LevelStandalone_BoundsFollowScale) {
    DescriptorScene scene("level-standalone-scale");
    REQUIRE(scene.ready);
    REQUIRE(EnableStreaming(scene));
    const InnerLevel inner = NewInner(scene, InnerId, "/Game/Maps/Inner");
    REQUIRE(!inner.level.IsNull());
    REQUIRE(BoxIn(scene, inner.level, Vec3d(100.0, 0.0, 0.0), BoxExtent) &&
            SaveInner(scene, inner));
    struct Case {
        double x;
        Vec3d scale;
        Vec3d low;
        Vec3d high;
    };
    const Case cases[] = {
        {3100.0, Vec3d(2.0, 2.0, 2.0), Vec3d(3280.0, 460.0, -60.0), Vec3d(3320.0, 540.0, 60.0)},
        {5500.0, Vec3d(-1.0, 1.0, 1.0), Vec3d(5390.0, 480.0, -30.0), Vec3d(5410.0, 520.0, 30.0)},
        {7500.0, Vec3d(1.0, 3.0, 1.0), Vec3d(7570.0, 440.0, -90.0), Vec3d(7630.0, 560.0, 90.0)},
        {9500.0, Vec3d(0.0, 1.0, 1.0), Vec3d(9500.0, 500.0, 0.0), Vec3d(9500.0, 500.0, 0.0)},
    };
    for (const Case& value : cases) {
        const ObjectHandle actor =
            StandaloneAt(scene, scene.level, InnerId, MoveTo(value.x, 500.0));
        REQUIRE(!actor.IsNull());
        // 배율 0인 자리에는 spawn할 수 없다.
        REQUIRE(scene.world->With<SceneComponent>(
            RootOf(scene, actor),
            [&](SceneComponent& root) noexcept { return root.SetRelativeScale(value.scale); }));
    }

    REQUIRE(scene.Save());
    const BoundsCook cook(scene, 25);
    REQUIRE(cook.ok);
    for (const Case& value : cases) {
        CHECK(cook.HasBox(value.low, value.high));
    }
}

// 바깥 레벨을 지나지 않는 고리(Inner와 Nested가 서로 담는다)는 어느 쪽에서 들어가도 한 바퀴를 센다.
// 두 인스턴스 가운데 무엇을 먼저 세는지와 무관하다.
TEST(LevelStandalone_BoundsCountCycleOnce) {
    DescriptorScene scene("level-standalone-cycle");
    REQUIRE(scene.ready);
    REQUIRE(EnableStreaming(scene));
    const InnerLevel nested = NewInner(scene, NestedId, "/Game/Maps/Nested");
    const InnerLevel inner = NewInner(scene, InnerId, "/Game/Maps/Inner");
    REQUIRE(!nested.level.IsNull() && !inner.level.IsNull());
    const Vec3d extent(10.0, 10.0, 10.0);
    REQUIRE(BoxIn(scene, nested.level, Vec3d(0.0, 0.0, 0.0), extent) &&
            !StandaloneAt(scene, nested.level, InnerId, MoveTo(300.0, 0.0)).IsNull() &&
            SaveInner(scene, nested));
    REQUIRE(BoxIn(scene, inner.level, Vec3d(0.0, 0.0, 0.0), extent) &&
            !StandaloneAt(scene, inner.level, NestedId, MoveTo(100.0, 0.0)).IsNull() &&
            SaveInner(scene, inner));
    // 같은 레벨의 둘째 인스턴스는 기억한 상자를 쓴다.
    REQUIRE(!StandaloneAt(scene, scene.level, InnerId, MoveTo(3100.0, 100.0)).IsNull() &&
            !StandaloneAt(scene, scene.level, NestedId, MoveTo(5100.0, 100.0)).IsNull() &&
            !StandaloneAt(scene, scene.level, InnerId, MoveTo(7100.0, 100.0)).IsNull());
    REQUIRE(scene.Save());
    const BoundsCook cook(scene, 26);
    REQUIRE(cook.ok);
    // Inner는 자기 상자와 100 옮긴 Nested, Nested는 자기 상자와 300 옮긴 Inner다. 고리를 끊은
    // 인스턴스는 그 Actor의 자리(두 이동의 합 400)만 센다.
    CHECK(cook.HasBox(Vec3d(3090.0, 90.0, -10.0), Vec3d(3500.0, 110.0, 10.0)));
    CHECK(cook.HasBox(Vec3d(5090.0, 90.0, -10.0), Vec3d(5500.0, 110.0, 10.0)));
    CHECK(cook.HasBox(Vec3d(7090.0, 90.0, -10.0), Vec3d(7500.0, 110.0, 10.0)));
}

// 스트리밍을 켠 안쪽 레벨은 주 Level로만 읽으므로 세지 않고 한 번 알린다.
TEST(LevelStandalone_BoundsSkipStreamingLevel) {
    DescriptorScene scene("level-standalone-streaming");
    REQUIRE(scene.ready);
    REQUIRE(EnableStreaming(scene));
    const InnerLevel inner = NewInner(scene, InnerId, "/Game/Maps/Inner");
    REQUIRE(!inner.level.IsNull());
    REQUIRE(BoxIn(scene, inner.level, BoxCenter, BoxExtent) && SaveInner(scene, inner));
    REQUIRE(!StandaloneAt(scene, scene.level, InnerId, MoveTo(PointPlaces[0], 100.0)).IsNull() &&
            !StandaloneAt(scene, scene.level, InnerId, MoveTo(PointPlaces[1], 100.0)).IsNull());
    REQUIRE(scene.Save());
    LevelAsset* level = EditLevel(scene, InnerId);
    REQUIRE(level != nullptr);
    level->streaming = true;
    DescriptorLogs logs("the game only loads it as the main level");
    REQUIRE(logs.started);
    const BoundsCook cook(scene, 27);
    logs.Pump();
    REQUIRE(cook.ok);
    CHECK(logs.counter.warnings == 1);
    CHECK(cook.HasBox(Vec3d(PointPlaces[0], 100.0, 0.0), Vec3d(PointPlaces[0], 100.0, 0.0)));
    CHECK(cook.HasBox(Vec3d(PointPlaces[1], 100.0, 0.0), Vec3d(PointPlaces[1], 100.0, 0.0)));
}

// 배치 하나가 크기 있는 Actor와 인스턴스 둘을 펼치면 한 행에 모두 합친다. 배치 행과 같은 모양을
// 크기 있는 Actor의 행으로 만든다.
TEST(LevelStandalone_BoundsMergeIntoSizedRow) {
    DescriptorScene scene("level-standalone-merge");
    REQUIRE(scene.ready);
    REQUIRE(EnableStreaming(scene));
    const InnerLevel inner = NewInner(scene, InnerId, "/Game/Maps/Inner");
    REQUIRE(!inner.level.IsNull());
    const Vec3d extent(10.0, 10.0, 10.0);
    REQUIRE(BoxIn(scene, inner.level, Vec3d(0.0, 0.0, 0.0), extent) && SaveInner(scene, inner));
    const ObjectHandle sized = SpawnIn<Actor>(scene, scene.level);
    REQUIRE(!sized.IsNull() &&
            !scene.AddBox(sized, Vec3d(3500.0, 500.0, 0.0), extent, true).IsNull());
    REQUIRE(scene.Save());
    LevelAsset* level = EditLevel(scene, MainId);
    REQUIRE(level != nullptr);
    LevelInstanceRow row;
    row.entity = scene.world->GetEntityId(sized);
    row.level = FixedId(InnerId);
    row.transform = MoveTo(3600.0, 500.0);
    REQUIRE(level->standaloneLevels.TryPushBack(row));
    row.transform = MoveTo(3700.0, 500.0);
    REQUIRE(level->standaloneLevels.TryPushBack(row));
    const BoundsCook cook(scene, 28);
    REQUIRE(cook.ok);
    CHECK(cook.HasBox(Vec3d(3490.0, 490.0, -10.0), Vec3d(3710.0, 510.0, 10.0)));
}

// 본문의 인스턴스에 행이 없으면(이 형식 앞에 저장) 스트리밍 레벨은 다시 저장하라고 멈추고, 아닌
// 레벨은 알리고 쿠킹한다. 그 레벨은 쿠킹 대상에 들지 않기 때문이다. 구운 레벨 안도 같다.
TEST(LevelStandalone_MissingRowsAreReported) {
    DescriptorScene scene("level-standalone-unsaved");
    REQUIRE(scene.ready);
    const InnerLevel nested = NewInner(scene, NestedId, "/Game/Maps/Nested");
    const InnerLevel inner = NewInner(scene, InnerId, "/Game/Maps/Inner");
    REQUIRE(!nested.level.IsNull() && !inner.level.IsNull() && SaveInner(scene, nested));
    REQUIRE(!StandaloneAt(scene, inner.level, NestedId, MoveTo(0.0, 0.0)).IsNull() &&
            SaveInner(scene, inner));
    REQUIRE(!StandaloneAt(scene, scene.level, NestedId, MoveTo(1100.0, 100.0)).IsNull() &&
            !EmbedAt(scene, scene.level, InnerId, MoveTo(3100.0, 100.0)).IsNull());
    REQUIRE(scene.Save());
    const auto warnings = [&scene]() noexcept {
        DescriptorLogs logs("was saved without its level instance rows");
        CellCook cooked(scene.env.allocator);
        CHECK(logs.started && CookMain(scene, cooked, {}));
        logs.Pump();
        return logs.counter.warnings;
    };
    CHECK(warnings() == 0);
    LevelAsset* level = EditLevel(scene, MainId);
    REQUIRE(level != nullptr);
    level->standaloneLevels.Clear();
    CHECK(warnings() == 1);
    level->embeddedLevels.Clear();
    CHECK(warnings() == 1);

    const auto stale = [&scene](uint64 id) noexcept {
        CellCook cooked(scene.env.allocator);
        return CookMain(scene, cooked, {}).Error() == ErrorCode::CorruptData &&
               cooked.failure.code == AssetDiagnosticCode::StreamingDescriptorsStale &&
               cooked.failure.asset == FixedId(id);
    };
    REQUIRE(EnableStreaming(scene) && scene.Save());
    level = EditLevel(scene, MainId);
    REQUIRE(level != nullptr && level->standaloneLevels.Size() == 1);
    const LevelInstanceRow row = level->standaloneLevels[0];
    level->standaloneLevels[0].level = FixedId(InnerId);
    CHECK(stale(MainId));
    level->standaloneLevels.Clear();
    CHECK(stale(MainId));
    REQUIRE(level->standaloneLevels.TryPushBack(row));
    LevelAsset* innerAsset = EditLevel(scene, InnerId);
    REQUIRE(innerAsset != nullptr);
    innerAsset->standaloneLevels.Clear();
    CHECK(stale(InnerId));
}

} // namespace rocks::level_standalone_level_tests_file
