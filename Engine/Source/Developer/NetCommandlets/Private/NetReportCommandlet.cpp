#include <NetCommandlets/NetReportCommandlet.h>

#include <Base/InitializerList.h>
#include <Base/NumericLimits.h>
#include <Core/FileRead.h>
#include <NetBase/NetMemory.h>
#include <NetReplication/NetObjectId.h>
#include <Platform/File.h>

namespace rocks::net {
namespace {

constexpr int32 ReportUsageExitCode = 2;
constexpr int32 ReportFailureExitCode = 1;
constexpr uint64 MaxReportFileBytes = uint64{1} << 30;
constexpr StringView ReportUsage =
    "usage: net-report <capture.rnetcap> [--conn <id>] [--packet <number> | --conn-events | "
    "--notes | --object <index[.generation]> | --diff <earlier capture or JSON report>] "
    "[--top <rows>] [--format text|json|csv]\n";

Result<int32> WriteTo(CommandletOutput& output, CommandletStream stream, StringView text,
                      int32 code) noexcept {
    auto written = output.write(output.context, stream, text);
    return written ? Result<int32>::Success(code) : Result<int32>::Failure(written.Error());
}

bool ParseNumber(StringView text, uint64 maximum, uint64& value) noexcept {
    value = 0;
    for (const char c : text) {
        if (c < '0' || c > '9') {
            return false;
        }

        const uint64 digit = static_cast<uint64>(c - '0');
        if (value > (maximum - digit) / 10) {
            return false;
        }

        value = value * 10 + digit;
    }

    return !text.IsEmpty();
}

bool ParseFormat(StringView text, NetReportFormat& format) noexcept {
    if (text == StringView("text")) {
        format = NetReportFormat::Text;
    } else if (text == StringView("json")) {
        format = NetReportFormat::Json;
    } else if (text == StringView("csv")) {
        format = NetReportFormat::Csv;
    } else {
        return false;
    }

    return true;
}

// "12"나 "12.3"이다. 번호는 1부터다.
bool ParseObject(StringView text, NetReportOptions& options) noexcept {
    const usize dot = text.Find(".", StringComparison::CaseSensitive);
    options.hasGeneration = dot != IndexNone;
    uint64 index = 0;
    uint64 generation = 0;
    if (!ParseNumber(options.hasGeneration ? text.SliceBytes(0, dot) : text, NetObjectId::MaxIndex,
                     index) ||
        index == 0) {
        return false;
    }

    if (options.hasGeneration &&
        !ParseNumber(text.SliceBytes(dot + 1, text.ByteCount() - dot - 1),
                     (1U << NetObjectId::GenerationBits) - 1, generation)) {
        return false;
    }

    options.showObject = true;
    options.objectIndex = static_cast<uint32>(index);
    options.objectGeneration = static_cast<uint8>(generation);
    return true;
}

// 한 번에 하나만 고르는 보고의 수다.
uint32 CountChosen(const NetReportOptions& options) noexcept {
    uint32 count = 0;
    for (const bool isChosen : {options.showPacket, options.showEvents, options.showNotes,
                                options.showObject, options.showDiff}) {
        count += isChosen ? 1 : 0;
    }

    return count;
}

bool ParseArguments(Span<const StringView> args, StringView& path, StringView& before,
                    NetReportOptions& options) noexcept {
    for (usize index = 0; index < args.Size(); ++index) {
        const StringView argument = args[index];
        if (argument == StringView("--conn-events")) {
            options.showEvents = true;
            continue;
        }

        if (argument == StringView("--notes")) {
            options.showNotes = true;
            continue;
        }

        if (!argument.StartsWith("--", StringComparison::CaseSensitive)) {
            if (!path.IsEmpty()) {
                return false;
            }

            path = argument;
            continue;
        }

        if (index + 1 == args.Size()) {
            return false;
        }

        const StringView value = args[++index];
        uint64 number = 0;
        if (argument == StringView("--format")) {
            if (!ParseFormat(value, options.format)) {
                return false;
            }
        } else if (argument == StringView("--conn")) {
            // 연결 번호는 1부터다.
            if (!ParseNumber(value, NumericLimits<uint32>::Max(), number) || number == 0) {
                return false;
            }

            options.connection = static_cast<uint32>(number);
        } else if (argument == StringView("--packet")) {
            if (!ParseNumber(value, NumericLimits<uint64>::Max(), number)) {
                return false;
            }

            options.showPacket = true;
            options.packetNumber = number;
        } else if (argument == StringView("--object")) {
            if (!ParseObject(value, options)) {
                return false;
            }
        } else if (argument == StringView("--top")) {
            if (!ParseNumber(value, NumericLimits<uint32>::Max(), number) || number == 0) {
                return false;
            }

            options.top = static_cast<uint32>(number);
        } else if (argument == StringView("--diff")) {
            if (value.IsEmpty()) {
                return false;
            }

            options.showDiff = true;
            before = value;
        } else {
            return false;
        }
    }

    return !path.IsEmpty() && CountChosen(options) <= 1;
}

// 읽지 못하면 까닭을 쓰고 거짓이다. 쓰지 못하면 그 오류다.
Result<bool> ReadInput(StringView path, Array<uint8>& bytes, CommandletOutput& output) noexcept {
    bool existed = false;
    const auto read =
        ReadWholeFile(platform::PhysicalFileSystem(), path, MaxReportFileBytes, bytes, existed);
    if (read && existed) {
        return Result<bool>::Success(true);
    }

    StringBuilder<> text(NetAllocator());
    if (auto formatted =
            text.TryAppendFormat("net-report: cannot read '{}' ({})\n", path,
                                 ErrorCodeName(read ? ErrorCode::NotFound : read.Error()));
        !formatted) {
        return Result<bool>::Failure(formatted.Error());
    }

    auto written = output.write(output.context, CommandletStream::Error, text.View());
    return written ? Result<bool>::Success(false) : Result<bool>::Failure(written.Error());
}

const char* ProblemOf(ErrorCode error, const NetReportOptions& options) noexcept {
    if (error == ErrorCode::NotFound) {
        return options.showObject ? "the capture has no notes about that object"
                                  : "the capture has no such packet";
    }

    if (error == ErrorCode::InvalidArgument) {
        return "--conn needs a capture file, not a JSON report";
    }

    return options.showDiff ? "one of them is not a readable capture file or JSON report"
                            : "not a readable capture file";
}

} // namespace

Result<int32> RunNetReportCommand(void*, Span<const StringView> args,
                                  CommandletOutput& output) noexcept {
    StringView path;
    StringView beforePath;
    NetReportOptions options;
    if (!ParseArguments(args, path, beforePath, options)) {
        return WriteTo(output, CommandletStream::Error, ReportUsage, ReportUsageExitCode);
    }

    Array<uint8> bytes(NetAllocator());
    Array<uint8> before(NetAllocator());
    auto isRead = ReadInput(path, bytes, output);
    if (isRead && isRead.Value() && options.showDiff) {
        isRead = ReadInput(beforePath, before, output);
        options.before = before.View();
    }

    if (!isRead) {
        return Result<int32>::Failure(isRead.Error());
    }

    if (!isRead.Value()) {
        return Result<int32>::Success(ReportFailureExitCode);
    }

    StringBuilder<> text(NetAllocator());
    if (auto reported = WriteNetReport(bytes.View(), options, text); !reported) {
        if (reported.Error() == ErrorCode::OutOfMemory) {
            return Result<int32>::Failure(reported.Error());
        }

        StringBuilder<> message(NetAllocator());
        if (auto formatted = message.TryAppendFormat(
                "net-report: '{}'{}{}{}: {} ({})\n", path, options.showDiff ? " and '" : "",
                beforePath, options.showDiff ? "'" : "", ProblemOf(reported.Error(), options),
                ErrorCodeName(reported.Error()));
            !formatted) {
            return Result<int32>::Failure(formatted.Error());
        }

        return WriteTo(output, CommandletStream::Error, message.View(), ReportFailureExitCode);
    }

    return WriteTo(output, CommandletStream::Output, text.View(), 0);
}

} // namespace rocks::net
