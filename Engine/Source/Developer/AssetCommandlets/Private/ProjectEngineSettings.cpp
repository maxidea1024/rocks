#include <AssetCommandlets/ProjectEngineSettings.h>

#include <AssetCommandlets/AssetCommandletSupport.h>
#include <Base/NumericLimits.h>
#include <Config/ConfigContext.h>
#include <Core/FileRead.h>
#include <Platform/File.h>

namespace rocks::commandlet_host {

namespace ProjectEngineSettings_cpp {

namespace {

// 쿠킹 프로젝트의 Engine branch 설정 파일(프로세스 설정 문맥의 Project 층 — PhysicsModule 7.1.30절
// PH6e3c)과 그 branch 이름이다.
constexpr StringView ProjectEngineSettingsFile = "Engine.json5";
constexpr StringView EngineSettingsBranch = "Engine";
// 그 파일의 크기 상한이다(실행 중 설정 로더 LoadConfigFiles처럼 상한이 없다 — 쿠킹에서만 거부되는
// 파일이 없게).
constexpr uint64 ProjectEngineSettingsMaxBytes = NumericLimits<uint64>::Max();

// 설정 진단 하나를 명령 출력 줄로 쓴다(파일 줄·열 — 위치가 없으면 파일만 — 과 필드 경로). code가
// 0이면 경고 줄이다(명령은 계속한다). 오류: 출력·할당 실패.
Result<int32> WriteConfigDiagnostic(CommandletOutput& output, Allocator& allocator, int32 code,
                                    StringView command, StringView file,
                                    const config::ConfigDiagnostic& item) noexcept {
    const StringView name = config::ConfigDiagnosticCodeName(item.code);
    const StringView kind = code == 0 ? StringView("warning ") : StringView();
    const StringView separator = item.path.IsEmpty() ? StringView() : StringView(" ");
    if (item.position.line == 0) {
        return Fail(output, allocator, command, code, "{}{}: {}: {}{}{}", kind, name, file,
                    item.path, separator, item.message);
    }

    return Fail(output, allocator, command, code, "{}{}: {}:{}:{}: {}{}{}", kind, name, file,
                item.position.line, item.position.column, item.path, separator, item.message);
}

} // namespace

} // namespace ProjectEngineSettings_cpp

Result<int32> ApplyProjectEngineSettings(CommandletOutput& output, Allocator& allocator,
                                         StringView command, config::ConfigContext& settings,
                                         platform::FileSystem& files,
                                         StringView configDirectory) noexcept {
    using namespace ProjectEngineSettings_cpp;
    StringBuilder<LineBytes> path(allocator);
    if (auto made = path.TryAppendFormat("{}/{}", configDirectory, ProjectEngineSettingsFile);
        !made) {
        return Result<int32>::Failure(made.Error());
    }

    Array<uint8> text(allocator);
    bool existed = false;
    if (auto read = ReadWholeFile(files, path.View(), ProjectEngineSettingsMaxBytes, text, existed);
        !read) {
        return read.Error() == ErrorCode::OutOfMemory
                   ? Result<int32>::Failure(read.Error())
                   : Fail(output, allocator, command, 1,
                          "{}: {}: cannot read the project engine settings",
                          ErrorCodeName(read.Error()), path.View());
    }

    config::ConfigDiagnostics& diagnostics = settings.Diagnostics();
    const usize before = diagnostics.Count();
    const usize errorsBefore = diagnostics.ErrorCount();
    const uint64 omittedBefore = diagnostics.Omitted();
    auto applied =
        existed
            ? settings.ReplaceLayerText(
                  config::ConfigLayer::Project, ProjectEngineSettingsFile, EngineSettingsBranch,
                  path.View(), StringView(reinterpret_cast<const char*>(text.Data()), text.Size()))
            : settings.Unset(config::ConfigLayer::Project, ProjectEngineSettingsFile);
    if (applied) {
        applied = settings.Sync();
    }

    if (!applied && applied.Error() == ErrorCode::OutOfMemory) {
        return Result<int32>::Failure(applied.Error());
    }

    const bool failed = !applied || diagnostics.ErrorCount() > errorsBefore ||
                        diagnostics.Omitted() > omittedBefore;
    if (failed) {
        for (usize index = before; index < diagnostics.Count(); ++index) {
            const config::ConfigDiagnostic item = diagnostics.Get(index);
            if (item.severity == config::ConfigSeverity::Error) {
                return WriteConfigDiagnostic(output, allocator, 1, command, path.View(), item);
            }
        }

        const ErrorCode error = applied ? ErrorCode::InvalidArgument : applied.Error();
        return Fail(output, allocator, command, 1,
                    "{}: {}: cannot apply the project engine settings", ErrorCodeName(error),
                    path.View());
    }

    for (usize index = before; index < diagnostics.Count(); ++index) {
        const config::ConfigDiagnostic item = diagnostics.Get(index);
        if (item.severity != config::ConfigSeverity::Warning) {
            continue;
        }

        if (auto written = WriteConfigDiagnostic(output, allocator, 0, command, path.View(), item);
            !written) {
            return written;
        }
    }

    return Result<int32>::Success(ContinueCommand);
}

} // namespace rocks::commandlet_host
