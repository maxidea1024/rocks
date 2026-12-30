#include <NetCommandlets/NetReportCommandlet.h>

#include <Base/NumericLimits.h>
#include <Core/FileRead.h>
#include <NetBase/NetMemory.h>
#include <Platform/File.h>

namespace rocks::net {
namespace {

constexpr int32 ReportUsageExitCode = 2;
constexpr int32 ReportFailureExitCode = 1;
constexpr uint64 MaxReportFileBytes = uint64{1} << 30;
constexpr StringView ReportUsage =
    "usage: net-report <capture.rnetcap> [--conn <id>] [--packet <number>] [--conn-events] "
    "[--format text|json|csv]\n";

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

bool ParseArguments(Span<const StringView> args, StringView& path,
                    NetReportOptions& options) noexcept {
    for (usize index = 0; index < args.Size(); ++index) {
        const StringView argument = args[index];
        if (argument == StringView("--conn-events")) {
            options.showEvents = true;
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
        } else {
            return false;
        }
    }

    return !path.IsEmpty() && !(options.showPacket && options.showEvents);
}

} // namespace

Result<int32> RunNetReportCommand(void*, Span<const StringView> args,
                                  CommandletOutput& output) noexcept {
    StringView path;
    NetReportOptions options;
    if (!ParseArguments(args, path, options)) {
        return WriteTo(output, CommandletStream::Error, ReportUsage, ReportUsageExitCode);
    }

    Array<uint8> bytes(NetAllocator());
    bool existed = false;
    auto read =
        ReadWholeFile(platform::PhysicalFileSystem(), path, MaxReportFileBytes, bytes, existed);
    StringBuilder<> text(NetAllocator());
    if (!read || !existed) {
        if (auto formatted =
                text.TryAppendFormat("net-report: cannot read '{}' ({})\n", path,
                                     ErrorCodeName(read ? ErrorCode::NotFound : read.Error()));
            !formatted) {
            return Result<int32>::Failure(formatted.Error());
        }

        return WriteTo(output, CommandletStream::Error, text.View(), ReportFailureExitCode);
    }

    if (auto reported = WriteNetReport(bytes.View(), options, text); !reported) {
        if (reported.Error() == ErrorCode::OutOfMemory) {
            return Result<int32>::Failure(reported.Error());
        }

        StringBuilder<> message(NetAllocator());
        const char* problem = reported.Error() == ErrorCode::NotFound
                                  ? "the capture has no such packet"
                                  : "not a readable capture file";
        if (auto formatted = message.TryAppendFormat("net-report: '{}': {} ({})\n", path, problem,
                                                     ErrorCodeName(reported.Error()));
            !formatted) {
            return Result<int32>::Failure(formatted.Error());
        }

        return WriteTo(output, CommandletStream::Error, message.View(), ReportFailureExitCode);
    }

    return WriteTo(output, CommandletStream::Output, text.View(), 0);
}

} // namespace rocks::net
