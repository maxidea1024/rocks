#include <AssetCommandlets/CommandNuggetCache.h>

#include <AssetCommandlets/AssetCommandletSupport.h>
#include <AssetRuntime/AssetDiagnosticCode.h>
#include <Core/Text/StringBuilder.h>
#include <Platform/File.h>

namespace rocks::commandlet_host {

namespace CommandNuggetCache_cpp {

namespace {

// 명령 끝 너겟 캐시 종료의 Put 대기 기한이다(처리기는 동기 Get·Put만 써서 진행 중 요청이 없다 —
// 방어적 기한).
constexpr uint32 NuggetShutdownDrainMilliseconds = 10000;

// 너겟 설정 거부 칸의 설명이다.
Result<void> AppendNuggetField(StringBuilderBase& out,
                               const NuggetSettingsFailure& failure) noexcept {
    switch (failure.field) {
    case NuggetSettingsField::File:
        return out.TryAppend("the file is too large");
    case NuggetSettingsField::Json:
        return out.TryAppendFormat("invalid JSON5 at {}:{}", failure.line, failure.column);
    case NuggetSettingsField::Root:
        return out.TryAppend("the root is not an object");
    case NuggetSettingsField::UnknownKey:
        return out.TryAppend("unknown key");
    case NuggetSettingsField::Backend:
        return out.TryAppend("invalid backend");
    case NuggetSettingsField::Required:
        return out.TryAppend("invalid required");
    case NuggetSettingsField::LocalPath:
        return out.TryAppend("invalid localPath");
    case NuggetSettingsField::Generation:
        return out.TryAppend("invalid generation");
    case NuggetSettingsField::None:
        break;
    }

    return out.TryAppend("cannot read");
}

} // namespace

} // namespace CommandNuggetCache_cpp

CommandNuggetCache::CommandNuggetCache(Allocator& allocator, platform::FileSystem& files) noexcept
    : allocator_(allocator), files_(files), cache_(allocator, files, clock_) {
}

CommandNuggetCache::~CommandNuggetCache() noexcept {
    cache_.Shutdown(CommandNuggetCache_cpp::NuggetShutdownDrainMilliseconds);
}

Result<int32> CommandNuggetCache::Open(CommandletOutput& output, StringView command,
                                       StringView projectRoot) noexcept {
    using namespace CommandNuggetCache_cpp;
    NuggetSettingsFailure nuggetFailure;
    auto nuggetSettings = ReadNuggetCacheSettings(allocator_, files_, projectRoot, &nuggetFailure);
    if (!nuggetSettings) {
        if (nuggetSettings.Error() == ErrorCode::OutOfMemory) {
            return Result<int32>::Failure(nuggetSettings.Error());
        }

        StringBuilder<LineBytes> field(allocator_);
        if (auto made = AppendNuggetField(field, nuggetFailure); !made) {
            return Result<int32>::Failure(made.Error());
        }

        // 거부 칸이 없으면 읽기 오류다(코드 자리에 원인 오류).
        const char* code = nuggetFailure.field != NuggetSettingsField::None
                               ? AssetDiagnosticName(AssetDiagnosticCode::InvalidSetting)
                               : ErrorCodeName(nuggetSettings.Error());
        return Fail(output, allocator_, command, 1, "{}: {}/{}: {} ({})", code, projectRoot,
                    NuggetSettingsFile, field.View(), ErrorCodeName(nuggetSettings.Error()));
    }

    String resolved(allocator_);
    if (auto made = ResolveNuggetLocalPath(nuggetSettings.Value(), projectRoot, resolved); !made) {
        return Result<int32>::Failure(made.Error());
    }

    if (auto opened = cache_.Open(nuggetSettings.Value(), projectRoot); !opened) {
        return opened.Error() == ErrorCode::OutOfMemory
                   ? Result<int32>::Failure(opened.Error())
                   : Fail(output, allocator_, command, 1, "{}: {}: cannot open the nugget cache",
                          ErrorCodeName(opened.Error()), resolved.View());
    }

    if (cache_.OpenError() != ErrorCode::None) {
        if (auto written =
                Fail(output, allocator_, command, 0, "{}: {}: warning NuggetCacheDisabled",
                     ErrorCodeName(cache_.OpenError()), resolved.View());
            !written) {
            return written;
        }
    }

    return Result<int32>::Success(ContinueCommand);
}

} // namespace rocks::commandlet_host
