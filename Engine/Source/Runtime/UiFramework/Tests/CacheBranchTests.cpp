#include <Core/Memory/SystemAllocator.h>
#include <TestSupport/Test.h>
#include <UiCore/CacheRoot.h>
#include <UiCore/Element.h>
#include <UiCore/PaintList.h>
#include <UiCore/UiHostServices.h>
#include <UiFramework/Effects/CachePanel.h>
#include <UiFramework/Effects/GlassGroup.h>
#include <UiFramework/Effects/GlassSurface.h>

// 창 cache를 다시 만들 때 바뀌지 않은 CachePanel 가지를 앞 기록에서 옮겨 쓰는 시험이다
// (Docs/Design/UiToolkit 53.10.2절 — UE UInvalidationBox).
//   - 형제만 바뀌면 판 아래 OnPaint를 부르지 않고, 결과는 처음부터 기록한 것과 같다(선·유리·회전
//     clip 값 포함).
//   - 자리·layer·불투명도·전경색·비활성·픽셀 맞춤·clip·내용·매 프레임·지연 중 하나라도 다르면
//     다시 그린다.
//   - 옮긴 뒤에도 내용 색 변경은 그 항목만 다시 기록하고, 겹친 판은 바깥이 다시 그려질 때 저마다
//     판정한다.
//   - 할당이 실패하면 앞 기록이 그대로 남는다.

namespace rocks::ui {

namespace cache_branch_tests_file {

constexpr LinearColor White{1, 1, 1, 1};
constexpr LinearColor Red{1, 0, 0, 1};
constexpr Vec2 WindowSize{200, 200};
constexpr Vec2 ItemSize{40, 20};
constexpr float HalfOpacity = 0.5f;
constexpr float Cosine = 0.8660254f;
constexpr float Sine = 0.5f;

Geometry At(Vec2 origin, Vec2 size) noexcept {
    return Geometry::Root(size, {1, 0, 0, 1, origin.x, origin.y});
}

// 상자·선·유리를 하나씩 그리고 그린 횟수를 세는 요소다.
class BranchProbe final : public Element {
    ROCKS_UI_ELEMENT(BranchProbe, Element)

public:
    explicit BranchProbe(Allocator& allocator) noexcept : Element(allocator) {
    }

    void SetColor(LinearColor color) noexcept {
        color_ = color;
        InvalidatePaint();
    }

    void SetExtraLayers(int32 layers) noexcept {
        extraLayers_ = layers;
        InvalidatePaint();
    }

    Result<void> OnPaint(PaintList& list, int32 layer) const noexcept override {
        ++paints_;
        const Vec2 points[] = {{0, 0}, {10, 5}, {20, 0}};
        if (auto added = list.TryAddBox({GetGeometry(), color_, layer + extraLayers_}); !added) {
            return added;
        }

        if (!rich) {
            return Result<void>::Success();
        }

        if (auto added = list.TryAddLines(GetGeometry(), points, {}, layer); !added) {
            return added;
        }

        return list.TryAddGlass(GetGeometry(), GlassPaint{}, layer);
    }

    usize Paints() const noexcept {
        return paints_;
    }

    bool rich = false;

private:
    LinearColor color_ = White;
    int32 extraLayers_ = 0;
    mutable usize paints_ = 0;
};

// 남은 횟수만큼 할당한 뒤부터 모두 실패하는 allocator다.
class BranchFailingAllocator final : public Allocator {
public:
    explicit BranchFailingAllocator(Allocator& inner) noexcept : inner_(inner) {
    }

    Result<void*> Allocate(usize bytes, usize alignment, uint32 tag = 0) noexcept override {
        if (remaining == 0) {
            return Result<void*>::Failure(ErrorCode::OutOfMemory);
        }

        --remaining;

        return inner_.Allocate(bytes, alignment, tag);
    }

    Result<void> Deallocate(void* address) noexcept override {
        return inner_.Deallocate(address);
    }

    usize remaining = MaxSize;

private:
    Allocator& inner_;
};

template <typename T>
SharedPtr<T> AddTo(Allocator& allocator, Element& parent, Vec2 origin, Vec2 size) noexcept {
    auto made = SharedPtr<T>::TryMake(allocator, allocator);
    if (!made || !parent.TryAddChild(made.Value())) {
        return {};
    }

    made.Value()->SetGeometry(At(origin, size));
    return made.Value();
}

// 루트 아래에 형제 하나와 판을 두고, 판 아래에 내용 둘을 둔다.
struct Scene {
    explicit Scene(Allocator& allocator) noexcept : cache(allocator) {
        auto made = SharedPtr<Element>::TryMake(allocator, allocator);
        if (!made) {
            return;
        }

        root = made.Value();
        root->SetGeometry(At({}, WindowSize));
        sibling = AddTo<BranchProbe>(allocator, *root, {0, 0}, ItemSize);
        holder = AddTo<Element>(allocator, *root, {0, 40}, WindowSize);
        if (!sibling || !holder) {
            return;
        }

        panel = AddTo<CachePanel>(allocator, *holder, {0, 40}, WindowSize);
        if (!panel) {
            return;
        }

        body = AddTo<Element>(allocator, *panel, {0, 40}, WindowSize);
        if (!body) {
            return;
        }

        first = AddTo<BranchProbe>(allocator, *body, {0, 40}, ItemSize);
        second = AddTo<BranchProbe>(allocator, *body, {0, 80}, ItemSize);
        ready = first && second;
    }

    bool Update() noexcept {
        return cache.Update(*root, 0).IsOk();
    }

    // 형제 자리를 옮겨 창 기록을 다시 만들게 한다(판 아래는 그대로다).
    bool MoveSibling() noexcept {
        siblingX += 1;
        sibling->SetGeometry(At({siblingX, 0}, ItemSize));
        return Update();
    }

    usize ContentPaints() const noexcept {
        return first->Paints() + second->Paints();
    }

    CacheRoot cache;
    SharedPtr<Element> root;
    SharedPtr<BranchProbe> sibling;
    SharedPtr<Element> holder;
    SharedPtr<CachePanel> panel;
    SharedPtr<Element> body;
    SharedPtr<BranchProbe> first;
    SharedPtr<BranchProbe> second;
    float siblingX = 0;
    bool ready = false;
};

// 풀 안 번호는 옮긴 순서에 따라 다를 수 있어 값으로 풀어 비교한다.
bool SameRecords(const PaintList& left, const PaintList& right) noexcept {
    if (left.Boxes().Size() != right.Boxes().Size()) {
        return false;
    }

    for (usize i = 0; i < left.Boxes().Size(); ++i) {
        PaintBox a = left.Boxes()[i];
        PaintBox b = right.Boxes()[i];
        if (a.kind != b.kind || a.operation != b.operation || a.pointCount != b.pointCount ||
            a.clipZoneCount != b.clipZoneCount) {
            return false;
        }

        if (a.kind != PaintBoxKind::Box) {
            for (uint32 point = 0; point < a.pointCount; ++point) {
                if (!(left.Points()[a.pointOffset + point].position ==
                      right.Points()[b.pointOffset + point].position)) {
                    return false;
                }
            }
        }

        if (a.operation == PaintOperation::Glass &&
            !(left.Glass()[a.glassIndex] == right.Glass()[b.glassIndex])) {
            return false;
        }

        for (uint32 zone = 0; zone < a.clipZoneCount; ++zone) {
            if (!(left.ClipZones()[a.clipZoneFirst + zone] ==
                  right.ClipZones()[b.clipZoneFirst + zone])) {
                return false;
            }
        }

        a.pointOffset = b.pointOffset = 0;
        a.glassIndex = b.glassIndex = 0;
        a.clipZoneFirst = b.clipZoneFirst = 0;
        if (!(a == b)) {
            return false;
        }
    }

    return true;
}

// 처음부터 기록한 목록과 같은지다. 새 cache가 판의 자리를 가져가므로 장면의 마지막에 부른다(다음
// 기록은 재사용하지 못한다).
bool MatchesFreshRecord(Allocator& allocator, Scene& scene) noexcept {
    CacheRoot fresh(allocator);
    return fresh.Update(*scene.root, 0) && fresh.LastUpdate().reusedBranches == 0 &&
           fresh.HighestLayer() == scene.cache.HighestLayer() &&
           SameRecords(fresh.List(), scene.cache.List());
}

// 형제만 바뀌면 판 아래는 다시 그리지 않는다. 판을 끄면 같은 변경에 내용을 모두 다시 그린다.
TEST(UiFramework_CacheBranchReusedWhenOnlySiblingChanges) {
    SystemAllocator allocator;
    Scene scene(allocator);
    REQUIRE(scene.ready);
    REQUIRE(scene.Update());
    CHECK(scene.cache.LastUpdate().rebuilt);
    CHECK(scene.cache.LastUpdate().reusedBranches == 0);
    CHECK(scene.ContentPaints() == 2);

    for (usize frame = 0; frame < 3; ++frame) {
        REQUIRE(scene.MoveSibling());
        CHECK(scene.cache.LastUpdate().rebuilt);
        CHECK(scene.cache.LastUpdate().reusedBranches == 1);
        // 판·내용 묶음·내용 둘의 본문과 전경이다.
        CHECK(scene.cache.LastUpdate().reusedEntries == 8);
        CHECK(scene.ContentPaints() == 2);
    }

    CHECK(MatchesFreshRecord(allocator, scene));

    scene.panel->SetCanCache(false);
    CHECK(!scene.panel->CanCache());
    REQUIRE(scene.Update());
    const usize before = scene.ContentPaints();
    REQUIRE(scene.MoveSibling());
    CHECK(scene.cache.LastUpdate().reusedBranches == 0);
    CHECK(scene.ContentPaints() == before + 2);
}

// 선·유리 값과 회전 clip zone도 새 목록으로 옮겨진다. 판 앞의 기록 길이가 바뀌어도 맞다.
TEST(UiFramework_CacheBranchMovesPooledValues) {
    SystemAllocator allocator;
    Scene scene(allocator);
    REQUIRE(scene.ready);
    scene.first->rich = true;
    scene.second->rich = true;
    scene.holder->SetGeometry(Geometry::Root({120, 90}, {Cosine, Sine, -Sine, Cosine, 60, 10}));
    scene.holder->SetClipping(ElementClipping::ClipToBounds);
    scene.body->SetClipping(ElementClipping::ClipToBoundsAlways);
    REQUIRE(scene.Update());
    REQUIRE(!scene.cache.List().ClipZones().IsEmpty());

    // 형제가 선과 유리를 더 그려 판의 상자·점·유리 시작 번호가 모두 밀린다.
    scene.sibling->rich = true;
    REQUIRE(scene.MoveSibling());
    CHECK(scene.cache.LastUpdate().reusedBranches == 1);
    CHECK(scene.ContentPaints() == 2);

    // 옮긴 항목은 clip 상태도 갖고 있어 안쪽만 다시 기록해도 같은 자리에 같은 clip으로 그린다.
    scene.second->SetColor(Red);
    REQUIRE(scene.Update());
    CHECK(!scene.cache.LastUpdate().rebuilt);
    CHECK(scene.cache.LastUpdate().paintCalls == 1);
    REQUIRE(scene.MoveSibling());
    CHECK(scene.cache.LastUpdate().reusedBranches == 1);
    CHECK(MatchesFreshRecord(allocator, scene));
}

// 옮긴 뒤의 내용 색 변경은 그 상자 범위만 갱신한다.
TEST(UiFramework_CacheBranchKeepsVertexUpdates) {
    SystemAllocator allocator;
    Scene scene(allocator);
    REQUIRE(scene.ready);
    REQUIRE(scene.Update());
    REQUIRE(scene.MoveSibling());
    CHECK(scene.cache.LastUpdate().reusedBranches == 1);

    const uint64 revision = scene.cache.Revision();
    scene.first->SetColor(Red);
    REQUIRE(scene.Update());
    CHECK(!scene.cache.LastUpdate().rebuilt);
    CHECK(scene.cache.CanUpdateVertices(revision));
    REQUIRE(scene.cache.ChangedRanges().Size() == 1);
    const PaintRange range = scene.cache.ChangedRanges()[0];
    REQUIRE(range.count == 1);
    CHECK(scene.cache.List().Boxes()[range.first].color == Red);
    CHECK(MatchesFreshRecord(allocator, scene));
}

// 물려받는 값이나 내용이 달라지면 그 프레임에는 다시 그리고, 그 다음부터 다시 재사용한다.
TEST(UiFramework_CacheBranchRepaintsWhenInputsChange) {
    SystemAllocator allocator;
    enum class Change : uint8 {
        Position,
        Layer,
        Opacity,
        Foreground,
        Disabled,
        PixelSnap,
        Clip,
        Content,
        ContentLayout
    };
    for (uint8 index = 0; index <= static_cast<uint8>(Change::ContentLayout); ++index) {
        Scene scene(allocator);
        REQUIRE(scene.ready);
        REQUIRE(scene.Update());
        REQUIRE(scene.MoveSibling());
        REQUIRE(scene.cache.LastUpdate().reusedBranches == 1);
        const usize before = scene.ContentPaints();
        switch (static_cast<Change>(index)) {
        case Change::Position:
            scene.panel->SetGeometry(At({5, 40}, WindowSize));
            break;
        case Change::Layer:
            scene.sibling->SetExtraLayers(3);
            break;
        case Change::Opacity:
            REQUIRE(scene.holder->SetRenderOpacity(HalfOpacity));
            break;
        case Change::Foreground:
            REQUIRE(
                scene.holder->SetForegroundColor({ColorSource::Specified, ThemeSlot::White, Red}));
            break;
        case Change::Disabled:
            scene.holder->SetEnabled(false);
            break;
        case Change::PixelSnap:
            scene.holder->SetPixelSnapping(PixelSnapping::Disabled);
            break;
        case Change::Clip:
            scene.holder->SetClipping(ElementClipping::ClipToBounds);
            break;
        case Change::Content:
            scene.first->SetColor(Red);
            break;
        case Change::ContentLayout:
            scene.first->SetGeometry(At({7, 40}, ItemSize));
            break;
        }

        REQUIRE(scene.MoveSibling());
        CHECK(scene.cache.LastUpdate().rebuilt);
        CHECK(scene.cache.LastUpdate().reusedBranches == 0);
        CHECK(scene.ContentPaints() == before + 2);
        REQUIRE(scene.MoveSibling());
        CHECK(scene.cache.LastUpdate().reusedBranches == 1);
        CHECK(scene.ContentPaints() == before + 2);
        CHECK(MatchesFreshRecord(allocator, scene));
    }
}

// 매 프레임 그리는 요소나 지연 그리기 요소가 안에 있으면 재사용하지 않는다. 없어지면 다시 쓴다.
TEST(UiFramework_CacheBranchSkipsVolatileAndDeferredContent) {
    SystemAllocator allocator;
    Scene scene(allocator);
    REQUIRE(scene.ready);
    REQUIRE(scene.Update());

    scene.second->SetVolatile(true);
    for (usize frame = 0; frame < 2; ++frame) {
        REQUIRE(scene.MoveSibling());
        CHECK(scene.cache.LastUpdate().reusedBranches == 0);
    }

    scene.second->SetVolatile(false);
    REQUIRE(scene.MoveSibling());
    REQUIRE(scene.MoveSibling());
    CHECK(scene.cache.LastUpdate().reusedBranches == 1);

    // 조상이 매 프레임이어도 같다.
    scene.holder->SetVolatile(true);
    REQUIRE(scene.MoveSibling());
    REQUIRE(scene.MoveSibling());
    CHECK(scene.cache.LastUpdate().reusedBranches == 0);
    scene.holder->SetVolatile(false);
    REQUIRE(scene.MoveSibling());
    REQUIRE(scene.MoveSibling());
    CHECK(scene.cache.LastUpdate().reusedBranches == 1);

    scene.second->SetPaintDeferral(PaintDeferral::Content);
    for (usize frame = 0; frame < 2; ++frame) {
        REQUIRE(scene.MoveSibling());
        CHECK(scene.cache.LastUpdate().reusedBranches == 0);
    }

    scene.second->SetPaintDeferral(PaintDeferral::None);
    REQUIRE(scene.MoveSibling());
    REQUIRE(scene.MoveSibling());
    CHECK(scene.cache.LastUpdate().reusedBranches == 1);
    CHECK(MatchesFreshRecord(allocator, scene));
}

// 바깥 판이 재사용되면 안쪽 판도 함께 옮겨지고, 바깥만 바뀌면 안쪽은 앞 기록을 쓴다. 옮긴 횟수가
// 여럿이어도 안쪽 자리가 맞다.
TEST(UiFramework_CacheBranchNestedPanelsDecideAlone) {
    SystemAllocator allocator;
    Scene scene(allocator);
    REQUIRE(scene.ready);
    auto inner = AddTo<CachePanel>(allocator, *scene.body, {0, 120}, ItemSize);
    REQUIRE(inner);
    auto leaf = AddTo<BranchProbe>(allocator, *inner, {0, 120}, ItemSize);
    REQUIRE(leaf);
    REQUIRE(scene.Update());
    CHECK(leaf->Paints() == 1);
    REQUIRE(scene.MoveSibling());
    REQUIRE(scene.MoveSibling());
    CHECK(scene.cache.LastUpdate().reusedBranches == 1);

    scene.first->SetGeometry(At({3, 40}, ItemSize));
    const usize before = scene.ContentPaints();
    REQUIRE(scene.Update());
    CHECK(scene.cache.LastUpdate().reusedBranches == 1);
    // 안쪽 판과 잎의 본문·전경이다.
    CHECK(scene.cache.LastUpdate().reusedEntries == 4);
    CHECK(scene.ContentPaints() == before + 2);
    CHECK(leaf->Paints() == 1);
    CHECK(MatchesFreshRecord(allocator, scene));
}

// 판을 없애고 새 판을 넣으면 새 판의 내용을 그린다(주소가 같아도 앞 기록을 쓰지 않는다).
TEST(UiFramework_CacheBranchNewPanelStartsEmpty) {
    SystemAllocator allocator;
    Scene scene(allocator);
    REQUIRE(scene.ready);
    REQUIRE(scene.Update());
    REQUIRE(scene.holder->RemoveChild(*scene.panel));
    scene.panel = {};
    scene.body = {};
    scene.first = {};
    scene.second = {};
    scene.panel = AddTo<CachePanel>(allocator, *scene.holder, {0, 40}, WindowSize);
    REQUIRE(scene.panel);
    scene.first = AddTo<BranchProbe>(allocator, *scene.panel, {0, 40}, ItemSize);
    REQUIRE(scene.first);
    scene.first->SetColor(Red);
    REQUIRE(scene.Update());
    CHECK(scene.cache.LastUpdate().reusedBranches == 0);
    CHECK(scene.first->Paints() == 1);
    CHECK(MatchesFreshRecord(allocator, scene));
}

// 테마를 바꾸거나 Reset하면 앞 기록을 쓰지 않는다.
TEST(UiFramework_CacheBranchDroppedWithRecords) {
    SystemAllocator allocator;
    Scene scene(allocator);
    REQUIRE(scene.ready);
    REQUIRE(scene.Update());
    scene.cache.SetTheme(nullptr, 1);
    REQUIRE(scene.Update());
    CHECK(scene.cache.LastUpdate().reusedBranches == 0);
    CHECK(scene.ContentPaints() == 4);
    scene.cache.Reset();
    REQUIRE(scene.Update());
    CHECK(scene.cache.LastUpdate().reusedBranches == 0);
    CHECK(scene.ContentPaints() == 6);
}

// 다시 만드는 중 몇 번째 할당이 실패해도 앞 기록은 그대로이고, 다음 Update는 맞는 기록을 만든다.
TEST(UiFramework_CacheBranchFailureKeepsPreviousRecord) {
    constexpr usize AttemptLimit = 256;
    SystemAllocator allocator;
    bool succeeded = false;
    usize failures = 0;
    for (usize budget = 0; budget < AttemptLimit && !succeeded; ++budget) {
        BranchFailingAllocator failing(allocator);
        Scene scene(allocator);
        REQUIRE(scene.ready);
        scene.first->rich = true;
        CacheRoot cache(failing);
        REQUIRE(cache.Update(*scene.root, 0));
        const uint64 revision = cache.Revision();
        const usize boxes = cache.List().Boxes().Size();

        scene.sibling->SetGeometry(At({1, 0}, ItemSize));
        failing.remaining = budget;
        succeeded = cache.Update(*scene.root, 0).IsOk();
        failing.remaining = MaxSize;
        if (succeeded) {
            CHECK(cache.LastUpdate().reusedBranches == 1);
        } else {
            ++failures;
            CHECK(cache.Revision() == revision);
            CHECK(cache.List().Boxes().Size() == boxes);
            REQUIRE(cache.Update(*scene.root, 0));
        }

        CHECK(cache.Revision() == revision + 1);
        CacheRoot fresh(allocator);
        REQUIRE(fresh.Update(*scene.root, 0));
        CHECK(SameRecords(fresh.List(), cache.List()));
    }

    CHECK(succeeded);
    CHECK(failures > 0);
}

// 부분 갱신(Refresh)이 조립 중 실패하면 항목 번호가 일부만 새것이다. 다음에 계획이 바뀌어 다시 만들
// 때 그 번호로 가지를 옮기지 않고 처음부터 기록한다.
TEST(UiFramework_CacheBranchRefreshFailureRecordsAgain) {
    constexpr usize AttemptLimit = 256;
    SystemAllocator allocator;
    bool succeeded = false;
    usize failures = 0;
    for (usize budget = 0; budget < AttemptLimit && !succeeded; ++budget) {
        BranchFailingAllocator failing(allocator);
        Scene scene(allocator);
        REQUIRE(scene.ready);
        scene.first->rich = true;
        scene.second->rich = true;
        CacheRoot cache(failing);
        REQUIRE(cache.Update(*scene.root, 0));
        scene.sibling->rich = true;
        scene.sibling->SetColor(Red);
        failing.remaining = budget;
        succeeded = cache.Update(*scene.root, 0).IsOk();
        failing.remaining = MaxSize;
        failures += succeeded ? 0 : 1;

        scene.sibling->SetGeometry(At({1, 0}, ItemSize));
        REQUIRE(cache.Update(*scene.root, 0));
        CacheRoot fresh(allocator);
        REQUIRE(fresh.Update(*scene.root, 0));
        CHECK(SameRecords(fresh.List(), cache.List()));
    }

    CHECK(succeeded);
    CHECK(failures > 0);
}

// 유리가 든 판을 자리 그대로 다른 GlassGroup으로 옮기면 새 그룹 값으로 다시 그린다.
TEST(UiFramework_CacheBranchGlassFollowsNewGroup) {
    SystemAllocator allocator;
    auto host = SharedPtr<UiHostServices>::TryMake(allocator, allocator);
    auto root = SharedPtr<Element>::TryMake(allocator, allocator);
    REQUIRE(host && root);
    root.Value()->SetGeometry(At({}, WindowSize));
    REQUIRE(root.Value()->SetUiHostServices(host.Value()));
    auto before = AddTo<GlassGroup>(allocator, *root.Value(), {}, WindowSize);
    auto after = AddTo<GlassGroup>(allocator, *root.Value(), {}, WindowSize);
    REQUIRE(before && after);
    auto panel = AddTo<CachePanel>(allocator, *before, {}, ItemSize);
    REQUIRE(panel);
    auto glass = AddTo<GlassSurface>(allocator, *panel, {}, ItemSize);
    REQUIRE(glass);
    CacheRoot cache(allocator);
    REQUIRE(cache.Update(*root.Value(), 0));
    REQUIRE(cache.List().Glass().Size() == 1);
    CHECK(cache.List().Glass()[0].group == before->GroupKey());

    REQUIRE(before->RemoveChild(*panel));
    REQUIRE(after->TryAddChild(panel));
    panel->SetGeometry(At({}, ItemSize));
    REQUIRE(cache.Update(*root.Value(), 0));
    REQUIRE(cache.List().Glass().Size() == 1);
    CHECK(cache.List().Glass()[0].group == after->GroupKey());
    (void)root.Value()->SetUiHostServices({});
}

} // namespace cache_branch_tests_file

} // namespace rocks::ui
