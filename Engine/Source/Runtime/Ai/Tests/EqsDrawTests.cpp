#include "../Private/Debugger/EqsItemMarks.h"
#include "EqsDrawTestSupport.h"

#include <Ai/Eqs/EqsDrawComponent.generated.h>
#include <Ai/Eqs/EqsDrawComponent.h>
#include <Ai/Eqs/Items/EnvQueryItemTypePoint.h>
#include <TestSupport/Test.h>

// EQS item의 표시와 그것을 그리는 component의 시험이다(Docs/Design/AiRuntime 16.3절).
namespace rocks::eqs_test::draw_file {

namespace {

constexpr const char* TooManyItems =
    "Query [{Query}] has {Count} items; only the first {Limit} are drawn";
constexpr double ItemSpacing = 100.0;

using RecordRef = SharedPtr<const EnvQueryRecord>;

// 질의를 돌리지 않고 기록을 만든다.
struct RecordMaker {
    // 거르기 시험이 하나인 질의다.
    RecordMaker() noexcept {
        const ObjectHandle asset = scene.Query(540, "Cover");
        const Vec3d point;
        const ObjectHandle option =
            scene.AddOption(asset, scene.Points(asset, Span<const Vec3d>(&point, 1)));
        const float value = 0.0f;
        (void)scene.AddTest(asset, option, EnvTestPurpose::FilterAndScore,
                            Span<const float>(&value, 1));
        if (auto built = scene.BuildQuery(asset)) {
            query = Move(built.Value());
        }
    }

    // 유효한 item의 점수와 걸러진 item의 수로 만든다. item은 x축에 ItemSpacing마다 있다.
    RecordRef Make(Span<const float> scores, usize failed = 0, usize testsRun = 1,
                   bool singleResult = false) noexcept {
        auto made = SharedPtr<EnvQueryRecord>::TryMake(allocator, allocator, query);
        if (!made) {
            return {};
        }

        EnvQueryRecord& record = *made.Value();
        const EnvQueryItemTypePoint& type = EnvQueryItemTypePoint::Get();
        const usize count = scores.Size() + failed;
        const usize stride = type.ValueSize();
        if (!record.rawData.TryResize(count * stride) || !record.items.TryReserve(count)) {
            return {};
        }

        for (usize item = 0; item < count; ++item) {
            const usize offset = item * stride;
            EnvQueryItemTypePoint::SetValue(record.rawData.Data() + offset,
                                            NavLocation{At(item), InvalidNavPolyRef});
            EnvQueryRecord::Item entry;
            entry.dataOffset = static_cast<int32>(offset);
            if (item < scores.Size()) {
                entry.score = scores[item];
            } else {
                entry.failedTest = 0;
            }

            (void)record.items.TryPushBack(entry);
        }

        record.itemType = &type;
        record.validCount = scores.Size();
        record.testsRun = testsRun;
        record.singleResult = singleResult;
        record.mode = singleResult ? EnvQueryRunMode::SingleResult : EnvQueryRunMode::AllMatching;
        return Move(made.Value());
    }

    static Vec3d At(usize item) noexcept {
        return Vec3d(static_cast<double>(item) * ItemSpacing, 0.0, 0.0);
    }

    SystemAllocator allocator;
    EqsScene scene;
    SharedPtr<const EnvQueryTemplate> query;
};

struct DrawScene {
    explicit DrawScene(WorldKind kind = WorldKind::Game) noexcept : world(kind) {
        if (!records.query || !world.world) {
            return;
        }

        auto spawned = world.world->SpawnActor<Actor>();
        if (!spawned) {
            return;
        }

        actor = spawned.Value();
        auto rooted = world.world->AddComponent<SceneComponent>(actor);
        auto added = world.world->AddComponent<EqsDrawComponent>(actor);
        ready = rooted && added;
        if (ready) {
            root = rooted.Value();
            component = added.Value();
        }
    }

    template <class Function>
    void OnDraw(Function&& function) noexcept {
        CHECK(world.world->With<EqsDrawComponent>(component, Forward<Function>(function)));
    }

    void Show(const RecordRef& record, const EqsDrawStyle& style = {}) noexcept {
        OnDraw([&](EqsDrawComponent& draw) noexcept { draw.Show(record, style); });
    }

    // 기록은 World보다 오래 산다.
    RecordMaker records;
    DrawWorld world;
    ObjectHandle actor;
    ObjectHandle root;
    ObjectHandle component;
    bool ready = false;
};

StringView LabelOf(const detail::EqsItemMarks& marks, usize item,
                   FixedStringBuilder& out) noexcept {
    out.Clear();
    marks.AppendLabel(item, out);
    return out.View();
}

} // namespace

TEST(EqsMarks_ItemsWithoutScoresHaveNoLabel) {
    RecordMaker records;
    REQUIRE(records.query);
    const float scores[] = {0.0f, 0.0f};
    const RecordRef record = records.Make(Span<const float>(scores), 0, 0);
    REQUIRE(record);
    const detail::EqsItemMarks marks(*record);
    char buffer[64];
    FixedStringBuilder text(buffer);
    CHECK(LabelOf(marks, 0, text).IsEmpty());
    CHECK(marks.ColorOf(0) == Color(124, 255, 255));
    CHECK(marks.IsHighlighted(0, EqsHighlightMode::All));
    CHECK(!marks.IsHighlighted(0, EqsHighlightMode::Best25Pct));
}

TEST(EqsMarks_HighlightsTheBestScores) {
    RecordMaker records;
    REQUIRE(records.query);
    const float scores[] = {10.0f, 9.5f, 9.4f, 7.5f, 7.4f};
    const RecordRef record = records.Make(Span<const float>(scores), 1);
    REQUIRE(record);
    const detail::EqsItemMarks marks(*record);
    const bool best5[] = {true, true, false, false, false, false};
    const bool best25[] = {true, true, true, true, false, false};
    for (usize item = 0; item < 6; ++item) {
        CHECK(marks.IsHighlighted(item, EqsHighlightMode::All));
        CHECK(marks.IsHighlighted(item, EqsHighlightMode::Best5Pct) == best5[item]);
        CHECK(marks.IsHighlighted(item, EqsHighlightMode::Best25Pct) == best25[item]);
    }

    // 고른 item은 점수가 낮아도 크다. 점수가 모두 음수여도 가장 높은 것은 크다.
    const float picked[] = {1.0f, 10.0f};
    const RecordRef single = records.Make(Span<const float>(picked), 0, 1, true);
    const float negative[] = {-1.0f, -2.0f};
    const RecordRef below = records.Make(Span<const float>(negative));
    REQUIRE(single && below);
    CHECK(detail::EqsItemMarks(*single).IsHighlighted(0, EqsHighlightMode::Best5Pct));
    CHECK(detail::EqsItemMarks(*below).IsHighlighted(0, EqsHighlightMode::Best5Pct));
    CHECK(!detail::EqsItemMarks(*below).IsHighlighted(1, EqsHighlightMode::Best5Pct));
}

#if ROCKS_DEBUG_DRAWING

TEST(EqsDraw_DrawsItemsAndLabels) {
    DrawScene s;
    REQUIRE(s.ready);
    CHECK(s.world.SphereCount() == 0 && s.world.LabelCount() == 0);
    const float scores[] = {1.0f, 0.5f};
    s.Show(s.records.Make(Span<const float>(scores), 1));
    CHECK(s.world.SphereCount() == 3);
    for (usize item = 0; item < 3; ++item) {
        CHECK(Near(RadiusAt(s.world.Drawn(), RecordMaker::At(item)), LargeRadius));
    }

    CHECK(s.world.LabelCount() == 3);
    CHECK(s.world.HasLabel("1.00") && s.world.HasLabel("0.50"));

    s.Show(s.records.Make(Span<const float>(scores), 1),
           EqsDrawStyle{.highlightMode = EqsHighlightMode::Best5Pct,
                        .drawLabels = false,
                        .drawFailedItems = false});
    CHECK(s.world.SphereCount() == 2 && s.world.LabelCount() == 0);
    CHECK(Near(RadiusAt(s.world.Drawn(), RecordMaker::At(0)), LargeRadius));
    CHECK(Near(RadiusAt(s.world.Drawn(), RecordMaker::At(1)), SmallRadius));

    s.OnDraw([](EqsDrawComponent& draw) noexcept { draw.Clear(); });
    CHECK(s.world.SphereCount() == 0);
}

// 편집 World에서는 주인 Actor를 고른 동안만 그린다. 어느 component에 표시가 있어도 고른 것이다.
TEST(EqsDraw_FollowsTheEditorSelection) {
    DrawScene s(WorldKind::Editor);
    REQUIRE(s.ready);
    const float scores[] = {1.0f};
    const RecordRef record = s.records.Make(Span<const float>(scores));
    s.Show(record);
    CHECK(s.world.SphereCount() == 0 && s.world.LabelCount() == 0);
    s.world.Select(s.root, true);
    CHECK(s.world.SphereCount() == 1 && s.world.LabelCount() == 1);
    s.world.Select(s.root, false);
    CHECK(s.world.SphereCount() == 0);

    s.Show(record, EqsDrawStyle{.drawUnselected = true});
    CHECK(s.world.SphereCount() == 1);
    s.Show(record);
    s.OnDraw([](EqsDrawComponent& draw) noexcept { draw.drawOnlyWhenSelected = false; });
    CHECK(s.world.SphereCount() == 1);
}

TEST(EqsDraw_HidesWithTheComponentAndActor) {
    DrawScene s;
    REQUIRE(s.ready);
    const float scores[] = {1.0f};
    s.Show(s.records.Make(Span<const float>(scores)));
    s.OnDraw([](EqsDrawComponent& draw) noexcept { draw.SetVisibility(false); });
    CHECK(s.world.SphereCount() == 0 && s.world.LabelCount() == 0);
    s.OnDraw([](EqsDrawComponent& draw) noexcept { draw.SetVisibility(true); });
    CHECK(s.world.SphereCount() == 1);
    REQUIRE(s.world.world->With<Actor>(
        s.actor, [](Actor& actor) noexcept { (void)actor.SetActorHiddenInGame(true); }));
    CHECK(s.world.SphereCount() == 0);

    // 없앤 component는 공급자 목록에 남지 않는다.
    REQUIRE(s.world.world->DestroyActor(s.actor));
    s.world.Frame();
    CHECK(s.world.SphereCount() == 0 && s.world.LabelCount() == 0);
}

// 상한을 넘으면 앞의 것만 그리고 기록마다 한 번 알린다.
TEST(EqsDraw_LimitsItems) {
    ai_bt_test::TreeLogs logs;
    LogInstallScope installed(logs.logs);
    DrawScene s;
    REQUIRE(s.ready);
    Array<float> scores(s.records.allocator);
    REQUIRE(scores.TryResize(EqsDrawComponent::MaxDrawnItems));
    for (float& score : scores) {
        score = 1.0f;
    }

    s.Show(s.records.Make(scores.View()));
    CHECK(s.world.SphereCount() == EqsDrawComponent::MaxDrawnItems);
    CHECK(logs.Count(LogLevel::Warning, TooManyItems) == 0);
    const RecordRef over = s.records.Make(scores.View(), 1);
    s.Show(over);
    CHECK(s.world.SphereCount() == EqsDrawComponent::MaxDrawnItems);
    CHECK(s.world.SphereCount() == EqsDrawComponent::MaxDrawnItems);
    s.Show(over);
    CHECK(s.world.SphereCount() == EqsDrawComponent::MaxDrawnItems);
    CHECK(logs.Count(LogLevel::Warning, TooManyItems) == 1);
}

#endif

} // namespace rocks::eqs_test::draw_file
