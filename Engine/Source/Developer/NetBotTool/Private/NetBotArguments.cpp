#include <Base/Compiler.h>
#include <NetBotTool/NetBotArguments.h>

#include <Core/FileRead.h>
#include <Core/Move.h>
#include <Core/Text/NumberText.h>

namespace rocks::net {
namespace {

constexpr uint32 MaxDurationSeconds = 7 * 24 * 3'600;
constexpr uint64 MaxTokenFileBytes = 64ull << 20;

constexpr StringView Usage =
    "usage: NetBot <address[:port]> [--count N] [--threads N] [--join-rate N]\n"
    "         [--duration <seconds>] [--name <prefix>] [--seed N] [--key <public key>]\n"
    "         [--password <text> | --token-file <file>] [--levels-file <file>]\n"
    "         [--level-set persistent|all|none] [--report <file>] [--exit-on-input-end]\n"
    "         [--sim none|good|average|poor|mobile|terrible] [--instance <run>]\n"
    "--key is the 64 digits net-query prints; a password or tokens need it.\n"
    "--password can be read by other users of this computer while the bots run.\n"
    "--levels-file is the file of the server's net.levels.file; without it no level is reported\n"
    "and the server sends less than it would to a real client.\n"
    "--instance is the 16 digits of \"run\" in the metrics and levels files of the server; the\n"
    "bots then join no other server.\n"
    "\n"
    "usage: NetBot --sweep <plan.json5> --out <empty folder> [--commit <id>]\n"
    "Starts the server of the plan and bots again and again and measures what it costs.\n"
    "The folder gets result.json, result.md and the raw files. Ends with 0 when every point has\n"
    "a number or is the limit, 1 when a point failed or was disturbed, 2 when the arguments or\n"
    "the plan are wrong.\n";

bool ParseUnsigned(StringView text, uint32 least, uint32 most, uint32& out) noexcept {
    auto parsed = TryParseUInt32(text);
    if (!parsed || parsed.Value() < least || parsed.Value() > most) {
        return false;
    }

    out = parsed.Value();
    return true;
}

uint32 HexDigit(char digit) noexcept {
    return digit >= '0' && digit <= '9'   ? static_cast<uint32>(digit - '0')
           : digit >= 'a' && digit <= 'f' ? static_cast<uint32>(digit - 'a') + 10
           : digit >= 'A' && digit <= 'F' ? static_cast<uint32>(digit - 'A') + 10
                                          : 16;
}

// 0은 정하지 않은 것과 같으므로 받지 않는다.
bool ParseInstance(StringView text, uint64& out) noexcept {
    constexpr uint32 Hex = 16;
    auto parsed = TryParseUInt64(text, Hex);
    out = parsed ? parsed.Value() : 0;
    return text.ByteCount() == Hex && out != 0;
}

bool ParseKey(StringView text, NetBotArguments& out) noexcept {
    if (text.ByteCount() != crypto::ChannelKeyBytes * 2) {
        return false;
    }

    for (usize index = 0; index < crypto::ChannelKeyBytes; ++index) {
        const uint32 high = HexDigit(text.Data()[index * 2]);
        const uint32 low = HexDigit(text.Data()[index * 2 + 1]);
        if (high == 16 || low == 16) {
            return false;
        }

        out.key[index] = static_cast<uint8>(high << 4 | low);
    }

    out.hasKey = true;
    return true;
}

bool ParseLevels(StringView text, NetBotLevels& out) noexcept {
    const struct {
        StringView name;
        NetBotLevels levels;
    } names[] = {{"none", NetBotLevels::None},
                 {"persistent", NetBotLevels::Persistent},
                 {"all", NetBotLevels::All}};
    for (const auto& entry : names) {
        if (entry.name == text) {
            out = entry.levels;
            return true;
        }
    }

    return false;
}

bool ParseSimulation(StringView text, NetSimulationPreset& out) noexcept {
    for (uint8 preset = 0; preset < NetSimulationPresetCount; ++preset) {
        const StringView name = NetSimulationPresetName(static_cast<NetSimulationPreset>(preset));
        if (EqualsIgnoringAsciiCase(name, text)) {
            out = static_cast<NetSimulationPreset>(preset);
            return true;
        }
    }

    return false;
}

bool ParseText(StringView text, StringView& out) noexcept {
    out = text;
    return !text.IsEmpty();
}

// 값을 받는 인자 하나를 읽는다.
bool ParseValue(StringView name, StringView value, NetBotArguments& out) noexcept {
    if (name == StringView("--count")) {
        return ParseUnsigned(value, 1, NetBotMaxCount, out.count);
    } else if (name == StringView("--threads")) {
        return ParseUnsigned(value, 1, NetBotMaxThreads, out.threads);
    } else if (name == StringView("--join-rate")) {
        return ParseUnsigned(value, 1, NetBotMaxPerSecond, out.joinRate);
    } else if (name == StringView("--duration")) {
        return ParseUnsigned(value, 0, MaxDurationSeconds, out.durationSeconds);
    } else if (name == StringView("--seed")) {
        auto seed = TryParseUInt64(value);
        out.seed = seed ? seed.Value() : 0;
        return seed.IsOk();
    } else if (name == StringView("--name")) {
        out.name = value;
        return IsNetBotNamePrefix(value);
    } else if (name == StringView("--key")) {
        return ParseKey(value, out);
    } else if (name == StringView("--password")) {
        return ParseText(value, out.password);
    } else if (name == StringView("--token-file")) {
        return ParseText(value, out.tokenPath);
    } else if (name == StringView("--levels-file")) {
        return ParseText(value, out.levelsPath);
    } else if (name == StringView("--instance")) {
        return ParseInstance(value, out.instance);
    } else if (name == StringView("--level-set")) {
        return ParseLevels(value, out.levels);
    } else if (name == StringView("--sim")) {
        return ParseSimulation(value, out.simulation);
    } else if (name == StringView("--report")) {
        return ParseText(value, out.reportPath);
    }

    return false;
}

// 오류에 적을 이름이다. `--password=값`이나 따옴표를 빠뜨린 비밀번호의 나머지를 적지 않는다.
StringView NameOf(StringView argument) noexcept {
    if (!argument.StartsWith("--", StringComparison::CaseSensitive)) {
        return "<address>";
    }

    const usize end = argument.Find("=");
    return end == StringView::NotFound ? argument : StringView(argument.Data(), end);
}

} // namespace

StringView NetBotUsage() noexcept {
    return Usage;
}

bool IsNetSweep(Span<const StringView> arguments) noexcept {
    for (const StringView argument : arguments) {
        if (argument == StringView("--sweep")) {
            return true;
        }
    }

    return false;
}

Result<NetSweepArguments> ParseNetSweepArguments(Span<const StringView> arguments,
                                                 StringView& rejected) noexcept {
    using Parsed = Result<NetSweepArguments>;
    NetSweepArguments parsed;
    for (usize index = 0; index < arguments.Size(); index += 2) {
        const StringView name = arguments[index];
        StringView* value = name == StringView("--sweep")    ? &parsed.planPath
                            : name == StringView("--out")    ? &parsed.outputPath
                            : name == StringView("--commit") ? &parsed.commit
                                                             : nullptr;
        rejected = NameOf(name);
        if (value == nullptr || !value->IsEmpty() || index + 1 == arguments.Size() ||
            !ParseText(arguments[index + 1], *value)) {
            return Parsed::Failure(ErrorCode::InvalidArgument);
        }
    }

    rejected = parsed.planPath.IsEmpty()     ? StringView("--sweep")
               : parsed.outputPath.IsEmpty() ? StringView("--out")
                                             : StringView();
    return rejected.IsEmpty() ? Parsed::Success(parsed)
                              : Parsed::Failure(ErrorCode::InvalidArgument);
}

Result<NetBotArguments> ParseNetBotArguments(Span<const StringView> arguments,
                                             StringView& rejected) noexcept {
    using Parsed = Result<NetBotArguments>;
    NetBotArguments parsed;
    bool hasLevels = false;
    for (usize index = 0; index < arguments.Size(); ++index) {
        const StringView argument = arguments[index];
        rejected = NameOf(argument);
        if (argument == StringView("--exit-on-input-end")) {
            parsed.exitsOnInputEnd = true;
        } else if (!argument.StartsWith("--", StringComparison::CaseSensitive)) {
            if (argument.IsEmpty() || !parsed.host.IsEmpty()) {
                return Parsed::Failure(ErrorCode::InvalidArgument);
            }

            parsed.host = argument;
        } else if (++index == arguments.Size() || !ParseValue(argument, arguments[index], parsed)) {
            return Parsed::Failure(ErrorCode::InvalidArgument);
        }

        hasLevels = hasLevels || argument == StringView("--level-set");
    }

    const bool hasPassword = !parsed.password.IsEmpty();
    const bool hasTokens = !parsed.tokenPath.IsEmpty();
    if (!hasLevels && !parsed.levelsPath.IsEmpty()) {
        parsed.levels = NetBotLevels::Persistent;
    }

    rejected = parsed.host.IsEmpty()                          ? StringView("<address>")
               : hasPassword && (hasTokens || !parsed.hasKey) ? StringView("--password")
               : hasTokens && !parsed.hasKey                  ? StringView("--token-file")
               : parsed.levels != NetBotLevels::None && parsed.levelsPath.IsEmpty()
                   ? StringView("--level-set")
                   : StringView();
    if (!rejected.IsEmpty()) {
        return Parsed::Failure(ErrorCode::InvalidArgument);
    }

#if !ROCKS_WITH_NET_SIMULATION
    if (parsed.simulation != NetSimulationPreset::None) {
        rejected = "--sim";
        return Parsed::Failure(ErrorCode::Unsupported);
    }
#endif

    return Parsed::Success(parsed);
}

Result<void> ReadNetBotTokens(platform::FileSystem& files, StringView path, uint32 count,
                              Array<Array<uint8>>& tokens) noexcept {
    Array<uint8> bytes(NetAllocator());
    bool existed = false;
    if (auto read = ReadWholeFile(files, path, MaxTokenFileBytes, bytes, existed); !read) {
        return read;
    }

    if (!existed) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    tokens.Clear();
    for (usize start = 0; start < bytes.Size() && tokens.Size() < count;) {
        usize end = start;
        while (end < bytes.Size() && bytes[end] != '\n') {
            ++end;
        }

        const usize next = end + 1;
        end -= end > start && bytes[end - 1] == '\r' ? 1 : 0;
        if (end - start > NetMaxJoinTokenBytes) {
            return Result<void>::Failure(ErrorCode::CapacityExceeded);
        }

        if (end != start) {
            Array<uint8> token(NetAllocator());
            if (auto copied = token.TryAppend(Span<const uint8>(bytes.Data() + start, end - start));
                !copied) {
                return copied;
            }

            if (auto added = tokens.TryPushBack(Move(token)); !added) {
                return Result<void>::Failure(added.Error());
            }
        }

        start = next;
    }

    return tokens.Size() == count ? Result<void>::Success()
                                  : Result<void>::Failure(ErrorCode::NotReady);
}

} // namespace rocks::net
