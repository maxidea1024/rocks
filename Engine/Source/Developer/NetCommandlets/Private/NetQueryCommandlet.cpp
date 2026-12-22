#include <NetCommandlets/NetQueryCommandlet.h>

#include <Core/Text/Json.h>
#include <NetBase/NetMemory.h>
#include <NetSocket/NetResolver.h>
#include <Platform/Thread.h>

namespace rocks::net {
namespace {

constexpr int32 QueryUsageExitCode = 2;
constexpr int32 QueryFailureExitCode = 1;
constexpr uint32 QueryPollMs = 1;
constexpr uint32 QueryMaxPortCount = 64;
constexpr uint32 QueryMaxPort = 65'535;
constexpr usize QueryMaxAddresses = 4;
constexpr double QueryNanosecondsPerMillisecond = 1e6;
constexpr usize QueryAddressTextBytes = 128;
// 공개키 32 byte의 16진수다.
constexpr usize QueryHexBytes = 65;
constexpr StringView QueryUsage =
    "usage: net-query <address[:port]> [--format text|json]\n"
    "       net-query --lan [--port <port>] [--port-count <count>] [--format text|json]\n";

struct QueryOptions {
    StringView host;
    bool lan = false;
    bool json = false;
    uint16 port = NetDefaultGamePort;
    uint16 portCount = NetServerBrowserDesc().lanPortCount;
};

// 32 byte 값의 16진수 글이다.
struct HexText {
    explicit HexText(Span<const uint8> bytes) noexcept : builder(Span<char>(storage)) {
        for (const uint8 byte : bytes) {
            (void)builder.TryAppendFormat("{:02x}", byte);
        }
    }

    char storage[QueryHexBytes] = {};
    FixedStringBuilder builder;
};

struct AddressText {
    explicit AddressText(const NetAddress& address) noexcept : builder(Span<char>(storage)) {
        (void)address.AppendText(builder);
    }

    char storage[QueryAddressTextBytes] = {};
    FixedStringBuilder builder;
};

Result<int32> WriteQueryOutput(CommandletOutput& output, CommandletStream stream, StringView text,
                               int32 code) noexcept {
    auto written = output.write(output.context, stream, text);
    return written ? Result<int32>::Success(code) : Result<int32>::Failure(written.Error());
}

bool ParseQueryNumber(StringView text, uint32 maximum, uint16& value) noexcept {
    uint32 number = 0;
    for (const char character : text) {
        if (character < '0' || character > '9') {
            return false;
        }

        number = number * 10 + static_cast<uint32>(character - '0');
        if (number > maximum) {
            return false;
        }
    }

    value = static_cast<uint16>(number);
    return number != 0;
}

bool ParseQueryArguments(Span<const StringView> args, QueryOptions& options) noexcept {
    bool rangeGiven = false;
    for (usize index = 0; index < args.Size(); ++index) {
        const StringView argument = args[index];
        if (argument == StringView("--lan")) {
            options.lan = true;
            continue;
        }

        if (!argument.StartsWith("--", StringComparison::CaseSensitive)) {
            if (!options.host.IsEmpty() || argument.IsEmpty()) {
                return false;
            }

            options.host = argument;
            continue;
        }

        if (index + 1 == args.Size()) {
            return false;
        }

        const StringView value = args[++index];
        if (argument == StringView("--format")) {
            options.json = value == StringView("json");
            if (!options.json && !(value == StringView("text"))) {
                return false;
            }
        } else if (argument == StringView("--port")) {
            rangeGiven = true;
            if (!ParseQueryNumber(value, QueryMaxPort, options.port)) {
                return false;
            }
        } else if (argument == StringView("--port-count")) {
            rangeGiven = true;
            if (!ParseQueryNumber(value, QueryMaxPortCount, options.portCount)) {
                return false;
            }
        } else {
            return false;
        }
    }

    // 주소와 --lan 가운데 하나만이고, 포트 범위는 --lan의 것이다.
    return options.lan ? options.host.IsEmpty() &&
                             uint32{options.port} + options.portCount - 1 <= QueryMaxPort
                       : !options.host.IsEmpty() && !rangeGiven;
}

// 글이 IP 주소면 그대로 읽고, 아니면 이름을 푼다. 주소 수를 돌려준다.
Result<uint32> ResolveQueryTargets(StringView text, Span<NetAddress> addresses) noexcept {
    if (auto parsed = NetAddress::TryParse(text, NetDefaultGamePort)) {
        addresses[0] = parsed.Value();
        return Result<uint32>::Success(1);
    }

    StringView host = text;
    uint16 port = NetDefaultGamePort;
    StringView left;
    StringView right;
    if (text.Split(":", left, right)) {
        host = left;
        if (!ParseQueryNumber(right, QueryMaxPort, port)) {
            return Result<uint32>::Failure(ErrorCode::InvalidArgument);
        }
    }

    return TryResolveNetHost(host, port, addresses);
}

void WriteServerJson(JsonWriter& json, const NetFoundServer& server) noexcept {
    const NetServerStatus& status = server.status;
    const AddressText address(server.address);
    const HexText key(status.publicKey.View());
    const HexText schema(Span<const uint8>(status.schemaHash.bytes));
    const HexText content(Span<const uint8>(status.contentHash.bytes));
    // JsonWriter는 첫 오류를 기억하므로 Finish만 본다.
    const auto text = [&](StringView name, StringView value) noexcept {
        (void)json.Key(name);
        (void)json.String(value);
    };
    const auto number = [&](StringView name, uint64 value) noexcept {
        (void)json.Key(name);
        (void)json.UInt64(value);
    };
    (void)json.BeginObject();
    text("address", address.builder.View());
    text("name", status.name);
    text("world", status.worldName);
    text("build", status.buildId);
    number("players", status.players);
    number("maxPlayers", status.maxPlayers);
    number("tickRate", status.tickRate);
    number("protocol", status.protocolVersion);
    (void)json.Key("password");
    (void)json.Bool(status.requiresPassword);
    (void)json.Key("rttMs");
    (void)json.Double(static_cast<double>(server.rttNs) / QueryNanosecondsPerMillisecond);
    text("publicKey", key.builder.View());
    text("schemaHash", schema.builder.View());
    text("contentHash", content.builder.View());
    (void)json.Key("attributes");
    (void)json.BeginObject();
    for (const NetSessionOption& option : status.attributes.View()) {
        text(option.key, option.value);
    }

    (void)json.EndObject();
    (void)json.EndObject();
}

// 찾은 것을 온 차례로 글에 붙인다. 주소 하나를 물을 때는 이름이 푼 주소마다 질의가 하나씩 있고, 첫
// 답만 쓴다.
class QueryCollector final : public NetServerBrowserHandler {
public:
    QueryCollector(bool json, bool all) noexcept
        : text_(NetAllocator()), writer_(text_), json_(json), all_(all) {
        if (json_) {
            (void)writer_.BeginArray();
        }
    }

    void OnServerFound(uint32, const NetFoundServer& server) noexcept override {
        if (IsAnswered()) {
            return;
        }

        ++count_;
        if (json_) {
            WriteServerJson(writer_, server);
        } else if (auto added = AppendServerStatusText(server, text_); !added) {
            error_ = added.Error();
        }
    }

    void OnQueryFinished(uint32, uint32) noexcept override {
    }

    // 더 기다릴 것이 없다.
    bool IsAnswered() const noexcept {
        return !all_ && count_ != 0;
    }

    void Finish() noexcept {
        if (json_) {
            (void)writer_.EndArray();
            auto closed = writer_.Finish();
            error_ = closed ? error_ : closed.Error();
        }
    }

    uint32 Count() const noexcept {
        return count_;
    }

    ErrorCode Error() const noexcept {
        return error_;
    }

    StringView Text() const noexcept {
        return text_.View();
    }

private:
    StringBuilder<> text_;
    JsonWriter writer_;
    ErrorCode error_ = ErrorCode::None;
    uint32 count_ = 0;
    bool json_ = false;
    bool all_ = false;
};

Result<void> RunQuery(const QueryOptions& options, QueryCollector& collector) noexcept {
    NetServerBrowserDesc desc;
    desc.lanPort = options.port;
    desc.lanPortCount = options.portCount;
    NetServerBrowser browser;
    if (auto ready = browser.TryInitialize(desc, collector); !ready) {
        return ready;
    }

    if (options.lan) {
        if (auto started = browser.TrySearchLan(); !started) {
            return Result<void>::Failure(started.Error());
        }
    } else {
        NetAddress addresses[QueryMaxAddresses];
        auto count = ResolveQueryTargets(options.host, Span<NetAddress>(addresses));
        if (!count) {
            return Result<void>::Failure(count.Error());
        }

        // 게임 포트를 한쪽 주소 체계로만 연 서버도 있으므로 모두 묻는다.
        ErrorCode error = ErrorCode::NotFound;
        for (uint32 index = 0; index < count.Value(); ++index) {
            auto started = browser.TryQuery(addresses[index]);
            error = started ? error : started.Error();
        }

        if (browser.PendingCount() == 0) {
            return Result<void>::Failure(error);
        }
    }

    // browser가 시한에 끝내므로 언제나 멈춘다.
    while (browser.PendingCount() != 0 && !collector.IsAnswered()) {
        if (auto updated = browser.Update(); !updated) {
            return updated;
        }

        platform::SleepFor(QueryPollMs);
    }

    collector.Finish();
    return collector.Error() == ErrorCode::None ? Result<void>::Success()
                                                : Result<void>::Failure(collector.Error());
}

} // namespace

Result<void> AppendServerStatusText(const NetFoundServer& server, StringBuilderBase& out) noexcept {
    const NetServerStatus& status = server.status;
    const AddressText address(server.address);
    const HexText key(status.publicKey.View());
    const HexText schema(Span<const uint8>(status.schemaHash.bytes));
    const HexText content(Span<const uint8>(status.contentHash.bytes));
    if (auto added = out.TryAppendFormat(
            "{}  {}\n  world {}, players {}/{}, rtt {:.1f} ms, tick rate {}, build {}, protocol "
            "{}{}\n  key {}\n  schema {}\n  content {}\n",
            address.builder.View(), status.name.IsEmpty() ? StringView("(no name)") : status.name,
            status.worldName, status.players, status.maxPlayers,
            static_cast<double>(server.rttNs) / QueryNanosecondsPerMillisecond, status.tickRate,
            status.buildId.IsEmpty() ? StringView("(unknown)") : status.buildId,
            status.protocolVersion, status.requiresPassword ? ", password required" : "",
            key.builder.View(), schema.builder.View(), content.builder.View());
        !added) {
        return added;
    }

    for (const NetSessionOption& option : status.attributes.View()) {
        if (auto added = out.TryAppendFormat("  {} = {}\n", option.key, option.value); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

Result<int32> RunNetQueryCommand(void*, Span<const StringView> args,
                                 CommandletOutput& output) noexcept {
    QueryOptions options;
    if (!ParseQueryArguments(args, options)) {
        return WriteQueryOutput(output, CommandletStream::Error, QueryUsage, QueryUsageExitCode);
    }

    QueryCollector collector(options.json, options.lan);
    if (auto ran = RunQuery(options, collector); !ran) {
        if (ran.Error() == ErrorCode::OutOfMemory) {
            return Result<int32>::Failure(ran.Error());
        }

        StringBuilder<> message(NetAllocator());
        if (auto formatted = message.TryAppendFormat(
                "net-query: cannot query '{}' ({})\n",
                options.lan ? StringView("the LAN") : options.host, ErrorCodeName(ran.Error()));
            !formatted) {
            return Result<int32>::Failure(formatted.Error());
        }

        return WriteQueryOutput(output, CommandletStream::Error, message.View(),
                                QueryFailureExitCode);
    }

    const int32 code = collector.Count() == 0 ? QueryFailureExitCode : 0;
    if (code != 0) {
        if (auto written = output.write(output.context, CommandletStream::Error,
                                        "net-query: no server answered\n");
            !written) {
            return Result<int32>::Failure(written.Error());
        }
    }

    // JSON은 답이 없어도 빈 배열을 쓴다.
    return collector.Text().IsEmpty()
               ? Result<int32>::Success(code)
               : WriteQueryOutput(output, CommandletStream::Output, collector.Text(), code);
}

} // namespace rocks::net
