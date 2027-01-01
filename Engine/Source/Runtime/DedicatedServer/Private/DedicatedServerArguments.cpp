#include <Base/Compiler.h>
#include <DedicatedServer/DedicatedServerHost.h>

#include <Base/InitializerList.h>
#include <Config/ConfigLoader.h>
#include <Config/DeviceProfiles.h>
#include <Core/Text/NumberText.h>
#include <NetGame/NetGameSettings.h>

namespace rocks {
namespace {

bool IsBootArgument(StringView argument) noexcept {
    for (const StringView prefix :
         {config::SetArgumentPrefix, config::DeviceProfileArgumentPrefix, StringView("--trace=")}) {
        if (argument.StartsWith(prefix, StringComparison::CaseSensitive)) {
            return true;
        }
    }

    return false;
}

} // namespace

Result<DedicatedServerArguments> ParseDedicatedServerArguments(Span<const StringView> arguments,
                                                               StringView& rejected) noexcept {
    DedicatedServerArguments parsed;
    for (usize index = 0; index < arguments.Size(); ++index) {
        const StringView argument = arguments[index];
        const bool hasValue = index + 1 < arguments.Size();
        if (argument == StringView("--frames") && hasValue) {
            auto frames = TryParseUInt64(arguments[index + 1]);
            if (frames && frames.Value() != 0) {
                parsed.frames = frames.Value();
                ++index;
                continue;
            }
        } else if (argument == StringView("--config") && hasValue &&
                   !arguments[index + 1].IsEmpty()) {
            // 명령줄 인자는 NUL로 끝난다(launch::ApplicationContext::Arguments).
            parsed.configPath = arguments[index + 1].Data();
            ++index;
            continue;
        } else if (argument == StringView("--net-metrics-file") && hasValue &&
                   !arguments[index + 1].IsEmpty()) {
            parsed.metricsPath = arguments[index + 1];
            ++index;
            continue;
        } else if (argument == StringView("--net-levels-file") && hasValue &&
                   !arguments[index + 1].IsEmpty()) {
            parsed.levelsPath = arguments[index + 1];
            ++index;
            continue;
#if ROCKS_WITH_NET_BOTS
        } else if (argument == StringView("--net-bots") && hasValue) {
            const auto count = TryParseUInt64(arguments[index + 1]);
            if (count && count.Value() <= net::NetMaxServerBots) {
                parsed.bots = arguments[index + 1];
                ++index;
                continue;
            }
#endif
        } else if (argument == StringView("--exit-on-input-end")) {
            parsed.exitsOnInputEnd = true;
            continue;
        } else if (IsBootArgument(argument)) {
            continue;
        }

        rejected = argument;
        return Result<DedicatedServerArguments>::Failure(ErrorCode::InvalidArgument);
    }

    return Result<DedicatedServerArguments>::Success(parsed);
}

} // namespace rocks
