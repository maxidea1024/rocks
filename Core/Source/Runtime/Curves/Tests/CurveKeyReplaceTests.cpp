#include <Core/Memory/SystemAllocator.h>
#include <Curves/CurveKeyHandleTable.h>
#include <Curves/TangentCurve.h>
#include <TestSupport/Test.h>

// 키 전체를 핸들과 함께 바꾸는 시험이다(CurveKeyHandleTable::TryReplaceKeys — Docs/Design/UiToolkit
// 53.12.3절이 쓴다).

namespace rocks {

namespace curve_key_replace_tests_file {

TEST(Curves_ReplaceKeysKeepsAndRestoresHandles) {
    SystemAllocator allocator;
    TangentCurve curve(allocator);
    CurveKeyHandleTable<TangentCurve> table(allocator);
    CurveKeyHandle handles[3];
    for (usize index = 0; index < 3; ++index) {
        auto added = table.TryAddKey(curve, static_cast<float>(index), 1.0f);
        REQUIRE(added);
        handles[index] = added.Value();
    }

    TangentCurveKey before[3];
    for (usize index = 0; index < 3; ++index) {
        before[index] = curve.Keys()[index];
    }

    // 가운데를 지우고 하나를 새로 넣는다.
    TangentCurveKey next[3] = {before[2], before[0], {}};
    next[0].time = -1.0f;
    next[2].time = 5.0f;
    const CurveKeyHandle order[3] = {handles[2], handles[0], CurveKeyHandle::Invalid()};
    REQUIRE(table.TryReplaceKeys(curve, order, next));
    auto moved = table.TryFindIndex(curve, handles[2]);
    REQUIRE(moved);
    CHECK(moved.Value() == 0);
    CHECK(table.TryFindIndex(curve, handles[1]).Error() == ErrorCode::NotFound);
    auto fresh = table.TryGetHandle(curve, 2);
    REQUIRE(fresh);
    CHECK(fresh.Value().value == 4);

    // 표 밖에서 커브를 바꿔 무효가 된 뒤에도 옛 키와 핸들을 함께 되살린다.
    REQUIRE(curve.TrySetKeyValue(0, 9.0f));
    CHECK(table.TryFindIndex(curve, handles[0]).Error() == ErrorCode::StaleHandle);
    REQUIRE(table.TryReplaceKeys(curve, handles, before));
    auto restored = table.TryFindIndex(curve, handles[1]);
    REQUIRE(restored);
    CHECK(restored.Value() == 1);
}

TEST(Curves_ReplaceKeysRejectsBadInputAndChangesNothing) {
    SystemAllocator allocator;
    TangentCurve curve(allocator);
    CurveKeyHandleTable<TangentCurve> table(allocator);
    auto first = table.TryAddKey(curve, 0.0f, 1.0f);
    auto second = table.TryAddKey(curve, 1.0f, 2.0f);
    REQUIRE(first && second);
    const TangentCurveKey keys[2] = {curve.Keys()[0], curve.Keys()[1]};
    const CurveKeyHandle twice[2] = {first.Value(), first.Value()};
    CHECK(table.TryReplaceKeys(curve, twice, keys).Error() == ErrorCode::InvalidArgument);
    const CurveKeyHandle unknown[2] = {first.Value(), CurveKeyHandle{99}};
    CHECK(table.TryReplaceKeys(curve, unknown, keys).Error() == ErrorCode::InvalidArgument);
    const CurveKeyHandle good[2] = {first.Value(), second.Value()};
    CHECK(table.TryReplaceKeys(curve, good, Span<const TangentCurveKey>(keys, 1)).Error() ==
          ErrorCode::InvalidArgument);
    const TangentCurveKey backwards[2] = {keys[1], keys[0]};
    CHECK(table.TryReplaceKeys(curve, good, backwards).Error() == ErrorCode::InvalidArgument);
    CHECK(curve.KeyCount() == 2);
    auto kept = table.TryFindIndex(curve, second.Value());
    REQUIRE(kept);
    CHECK(kept.Value() == 1);
}

} // namespace curve_key_replace_tests_file

} // namespace rocks
