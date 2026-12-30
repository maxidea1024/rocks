#include "../Private/InspectorGalleryScene.h"
#include "../Private/InspectorSource.h"

#include <Base/Compiler.h>
#include <Core/Memory/SystemAllocator.h>
#include <EditorBackend/Transactions/TransactionHistory.h>
#include <InspectorGallery/InspectorGalleryComponent.generated.h>
#include <TestSupport/Test.h>
#include <ToolElements/PropertyGrid/PropertyGrid.h>

// 갤러리 장면 시험이다(Docs/Design/RocksStrata 29장 ST6e2): 장면이 서고(Actor·컴포넌트 둘, 자기
// 문서), 두 컴포넌트를 대상으로 한 원본이 범주마다 행을 짓고(달리 둔 행은 Multiple Values), 쓰기가
// 장면 문서의 Transaction 하나이고 Undo로 돌아간다.
#if ROCKS_WITH_EDITOR_DATA

using namespace rocks;

namespace inspector_gallery_tests_file {

using editor::InspectorGalleryScene;
using editor::InspectorSource;
using inspector_gallery::InspectorGalleryComponent;

namespace {

constexpr StringView GalleryCategories[] = {"Basic",      "Math",       "Containers", "Shapes",
                                            "References", "Conditions", "Units",      "Buttons"};

ui::PropertyGridItem DescribeRow(const InspectorSource& source, uint64 key) noexcept {
    ui::PropertyGridItem item;
    CHECK(source.Describe(key, item));
    return item;
}

uint64 RootNamed(const InspectorSource& source, StringView name) noexcept {
    for (uint32 index = 0; index < source.RootCount(); ++index) {
        if (DescribeRow(source, source.RootKey(index)).displayName.text.SourcePattern() == name) {
            return source.RootKey(index);
        }
    }

    return 0;
}

int32 CountOf(InspectorGalleryScene& scene, ObjectHandle component) noexcept {
    int32 count = -1;
    (void)scene.GetWorld().With<InspectorGalleryComponent>(
        component, [&count](InspectorGalleryComponent& value) noexcept {
            count = value.count;
            return Result<void>::Success();
        });
    return count;
}

} // namespace

TEST(InspectorGallery_SceneStandsAndBuildsRows) {
    SystemAllocator allocator;
    InspectorGalleryScene scene(allocator);
    REQUIRE(scene.Start());
    CHECK(scene.IsStarted());
    CHECK(scene.Start().Error() == ErrorCode::AlreadyExists);
    const ObjectHandle first = scene.ComponentAt(0);
    const ObjectHandle second = scene.ComponentAt(1);
    REQUIRE(!first.IsNull() && !second.IsNull());
    CHECK(!scene.ActorAt(0).IsNull() && !scene.ActorAt(1).IsNull());
    CHECK(scene.ComponentAt(InspectorGalleryScene::ObjectCount).IsNull());
    CHECK(CountOf(scene, first) == 3 && CountOf(scene, second) == 8);

    // 한 대상: 범주마다 행이 있다.
    InspectorSource single(allocator);
    const ObjectHandle one[] = {first};
    REQUIRE(single.SetTargets(
        {.document = &scene.Document(), .commands = &scene.Commands(), .objects = one}));
    for (const StringView category : GalleryCategories) {
        const uint64 key = RootNamed(single, category);
        CHECK(key != 0);
        CHECK(key == 0 || single.ChildCount(key) > 0u);
    }

    // 접근 행: 고급·ReadOnly·DisplayOnly.
    const uint64 tuning = single.FindKey("InspectorGalleryComponent/Basic/tuning");
    const uint64 locked = single.FindKey("InspectorGalleryComponent/Basic/lockedCount");
    const uint64 shown = single.FindKey("InspectorGalleryComponent/Basic/shownCount");
    REQUIRE(tuning != 0 && locked != 0 && shown != 0);
    CHECK(DescribeRow(single, tuning).advanced);
    CHECK(DescribeRow(single, locked).readOnly && DescribeRow(single, shown).readOnly);
    // 버튼 줄은 묶음마다 하나다.
    CHECK(single.FindKey("InspectorGalleryComponent/Buttons/EditorButtons") != 0);
    CHECK(single.FindKey("InspectorGalleryComponent/Buttons/EditorButtons|Batch") != 0);
    CHECK(single.FindKey("InspectorGalleryComponent/Buttons|Batch/batchRuns") != 0);
    // 컨테이너는 장면이 채운 원소를 보인다.
    const uint64 numbers = single.FindKey("InspectorGalleryComponent/Containers/numbers");
    REQUIRE(numbers != 0);
    CHECK(single.ChildCount(numbers) == 3u);

    // 두 대상: 달리 둔 행은 Multiple Values, 같은 행은 아니다.
    InspectorSource both(allocator);
    const ObjectHandle two[] = {first, second};
    REQUIRE(both.SetTargets(
        {.document = &scene.Document(), .commands = &scene.Commands(), .objects = two}));
    const uint64 count = both.FindKey("InspectorGalleryComponent/Basic/count");
    const uint64 level = both.FindKey("InspectorGalleryComponent/Basic/level");
    REQUIRE(count != 0 && level != 0);
    CHECK(DescribeRow(both, count).undetermined);
    CHECK(!DescribeRow(both, level).undetermined);
}

TEST(InspectorGallery_WriteIsTransactionOnSceneDocument) {
    SystemAllocator allocator;
    InspectorGalleryScene scene(allocator);
    REQUIRE(scene.Start());
    const ObjectHandle two[] = {scene.ComponentAt(0), scene.ComponentAt(1)};
    InspectorSource source(allocator);
    REQUIRE(source.SetTargets(
        {.document = &scene.Document(), .commands = &scene.Commands(), .objects = two}));
    const uint64 count = source.FindKey("InspectorGalleryComponent/Basic/count");
    REQUIRE(count != 0);

    FieldValue value(allocator);
    value.kind = ValueKind::Int32;
    value.signedInteger = 12;
    auto set = source.Handle(count).Set(value);
    REQUIRE(set);
    CHECK(set.Value().IsSuccess());
    CHECK(CountOf(scene, two[0]) == 12 && CountOf(scene, two[1]) == 12);
    editor::TransactionHistory& history = scene.Document().History();
    CHECK(history.UndoCount() == 1);
    CHECK(history.NextUndoTitle() == StringView("Edit Count"));

    REQUIRE(scene.Commands().Undo({.document = scene.Document().Id()}).IsSuccess());
    CHECK(CountOf(scene, two[0]) == 3 && CountOf(scene, two[1]) == 8);
    CHECK(history.UndoCount() == 0);
}

} // namespace inspector_gallery_tests_file

#endif
