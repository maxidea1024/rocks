#include <Core/Math/MathUtility.h>
#include <Core/Memory/SystemAllocator.h>
#include <TestSupport/Test.h>
#include <UiCore/CacheRoot.h>
#include <UiCore/DrawBatch.h>
#include <UiCore/Element.h>
#include <UiCore/PaintList.h>

// 축 정렬이 아닌 clip(stencil clip zone) 기록 시험이다(Docs/Design/UiToolkit 45.7절 SH-F4 1·2항 —
// UE FSlateClippingManager::CreateClippingState). PaintList가 zone 목록을 쌓고 옮기고, CacheRoot
// 부분 재기록이 zone을 지키고, DrawBatch가 zone 목록이 같은 명령끼리만 묶는지 본다.

namespace rocks::ui {

namespace {

constexpr float Cosine = 0.8660254f;
constexpr float Sine = 0.5f;
constexpr LinearColor White{1, 1, 1, 1};

// 30도 회전한 패널이다.
Geometry RotatedPanel(Vec2 origin = {40, 8}) noexcept {
    return Geometry::Root({30, 12}, {Cosine, Sine, -Sine, Cosine, origin.x, origin.y});
}

// geometry 사각형의 네 꼭짓점이다(기록과 같은 순서).
ClipZone ZoneOf(const Geometry& geometry) noexcept {
    const AffineTransform2D& render = geometry.render;
    const Vec2 size = geometry.size;
    return {render.Apply({0, 0}), render.Apply({size.x, 0}), render.Apply({0, size.y}),
            render.Apply(size)};
}

ClipZone RectZone(Vec2 min, Vec2 max) noexcept {
    return {min, {max.x, min.y}, {min.x, max.y}, max};
}

Box2<float> Intersect(const Box2<float>& left, const Box2<float>& right) noexcept {
    return {ComponentMax(left.min, right.min), ComponentMin(left.max, right.max)};
}

// 기록 box의 zone 목록이다.
Span<const ClipZone> ZonesOf(const PaintList& list, const PaintBox& box) noexcept {
    return list.ClipZones().Slice(box.clipZoneFirst, box.clipZoneCount);
}

// fail이 참인 동안 할당을 거부하는 allocator다(실패 경로 시험).
class GateAllocator final : public Allocator {
public:
    explicit GateAllocator(Allocator& inner) noexcept : inner_(inner) {
    }

    Result<void*> Allocate(usize bytes, usize alignment, uint32 tag = 0) noexcept override {
        if (fail) {
            return Result<void*>::Failure(ErrorCode::OutOfMemory);
        }

        return inner_.Allocate(bytes, alignment, tag);
    }

    Result<void> Deallocate(void* address) noexcept override {
        return inner_.Deallocate(address);
    }

    void TrimMemory() noexcept override {
        inner_.TrimMemory();
    }

    void MarkThreadIdle() noexcept override {
        inner_.MarkThreadIdle();
    }

    void MarkThreadActive() noexcept override {
        inner_.MarkThreadActive();
    }

    bool fail = false;

private:
    Allocator& inner_;
};

// 자기 geometry 상자 하나를 그리는 요소다.
class ZoneBoxProbe final : public Element {
    ROCKS_UI_ELEMENT(ZoneBoxProbe, Element)

public:
    explicit ZoneBoxProbe(Allocator& allocator) noexcept : Element(allocator) {
    }

    Result<void> OnPaint(PaintList& list, int32 layer) const noexcept override {
        return list.TryAddBox({GetGeometry(), White, layer});
    }
};

} // namespace

// 회전한 PushClip은 zone 하나를 쌓고, 기록은 그 범위와 zone 경계 상자를 clip으로 받는다.
TEST(UiCore_RotatedClipStacksOneZone) {
    SystemAllocator allocator;
    PaintList list(allocator);
    const Geometry panel = RotatedPanel();
    REQUIRE(list.PushClip(panel));
    REQUIRE(list.TryAddBox({panel, White, 0}));
    const PaintBox& box = list.Boxes()[0];
    REQUIRE(box.hasClip && !box.emptyClip && box.clipZoneCount == 1);
    CHECK(ZonesOf(list, box)[0] == ZoneOf(panel));
    CHECK(box.clip == ZoneOf(panel).Bounds());

    // Pop 뒤 기록에는 zone이 없다.
    list.PopClip();
    REQUIRE(list.TryAddBox({panel, White, 0}));
    CHECK(!list.Boxes()[1].hasClip && list.Boxes()[1].clipZoneCount == 0);
}

// 축 정렬 부모 아래의 회전 clip은 [부모 사각형, 새 zone]이고 경계는 둘의 교집합이다.
TEST(UiCore_RotatedClipUnderAScissorAddsTheParentRect) {
    SystemAllocator allocator;
    PaintList list(allocator);
    const Geometry frame = Geometry::Root({50, 40}, {1, 0, 0, 1, 10, 10});
    const Geometry panel = RotatedPanel();
    REQUIRE(list.PushClip(frame));
    REQUIRE(list.PushClip(panel));
    REQUIRE(list.TryAddBox({panel, White, 0}));
    const PaintBox& box = list.Boxes()[0];
    REQUIRE(box.clipZoneCount == 2);
    CHECK(ZonesOf(list, box)[0] == RectZone({10, 10}, {60, 50}));
    CHECK(ZonesOf(list, box)[1] == ZoneOf(panel));
    const Box2<float> frameRect{{10, 10}, {60, 50}};
    CHECK(box.clip == Intersect(ZoneOf(panel).Bounds(), frameRect));
}

// zone 부모 아래의 회전 clip은 목록 뒤에 붙는다. 축 정렬 clip은 부모 목록을 그대로 물려받고
// 경계만 교차한다(scissor가 그 사각형을 자른다 — 45.7절 SH-F4 1항).
TEST(UiCore_ClipsUnderAZoneParentKeepTheParentZones) {
    SystemAllocator allocator;
    PaintList list(allocator);
    const Geometry outer = RotatedPanel({40, 8});
    const Geometry inner = RotatedPanel({44, 10});
    REQUIRE(list.PushClip(outer));
    REQUIRE(list.PushClip(inner));
    REQUIRE(list.TryAddBox({inner, White, 0}));
    const PaintBox& rotated = list.Boxes()[0];
    REQUIRE(rotated.clipZoneCount == 2);
    CHECK(ZonesOf(list, rotated)[0] == ZoneOf(outer));
    CHECK(ZonesOf(list, rotated)[1] == ZoneOf(inner));
    list.PopClip();

    const Geometry strip = Geometry::Root({20, 4}, {1, 0, 0, 1, 30, 20});
    REQUIRE(list.PushClip(strip));
    REQUIRE(list.TryAddBox({strip, White, 0}));
    const PaintBox& aligned = list.Boxes()[1];
    REQUIRE(aligned.clipZoneCount == 1);
    CHECK(ZonesOf(list, aligned)[0] == ZoneOf(outer));
    const Box2<float> stripRect{{30, 20}, {50, 24}};
    CHECK(aligned.clip == Intersect(stripRect, ZoneOf(outer).Bounds()));
}

// 꼭짓점이 ClipAxisTolerancePixels 안이면 축 정렬 사각형(scissor)이고, 넘으면 zone이다(UE 두 변
// 판정).
TEST(UiCore_NearlyAxisAlignedClipsStayScissors) {
    SystemAllocator allocator;
    constexpr Vec2 StripSize{20, 10};
    // 20 x sin(0.004) = 0.08 화소, 20 x sin(0.006) = 0.12 화소다.
    constexpr float WithinAngle = 0.004f;
    constexpr float BeyondAngle = 0.006f;
    const auto clipZones = [&](float angle) noexcept {
        PaintList list(allocator);
        const Geometry strip =
            Geometry::Root(StripSize, {math::Cos(angle), math::Sin(angle), -math::Sin(angle),
                                       math::Cos(angle), 5, 5});
        if (!list.PushClip(strip) || !list.TryAddBox({strip, White, 0})) {
            return MaxSize;
        }

        return static_cast<usize>(list.Boxes()[0].clipZoneCount);
    };
    CHECK(clipZones(WithinAngle) == 0);
    CHECK(clipZones(BeyondAngle) == 1);
}

// 상태 하나의 zone은 MaxClipZones까지다. 넘는 PushClip은 Overflow이고 clip 상태는 그대로다.
TEST(UiCore_ClipZoneListsStopAtTheLimit) {
    SystemAllocator allocator;
    PaintList list(allocator);
    const Geometry panel = RotatedPanel();
    for (usize index = 0; index < MaxClipZones; ++index) {
        REQUIRE(list.PushClip(panel));
    }

    auto overflowed = list.PushClip(panel);
    REQUIRE(!overflowed);
    CHECK(overflowed.Error() == ErrorCode::Overflow);
    REQUIRE(list.TryAddBox({panel, White, 0}));
    CHECK(list.Boxes()[0].clipZoneCount == MaxClipZones);
}

// 부모 밖의 회전 clip은 빈 clip이고 DrawBatch는 그리지 않는다.
TEST(UiCore_RotatedClipsOutsideTheParentAreEmpty) {
    SystemAllocator allocator;
    PaintList list(allocator);
    REQUIRE(list.PushClip(Geometry::Root({10, 10}, {})));
    const Geometry far = RotatedPanel({200, 200});
    REQUIRE(list.PushClip(far));
    REQUIRE(list.TryAddBox({far, White, 0}));
    CHECK(list.Boxes()[0].emptyClip);
    DrawBatch batch(allocator);
    REQUIRE(batch.Build(list));
    CHECK(batch.Commands().IsEmpty());
}

// TryAppendRecorded는 zone을 이 목록 풀로 옮긴다: clip이 없으면 그대로, 지금 clip이 zone 목록이면
// [지금 목록..., 기록 목록...], scissor면 기록 목록과 경계 교차다. 같은 범위를 가리킨 연속 기록은
// 옮긴 목록 하나를 함께 쓴다.
TEST(UiCore_AppendedRecordsCarryTheirZones) {
    SystemAllocator allocator;
    const Geometry panel = RotatedPanel();
    PaintList source(allocator);
    REQUIRE(source.PushClip(panel));
    REQUIRE(source.TryAddBox({panel, White, 0}));
    REQUIRE(source.TryAddBox({panel, White, 0}));
    source.PopClip();
    REQUIRE(source.TryAddBox({panel, White, 0}));

    PaintList plain(allocator);
    REQUIRE(plain.TryAppendRecorded(source.Boxes(), source.Pools()));
    REQUIRE(plain.Boxes().Size() == 3);
    CHECK(plain.ClipZones().Size() == 1);
    CHECK(plain.Boxes()[0].clipZoneCount == 1 && plain.Boxes()[1].clipZoneCount == 1);
    CHECK(plain.Boxes()[0].clipZoneFirst == plain.Boxes()[1].clipZoneFirst);
    CHECK(ZonesOf(plain, plain.Boxes()[0])[0] == ZoneOf(panel));
    CHECK(plain.Boxes()[2].clipZoneCount == 0);

    const Geometry outer = RotatedPanel({36, 4});
    PaintList zoned(allocator);
    REQUIRE(zoned.PushClip(outer));
    REQUIRE(zoned.TryAppendRecorded(source.Boxes(), source.Pools()));
    const PaintBox& inner = zoned.Boxes()[0];
    REQUIRE(inner.clipZoneCount == 2);
    CHECK(ZonesOf(zoned, inner)[0] == ZoneOf(outer));
    CHECK(ZonesOf(zoned, inner)[1] == ZoneOf(panel));
    CHECK(zoned.Boxes()[1].clipZoneFirst == inner.clipZoneFirst);
    CHECK(inner.clip == Intersect(ZoneOf(panel).Bounds(), ZoneOf(outer).Bounds()));
    // clip 없던 기록은 지금 목록을 받는다.
    REQUIRE(zoned.Boxes()[2].clipZoneCount == 1);
    CHECK(ZonesOf(zoned, zoned.Boxes()[2])[0] == ZoneOf(outer));

    const Box2<float> frameRect{{30, 0}, {50, 40}};
    PaintList scissored(allocator);
    REQUIRE(scissored.PushClip(Geometry::Root({20, 40}, {1, 0, 0, 1, 30, 0})));
    REQUIRE(scissored.TryAppendRecorded(source.Boxes(), source.Pools()));
    REQUIRE(scissored.Boxes()[0].clipZoneCount == 1);
    CHECK(ZonesOf(scissored, scissored.Boxes()[0])[0] == ZoneOf(panel));
    CHECK(scissored.Boxes()[0].clip == Intersect(ZoneOf(panel).Bounds(), frameRect));
    CHECK(scissored.Boxes()[2].clipZoneCount == 0 && scissored.Boxes()[2].clip == frameRect);

    // 풀 밖 범위는 InvalidArgument다.
    PaintList broken(allocator);
    auto refused = broken.TryAppendRecorded(source.Boxes().Slice(0, 1), {});
    REQUIRE(!refused);
    CHECK(refused.Error() == ErrorCode::InvalidArgument);
}

// 회전 공간에서 직접 준 clip은 zone이다: clip 상태가 없으면 [직접], 있으면 [지금 목록..., 직접]
// 이다. 항등 공간의 사각형 직접 clip은 지금 clip과 교차한다(목록 clip으로 바뀌지 않는다).
TEST(UiCore_DirectClipsJoinTheCurrentClip) {
    SystemAllocator allocator;
    const AffineTransform2D rotation{Cosine, Sine, -Sine, Cosine, 20, 0};
    PaintBox box{Geometry::Root({8, 8}, {1, 0, 0, 1, 3, 4}), White, 0};
    box.hasClip = true;
    box.clip = {{1, 2}, {11, 12}};
    const ClipZone direct{rotation.Apply({1, 2}), rotation.Apply({11, 2}), rotation.Apply({1, 12}),
                          rotation.Apply({11, 12})};
    constexpr float CornerTolerance = 1e-4f;
    const auto near = [&](const ClipZone& left, const ClipZone& right) noexcept {
        const auto point = [&](Vec2 a, Vec2 b) noexcept {
            return math::Abs(a.x - b.x) < CornerTolerance && math::Abs(a.y - b.y) < CornerTolerance;
        };
        return point(left.topLeft, right.topLeft) && point(left.topRight, right.topRight) &&
               point(left.bottomLeft, right.bottomLeft) &&
               point(left.bottomRight, right.bottomRight);
    };

    PaintList list(allocator);
    list.SetRecordSpace(rotation);
    REQUIRE(list.TryAddBox(box));
    REQUIRE(list.Boxes()[0].clipZoneCount == 1);
    CHECK(near(ZonesOf(list, list.Boxes()[0])[0], direct));

    const Geometry frame = Geometry::Root({40, 40}, {});
    REQUIRE(list.PushClip(frame));
    REQUIRE(list.TryAddBox(box));
    const PaintBox& joined = list.Boxes()[1];
    REQUIRE(joined.clipZoneCount == 2);
    // 회전 공간에서는 사각형 PushClip도 zone이다.
    const ClipZone frameZone{rotation.Apply({0, 0}), rotation.Apply({40, 0}),
                             rotation.Apply({0, 40}), rotation.Apply({40, 40})};
    CHECK(near(ZonesOf(list, joined)[0], frameZone));
    CHECK(near(ZonesOf(list, joined)[1], direct));

    PaintList window(allocator);
    REQUIRE(window.PushClip(Geometry::Root({6, 6}, {1, 0, 0, 1, 4, 4})));
    REQUIRE(window.TryAddBox(box));
    const Box2<float> expected{{4, 4}, {10, 10}};
    CHECK(window.Boxes()[0].clip == expected && window.Boxes()[0].clipZoneCount == 0);
}

// CacheRoot 부분 재기록은 zone을 지킨다: 자식만 다시 그려도 자식 기록의 zone이 같고, zone 기록은
// 다시 조립되어 새 판이다(정점만 갱신하지 않는다).
TEST(UiCore_CacheRootRefreshKeepsClipZones) {
    SystemAllocator allocator;
    auto rootMade = SharedPtr<Element>::TryMake(allocator, allocator);
    auto childMade = SharedPtr<ZoneBoxProbe>::TryMake(allocator, allocator);
    REQUIRE(rootMade && childMade);
    auto root = rootMade.Value();
    auto child = childMade.Value();
    const Geometry panel = RotatedPanel();
    root->SetGeometry(panel);
    root->SetClipToBounds(true);
    child->SetGeometry(panel);
    REQUIRE(root->TryAddChild(child));

    CacheRoot cache(allocator);
    REQUIRE(cache.Update(*root, 0));
    REQUIRE(cache.List().Boxes().Size() == 1);
    REQUIRE(cache.List().Boxes()[0].clipZoneCount == 1);
    CHECK(ZonesOf(cache.List(), cache.List().Boxes()[0])[0] == ZoneOf(panel));
    const uint64 recorded = cache.Revision();

    child->InvalidatePaint();
    REQUIRE(cache.Update(*root, 0));
    CHECK(!cache.LastUpdate().rebuilt);
    CHECK(cache.Revision() != recorded);
    CHECK(!cache.CanUpdateVertices(recorded));
    REQUIRE(cache.List().Boxes()[0].clipZoneCount == 1);
    CHECK(ZonesOf(cache.List(), cache.List().Boxes()[0])[0] == ZoneOf(panel));

    // 각도만 바꿔도 zone이 새 각도다.
    const Geometry turned =
        Geometry::Root(panel.size, {Sine, Cosine, -Cosine, Sine, panel.render.tx, panel.render.ty});
    root->SetGeometry(turned);
    REQUIRE(cache.Update(*root, 0));
    REQUIRE(cache.List().Boxes()[0].clipZoneCount == 1);
    CHECK(ZonesOf(cache.List(), cache.List().Boxes()[0])[0] == ZoneOf(turned));

    // 전체 재기록 두 번(항목 zone 배열 바꿔치기 두 번) 뒤의 부분 재기록도 zone을 지킨다.
    child->InvalidatePaint();
    REQUIRE(cache.Update(*root, 0));
    CHECK(!cache.LastUpdate().rebuilt);
    REQUIRE(cache.List().Boxes()[0].clipZoneCount == 1);
    CHECK(ZonesOf(cache.List(), cache.List().Boxes()[0])[0] == ZoneOf(turned));
}

// DrawBatch는 zone 목록 내용이 같은 명령끼리만 묶는다. 다시 쌓은 같은 목록은 한 명령이고, 다른
// 목록은 새 명령이다.
TEST(UiCore_DrawBatchGroupsOnlyEqualZoneLists) {
    SystemAllocator allocator;
    PaintList list(allocator);
    const Geometry first = RotatedPanel({40, 8});
    const Geometry second = RotatedPanel({42, 8});
    REQUIRE(list.PushClip(first));
    REQUIRE(list.TryAddBox({first, White, 0}));
    REQUIRE(list.TryAddBox({first, White, 0}));
    list.PopClip();
    REQUIRE(list.PushClip(first));
    REQUIRE(list.TryAddBox({first, White, 0}));
    list.PopClip();
    REQUIRE(list.PushClip(second));
    REQUIRE(list.TryAddBox({second, White, 0}));
    list.PopClip();
    REQUIRE(list.TryAddBox({first, White, 0}));

    DrawBatch batch(allocator);
    REQUIRE(batch.Build(list));
    const Span<const DrawCommand> commands = batch.Commands();
    REQUIRE(commands.Size() == 3);
    CHECK(commands[0].indexCount == 18 && commands[0].clipZoneCount == 1);
    CHECK(batch.ClipZones()[commands[0].clipZoneFirst] == ZoneOf(first));
    REQUIRE(commands[1].clipZoneCount == 1);
    CHECK(batch.ClipZones()[commands[1].clipZoneFirst] == ZoneOf(second));
    CHECK(!commands[2].hasClip && commands[2].clipZoneCount == 0);
    CHECK(batch.ClipZones().Size() == 2);
}

// zone 목록이 같아도 scissor가 다르면(zone 부모 아래 축 정렬 자식 둘) 묶지 않는다.
TEST(UiCore_DrawBatchSplitsEqualZonesWithDifferentScissors) {
    SystemAllocator allocator;
    PaintList list(allocator);
    const Geometry panel = RotatedPanel();
    REQUIRE(list.PushClip(panel));
    const Geometry left = Geometry::Root({8, 6}, {1, 0, 0, 1, 42, 10});
    const Geometry right = Geometry::Root({8, 6}, {1, 0, 0, 1, 48, 12});
    REQUIRE(list.PushClip(left));
    REQUIRE(list.TryAddBox({left, White, 0}));
    list.PopClip();
    REQUIRE(list.PushClip(right));
    REQUIRE(list.TryAddBox({right, White, 0}));
    list.PopClip();

    DrawBatch batch(allocator);
    REQUIRE(batch.Build(list));
    REQUIRE(batch.Commands().Size() == 2);
    CHECK(batch.Commands()[0].clipZoneFirst == batch.Commands()[1].clipZoneFirst);
    CHECK(batch.Commands()[0].clipZoneCount == 1 && batch.Commands()[1].clipZoneCount == 1);
    CHECK(batch.ClipZones().Size() == 1);
}

// 유한하지 않은 zone 꼭짓점은 DrawBatch가 InvalidArgument로 거부한다(옮겨 붙이기는 값을 보지
// 않는다).
TEST(UiCore_DrawBatchRejectsNonFiniteZones) {
    SystemAllocator allocator;
    // float 최댓값의 두 배는 무한대다.
    float infinite = NumericLimits<float>::Max();
    infinite *= 2.0f;
    const ClipZone broken{{0, 0}, {infinite, 0}, {0, 10}, {10, 10}};
    PaintBox box{Geometry::Root({4, 4}, {}), White, 0};
    box.hasClip = true;
    box.clip = {{0, 0}, {10, 10}};
    box.clipZoneCount = 1;
    PaintRecordPools pools;
    pools.clipZones = {&broken, 1};
    PaintList list(allocator);
    REQUIRE(list.TryAppendRecorded({&box, 1}, pools));
    DrawBatch batch(allocator);
    auto built = batch.Build(list);
    REQUIRE(!built);
    CHECK(built.Error() == ErrorCode::InvalidArgument);
}

// 형제 회전 clip은 부모 목록을 복사해 새 목록을 만든다(부모 목록이 풀 끝이 아니다). 앞 형제
// 기록의 범위는 그대로다.
TEST(UiCore_SiblingRotatedClipsCopyTheParentList) {
    SystemAllocator allocator;
    PaintList list(allocator);
    const Geometry parent = RotatedPanel({40, 8});
    const Geometry first = RotatedPanel({42, 9});
    const Geometry second = RotatedPanel({44, 10});
    REQUIRE(list.PushClip(parent));
    REQUIRE(list.PushClip(first));
    REQUIRE(list.TryAddBox({first, White, 0}));
    list.PopClip();
    REQUIRE(list.PushClip(second));
    REQUIRE(list.TryAddBox({second, White, 0}));

    const PaintBox& older = list.Boxes()[0];
    const PaintBox& newer = list.Boxes()[1];
    REQUIRE(older.clipZoneCount == 2 && newer.clipZoneCount == 2);
    CHECK(older.clipZoneFirst != newer.clipZoneFirst);
    CHECK(ZonesOf(list, older)[0] == ZoneOf(parent) && ZonesOf(list, older)[1] == ZoneOf(first));
    CHECK(ZonesOf(list, newer)[0] == ZoneOf(parent) && ZonesOf(list, newer)[1] == ZoneOf(second));
}

// 90도 회전과 거울 배율은 축 정렬 사각형이다(UE 두 변 판정의 둘째 분기, 뒤집힌 꼭짓점).
TEST(UiCore_QuarterTurnsAndMirrorsStayScissors) {
    SystemAllocator allocator;
    const auto record = [&](const AffineTransform2D& render, Box2<float>& clip) noexcept {
        PaintList list(allocator);
        const Geometry strip = Geometry::Root({20, 10}, render);
        if (!list.PushClip(strip) || !list.TryAddBox({strip, White, 0})) {
            return MaxSize;
        }

        clip = list.Boxes()[0].clip;
        return static_cast<usize>(list.Boxes()[0].clipZoneCount);
    };
    Box2<float> clip{};
    // 90도: (x, y) → (-y + 50, x).
    REQUIRE(record({0, -1, 1, 0, 50, 0}, clip) == 0);
    const Box2<float> turned{{40, 0}, {50, 20}};
    CHECK(clip == turned);
    // 거울: (x, y) → (-x + 50, y).
    REQUIRE(record({-1, 0, 0, 1, 50, 0}, clip) == 0);
    const Box2<float> mirrored{{30, 0}, {50, 10}};
    CHECK(clip == mirrored);
}

// 넓이 0인 회전 clip은 빈 clip이다(회전한 경계 상자는 넓이가 있어도).
TEST(UiCore_ZeroAreaRotatedClipsAreEmpty) {
    SystemAllocator allocator;
    PaintList list(allocator);
    const Geometry line = Geometry::Root({30, 0}, {Cosine, Sine, -Sine, Cosine, 40, 8});
    REQUIRE(list.PushClip(line));
    REQUIRE(list.TryAddBox({line, White, 0}));
    CHECK(list.Boxes()[0].emptyClip);
}

// TryAppendRecorded가 zone 상한에 걸리면 Overflow이고 앞 기록도 남기지 않는다. 자기 배열을 넘기면
// InvalidArgument다.
TEST(UiCore_AppendedZonesOverflowWithoutPartialRecords) {
    SystemAllocator allocator;
    const Geometry panel = RotatedPanel();
    PaintList source(allocator);
    REQUIRE(source.TryAddBox({panel, White, 0}));
    REQUIRE(source.PushClip(panel));
    REQUIRE(source.TryAddBox({panel, White, 0}));

    PaintList deep(allocator);
    for (usize index = 0; index < MaxClipZones; ++index) {
        REQUIRE(deep.PushClip(panel));
    }

    const usize zones = deep.ClipZones().Size();
    auto overflowed = deep.TryAppendRecorded(source.Boxes(), source.Pools());
    REQUIRE(!overflowed);
    CHECK(overflowed.Error() == ErrorCode::Overflow);
    CHECK(deep.Boxes().IsEmpty());
    CHECK(deep.ClipZones().Size() == zones);

    auto self = source.TryAppendRecorded(source.Boxes(), source.Pools());
    REQUIRE(!self);
    CHECK(self.Error() == ErrorCode::InvalidArgument);
    CHECK(source.Boxes().Size() == 2);
}

// 할당이 실패하면 회전 PushClip은 실패하고 zone·clip 상태를 남기지 않는다.
TEST(UiCore_RotatedClipAllocationFailureLeavesNoState) {
    SystemAllocator system;
    GateAllocator gate(system);
    PaintList list(gate);
    const Geometry panel = RotatedPanel();
    gate.fail = true;
    REQUIRE(!list.PushClip(panel));
    gate.fail = false;
    CHECK(list.ClipZones().IsEmpty());
    REQUIRE(list.TryAddBox({panel, White, 0}));
    CHECK(!list.Boxes()[0].hasClip);
}

} // namespace rocks::ui
