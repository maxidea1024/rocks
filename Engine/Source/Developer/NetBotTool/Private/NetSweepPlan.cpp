#include <NetBotTool/NetSweepPlan.h>

#include <Base/InitializerList.h>
#include <Core/Move.h>
#include <Core/Text/Json.h>
#include <Core/Text/NumberText.h>
#include <NetBots/NetBotCrowd.h>
#include <Platform/Thread.h>
#include <math.h>

namespace rocks::net {
namespace {

constexpr uint32 MaxSeconds = 3'600;
constexpr uint32 MaxRuns = 20;
constexpr uint32 MaxCores = 64;
constexpr usize MaxAxisValues = 64;
constexpr StringView Placeholder = "{}";

Result<void> AppendText(Array<String>& out, StringView text) noexcept {
    String copy(NetAllocator());
    if (auto assigned = copy.TryAssign(text); !assigned) {
        return assigned;
    }

    return out.TryPushBack(Move(copy));
}

Result<void> AppendSetting(Array<NetSweepSetting>& out, StringView name,
                           StringView value) noexcept {
    NetSweepSetting setting;
    if (auto assigned = setting.name.TryAssign(name); !assigned) {
        return assigned;
    }

    if (auto assigned = setting.value.TryAssign(value); !assigned) {
        return assigned;
    }

    return out.TryPushBack(Move(setting));
}

// 도구가 정하는 CVar다. AppendNetSweepSettings와 AppendNetSweepServerArguments가 넘기는 것을 모두
// 덮는다. 여기에 들지 않은 값을 재려다가 모두 같은 값으로 재게 되지 않게 한다.
constexpr StringView OwnSettings[] = {
    "net.server.port",         "net.levels.file",         "net.metrics.",
    "net.session.max_players", "net.session.max_pending", "net.handshake."};

bool IsOwnSetting(StringView name) noexcept {
    for (const StringView own : OwnSettings) {
        if (own.EndsWith(".") ? name.StartsWith(own) : name == own) {
            return true;
        }
    }

    return false;
}

// 인자 하나에서 도구가 정하는 것을 찾는다. 없으면 빈 글이다. "--set=이름=값"과, "--set" 뒤에 따로
// 온 "이름=값"이 있다.
StringView FindOwnSetting(StringView argument) noexcept {
    // 이 둘은 뒤에 오는 --set보다도 세다.
    if (argument.StartsWith("--net-metrics-file") || argument.StartsWith("--net-levels-file")) {
        return argument;
    }

    constexpr StringView Set = "--set=";
    const usize start = argument.StartsWith(Set) ? Set.ByteCount() : 0;
    const StringView assigned = argument.SliceBytes(start, argument.ByteCount() - start);
    StringView name = assigned;
    StringView value;
    return assigned.Split("=", name, value) && IsOwnSetting(name) ? name : StringView();
}

// 첫 오류를 why에 적고 멈춘다. 메모리가 모자란 것은 isOutOfMemory다.
class PlanReader {
public:
    PlanReader(NetSweepPlan& plan, StringBuilderBase& why) noexcept : plan_(plan), why_(why) {
    }

    bool Read(JsonValue root) noexcept;

    bool IsOutOfMemory() const noexcept {
        return isOutOfMemory_;
    }

private:
    template <class... Args>
    bool Fail(JsonValue at, StringView format, const Args&... args) noexcept {
        (void)why_.TryAppendFormat("line {}: ", at.Position().line);
        (void)why_.TryAppendFormat(format, args...);
        return false;
    }

    bool Keep(const Result<void>& kept) noexcept {
        isOutOfMemory_ = isOutOfMemory_ || !kept;
        return kept.IsOk();
    }

    bool ReadRoot(StringView name, JsonValue value) noexcept;
    bool ReadServer(JsonValue server) noexcept;
    bool ReadArguments(JsonValue list) noexcept;
    bool ReadBase(JsonValue base) noexcept;
    bool ReadAxes(JsonValue axes) noexcept;
    bool ReadAxis(StringView name, JsonValue list) noexcept;
    bool ReadPasses(JsonValue passes) noexcept;
    bool ReadAffinity(JsonValue affinity) noexcept;
    bool ReadCores(JsonValue value, uint64& cores) noexcept;
    bool ReadLevels(JsonValue value) noexcept;
    bool ReadCount(JsonValue value, StringView name, uint32 least, uint32 most,
                   uint32& out) noexcept;
    // 기준값이 아직 없으면 더한다.
    bool AddBase(JsonValue at, StringView name, StringView value) noexcept;
    bool AddDefaults(JsonValue root) noexcept;
    bool CheckKnown(JsonValue at, StringView name, StringView value) noexcept;
    bool CheckPassed(JsonValue root) noexcept;
    bool ReadText(JsonValue value, StringView name, String& out) noexcept;
    usize FindBase(StringView name) const noexcept;

    NetSweepPlan& plan_;
    StringBuilderBase& why_;
    bool isOutOfMemory_ = false;
};

// 설정의 값으로 쓸 글이다. 수는 적은 그대로 넘긴다.
bool TextOf(JsonValue value, StringView& out) noexcept {
    if (value.IsNumber()) {
        out = value.RawNumber();
    } else if (value.IsString()) {
        out = value.GetString();
    } else if (value.IsBool()) {
        out = value.GetBool() ? StringView("true") : StringView("false");
    } else {
        return false;
    }

    return true;
}

bool PlanReader::ReadText(JsonValue value, StringView name, String& out) noexcept {
    if (!value.IsString() || value.GetString().IsEmpty()) {
        return Fail(value, "\"{}\" must be a text that is not empty", name);
    }

    return Keep(out.TryAssign(value.GetString()));
}

bool PlanReader::ReadCount(JsonValue value, StringView name, uint32 least, uint32 most,
                           uint32& out) noexcept {
    auto count = value.TryGetUInt64();
    if (!count || count.Value() < least || count.Value() > most) {
        return Fail(value, "\"{}\" must be a whole number from {} to {}", name, least, most);
    }

    out = static_cast<uint32>(count.Value());
    return true;
}

usize PlanReader::FindBase(StringView name) const noexcept {
    usize index = 0;
    while (index < plan_.base.Size() && plan_.base[index].name.View() != name) {
        ++index;
    }

    return index;
}

bool PlanReader::CheckKnown(JsonValue at, StringView name, StringView value) noexcept {
    const struct {
        StringView name;
        uint32 most;
    } known[] = {{NetSweepConnections, NetBotMaxCount},
                 {NetSweepJoinRate, NetBotMaxPerSecond},
                 {NetSweepServers, NetSweepMaxServers}};
    for (const auto& entry : known) {
        auto parsed = TryParseUInt32(value);
        if (entry.name == name && (!parsed || parsed.Value() == 0 || parsed.Value() > entry.most)) {
            return Fail(at, "\"{}\" must be a whole number from 1 to {}", name, entry.most);
        }
    }

    return true;
}

bool PlanReader::AddBase(JsonValue at, StringView name, StringView value) noexcept {
    if (FindBase(name) != plan_.base.Size()) {
        return Fail(at, "\"{}\" is given twice", name);
    }

    return CheckKnown(at, name, value) && Keep(AppendSetting(plan_.base, name, value));
}

bool PlanReader::ReadArguments(JsonValue list) noexcept {
    if (!list.IsArray()) {
        return Fail(list, "\"args\" must be a list of texts");
    }

    for (usize index = 0; index < list.Size(); ++index) {
        const JsonValue argument = list.At(index);
        if (!argument.IsString()) {
            return Fail(argument, "\"args\" must be a list of texts");
        }

        if (!Keep(AppendText(plan_.arguments, argument.GetString()))) {
            return false;
        }
    }

    return true;
}

bool PlanReader::ReadServer(JsonValue server) noexcept {
    if (!server.IsObject()) {
        return Fail(server, "\"server\" must be an object");
    }

    for (usize index = 0; index < server.Size(); ++index) {
        const StringView name = server.KeyAt(index);
        const JsonValue value = server.ValueAt(index);
        bool isRead = false;
        if (name == StringView("program")) {
            isRead = ReadText(value, name, plan_.program);
        } else if (name == StringView("args")) {
            isRead = ReadArguments(value);
        } else if (name == StringView("port")) {
            uint32 port = 0;
            isRead = ReadCount(value, name, 1, 65'535, port);
            plan_.port = static_cast<uint16>(port);
        } else if (name == StringView("count")) {
            uint32 count = 0;
            isRead = ReadCount(value, name, 1, NetSweepMaxServers, count) &&
                     AddBase(value, NetSweepServers, value.RawNumber());
        } else {
            isRead = Fail(value, "\"server\" has no field \"{}\"", name);
        }

        if (!isRead) {
            return false;
        }
    }

    return !plan_.program.IsEmpty() || Fail(server, "\"server\" needs a \"program\"");
}

bool PlanReader::ReadBase(JsonValue base) noexcept {
    if (!base.IsObject()) {
        return Fail(base, "\"base\" must be an object");
    }

    for (usize index = 0; index < base.Size(); ++index) {
        StringView value;
        if (!TextOf(base.ValueAt(index), value)) {
            return Fail(base.ValueAt(index), "\"{}\" must be a number, a text, true or false",
                        base.KeyAt(index));
        }

        if (!AddBase(base.ValueAt(index), base.KeyAt(index), value)) {
            return false;
        }
    }

    return true;
}

bool PlanReader::ReadAxis(StringView name, JsonValue list) noexcept {
    NetSweepAxis axis;
    axis.setting = FindBase(name);
    if (axis.setting == plan_.base.Size()) {
        return Fail(list, "the axis \"{}\" needs its usual value in \"base\"", name);
    }

    if (!list.IsArray() || list.Size() == 0 || list.Size() > MaxAxisValues) {
        return Fail(list, "the axis \"{}\" must be a list of 1 to {} numbers", name, MaxAxisValues);
    }

    const StringView baseText = plan_.base[axis.setting].value.View();
    auto base = TryParseDouble(baseText);
    if (!base) {
        return Fail(list, "the axis \"{}\" needs a number in \"base\"", name);
    }

    // 값이 하나뿐이면 기준값 쪽에서 멀어진다고 본다.
    double previous = 0.0;
    double direction = 0.0;
    bool hasBase = false;
    for (usize index = 0; index < list.Size(); ++index) {
        const JsonValue item = list.At(index);
        auto number = item.TryGetDouble();
        if (!item.IsNumber() || !number || !isfinite(number.Value())) {
            return Fail(item, "the axis \"{}\" must be a list of 1 to {} numbers", name,
                        MaxAxisValues);
        }

        if (index == 0 && list.Size() > 1) {
            auto second = list.At(1).TryGetDouble();
            direction = second && second.Value() < number.Value() ? -1.0 : 1.0;
        } else if (index == 0) {
            direction = number.Value() < base.Value() ? -1.0 : 1.0;
        } else if ((number.Value() - previous) * direction <= 0.0) {
            return Fail(item,
                        "the axis \"{}\" must run one way, from the lightest load to the heaviest",
                        name);
        }

        if (!CheckKnown(item, name, item.RawNumber())) {
            return false;
        }

        if (!hasBase && (number.Value() - base.Value()) * direction >= 0.0) {
            hasBase = true;
            axis.baseIndex = axis.values.Size();
            if (!Keep(AppendText(axis.values, baseText))) {
                return false;
            }
        }

        if (number.Value() != base.Value() && !Keep(AppendText(axis.values, item.RawNumber()))) {
            return false;
        }

        previous = number.Value();
    }

    if (!hasBase) {
        axis.baseIndex = axis.values.Size();
        if (!Keep(AppendText(axis.values, baseText))) {
            return false;
        }
    }

    return Keep(plan_.axes.TryPushBack(Move(axis)));
}

bool PlanReader::ReadAxes(JsonValue axes) noexcept {
    if (!axes.IsValid()) {
        return true;
    }

    if (!axes.IsObject()) {
        return Fail(axes, "\"axes\" must be an object");
    }

    for (usize index = 0; index < axes.Size(); ++index) {
        if (!ReadAxis(axes.KeyAt(index), axes.ValueAt(index))) {
            return false;
        }
    }

    return true;
}

bool PlanReader::ReadPasses(JsonValue passes) noexcept {
    if (!passes.IsObject()) {
        return Fail(passes, "\"pass\" must be an object");
    }

    for (usize index = 0; index < passes.Size(); ++index) {
        const JsonValue value = passes.ValueAt(index);
        const StringView name = passes.KeyAt(index);
        if (!value.IsString() || value.GetString().Find(Placeholder) == StringView::NotFound) {
            return Fail(value, "\"{}\" in \"pass\" must be a text with {} in it", name,
                        Placeholder);
        }

        NetSweepPass pass;
        if (!Keep(pass.name.TryAssign(name)) || !Keep(pass.pattern.TryAssign(value.GetString())) ||
            !Keep(plan_.passes.TryPushBack(Move(pass)))) {
            return false;
        }
    }

    return true;
}

// "0-3,8"을 읽는다.
bool PlanReader::ReadCores(JsonValue value, uint64& cores) noexcept {
    const auto fail = [&]() noexcept {
        return Fail(value, "the cores must be a text like \"0-3,8\" with numbers below {}",
                    MaxCores);
    };
    if (!value.IsString()) {
        return fail();
    }

    StringView rest = value.GetString();
    do {
        StringView part = rest;
        StringView after;
        if (rest.Split(",", part, after) && after.IsEmpty()) {
            return fail();
        }

        StringView first = part;
        StringView last = part;
        (void)part.Split("-", first, last);
        auto low = TryParseUInt32(first);
        auto high = TryParseUInt32(last);
        if (!low || !high || low.Value() > high.Value() || high.Value() >= MaxCores) {
            return fail();
        }

        for (uint32 core = low.Value(); core <= high.Value(); ++core) {
            cores |= uint64{1} << core;
        }

        rest = after;
    } while (!rest.IsEmpty());

    return true;
}

bool PlanReader::ReadAffinity(JsonValue affinity) noexcept {
    const JsonValue server = affinity.IsObject() ? affinity.Find("server") : JsonValue();
    const JsonValue bots = affinity.IsObject() ? affinity.Find("bots") : JsonValue();
    if (!server.IsValid() || !bots.IsValid() || affinity.Size() != 2) {
        return Fail(affinity, "\"affinity\" must have \"server\" and \"bots\" and nothing else");
    }

    if (!ReadCores(server, plan_.serverCores) || !ReadCores(bots, plan_.botCores)) {
        return false;
    }

    return (plan_.serverCores & plan_.botCores) == 0 ||
           Fail(affinity, "the server and the bots must not share cores");
}

bool PlanReader::ReadLevels(JsonValue value) noexcept {
    const struct {
        StringView name;
        NetBotLevels levels;
    } names[] = {{"none", NetBotLevels::None},
                 {"persistent", NetBotLevels::Persistent},
                 {"all", NetBotLevels::All}};
    for (const auto& entry : names) {
        if (value.IsString() && value.GetString() == entry.name) {
            plan_.levels = entry.levels;
            return true;
        }
    }

    return Fail(value, "\"levels\" must be \"none\", \"persistent\" or \"all\"");
}

bool PlanReader::ReadRoot(StringView name, JsonValue value) noexcept {
    if (name == StringView("server") || name == StringView("base") || name == StringView("axes") ||
        name == StringView("pass")) {
        return true; // 차례를 지켜 따로 읽는다
    }

    if (name == StringView("levels")) {
        return ReadLevels(value);
    }

    if (name == NetSweepJoinRate) {
        uint32 rate = 0;
        return ReadCount(value, name, 1, NetBotMaxPerSecond, rate) &&
               AddBase(value, name, value.RawNumber());
    }

    if (name == StringView("warmSeconds")) {
        return ReadCount(value, name, 0, MaxSeconds, plan_.warmSeconds);
    }

    if (name == StringView("measureSeconds")) {
        return ReadCount(value, name, 1, MaxSeconds, plan_.measureSeconds);
    }

    if (name == StringView("runs")) {
        return ReadCount(value, name, 1, MaxRuns, plan_.runs);
    }

    if (name == StringView("affinity")) {
        return ReadAffinity(value);
    }

    if (name == StringView("otherCpuCores")) {
        auto cores = value.TryGetDouble();
        plan_.otherCpuCores = cores ? cores.Value() : -1.0;
        return (plan_.otherCpuCores >= 0.0 && plan_.otherCpuCores <= MaxCores) ||
               Fail(value, "\"{}\" must be a number from 0 to {}", name, MaxCores);
    }

    if (name == StringView("measure")) {
        plan_.measuresJoin = value.IsString() && value.GetString() == StringView("join");
        return plan_.measuresJoin ||
               (value.IsString() && value.GetString() == StringView("steady")) ||
               Fail(value, "\"measure\" must be \"steady\" or \"join\"");
    }

    return Fail(value, "there is no field \"{}\"", name);
}

bool PlanReader::AddDefaults(JsonValue root) noexcept {
    if (FindBase(NetSweepConnections) == plan_.base.Size()) {
        return Fail(root, "\"base\" needs \"{}\"", NetSweepConnections);
    }

    return (FindBase(NetSweepJoinRate) != plan_.base.Size() ||
            AddBase(root, NetSweepJoinRate, "15")) &&
           (FindBase(NetSweepServers) != plan_.base.Size() || AddBase(root, NetSweepServers, "1"));
}

bool PlanReader::CheckPassed(JsonValue root) noexcept {
    const auto refuse = [&](StringView name) noexcept {
        return Fail(root, "{} is set by this program and cannot be changed in the file", name);
    };
    for (const String& argument : plan_.arguments) {
        if (const StringView own = FindOwnSetting(argument.View()); !own.IsEmpty()) {
            return refuse(own);
        }
    }

    for (const NetSweepPass& pass : plan_.passes) {
        StringView rest = pass.pattern.View();
        while (!rest.IsEmpty()) {
            StringView part = rest;
            StringView after;
            (void)rest.Split(" ", part, after);
            if (const StringView own = FindOwnSetting(part); !own.IsEmpty()) {
                return refuse(own);
            }

            rest = after;
        }
    }

    for (const NetSweepSetting& setting : plan_.base) {
        const StringView name = setting.name.View();
        bool isPassed =
            name == NetSweepConnections || name == NetSweepJoinRate || name == NetSweepServers;
        for (const NetSweepPass& pass : plan_.passes) {
            isPassed = isPassed || pass.name.View() == name;
        }

        if (!isPassed) {
            return Fail(root, "\"{}\" never reaches the server: \"pass\" does not name it", name);
        }
    }

    for (const NetSweepPass& pass : plan_.passes) {
        if (FindBase(pass.name.View()) == plan_.base.Size()) {
            return Fail(root, "\"{}\" in \"pass\" has no value in \"base\"", pass.name.View());
        }
    }

    // 가장 많을 때의 마지막 서버도 포트가 있어야 한다.
    uint32 servers = 1;
    const usize setting = FindBase(NetSweepServers);
    auto base = TryParseUInt32(plan_.base[setting].value.View());
    servers = base ? base.Value() : servers;
    for (const NetSweepAxis& axis : plan_.axes) {
        for (const String& value : axis.values) {
            auto count = TryParseUInt32(value.View());
            servers = axis.setting == setting && count && count.Value() > servers ? count.Value()
                                                                                  : servers;
        }
    }

    return uint32{plan_.port} + servers - 1 <= 65'535 ||
           Fail(root, "the last of {} servers has no port after {}", servers, plan_.port);
}

bool PlanReader::Read(JsonValue root) noexcept {
    if (!root.IsObject()) {
        return Fail(root, "the file must be an object");
    }

    for (const StringView needed : {"server", "base", "pass"}) {
        if (!root.Find(needed).IsValid()) {
            return Fail(root, "\"{}\" is missing", needed);
        }
    }

    for (usize index = 0; index < root.Size(); ++index) {
        if (!ReadRoot(root.KeyAt(index), root.ValueAt(index))) {
            return false;
        }
    }

    return ReadServer(root.Find("server")) && ReadBase(root.Find("base")) && AddDefaults(root) &&
           ReadAxes(root.Find("axes")) && ReadPasses(root.Find("pass")) && CheckPassed(root);
}

// pattern을 빈칸에서 나누고 그 뒤에 값을 넣는다. 값에 빈칸이 있어도 인자 하나다.
Result<void> AppendPassed(StringView pattern, StringView value, Array<String>& out) noexcept {
    for (usize start = 0; start < pattern.ByteCount();) {
        usize end = start;
        while (end < pattern.ByteCount() && pattern.Data()[end] != ' ') {
            ++end;
        }

        if (end != start) {
            String argument(NetAllocator());
            auto made = argument.TryAssign(pattern.SliceBytes(start, end - start));
            if (made) {
                auto replaced = argument.TryReplace(Placeholder, value);
                made = replaced ? Result<void>::Success() : Result<void>::Failure(replaced.Error());
            }

            if (made) {
                made = out.TryPushBack(Move(argument));
            }

            if (!made) {
                return made;
            }
        }

        start = end + 1;
    }

    return Result<void>::Success();
}

Result<void> AppendAssignment(StringView name, StringView value, Array<String>& out) noexcept {
    StringBuilder<> text(NetAllocator());
    if (auto written = text.TryAppendFormat("--set={}={}", name, value); !written) {
        return written;
    }

    return AppendText(out, text.View());
}

} // namespace

Result<void> TryReadNetSweepPlan(StringView text, NetSweepPlan& plan,
                                 StringBuilderBase& why) noexcept {
    plan = {};
    JsonDocument document(NetAllocator());
    JsonReadOptions options;
    options.syntax = JsonSyntax::Json5;
    if (const JsonError error = document.Parse(text, options); !error.Succeeded()) {
        (void)why.TryAppendFormat("line {}: {}", error.position.line,
                                  StringView(JsonErrorMessage(error.code, JsonSyntax::Json5)));
        return Result<void>::Failure(error.code == JsonErrorCode::OutOfMemory
                                         ? ErrorCode::OutOfMemory
                                         : ErrorCode::CorruptData);
    }

    PlanReader reader(plan, why);
    if (!reader.Read(document.Root())) {
        return Result<void>::Failure(reader.IsOutOfMemory() ? ErrorCode::OutOfMemory
                                                            : ErrorCode::CorruptData);
    }

    return Result<void>::Success();
}

Result<void> TryMakeNetSweepValues(const NetSweepPlan& plan, const NetSweepAxis* axis, usize index,
                                   NetSweepValues& values) noexcept {
    values.Clear();
    for (const NetSweepSetting& setting : plan.base) {
        if (auto added = values.TryPushBack(setting.value.View()); !added) {
            return added;
        }
    }

    if (axis != nullptr) {
        values[axis->setting] = axis->values[index].View();
    }

    return Result<void>::Success();
}

StringView FindNetSweepValue(const NetSweepPlan& plan, Span<const StringView> values,
                             StringView name) noexcept {
    for (usize index = 0; index < plan.base.Size(); ++index) {
        if (plan.base[index].name.View() == name) {
            return values[index];
        }
    }

    return {};
}

uint32 ReadNetSweepNumber(const NetSweepPlan& plan, Span<const StringView> values, StringView name,
                          uint32 missing) noexcept {
    auto parsed = TryParseUInt32(FindNetSweepValue(plan, values, name));
    return parsed ? parsed.Value() : missing;
}

Result<void> AppendNetSweepSettings(uint32 connections, Array<NetSweepSetting>& out) noexcept {
    StringBuilder<> count(NetAllocator());
    if (auto written = count.TryAppendFormat("{}", connections); !written) {
        return written;
    }

    const struct {
        StringView name;
        StringView value;
    } settings[] = {
        {"net.session.max_players", count.View()}, {"net.session.max_pending", count.View()},
        {"net.handshake.prefix_rate", "100000"},   {"net.handshake.prefix_burst", "100000"},
        {"net.handshake.cookie_rate", "1000000"},  {"net.handshake.cookie_threshold", "65536"},
        {"net.metrics.interval_ms", "1000"},       {"net.metrics.samples", "true"},
    };
    for (const auto& setting : settings) {
        if (auto added = AppendSetting(out, setting.name, setting.value); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

Result<void> AppendNetSweepServerArguments(const NetSweepPlan& plan, Span<const StringView> values,
                                           const NetSweepServerFiles& files,
                                           Array<String>& out) noexcept {
    for (const String& argument : plan.arguments) {
        if (auto added = AppendText(out, argument.View()); !added) {
            return added;
        }
    }

    for (const NetSweepPass& pass : plan.passes) {
        const StringView value = FindNetSweepValue(plan, values, pass.name.View());
        if (auto added = AppendPassed(pass.pattern.View(), value, out); !added) {
            return added;
        }
    }

    Array<NetSweepSetting> settings(NetAllocator());
    const uint32 connections = ReadNetSweepNumber(plan, values, NetSweepConnections, 0);
    if (auto listed = AppendNetSweepSettings(connections, settings); !listed) {
        return listed;
    }

    for (const NetSweepSetting& setting : settings) {
        if (auto added = AppendAssignment(setting.name.View(), setting.value.View(), out); !added) {
            return added;
        }
    }

    StringBuilder<> port(NetAllocator());
    if (auto written = port.TryAppendFormat("{}", files.port); !written) {
        return written;
    }

    const struct {
        StringView name;
        StringView value;
    } own[] = {{"net.server.port", port.View()},
               {"net.metrics.file", files.metrics},
               {"net.levels.file", files.levels}};
    for (const auto& setting : own) {
        if (auto added = AppendAssignment(setting.name, setting.value, out); !added) {
            return added;
        }
    }

    return AppendText(out, "--exit-on-input-end");
}

} // namespace rocks::net
