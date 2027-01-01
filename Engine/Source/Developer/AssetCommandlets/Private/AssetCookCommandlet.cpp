#include <AssetCommandlets/AssetCookCommandlet.h>
#include <AssetCommandlets/AssetCommandletSupport.h>
#include <AssetCommandlets/CommandNuggetCache.h>
#include <AssetCommandlets/ProjectEngineSettings.h>

#include <AssetCooker/CookConfig.h>
#include <AssetCooker/CookHeaderHashes.h>
#include <AssetCooker/CookProject.h>
#include <AssetDatabase/ProjectCookPluginMounts.h>
#include <AssetRuntime/AssetDiagnosticCode.h>
#include <AssetRuntime/LocalizedAssetCulture.h>
#include <Base/NumericLimits.h>
#include <Config/ConfigContext.h>
#include <Core/Build/BuildInfo.h>
#include <Core/FileRead.h>
#include <Core/Math/MathUtility.h>
#include <Core/ScopeExit.h>
#include <Core/Text/NumberText.h>
#include <Core/Text/Path.h>
#include <HostConfig/HostSettings.h>
#include <LocalizationTools/GameTextCook.h>
#include <ModuleLoader/ModuleLoader.h>
#include <Object/ObjectRegistry.h>
#include <Platform/Clock.h>
#include <Platform/File.h>

// asset-cook 명령 구현이다(Docs/Design/AssetSystem 13절, 10.2절 "A4e 구현 세부" — A4e1).
// 쿠킹 흐름은 CookProject(AssetCooker)가 맡고 여기서는 인수·세션·설정·너겟 캐시·출력만 다룬다.
namespace rocks::commandlet_host {

namespace {

constexpr StringView CookName = "asset-cook";
constexpr StringView CookUsage =
    "usage: asset-cook --profile=<id> [<path>...] [--verify-nuggets] "
    "[--verify-nuggets-source=local|remote] [--json] [--project=<dir>] [--wait=<seconds>] "
    "[--workers=<n>] [--sparks-program=<file>...]\n"
    "       asset-cook --engine --profile=<id> [--verify-nuggets] [--json] [--wait=<seconds>] "
    "[--workers=<n>]\n";
// 쿠킹 설정·보고서 struct를 등록하는 모듈이다.
constexpr StringView CookerModule = "AssetCooker";
constexpr StringView VerifySourceLocal = "local";
constexpr StringView VerifySourceRemote = "remote";
// --json이 읽어 쓰는 보고서 크기 상한이다.
constexpr uint64 CookReportPrintMaxBytes = 64ull * 1024 * 1024;

// `--sparks-program`을 받는 최대 횟수다(뺀 코드의 구분 수).
constexpr usize MaxSparksPrograms = 3;

// asset-cook의 인자다.
struct CookArgs {
    explicit CookArgs(Allocator& allocator) noexcept : sparksPrograms(allocator), paths(allocator) {
    }

    StringView project;
    StringView wait;
    StringView profile;
    StringView source;
    StringView workers;
    // workers를 읽은 값이다(없으면 0 — 기본값대로).
    uint32 workerCount = 0;
    bool verify = false;
    bool json = false;
    bool help = false;
    // Sparks 프로그램 목록이다(ScriptRuntime 38-EI6f3b.ko.md 32.129절 b2-D10 — 프로젝트 쿠킹만).
    // 뺀 코드의 구분마다 하나씩 여러 번 받는다(SparksRelease 4절).
    Array<StringView> sparksPrograms;
    // 엔진 전용 쿠킹(10.3.1절 A4f4 4번 — 프로젝트·경로·대조 원천과 함께 쓰지 않는다)이다.
    bool engine = false;
    Array<StringView> paths;
};

// 인자를 읽는다. 사용법 위반은 false, 할당 실패는 오류다.
Result<bool> ParseCook(Span<const StringView> args, CookArgs& out) noexcept {
    if (args.Size() == 1 && args[0] == "--help") {
        out.help = true;
        return Result<bool>::Success(true);
    }

    for (StringView argument : args) {
        if (!argument.StartsWith("--", StringComparison::CaseSensitive)) {
            if (argument.IsEmpty()) {
                return Result<bool>::Success(false);
            }

            if (auto pushed = out.paths.TryPushBack(argument); !pushed) {
                return Result<bool>::Failure(pushed.Error());
            }

            continue;
        }

        bool* const flags[] = {&out.verify, &out.json, &out.engine};
        const StringView flagNames[] = {"--verify-nuggets", "--json", "--engine"};
        constexpr usize FlagCount = 3;
        bool matched = false;
        for (usize index = 0; index < FlagCount && !matched; ++index) {
            if (argument == flagNames[index]) {
                if (*flags[index]) {
                    return Result<bool>::Success(false);
                }

                *flags[index] = true;
                matched = true;
            }
        }

        constexpr StringView ProgramOption = "--sparks-program=";
        if (argument.StartsWith(ProgramOption, StringComparison::CaseSensitive)) {
            const StringView value = argument.SliceBytes(
                ProgramOption.ByteCount(), argument.ByteCount() - ProgramOption.ByteCount());
            // 구분이 셋이라 넷은 언제나 겹친다. 같은 파일 둘도 마찬가지다.
            bool valid = !value.IsEmpty() && out.sparksPrograms.Size() < MaxSparksPrograms;
            for (StringView known : out.sparksPrograms) {
                valid = valid && known != value;
            }

            if (!valid) {
                return Result<bool>::Success(false);
            }

            if (auto pushed = out.sparksPrograms.TryPushBack(value); !pushed) {
                return Result<bool>::Failure(pushed.Error());
            }

            continue;
        }

        StringView* const slots[] = {&out.project, &out.wait, &out.profile, &out.source,
                                     &out.workers};
        const StringView names[] = {
            "--project=", "--wait=", "--profile=", "--verify-nuggets-source=", "--workers="};
        constexpr usize SlotCount = 5;
        for (usize index = 0; index < SlotCount && !matched; ++index) {
            if (argument.StartsWith(names[index], StringComparison::CaseSensitive)) {
                const StringView value = argument.SliceBytes(
                    names[index].ByteCount(), argument.ByteCount() - names[index].ByteCount());
                if (!slots[index]->IsEmpty() || value.IsEmpty()) {
                    return Result<bool>::Success(false);
                }

                *slots[index] = value;
                matched = true;
            }
        }

        if (!matched) {
            return Result<bool>::Success(false);
        }
    }

    // source는 verify와 함께만, local·remote만 받는다(효과 없는 옵션을 조용히 받지 않는다).
    if (!out.source.IsEmpty() &&
        (!out.verify || (out.source != VerifySourceLocal && out.source != VerifySourceRemote))) {
        return Result<bool>::Success(false);
    }

    // 엔진 전용은 프로젝트·경로 인자·대조 원천(프로젝트 너겟 설정)·Sparks 프로그램(프로젝트
    // 스크립트)과 함께 쓰지 않는다.
    if (out.engine && (!out.project.IsEmpty() || !out.paths.IsEmpty() || !out.source.IsEmpty() ||
                       !out.sparksPrograms.IsEmpty())) {
        return Result<bool>::Success(false);
    }

    if (!out.workers.IsEmpty()) {
        auto workers = TryParseUInt32(out.workers);
        if (!workers || workers.Value() == 0) {
            return Result<bool>::Success(false);
        }

        out.workerCount = workers.Value();
    }

    uint32 milliseconds = 0;
    return Result<bool>::Success(!out.profile.IsEmpty() &&
                                 ParseWaitMilliseconds(out.wait, milliseconds));
}

// `--wait` 마감 시각 하나에서 남은 밀리초다(10.3.1절 A4f4 1번).
uint32 RemainingWait(uint32 waitMilliseconds, uint64 startNanoseconds) noexcept {
    return RemainingWaitMilliseconds(waitMilliseconds, startNanoseconds,
                                     platform::MonotonicNanoseconds());
}

// 쿠킹 루트 잠금을 잡는다(실패하면 줄을 쓰고 failure에 종료 코드를 둔다).
bool LockCookRoot(CommandletOutput& output, Allocator& allocator, CookRootLock& lock,
                  StringView saved, StringView profile, StringView root, uint32 waitMilliseconds,
                  Result<int32>& failure) noexcept {
    if (auto held = lock.Acquire(allocator, saved, CookRootKind::Game, profile, waitMilliseconds);
        !held) {
        failure = held.Error() == ErrorCode::OutOfMemory ? Result<int32>::Failure(held.Error())
                  : held.Error() == ErrorCode::Busy
                      ? Fail(output, allocator, CookName, 1,
                             "Busy: {}: the cook root is locked by another process; use "
                             "--wait=<seconds>",
                             root)
                      : Fail(output, allocator, CookName, 1, "{}: {}: cannot lock the cook root",
                             ErrorCodeName(held.Error()), root);
        return false;
    }

    return true;
}

// 설정 실패 파일의 경로다(파일 밖 판정 — id 형식·합친 값 — 은 `TargetProfiles/<id>`).
Result<void> AppendConfigFile(StringBuilderBase& out, const CookConfigContext& context,
                              StringView profile, CookConfigFile file) noexcept {
    switch (file) {
    case CookConfigFile::EngineProfile:
        return out.TryAppendFormat("{}/{}/{}.json5", context.engineConfigDirectory,
                                   TargetProfileDirectory, profile);
    case CookConfigFile::ProjectProfile:
        return out.TryAppendFormat("{}/{}/{}.json5", context.projectConfigDirectory,
                                   TargetProfileDirectory, profile);
    case CookConfigFile::CookSettings:
        return out.TryAppendFormat("{}/{}", context.projectConfigDirectory, CookSettingsFile);
    case CookConfigFile::EngineContent:
        return out.TryAppendFormat("{}/{}", context.engineConfigDirectory, EngineContentFile);
    case CookConfigFile::None:
        break;
    }

    return out.TryAppendFormat("{}/{}", TargetProfileDirectory, profile);
}

// 설정 실패 칸의 설명이다(배열 칸은 순번을 붙인다).
Result<void> AppendConfigField(StringBuilderBase& out, const CookConfigFailure& failure) noexcept {
    switch (failure.field) {
    case CookConfigField::File:
        return out.TryAppend("the file is too large");
    case CookConfigField::Json:
        return out.TryAppendFormat("invalid JSON5 at {}:{}", failure.line, failure.column);
    case CookConfigField::Text:
        return out.TryAppend("invalid values");
    case CookConfigField::Id:
        return out.TryAppend("invalid id");
    case CookConfigField::BulkAlignment:
        return out.TryAppend("invalid bulkAlignment");
    case CookConfigField::AlwaysCook:
        return out.TryAppendFormat("invalid alwaysCook[{}]", failure.index);
    case CookConfigField::NeverCook:
        return out.TryAppendFormat("invalid neverCook[{}]", failure.index);
    case CookConfigField::PrimaryAssetType:
        return out.TryAppendFormat("invalid primaryAssets[{}].type", failure.index);
    case CookConfigField::PrimaryAssetDirectory:
        return out.TryAppendFormat("invalid primaryAssets[{}].directories[{}]", failure.index,
                                   failure.item);
    case CookConfigField::GraphicsBackends:
        return out.TryAppendFormat("invalid graphicsBackends[{}]", failure.index);
    case CookConfigField::PreviewGraphicsBackends:
        return out.TryAppendFormat("invalid previewGraphicsBackends[{}]", failure.index);
    case CookConfigField::ShaderFormats:
        // index는 backend 번호다(목록에 없는 키만 Map 순서 번호 — 10.3.1절 판정 순서).
        return out.TryAppendFormat("invalid shaderFormats (entry {})", failure.index);
    case CookConfigField::TextureLodGroup:
        // index는 TextureGroup 값이다(12.14절 검증 — 크기·mipGen·mipLoadOptions).
        return out.TryAppendFormat("invalid textureLodGroups entry (TextureGroup value {})",
                                   failure.index);
    case CookConfigField::AudioCook: {
        // index는 AudioCookFieldIndex다(Docs/Design/AudioSystem 3.39.1절 — 이름은 그 순서).
        constexpr const char* AudioCookFieldNames[] = {
            "resampleForDevice",         "maxSampleRate", "highSampleRate",
            "mediumSampleRate",          "lowSampleRate", "minSampleRate",
            "compressionQualityModifier"};
        constexpr uint32 AudioCookFieldCount =
            sizeof(AudioCookFieldNames) / sizeof(AudioCookFieldNames[0]);
        static_assert(AudioCookFieldCount == static_cast<uint32>(AudioCookFieldIndex::Count),
                      "audioCook field names must match AudioCookFieldIndex");
        return failure.index < AudioCookFieldCount
                   ? out.TryAppendFormat("invalid audioCook.{}", AudioCookFieldNames[failure.index])
                   : out.TryAppend("invalid audioCook");
    }

    case CookConfigField::LayeredBudget:
        return failure.index == 0
                   ? out.TryAppendFormat("invalid shaderSettings.layeredBytesPerPixel ({} to {})",
                                         LayeredMinBytesPerPixel, LayeredMaxBytesPerPixel)
                   : out.TryAppendFormat("invalid shaderSettings.layeredClosuresPerPixel (1 to {})",
                                         LayeredMaxClosuresPerPixel);
    case CookConfigField::MeshDistanceFields:
        return failure.index == 0
                   ? out.TryAppendFormat("invalid meshDistanceFields.maxMeshResolution ({} to {})",
                                         MeshDistanceFieldMinResolution,
                                         MeshDistanceFieldMaxResolution)
                   : out.TryAppendFormat("invalid meshDistanceFields.voxelDensity (above 0, up to "
                                         "{})",
                                         MeshDistanceFieldMaxVoxelDensity);
    case CookConfigField::MeshLodGroup:
        // index는 테이블 차례다(이름과 값의 범위 — Docs/Design/MeshAnimationAssets 5.8.1절).
        return out.TryAppendFormat("invalid meshLodGroups entry {} (name or a value out of range)",
                                   failure.index);
    case CookConfigField::RequiredAsset: {
        // item은 EngineRequiredAssetField다(10.4절 결정 1).
        constexpr const char* RequiredAssetFieldNames[] = {"path", "id", "type"};
        constexpr uint32 RequiredAssetFieldCount =
            sizeof(RequiredAssetFieldNames) / sizeof(RequiredAssetFieldNames[0]);
        return out.TryAppendFormat(
            "invalid requiredAssets[{}].{}", failure.index,
            failure.item < RequiredAssetFieldCount ? RequiredAssetFieldNames[failure.item] : "?");
    }

    case CookConfigField::RenderPaths:
        return out.TryAppendFormat(
            "invalid renderPaths[{}] (ForwardPlus, Deferred or DeferredLayered, once each)",
            failure.index);
    case CookConfigField::Cultures:
        // item은 LocalizedCultureFolder다(Valid면 앞 원소와 같은 이름).
        return failure.item == static_cast<uint32>(LocalizedCultureFolder::Valid)
                   ? out.TryAppendFormat("invalid cultures[{}] (listed twice)", failure.index)
                   : out.TryAppendFormat(
                         "invalid cultures[{}] ({})", failure.index,
                         LocalizedCultureFolderName(static_cast<LocalizedCultureFolder>(
                             static_cast<uint8>(failure.item))));
    case CookConfigField::None:
        break;
    }

    // 칸이 없는 거부는 엔진 프로파일 파일이 없는 것이다(나머지는 읽기 오류).
    return out.TryAppend(failure.code != AssetDiagnosticCode::None ? "the file does not exist"
                                                                   : "cannot read");
}

// 설정 읽기 실패를 쓴다: 값 대입 진단 줄들과 `<코드>: <파일>: <칸> (<원인 오류>)` 한 줄이다.
Result<int32> WriteConfigFailure(CommandletOutput& output, Allocator& allocator,
                                 const CookConfigContext& context, StringView profile,
                                 const reflection_text::TextDiagnostics& diagnostics,
                                 const CookConfigFailure& failure, ErrorCode error) noexcept {
    if (error == ErrorCode::OutOfMemory) {
        return Result<int32>::Failure(error);
    }

    for (usize index = 0; index < diagnostics.Count(); ++index) {
        const auto entry = diagnostics.Get(index);
        auto written = Fail(output, allocator, CookName, 1, "{}: {}: {}",
                            AssetTextDiagnosticName(entry.code), entry.path, entry.message);
        if (!written) {
            return written;
        }
    }

    StringBuilder<LineBytes> file(allocator);
    StringBuilder<LineBytes> field(allocator);
    if (auto made = AppendConfigFile(file, context, profile, failure.file); !made) {
        return Result<int32>::Failure(made.Error());
    }

    if (auto made = AppendConfigField(field, failure); !made) {
        return Result<int32>::Failure(made.Error());
    }

    const char* code = failure.code != AssetDiagnosticCode::None ? AssetDiagnosticName(failure.code)
                                                                 : ErrorCodeName(error);
    return Fail(output, allocator, CookName, 1, "{}: {}: {} ({})", code, file.View(), field.View(),
                ErrorCodeName(error));
}

// 진단 대상 텍스트다: 에셋이면 색인의 논리 경로(고유하게 없으면 AssetId), 에셋이 없는 경로
// 진단은 부분 쿠킹의 인자 경로·전체 쿠킹의 `alwaysCook[<순번>]`, 그 밖은 쿠킹 루트다. roots는
// 실제로 부분 쿠킹했을 때만 인자 경로다(기존 매니페스트가 없거나 깨져 전체 쿠킹으로 바뀌면 비어
// 있다 — 그때 순번은 alwaysCook 순번이다).
Result<void> AppendTarget(StringBuilderBase& out, const AssetIndex* index, AssetId asset,
                          const CookDiagnostic& diagnostic, Span<const StringView> roots,
                          StringView root) noexcept {
    if (!asset.IsNull()) {
        if (index == nullptr) {
            return out.TryAppendFormat("{}", asset);
        }

        if (auto found = index->FindById(asset); found) {
            return out.TryAppend(found.Value()->path.View());
        }

        return out.TryAppendFormat("{}", asset);
    }

    const bool pathCode = diagnostic.code == AssetDiagnosticCode::InvalidPath ||
                          diagnostic.code == AssetDiagnosticCode::DuplicatePath;
    if (pathCode && diagnostic.setting < roots.Size()) {
        return out.TryAppend(roots[diagnostic.setting]);
    }

    if (pathCode) {
        return out.TryAppendFormat("alwaysCook[{}]", diagnostic.setting);
    }

    return out.TryAppend(root);
}

// 쿠킹 진단을 한 줄씩 쓴다.
Result<int32> WriteDiagnostics(CommandletOutput& output, Allocator& allocator,
                               const AssetIndex* index, const CookProjectResult& result,
                               Span<const StringView> paths, StringView root) noexcept {
    const Span<const StringView> roots = result.partial ? paths : Span<const StringView>{};
    for (const CookDiagnostic& diagnostic : result.diagnostics) {
        StringBuilder<LineBytes> line(allocator);
        const char* code = diagnostic.code != AssetDiagnosticCode::None
                               ? AssetDiagnosticName(diagnostic.code)
                               : ErrorCodeName(diagnostic.error);
        Result<void> made = line.TryAppendFormat("{}: ", code);
        if (made) {
            made = AppendTarget(line, index, diagnostic.asset, diagnostic, roots, root);
        }

        if (made) {
            made = line.TryAppendFormat(": {}", diagnostic.warning ? "warning" : "error");
        }

        if (made && diagnostic.code != AssetDiagnosticCode::None &&
            diagnostic.error != ErrorCode::None) {
            made = line.TryAppendFormat(" {}", ErrorCodeName(diagnostic.error));
        }

        if (made && !diagnostic.related.IsNull()) {
            made = line.TryAppend(" (related ");
            if (made) {
                made = AppendTarget(line, index, diagnostic.related, diagnostic, roots, root);
            }

            if (made) {
                made = line.TryAppend(")");
            }
        }

        if (!made) {
            return Result<int32>::Failure(made.Error());
        }

        if (auto written = Fail(output, allocator, CookName, 0, "{}", line.View()); !written) {
            return written;
        }
    }

    return Result<int32>::Success(0);
}

// 쿠킹 결과를 쓴다: 함수 오류는 실패 줄(단계가 멈췄으면 정체성·호출·형식, 문구를 쓰지 못했으면
// 언어), 그 밖은 진단 줄 →
// `--json`이면 보고서, 아니면 요약 줄. 종료 코드는 게시했으면 0이다.
Result<int32> WriteCookOutcome(CommandletOutput& output, Allocator& allocator,
                               platform::FileSystem& files, const AssetIndex* index,
                               Span<const StringView> paths, StringView root, StringView profile,
                               bool json, const Result<void>& cooked,
                               const CookProjectResult& result) noexcept {
    if (!cooked) {
        if (cooked.Error() == ErrorCode::OutOfMemory) {
            return Result<int32>::Failure(cooked.Error());
        }

        // 단계가 멈췄으면 그 정체성·호출·형식을 적는다(교차 검증 3 — 보고서가 없다).
        const CookArtifactFailure& stage = result.stageFailure;
        if (stage.call != CookArtifactCall::None) {
            return Fail(output, allocator, CookName, 1, "{}: {}: stage {} {}({}): the cook failed",
                        ErrorCodeName(cooked.Error()), root, stage.stage,
                        CookArtifactCallName(stage.call), stage.formatId.View());
        }

        if (!result.failedText.IsEmpty()) {
            return Fail(output, allocator, CookName, 1,
                        "{}: {}: could not write the texts of the culture '{}'",
                        ErrorCodeName(cooked.Error()), root, result.failedText.View());
        }

        if (!result.failedScriptProgram.IsEmpty()) {
            return Fail(output, allocator, CookName, 1,
                        "{}: {}: could not write the Sparks program '{}'",
                        ErrorCodeName(cooked.Error()), root, result.failedScriptProgram.View());
        }

        return Fail(output, allocator, CookName, 1, "{}: {}: the cook failed",
                    ErrorCodeName(cooked.Error()), root);
    }

    if (auto written = WriteDiagnostics(output, allocator, index, result, paths, root); !written) {
        return written;
    }

    const int32 code = result.published ? 0 : 1;
    if (json) {
        StringBuilder<LineBytes> path(allocator);
        if (auto made = path.TryAppendFormat("{}/{}", root, CookReportFileName); !made) {
            return Result<int32>::Failure(made.Error());
        }

        Array<uint8> report(allocator);
        bool existed = false;
        if (auto read = ReadWholeFile(files, path.View(), CookReportPrintMaxBytes, report, existed);
            !read || !existed) {
            const ErrorCode error = read ? ErrorCode::NotFound : read.Error();
            return error == ErrorCode::OutOfMemory
                       ? Result<int32>::Failure(error)
                       : Fail(output, allocator, CookName, 1, "{}: {}: cannot read the cook report",
                              ErrorCodeName(error), path.View());
        }

        return Write(output, CommandletStream::Output,
                     StringView(reinterpret_cast<const char*>(report.Data()), report.Size()), code);
    }

    StringBuilder<LineBytes> summary(allocator);
    if (auto made = summary.TryAppendFormat(
            "{}: {} {} targets {} cooked {} reused {} bytes {}{}\n", CookName, profile,
            result.published ? "published" : "not published", result.targets, result.cooked,
            result.reused, result.bytesWritten, result.partial ? " partial" : "");
        !made) {
        return Result<int32>::Failure(made.Error());
    }

    return Write(output, CommandletStream::Output, summary.View(), code);
}

} // namespace

Result<int32> RunAssetCookCommand(void* context, Span<const StringView> args,
                                  CommandletOutput& output) noexcept {
    const AssetCommandContext& command = *static_cast<const AssetCommandContext*>(context);
    Allocator& allocator = *command.allocator;
    CookArgs parsed(allocator);
    auto valid = ParseCook(args, parsed);
    if (!valid) {
        return Result<int32>::Failure(valid.Error());
    }

    if (parsed.help) {
        return Write(output, CommandletStream::Output, CookUsage, 0);
    }

    if (!valid.Value()) {
        return Write(output, CommandletStream::Error, CookUsage, 2);
    }

    // Sparks 쿠킹 준비가 없는 호스트(시험 호스트 등)는 옵션을 받지 않는다(b2-D10).
    if (!parsed.sparksPrograms.IsEmpty() && command.cookScripts.begin == nullptr) {
        return Fail(output, allocator, CookName, 2,
                    "--sparks-program needs a host with Sparks cook support");
    }

    // 원격 대조는 Rockpile backend가 생기기 전까지 받지 않는다(9.1절 결정 16).
    if (parsed.source == VerifySourceRemote) {
        return Fail(output, allocator, CookName, 1,
                    "Unsupported: remote: the Rockpile nugget backend is not available");
    }

    // `--wait` 마감 시각은 하나다(에셋 DB 잠금 → 쿠킹 루트 잠금 — 10.3.1절 A4f4 1번).
    uint32 waitMilliseconds = 0;
    (void)ParseWaitMilliseconds(parsed.wait, waitMilliseconds);
    const uint64 waitStart = platform::MonotonicNanoseconds();
    // 엔진 전용 쿠킹은 엔진 전용 배치 세션의 같은 흐름이다(10.4절 "EC2 구현 세부" 4 — 잠금·색인·
    // 쿠킹 루트·CookSettings·너겟이 모두 엔진 디렉터리의 것).
    const AssetSessionScope scope =
        parsed.engine ? AssetSessionScope::EngineOnly : AssetSessionScope::Project;
    EditSession session(command);
    Result<int32> failure = Result<int32>::Success(1);
    if (!OpenSession(output, allocator, CookName, parsed.project, command.engineDirectory,
                     parsed.wait, true, session, failure, scope)) {
        return failure;
    }

    // 세션 등록기가 붙어 있으므로 쿠커 모듈의 타입(설정·보고서 struct)이 세션 Registry에 들어간다.
    if (auto loaded = command.modules->Load(CookerModule); !loaded.IsOk()) {
        const ErrorCode error =
            loaded.error != ErrorCode::None ? loaded.error : ErrorCode::Unsupported;
        return error == ErrorCode::OutOfMemory
                   ? Result<int32>::Failure(error)
                   : Fail(output, allocator, CookName, 1, "{}: {}: cannot start the cooker module",
                          ErrorCodeName(error), CookerModule);
    }

    // 엔진 설정은 세션 배치의 엔진 디렉터리다(문맥 재정의 — 명령 시험, 없으면 FindEngineDirectory).
    StringBuilder<LineBytes> engineConfig(allocator);
    if (auto made = engineConfig.TryAppendFormat("{}/Config", session.layout.EngineDirectory());
        !made) {
        return Result<int32>::Failure(made.Error());
    }

    platform::FileSystem& files = platform::PhysicalFileSystem();
    EditorPackageSet& packages = session.service->Packages();
    // 엔진 전용 배치의 Config는 엔진 Config다: CookSettings는 그 파일(10.3절 7항)이고, 프로필은
    // 엔진 파일만 읽는다(프로젝트 층 없음).
    CookConfigContext config{&allocator,
                             &files,
                             &packages.Registry(),
                             packages.Access(),
                             &session.types.Types(),
                             engineConfig.View(),
                             session.layout.ConfigDirectory(),
                             &session.layout};
    CookConfigContext profileConfig = config;
    if (parsed.engine) {
        profileConfig.projectConfigDirectory = StringView();
    }

    TargetProfile profile(allocator);
    CookSettings settings(allocator);
    EngineContentSettings engineContent(allocator);
    CookConfigFailure configFailure;
    if (auto read = ReadTargetProfile(profileConfig, parsed.profile, profile, session.diagnostics,
                                      &configFailure);
        !read) {
        return WriteConfigFailure(output, allocator, profileConfig, parsed.profile,
                                  session.diagnostics, configFailure, read.Error());
    }

    if (auto read = ReadCookSettings(config, settings, session.diagnostics, &configFailure);
        !read) {
        return WriteConfigFailure(output, allocator, config, parsed.profile, session.diagnostics,
                                  configFailure, read.Error());
    }

    // 엔진 콘텐츠 설정은 필수다(10.4절 결정 1).
    if (auto read =
            ReadEngineContentSettings(config, engineContent, session.diagnostics, &configFailure);
        !read) {
        return WriteConfigFailure(output, allocator, config, parsed.profile, session.diagnostics,
                                  configFailure, read.Error());
    }

    // 세 struct는 위에서 읽혔으므로 등록되어 있다 — 해시 실패는 할당 실패뿐이다.
    // 에디터 원천 매니페스트(MakeEditorSourceManifest)와 같은 계산이다(22.4절 1).
    auto headerHashes = HashCookHeader(config, profile, settings, engineContent);
    if (!headerHashes) {
        return Result<int32>::Failure(headerHashes.Error());
    }

    CommandNuggetCache commandNuggets(allocator, files);
    auto nuggetsOpened = commandNuggets.Open(output, CookName, session.layout.Root());
    if (!nuggetsOpened || nuggetsOpened.Value() != ContinueCommand) {
        return nuggetsOpened;
    }

    NuggetCache& nuggets = commandNuggets.Get();
    StringBuilder<LineBytes> root(allocator);
    if (auto made = AppendCookedRoot(root, session.layout.SavedDirectory(), CookRootKind::Game,
                                     profile.id.View());
        !made) {
        return Result<int32>::Failure(made.Error());
    }

    // 처리기는 등록 때 프로젝트 설정을 읽는다(PhysicsModule 7.1.30절 PH6e3c — 엔진 전용 쿠킹은
    // 프로젝트 층이 없다).
    if (command.settings != nullptr && !parsed.engine) {
        auto added = ApplyProjectEngineSettings(output, allocator, CookName, *command.settings,
                                                files, session.layout.ConfigDirectory());
        if (!added || added.Value() != ContinueCommand) {
            return added;
        }
    }

    // 대상에서 꺼지는 플러그인의 콘텐츠는 쿠킹하지 않는다(4.8절 8). 게임이 모르는 플러그인 타입이
    // 든 결과는 오류다(Docs/Design/BuildTargets 3.15절 BD66 — 처리기가 등록 때 이 목록을 읽는다).
    ProjectCookPluginMounts pluginMounts(allocator);
    if (auto collected = pluginMounts.Collect(session.layout, profile.id.View()); !collected) {
        return collected.Error() == ErrorCode::OutOfMemory
                   ? Result<int32>::Failure(collected.Error())
                   : Fail(output, allocator, CookName, 1, "{}: {}",
                          ErrorCodeName(collected.Error()), pluginMounts.ErrorText());
    }

    DefaultCookProcessor processor;
    CookProcessorTable processors(allocator, session.types.Types(), processor);
    processors.SetSettings(&settings);
    processors.SetUnavailableTypes(pluginMounts.UnavailableTypes());
    const AssetCookProcessorSetup& setup = command.cookProcessors;
    if (setup.prepare != nullptr) {
        if (auto prepared = setup.prepare(setup.state, session); !prepared) {
            return prepared.Error() == ErrorCode::OutOfMemory
                       ? Result<int32>::Failure(prepared.Error())
                       : Fail(output, allocator, CookName, 1, "{}: cannot prepare cook processors",
                              ErrorCodeName(prepared.Error()));
        }
    }

    if (setup.registerProcessors != nullptr) {
        if (auto registered = setup.registerProcessors(setup.state, processors); !registered) {
            return registered.Error() == ErrorCode::OutOfMemory
                       ? Result<int32>::Failure(registered.Error())
                       : Fail(output, allocator, CookName, 1, "{}: cannot register cook processors",
                              ErrorCodeName(registered.Error()));
        }
    }

    ROCKS_ON_SCOPE_EXIT {
        if (command.cookProcessors.releaseTypes != nullptr) {
            command.cookProcessors.releaseTypes(command.cookProcessors.state);
        }
    };

    // Sparks 프로그램은 처리기 등록 뒤·쿠킹 전에 세운다(b2-D10 — 레벨 처리기에 키 공급을 건다).
    // 원인 로그는 begin이 남긴다(프로그램 없음·링크 거부는 성공 — 그 레벨만 실패한다, R1·R3).
    bool scriptsBegun = false;
    ROCKS_ON_SCOPE_EXIT {
        if (scriptsBegun) {
            command.cookScripts.end(command.cookScripts.state);
        }
    };
    AssetCookScriptOutput scripts;
    if (!parsed.sparksPrograms.IsEmpty()) {
        Array<String> programPaths(allocator);
        Array<StringView> programFiles(allocator);
        for (StringView program : parsed.sparksPrograms) {
            auto programFile = AbsoluteCommandPath(allocator, program);
            if (!programFile) {
                return programFile.Error() == ErrorCode::OutOfMemory
                           ? Result<int32>::Failure(programFile.Error())
                           : Fail(output, allocator, CookName, 1,
                                  "{}: {}: cannot resolve the Sparks program path",
                                  ErrorCodeName(programFile.Error()), program);
            }

            if (auto pushed = programPaths.TryPushBack(Move(programFile.Value())); !pushed) {
                return Result<int32>::Failure(pushed.Error());
            }
        }

        // 글자가 옮겨지지 않게 다 모은 뒤 가리킨다.
        for (const String& path : programPaths) {
            if (auto pushed = programFiles.TryPushBack(path.View()); !pushed) {
                return Result<int32>::Failure(pushed.Error());
            }
        }

        StringBuilder<256> reason(allocator);
        if (auto begun =
                command.cookScripts.begin(command.cookScripts.state, session, programFiles.View(),
                                          command.settings, scripts, reason);
            !begun) {
            return begun.Error() == ErrorCode::OutOfMemory
                       ? Result<int32>::Failure(begun.Error())
                       : Fail(output, allocator, CookName, 1,
                              "{}: cannot prepare the Sparks program for cooking{}{}",
                              ErrorCodeName(begun.Error()), reason.View().IsEmpty() ? "" : ": ",
                              reason.View());
        }

        scriptsBegun = true;
    }

    CookProjectRequest request;
    request.disabledMounts = pluginMounts.Disabled();
    request.files = &files;
    request.layout = &session.layout;
    request.lock = &session.lock;
    request.index = &session.service->Index();
    request.packages = &packages;
    request.types = &session.types.Types();
    request.processors = &processors;
    request.profile = &profile;
    request.profileSettings = headerHashes.Value().profileSettings;
    request.settings = &settings;
    request.cookSettings = headerHashes.Value().cookSettings;
    request.engineContent = &engineContent;
    request.engineContentSettings = headerHashes.Value().engineContentSettings;
    request.paths = parsed.paths.View();
    request.projectGeneration = nuggets.ProjectGeneration();
    request.cookedBy = build::CurrentEngineVersion();
    request.nuggets = &nuggets;
    request.verifyNuggets = parsed.verify;
    // 비에셋 산출물 단계(셰이더 라이브러리 — 구현 모듈이 시작 hook에서 등록, 10.3.1절 A4f3 6번)다.
    request.stages = &CookArtifactStages();
    CookProjectResult result(allocator);
    CookRootLock cookLock;
    if (!LockCookRoot(output, allocator, cookLock, session.layout.SavedDirectory(),
                      profile.id.View(), root.View(), RemainingWait(waitMilliseconds, waitStart),
                      failure)) {
        return failure;
    }

    request.cookLock = &cookLock;
    // 문구는 먼저 읽고 검사한다(Docs/Design/Localization 7.6절 "LZ5b2c 구현 규칙"): 번역 오류가
    // 있으면 에셋도 게시하지 않는다. 만든 byte는 쿠커가 에셋과 한 번에 게시한다("LZ5b2c3 구현
    // 규칙").
    GameTextCookDesc textCook;
    textCook.commandName = CookName;
    textCook.files = &files;
    textCook.engineDirectory = session.layout.EngineDirectory();
    textCook.projectDirectory = parsed.engine ? StringView() : session.layout.Root();
    textCook.cultures = settings.cultures.View();
    PreparedTextCatalogs texts;
    if (auto prepared = PrepareGameTexts(textCook, texts, output);
        !prepared || prepared.Value() != 0) {
        return prepared;
    }

    Array<CookTextFile> textFiles(allocator);
    if (auto reserved = textFiles.TryReserve(texts.files.Size()); !reserved) {
        return Result<int32>::Failure(reserved.Error());
    }

    for (const PreparedTextCatalog& file : texts.files) {
        // 예약했다.
        (void)textFiles.TryPushBack(CookTextFile{file.culture.View(), file.bytes.View()});
    }

    request.texts = textFiles.View();
    request.scriptPrograms = scripts.programs;
    request.scriptProgramAssets = scripts.assets;

    // 처리기 안 병렬(텍스처 블록 압축)은 쿠킹 전용 scheduler로 한다(12.17.9 4 — 잠금을 잡은 뒤에
    // 띄운다). scratch는 명령의 allocator(프로세스 기본 — 여러 스레드 동시 호출 안전)다.
    // --workers는 이 scheduler와 셰이더 컴파일 워커의 수를 함께 정한다.
    const uint32 workerLimit = parsed.workerCount != 0
                                   ? math::Min(parsed.workerCount, command.workerLimit)
                                   : command.workerLimit;
    CookWorkScheduler cookWork(allocator, workerLimit);
    request.workerProcesses = parsed.workerCount;
    request.scheduler = cookWork.Get();
    request.scratch = &allocator;
    const Result<void> cooked = CookProject(allocator, request, result);
    return WriteCookOutcome(output, allocator, files, &session.service->Index(),
                            parsed.paths.View(), root.View(), profile.id.View(), parsed.json,
                            cooked, result);
}

} // namespace rocks::commandlet_host
