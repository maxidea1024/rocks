#include <Core/Memory/SystemAllocator.h>
#include <TestSupport/Test.h>
#include <UiCore/CacheRoot.h>
#include <UiCore/Element.h>
#include <UiCore/PaintList.h>

// 지연 그리기 시험이다(Docs/Design/UiToolkit 48.3절 UC2a — UE QueueDeferredPainting·
// PaintDeferred).
//   - 지연 요소는 자리에서 그리지 않고 창 그리기 끝에 내용 위 layer로, clip 없이 그린다.
//   - 넣은 순서대로 풀고, 풀다가 들어온 지연은 끝에 붙는다.
//   - 상속 상태(불투명도)는 풀 때 조상 사슬로 다시 구한다 — cache 재사용 프레임에도 맞다.
//   - 창 CacheRoot는 지연을 항목으로 기록해 재사용 프레임에도 그린다. 지역 cache는 풀지 않고
//     받는 목록에 넣는다.
//   - 진입 전 목록에 있던 지연은 풀지 않고, 그린 트리 밖 요소는 계약 위반이다.

namespace rocks::ui {

namespace deferred_paint_tests_file {

constexpr LinearColor White{1, 1, 1, 1};
constexpr Vec2 WindowSize{200, 200};
constexpr Vec2 ClipSize{100, 100};
constexpr float HalfOpacity = 0.5f;
constexpr Vec2 MarkOrigin{80, 80};

Geometry At(Vec2 origin, Vec2 size) noexcept {
    return Geometry::Root(size, {1, 0, 0, 1, origin.x, origin.y});
}

Box2<float> Rect(Vec2 min, Vec2 max) noexcept {
    return {min, max};
}

// 자기 geometry 상자 하나를 그리는 요소다.
class DeferredPlainProbe : public Element {
    ROCKS_UI_ELEMENT(DeferredPlainProbe, Element)

public:
    explicit DeferredPlainProbe(Allocator& allocator) noexcept : Element(allocator) {
    }

    Result<void> OnPaint(PaintList& list, int32 layer) const noexcept override {
        return list.TryAddBox({GetGeometry(), White, layer});
    }
};

// 자기 상자를 그리는 지연 요소다.
class DeferredMarkProbe final : public DeferredPlainProbe {
    ROCKS_UI_ELEMENT(DeferredMarkProbe, DeferredPlainProbe)

public:
    explicit DeferredMarkProbe(Allocator& allocator) noexcept : DeferredPlainProbe(allocator) {
        SetPaintDeferred(true);
    }
};

// 자기 하위 트리를 지역 cache로 기록하는 요소다.
class DeferredCacheProbe final : public Element {
    ROCKS_UI_ELEMENT(DeferredCacheProbe, Element)

public:
    explicit DeferredCacheProbe(Allocator& allocator) noexcept
        : Element(allocator), cache_(allocator) {
    }

    const CacheRoot& Cache() const noexcept {
        return cache_;
    }

protected:
    CacheRoot* LocalPaintCache() const noexcept override {
        return &cache_;
    }

private:
    mutable CacheRoot cache_;
};

// 그릴 때 트리 밖 요소를 지연 목록에 넣는 요소다(계약 위반).
class DeferredForeignProbe final : public Element {
    ROCKS_UI_ELEMENT(DeferredForeignProbe, Element)

public:
    explicit DeferredForeignProbe(Allocator& allocator) noexcept : Element(allocator) {
    }

    void SetForeign(const Element& foreign) noexcept {
        foreign_ = &foreign;
    }

    Result<void> OnPaint(PaintList& list, int32) const noexcept override {
        return list.QueueDeferredPaint(*foreign_);
    }

private:
    const Element* foreign_ = nullptr;
};

template <typename T>
SharedPtr<T> AddTo(Allocator& allocator, Element& parent, const Geometry& geometry) noexcept {
    auto made = SharedPtr<T>::TryMake(allocator, allocator);
    if (!made || !parent.TryAddChild(made.Value())) {
        return {};
    }

    made.Value()->SetGeometry(geometry);
    return made.Value();
}

// 목록에서 geometry 크기가 size인 상자의 색인이다(없으면 MaxSize).
usize BoxOfSize(const PaintList& list, Vec2 size) noexcept {
    const auto boxes = list.Boxes();
    for (usize i = 0; i < boxes.Size(); ++i) {
        if (boxes[i].geometry.size == size) {
            return i;
        }
    }

    return MaxSize;
}

// 창(200) → scroll(0..100, 자름) → 앞 상자 A(0..100) → 지연 D(80..140) → 뒤 상자 B(10..30)이다.
struct DeferredBench {
    bool Build() noexcept {
        auto window = SharedPtr<Element>::TryMake(allocator, allocator);
        if (!window) {
            return false;
        }

        root = window.Value();
        root->SetGeometry(Geometry::Root(WindowSize, {}));
        scroll = AddTo<Element>(allocator, *root, At({0, 0}, ClipSize));
        if (!scroll) {
            return false;
        }

        scroll->SetClipping(ElementClipping::ClipToBounds);
        front = AddTo<DeferredPlainProbe>(allocator, *scroll, At({0, 0}, ClipSize));
        deferred = AddTo<DeferredMarkProbe>(allocator, *scroll, At(MarkOrigin, MarkSize));
        back = AddTo<DeferredPlainProbe>(allocator, *scroll, At({10, 10}, BackSize));
        return front && deferred && back;
    }

    static constexpr Vec2 MarkSize{60, 60};
    static constexpr Vec2 BackSize{20, 20};
    SystemAllocator allocator;
    SharedPtr<Element> root;
    SharedPtr<Element> scroll;
    SharedPtr<DeferredPlainProbe> front;
    SharedPtr<DeferredMarkProbe> deferred;
    SharedPtr<DeferredPlainProbe> back;
};

// 지연 요소는 뒤 형제보다 나중에, 내용 최고 layer 위에, scroll clip 없이 그려진다. 풀고 나면
// 대기열은 빈다.
TEST(UiCore_DeferredPaintDrawsAboveTheWindowWithoutClip) {
    DeferredBench bench;
    REQUIRE(bench.Build());
    CHECK(bench.deferred->IsPaintDeferred());
    PaintList list(bench.allocator);
    REQUIRE(bench.root->Paint(list, 0));
    REQUIRE(list.Boxes().Size() == 3);
    const usize mark = BoxOfSize(list, DeferredBench::MarkSize);
    REQUIRE(mark == 2);
    const PaintBox& box = list.Boxes()[mark];
    CHECK(!box.hasClip);
    CHECK(box.geometry.render.Apply({0, 0}) == MarkOrigin);
    CHECK(box.layer > list.Boxes()[0].layer);
    CHECK(box.layer > list.Boxes()[1].layer);
    CHECK(list.Boxes()[BoxOfSize(list, DeferredBench::BackSize)].hasClip);
    CHECK(list.DeferredPaints().IsEmpty());
}

// 넣은 순서대로 풀고, 지연 안의 지연은 같은 풀기의 끝에 붙는다(그리기 순서 D1, D3, D2).
TEST(UiCore_DeferredPaintKeepsQueueOrderAndNestsAtTheEnd) {
    SystemAllocator allocator;
    auto window = SharedPtr<Element>::TryMake(allocator, allocator);
    REQUIRE(window);
    SharedPtr<Element> root = window.Value();
    root->SetGeometry(Geometry::Root(WindowSize, {}));
    constexpr Vec2 FirstSize{50, 50};
    constexpr Vec2 NestedSize{30, 30};
    constexpr Vec2 ThirdSize{40, 40};
    auto first = AddTo<DeferredMarkProbe>(allocator, *root, At({0, 0}, FirstSize));
    REQUIRE(first);
    auto nested = AddTo<DeferredMarkProbe>(allocator, *first, At({10, 10}, NestedSize));
    auto third = AddTo<DeferredMarkProbe>(allocator, *root, At({60, 0}, ThirdSize));
    REQUIRE(nested && third);

    PaintList list(allocator);
    REQUIRE(root->Paint(list, 0));
    REQUIRE(list.Boxes().Size() == 3);
    CHECK(list.Boxes()[0].geometry.size == FirstSize);
    CHECK(list.Boxes()[1].geometry.size == ThirdSize);
    CHECK(list.Boxes()[2].geometry.size == NestedSize);
    CHECK(list.Boxes()[1].layer > list.Boxes()[0].layer);
    CHECK(list.Boxes()[2].layer > list.Boxes()[1].layer);
}

// 풀 때 상속 상태를 조상 사슬로 구한다 — 반투명 조상 아래 지연 요소는 그 불투명도로 그려진다.
TEST(UiCore_DeferredPaintInheritsTheAncestorOpacity) {
    DeferredBench bench;
    REQUIRE(bench.Build());
    REQUIRE(bench.scroll->SetRenderOpacity(HalfOpacity));
    PaintList list(bench.allocator);
    REQUIRE(bench.root->Paint(list, 0));
    const usize mark = BoxOfSize(list, DeferredBench::MarkSize);
    REQUIRE(mark != MaxSize);
    CHECK(list.Boxes()[mark].color.a == HalfOpacity);
}

// 창 CacheRoot는 지연을 내용 위 항목으로 기록한다. 재사용 프레임에도 그대로 있고, 조상
// 불투명도만 바뀐 부분 재기록도 지연 상자에 새 값을 준다. 지연 요소를 떼면 다음 판에 없다.
TEST(UiCore_CacheRootKeepsDeferredPaintAcrossFrames) {
    DeferredBench bench;
    REQUIRE(bench.Build());
    CacheRoot cache(bench.allocator);
    REQUIRE(cache.Update(*bench.root, 0));
    const auto markIn = [&]() noexcept -> const PaintBox* {
        const usize mark = BoxOfSize(cache.List(), DeferredBench::MarkSize);
        return mark == cache.List().Boxes().Size() - 1 ? &cache.List().Boxes()[mark] : nullptr;
    };
    const PaintBox* box = markIn();
    REQUIRE(box);
    CHECK(!box->hasClip);
    CHECK(box->layer > cache.List().Boxes()[0].layer);
    CHECK(cache.HighestLayer() == box->layer);

    REQUIRE(cache.Update(*bench.root, 0));
    CHECK(!cache.LastUpdate().rebuilt);
    REQUIRE(markIn());

    REQUIRE(bench.scroll->SetRenderOpacity(HalfOpacity));
    REQUIRE(cache.Update(*bench.root, 0));
    CHECK(!cache.LastUpdate().rebuilt);
    box = markIn();
    REQUIRE(box);
    CHECK(box->color.a == HalfOpacity);

    REQUIRE(bench.scroll->RemoveChild(*bench.deferred));
    REQUIRE(cache.Update(*bench.root, 0));
    CHECK(BoxOfSize(cache.List(), DeferredBench::MarkSize) == MaxSize);
}

// 지역 cache는 지연을 풀지 않는다. 기록을 붙인 뒤 지연 요소를 받는 목록에 넣으므로 cache를
// 재사용하는 프레임에도 창 끝에 그려진다.
TEST(UiCore_LocalPaintCacheHandsDeferredPaintToTheReceiver) {
    SystemAllocator allocator;
    auto window = SharedPtr<Element>::TryMake(allocator, allocator);
    REQUIRE(window);
    SharedPtr<Element> root = window.Value();
    root->SetGeometry(Geometry::Root(WindowSize, {}));
    auto cached = AddTo<DeferredCacheProbe>(allocator, *root, At({0, 0}, ClipSize));
    REQUIRE(cached);
    cached->SetClipping(ElementClipping::ClipToBounds);
    auto plain = AddTo<DeferredPlainProbe>(allocator, *cached, At({0, 0}, ClipSize));
    auto mark =
        AddTo<DeferredMarkProbe>(allocator, *cached, At(MarkOrigin, DeferredBench::MarkSize));
    REQUIRE(plain && mark);

    for (int frame = 0; frame < 2; ++frame) {
        PaintList list(allocator);
        REQUIRE(root->Paint(list, 0));
        REQUIRE(list.Boxes().Size() == 2);
        CHECK(list.Boxes()[0].geometry.size == ClipSize);
        CHECK(list.Boxes()[1].geometry.size == DeferredBench::MarkSize);
        CHECK(!list.Boxes()[1].hasClip);
        CHECK(list.Boxes()[1].layer > list.Boxes()[0].layer);
        CHECK(cached->Cache().List().DeferredPaints().IsEmpty());
        CHECK(frame == 0 || !cached->Cache().LastUpdate().rebuilt);
    }
}

// 진입 전에 목록에 있던 지연 항목은 이 그리기가 풀지 않는다(UE BeginDeferredGroup). 그리는
// 트리 밖 요소를 그리기 중에 넣으면 InvalidArgument다.
TEST(UiCore_DeferredPaintResolvesOnlyItsOwnTree) {
    DeferredBench bench;
    REQUIRE(bench.Build());
    auto outside = SharedPtr<DeferredPlainProbe>::TryMake(bench.allocator, bench.allocator);
    REQUIRE(outside);
    PaintList list(bench.allocator);
    REQUIRE(list.QueueDeferredPaint(*outside.Value()));
    REQUIRE(bench.root->Paint(list, 0));
    REQUIRE(list.DeferredPaints().Size() == 1);
    CHECK(list.DeferredPaints()[0] == outside.Value().Get());
    CHECK(list.Boxes().Size() == 3);

    auto foreign = AddTo<DeferredForeignProbe>(bench.allocator, *bench.root, At({0, 0}, ClipSize));
    REQUIRE(foreign);
    foreign->SetForeign(*outside.Value());
    PaintList broken(bench.allocator);
    auto painted = bench.root->Paint(broken, 0);
    REQUIRE(!painted);
    CHECK(painted.Error() == ErrorCode::InvalidArgument);
}

// 지연 요소 수는 하위 트리 단위로 센다 — 붙이기·떼기·표시 바꾸기를 따른다.
// 지역 cache 주인은 그 수로 지연 요소를 찾으므로, 떼면 빠지고 다른 가지 아래로 다시 붙이면 다시
// 그려진다.
TEST(UiCore_DeferredCountFollowsTheSubtree) {
    SystemAllocator allocator;
    auto window = SharedPtr<Element>::TryMake(allocator, allocator);
    REQUIRE(window);
    SharedPtr<Element> root = window.Value();
    root->SetGeometry(Geometry::Root(WindowSize, {}));
    auto cached = AddTo<DeferredCacheProbe>(allocator, *root, At({0, 0}, ClipSize));
    REQUIRE(cached);
    auto branch = AddTo<Element>(allocator, *cached, At({0, 0}, ClipSize));
    REQUIRE(branch);
    auto mark =
        AddTo<DeferredMarkProbe>(allocator, *branch, At(MarkOrigin, DeferredBench::MarkSize));
    REQUIRE(mark);
    const auto paintedMarks = [&]() noexcept -> usize {
        PaintList list(allocator);
        return root->Paint(list, 0) ? list.Boxes().Size() : MaxSize;
    };

    CHECK(paintedMarks() == 1);
    REQUIRE(branch->RemoveChild(*mark));
    CHECK(paintedMarks() == 0);
    auto other = AddTo<Element>(allocator, *cached, At({0, 0}, ClipSize));
    REQUIRE(other);
    REQUIRE(other->TryAddChild(mark));
    CHECK(paintedMarks() == 1);
    mark->SetVisibility(Visibility::Collapsed);
    CHECK(paintedMarks() == 0);
}

} // namespace deferred_paint_tests_file

} // namespace rocks::ui
