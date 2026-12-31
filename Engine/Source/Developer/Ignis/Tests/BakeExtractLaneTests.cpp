#include "../Private/Extract/ExtractGameLane.h"
#include "ExtractBothWays.h"
#include "IgnisExtractFixture.h"

#include <AssetDatabase/AssetDatabaseLock.h>
#include <Platform/Atomics.h>
#include <Platform/Clock.h>

// 뒤 스레드에서 하는 추출의 시험이다(Docs/Design/Ignis 14.20.10절 IG-V6a). 결과가 바로 한 추출과
// 같은지는 추출 시험들이 ExtractBothWays로 장면마다 본다. 여기서는 도중에 닫기, 그 사이에 연
// 패키지, 파일을 읽는 스레드를 본다.
namespace rocks::ignis_extract_test {

using bake_extract::ExtractGameLane;

namespace {

namespace bake_extract_lane_tests {

// 저장해 닫아 둔 메시를 쓰는 Cornell box다. 추출이 메시 패키지를 연다.
struct SavedScene {
    SavedScene() noexcept : root("ignis-lane"), fixture(&root) {
        ready = root.made && fixture.ready && lock.Acquire(fixture.project.layout, 0).IsOk() &&
                fixture.Build() && fixture.set.Save(fixture.mesh, lock, EditorSaveOptions{}) &&
                fixture.set.Close(fixture.mesh) && fixture.set.Find(fixture.mesh) == nullptr;
    }

    TempProject root;
    Fixture fixture;
    AssetDatabaseLock lock;
    bool ready = false;
};

} // namespace bake_extract_lane_tests

} // namespace

using namespace bake_extract_lane_tests;

// 어느 항목 앞에서 닫아도 Cancelled로 끝나고, 연 패키지가 남지 않고, 다음 추출에 흔적이 없다.
TEST(BakeExtractLane_CloseBeforeAnyItem) {
    SavedScene scene;
    REQUIRE(scene.ready);
    Fixture& fixture = scene.fixture;
    World& world = fixture.GetWorld();
    const usize open = fixture.set.Count();
    const BakeExtractOptions options = fixture.Options();
    BakeExtractResult whole;
    usize items = 0;
    REQUIRE(ExtractInBackground(
        world, options, whole,
        BeforeExtractItem::CreateLambda([&](usize, ExtractGameLane&) noexcept { ++items; })));
    CHECK(whole.status == BakeExtractStatus::Ok);
    REQUIRE(items > 0);
    for (usize closeAt = 0; closeAt < items; ++closeAt) {
        BakeExtractResult result;
        const auto extracted = ExtractInBackground(
            world, options, result,
            BeforeExtractItem::CreateLambda([closeAt](usize item, ExtractGameLane& lane) noexcept {
                if (item == closeAt) {
                    lane.Close();
                }
            }));
        CHECK(!extracted && extracted.Error() == ErrorCode::Cancelled);
        CHECK(result.scene.instances.IsEmpty() && result.diagnostics.IsEmpty());
        CHECK(fixture.set.Count() == open);
    }

    BakeExtractResult again;
    REQUIRE(ExtractInBackground(world, options, again));
    CHECK(SameExtraction(whole, again));
}

// 항목 사이에 사용자가 연 패키지는 추출이 닫지 않는다.
TEST(BakeExtractLane_KeepsPackagesOpenedBetweenItems) {
    SavedScene scene;
    REQUIRE(scene.ready);
    EditorPackageSet& set = scene.fixture.set;
    const AssetId mesh = scene.fixture.mesh;
    BakeExtractResult result;
    REQUIRE(ExtractInBackground(
        scene.fixture.GetWorld(), scene.fixture.Options(), result,
        BeforeExtractItem::CreateLambda([&](usize item, ExtractGameLane&) noexcept {
            CHECK((set.Find(mesh) != nullptr) == (item > 1));
            if (item == 1) {
                CHECK(set.Open(mesh).IsOk());
            }
        })));
    CHECK(result.status == BakeExtractStatus::Ok);
    CHECK(set.Find(mesh) != nullptr);
}

// 게임 스레드는 패키지를 열 때만 파일을 읽는다. 메시의 원본은 추출 스레드가 읽는다.
TEST(BakeExtractLane_ReadsBulksOffTheGameThread) {
    SavedScene scene;
    REQUIRE(scene.ready);
    Fixture& fixture = scene.fixture;
    const uint64 game = platform::CurrentThreadId();
    platform::Atomic<uint32> onGame{0};
    platform::Atomic<uint32> elsewhere{0};
    fixture.project.files.beforeOpen = Delegate<void()>::CreateLambda([&]() noexcept {
        (void)(platform::CurrentThreadId() == game ? onGame : elsewhere)
            .FetchAdd<platform::MemoryOrder::Relaxed>(1);
    });

    // 패키지를 한 번 여는 데 드는 수다.
    REQUIRE(fixture.set.Open(fixture.mesh));
    REQUIRE(fixture.set.Close(fixture.mesh).IsOk());
    const uint32 perOpen = onGame.Load<platform::MemoryOrder::Relaxed>();
    REQUIRE(perOpen > 0);

    BakeExtractResult result;
    REQUIRE(ExtractInBackground(fixture.GetWorld(), fixture.Options(), result));
    CHECK(result.status == BakeExtractStatus::Ok);
    CHECK(onGame.Load<platform::MemoryOrder::Relaxed>() == perOpen * 2);
    CHECK(elsewhere.Load<platform::MemoryOrder::Relaxed>() > 0);
}

} // namespace rocks::ignis_extract_test
