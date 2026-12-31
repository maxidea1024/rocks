#include "EqsDebuggerCategory.h"

#include "DebuggerObjects.h"
#include "EqsItemMarks.h"

#include <Ai/AiSystemSwitch.h>
#include <Ai/Eqs/EnvQueryDescribeContext.h>
#include <Ai/Eqs/EnvQueryManager.h>
#include <Ai/Eqs/EnvQueryRuntimeGenerator.h>
#include <Ai/Eqs/EnvQueryRuntimeTest.h>
#include <Ai/Eqs/EnvQueryTemplate.h>
#include <Ai/Eqs/EnvQueryTypes.h>
#include <Core/Math/Color.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/Vector3.h>
#include <Core/Text/StringBuilder.h>
#include <Core/Text/StringView.h>
#include <GameplayDebugger/GameplayDebuggerContext.h>
#include <GameplayDebugger/GameplayDebuggerReport.h>
#include <World/World.h>

namespace rocks::detail {

namespace {

constexpr usize MaxListedQueries = 5;
constexpr usize MaxDrawnItems = 2048;
constexpr usize MaxTableRows = 10;

// EqsDebuggerCategory::Keys의 차례다.
constexpr usize CycleKey = 0;
constexpr usize DetailsKey = 1;

constexpr usize DescriptionBytes = 512;
// 표의 첫 열에 들어가는 글자 수다. 넘으면 "..."로 줄인다.
constexpr usize ItemTextBytes = 40;
constexpr usize ItemLabelBytes = 256;

constexpr float ItemRadius = 30.0f;
// item의 점을 덮는다.
constexpr float LookedAtRadius = 33.0f;
constexpr float LookedAtLength = 100.0f;
constexpr Vec3d LookedAtDirection(0.0, 0.0, 1.0);

constexpr float ScoreColumn = 312.0f;
constexpr float TestColumn = 362.0f;
constexpr float TestColumnWidth = 100.0f;
constexpr float ScoreBarWidth = 48.0f;

// 이보다 작은 점수는 0으로 본다(UE FMath::IsNearlyZero).
constexpr float SmallestScore = 1.0e-8f;

constexpr Color UnselectedColor(128, 128, 128);
constexpr Color DetailColor(173, 216, 230);
constexpr Color DimScoreColor(0, 96, 0);
constexpr Color ValueColor(192, 192, 192);
constexpr Color DimValueColor(96, 96, 96);
constexpr Color OddRow(0, 0, 0, 153);
constexpr Color EvenRow(0, 0, 102, 102);
constexpr Color LookedAtRow(51, 51, 0, 102);

StringView ModeText(EnvQueryRunMode mode) noexcept {
    switch (mode) {
    case EnvQueryRunMode::SingleResult:
        return "the best item";
    case EnvQueryRunMode::RandomBest5Pct:
        return "a random item of the best 5%";
    case EnvQueryRunMode::RandomBest25Pct:
        return "a random item of the best 25%";
    case EnvQueryRunMode::AllMatching:
        break;
    }

    return "all matching items";
}

// "제목 (세부)"를 붙인다.
void AddTest(World& world, const EnvQueryRecord& record, usize test,
             GameplayDebuggerLine& line) noexcept {
    const EnvQueryDescribeContext context{.world = world, .names = record.query->Names()};
    char titleBuffer[DescriptionBytes];
    FixedStringBuilder title(titleBuffer);
    record.Test(test).DescribeTo(context, title);
    char detailBuffer[DescriptionBytes];
    FixedStringBuilder details(detailBuffer);
    record.Test(test).DescribeDetailsTo(context, details);
    line.Value(title.View())
        .Colored(DetailColor, " (")
        .Colored(DetailColor, details.View())
        .Colored(DetailColor, ")");
}

// 시험이 낸 값이다. 길이 없을 때의 큰 수는 값이 아니다.
void AddTestValue(Optional<float> value, Color color, GameplayDebuggerLine& line) noexcept {
    if (!value.HasValue() || value.Value() >= EnvQueryBigNumber) {
        line.Colored(color, "none");
    } else if (value.Value() == EnvQuerySkippedItemValue) {
        line.Colored(color, "SKIP");
    } else {
        line.Colored(color, value.Value());
    }
}

// 표의 첫 열에 맞게 줄인 글이다. 글자 중간에서 자르지 않는다.
void AddItemText(StringView text, GameplayDebuggerLine& line) noexcept {
    if (text.ByteCount() <= ItemTextBytes) {
        line.Text(text);
        return;
    }

    usize bytes = ItemTextBytes;
    while (bytes > 0 && (static_cast<uint8>(text.Data()[bytes]) & 0xc0u) == 0x80u) {
        --bytes;
    }

    line.Text(text.SliceBytes(0, bytes)).Text("...");
}

float TotalScore(const EnvQueryRecord& record, usize item) noexcept {
    float total = 0.0f;
    for (usize test = 0; test < record.TestCount(); ++test) {
        total += record.Score(item, test);
    }

    return total;
}

// 표에 놓는 item이다. 점수가 모두 0인 시험은 열을 두지 않는다.
struct TableRows {
    TableRows(const EnvQueryRecord& record, Optional<usize> lookedAt) noexcept
        : count(math::Min(record.validCount, MaxTableRows)) {
        for (usize row = 0; row < count; ++row) {
            items[row] = row;
        }

        if (lookedAt.HasValue() && lookedAt.Value() >= count &&
            lookedAt.Value() < record.validCount) {
            items[count - 1] = lookedAt.Value();
        }

        for (const usize item : Shown()) {
            highest = math::Max(highest, TotalScore(record, item));
        }
    }

    Span<const usize> Shown() const noexcept {
        return Span<const usize>(items, count);
    }

    bool Uses(const EnvQueryRecord& record, usize test) const noexcept {
        for (const usize item : Shown()) {
            if (record.Score(item, test) != 0.0f) {
                return true;
            }
        }

        return false;
    }

    usize items[MaxTableRows] = {};
    usize count = 0;
    float highest = 0.0f;
};

void AddRow(World& world, const EnvQueryRecord& record, const TableRows& rows, usize item,
            GameplayDebuggerLine& line) noexcept {
    char buffer[DescriptionBytes];
    FixedStringBuilder text(buffer);
    text.AppendFormat("[{}] ", item);
    record.DescribeItem(world, item, text);
    AddItemText(text.View(), line);
    const float total = TotalScore(record, item);
    line.At(ScoreColumn)
        .Value(total)
        .Bar(ScoreColumn, ScoreBarWidth, rows.highest > 0.0f ? total / rows.highest : 0.0f,
             Color::Yellow());
    float x = TestColumn;
    for (usize test = 0; test < record.TestCount(); ++test) {
        if (!rows.Uses(record, test)) {
            continue;
        }

        const float score = record.Score(item, test);
        const bool dim = math::Abs(score) <= SmallestScore;
        line.At(x).Colored(dim ? DimScoreColor : Color::Green(), score).Text(" ");
        AddTestValue(record.Value(item, test), dim ? DimValueColor : ValueColor, line);
        x += TestColumnWidth;
    }
}

} // namespace

EqsDebuggerCategory::EqsDebuggerCategory(Allocator& allocator) noexcept : records_(allocator) {
}

Span<const GameplayDebuggerKey> EqsDebuggerCategory::Keys() noexcept {
    static constexpr GameplayDebuggerKey keys[] = {
        {.key = input::Key::NumpadMultiply, .help = "Show the next query"},
        {.key = input::Key::NumpadDivide, .help = "Show or hide the table of items"}};
    return Span<const GameplayDebuggerKey>(keys);
}

void EqsDebuggerCategory::Collect(const GameplayDebuggerContext& context,
                                  GameplayDebuggerReport& out) noexcept {
    World& world = context.world;
    // 목록이 없을 때 누른 키는 버린다. 나중에 목록이 생겨도 한꺼번에 넘어가지 않는다.
    const usize steps = steps_;
    steps_ = 0;
    const auto* const manager = FindActiveAiSubsystem<EnvQueryManager>(world);
    if (manager == nullptr) {
        out.Line().Text("Query manager: ").Value("none");
        return;
    }

    if (!manager->RecordsQueries()) {
        out.Line().Text("Queries are not recorded: ").Value("ai.eqs.recorded_queries is 0");
        return;
    }

    if (auto gathered = Gather(world, *manager, context.target); !gathered) {
        records_.Clear();
        out.Line().Colored(Color::Red(), "Not enough memory to list the queries");
        return;
    }

    GameplayDebuggerLine header = out.Line();
    header.Text("Queries: ").Value(records_.Size());
    if (records_.IsEmpty()) {
        return;
    }

    if (records_.Size() > 1) {
        header.Text(", press ").Value("[NumpadMultiply]").Text(" to cycle");
    }

    const usize shown = PickShown(steps);
    for (usize index = 0; index < records_.Size(); ++index) {
        const EnvQueryRecord& record = *records_[index];
        const Color color = index == shown ? Color::Green() : UnselectedColor;
        out.Line()
            .Colored(color, "[")
            .Colored(color, record.queryId)
            .Colored(color, "] ")
            .Colored(color, record.query->Name());
    }

    const EnvQueryRecord& record = *records_[shown];
    out.Line();
    out.Line()
        .Text("Finished: ")
        .Value(record.time)
        .Text(" (")
        .Value(world.Clock().GameTimeSeconds() - record.time)
        .Text(" s ago), picks ")
        .Value(ModeText(record.mode));
    GameplayDebuggerLine options = out.Line();
    options.Text("Options: ");
    const Span<const EnvQueryTemplate::Option> all = record.query->Options();
    for (usize index = 0; index < all.Size(); ++index) {
        const EnvQueryRuntimeGenerator& generator = *all[index].generator;
        const StringView name =
            generator.OptionName().IsEmpty() ? generator.NodeName() : generator.OptionName();
        options.Text("[")
            .Colored(index == record.option ? Color::Green() : Color::White(), name)
            .Text("] ");
    }

    const Optional<usize> lookedAt = DrawItems(context, record, out);
    if (lookedAt.HasValue()) {
        AddLookedAt(world, record, lookedAt.Value(), out);
    }

    out.Line()
        .Text("Details: ")
        .Value(showsDetails_ ? "on" : "off")
        .Text(", press ")
        .Value("[NumpadDivide]")
        .Text(" to toggle");
    if (showsDetails_) {
        AddTable(world, record, lookedAt, out);
    }

    records_.Clear();
}

Result<void> EqsDebuggerCategory::Gather(World& world, const EnvQueryManager& manager,
                                         ObjectHandle target) noexcept {
    records_.Clear();
    auto gathered = manager.RecordsOf(target, records_);
    const ObjectHandle controller = ControllerOf(world, target);
    if (gathered && !controller.IsNull()) {
        gathered = manager.RecordsOf(controller, records_);
    }

    if (!gathered) {
        return gathered;
    }

    using Record = SharedPtr<const EnvQueryRecord>;
    records_.Sort([](const Record& a, const Record& b) noexcept {
        return a->time != b->time ? a->time > b->time : a->queryId > b->queryId;
    });
    if (records_.Size() > MaxListedQueries) {
        // 보고 있는 질의는 오래돼도 남긴다.
        for (usize index = MaxListedQueries; index < records_.Size(); ++index) {
            if (IsShown(*records_[index])) {
                records_[MaxListedQueries - 1] = records_[index];
                break;
            }
        }

        (void)records_.TryResize(MaxListedQueries);
    }

    bool isKept = false;
    for (const Record& record : records_) {
        isKept = isKept || IsShown(*record);
    }

    if (!isKept && !records_.IsEmpty()) {
        Show(*records_[0]);
    }

    // 결과가 새로 와도 목록의 차례가 바뀌지 않는다.
    records_.Sort([](const Record& a, const Record& b) noexcept {
        const int order = CompareIgnoringAsciiCase(a->query->Name(), b->query->Name());
        if (order != 0) {
            return order < 0;
        }

        const EnvQueryRecord::Key x = a->QueryKey();
        const EnvQueryRecord::Key y = b->QueryKey();
        if (x.asset != y.asset) {
            return ObjectHandleLess(x.asset, y.asset);
        }

        return x.source != y.source ? x.source < y.source : ObjectHandleLess(x.owner, y.owner);
    });
    return Result<void>::Success();
}

bool EqsDebuggerCategory::IsShown(const EnvQueryRecord& record) const noexcept {
    return record.QueryKey() == shown_;
}

void EqsDebuggerCategory::Show(const EnvQueryRecord& record) noexcept {
    shown_ = record.QueryKey();
}

usize EqsDebuggerCategory::PickShown(usize steps) noexcept {
    usize shown = 0;
    for (usize index = 0; index < records_.Size(); ++index) {
        if (IsShown(*records_[index])) {
            shown = index;
        }
    }

    shown = (shown + steps) % records_.Size();
    Show(*records_[shown]);
    return shown;
}

Optional<usize> EqsDebuggerCategory::DrawItems(const GameplayDebuggerContext& context,
                                               const EnvQueryRecord& record,
                                               GameplayDebuggerReport& out) noexcept {
    const EqsItemMarks marks(record);
    Optional<usize> lookedAt;
    Vec3d lookedAtLocation;
    double closest = 0.0;
    usize drawn = 0;
    usize item = 0;
    for (; item < record.items.Size() && drawn < MaxDrawnItems; ++item) {
        const Optional<Vec3d> location = record.ItemLocation(context.world, item);
        if (!location.HasValue()) {
            continue;
        }

        char buffer[ItemLabelBytes];
        FixedStringBuilder label(buffer);
        marks.AppendLabel(item, label);
        out.AddPoint(location.Value(), ItemRadius, marks.ColorOf(item));
        out.AddLabel(location.Value(), label.View(), Color::White());
        ++drawn;
        // 시선과 이루는 각이 가장 작은 item을 보고 있다. 시점 뒤의 item은 뺀다.
        const Vec3d offset = location.Value() - context.viewLocation;
        const double length = offset.Length();
        const double facing = length > 0.0 ? Dot(offset, context.viewDirection) / length : 0.0;
        if (facing > closest) {
            closest = facing;
            lookedAt = item;
            lookedAtLocation = location.Value();
        }
    }

    if (item < record.items.Size()) {
        out.Line()
            .Text("Drawing ")
            .Value(drawn)
            .Text(" of ")
            .Value(record.items.Size())
            .Text(" items");
    }

    if (lookedAt.HasValue()) {
        out.AddPoint(lookedAtLocation, LookedAtRadius, Color::Red());
        out.AddCone(lookedAtLocation, LookedAtDirection, LookedAtLength, Color::Red());
    }

    return lookedAt;
}

void EqsDebuggerCategory::AddLookedAt(World& world, const EnvQueryRecord& record, usize item,
                                      GameplayDebuggerReport& out) noexcept {
    const EnvQueryRecord::Item& entry = record.items[item];
    if (entry.failedTest < 0) {
        out.Line().Text("Selected item: ").Value(item);
        return;
    }

    char buffer[DescriptionBytes];
    FixedStringBuilder text(buffer);
    record.DescribeItem(world, item, text);
    GameplayDebuggerLine line = out.Line();
    line.Colored(Color::Red(), "Selected item ")
        .Colored(Color::Red(), item)
        .Colored(Color::Red(), " (")
        .Colored(Color::Red(), text.View())
        .Colored(Color::Red(), ") failed test ")
        .Colored(Color::Red(), entry.failedTest)
        .Colored(Color::Red(), ": ");
    AddTest(world, record, static_cast<usize>(entry.failedTest), line);
    GameplayDebuggerLine value = out.Line();
    value.Text("Value: ");
    AddTestValue(entry.failedValue, Color::Yellow(), value);
}

void EqsDebuggerCategory::AddTable(World& world, const EnvQueryRecord& record,
                                   Optional<usize> lookedAt, GameplayDebuggerReport& out) noexcept {
    const TableRows rows(record, lookedAt);
    GameplayDebuggerLine header = out.Line();
    header.Background(OddRow).Text("Valid items: ").Value(record.validCount);
    if (rows.count == 0) {
        return;
    }

    header.At(ScoreColumn).Text("Score");
    float x = TestColumn;
    for (usize test = 0; test < record.TestCount(); ++test) {
        if (rows.Uses(record, test)) {
            header.At(x).Text("Test ").Text(test);
            x += TestColumnWidth;
        }
    }

    for (usize row = 0; row < rows.count; ++row) {
        const usize item = rows.items[row];
        const bool isLookedAt = lookedAt.HasValue() && lookedAt.Value() == item;
        GameplayDebuggerLine line = out.Line();
        line.Background(isLookedAt ? LookedAtRow : (row % 2 != 0 ? OddRow : EvenRow));
        AddRow(world, record, rows, item, line);
    }

    for (usize test = 0; test < record.TestCount(); ++test) {
        if (rows.Uses(record, test)) {
            GameplayDebuggerLine line = out.Line();
            line.Text("Test ").Text(test).Text(": ");
            AddTest(world, record, test, line);
        }
    }
}

void EqsDebuggerCategory::OnKey(const GameplayDebuggerContext&, usize key) noexcept {
    if (key == CycleKey) {
        ++steps_;
    } else if (key == DetailsKey) {
        showsDetails_ = !showsDetails_;
    }
}

void EqsDebuggerCategory::OnTargetChanged() noexcept {
    shown_ = {};
    steps_ = 0;
}

} // namespace rocks::detail
