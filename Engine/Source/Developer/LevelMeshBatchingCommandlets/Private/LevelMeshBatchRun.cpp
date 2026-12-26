#include "LevelMeshBatchRun.h"

#include <AssetCommandlets/ProjectEngineSettings.h>
#include <AssetDatabase/LogicalPath.h>
#include <Core/Text/StringBuilder.h>
#include <LevelMeshBatchingCommandlets/LevelMeshBatchCommandlet.h>
#include <ModuleLoader/ModuleLoader.h>
#include <Platform/File.h>
#include <Prefab/PrefabAsset.generated.h>

namespace rocks::commandlet_host {

namespace LevelMeshBatchRun_cpp {

namespace {

// 레벨에 놓을 수 있는 타입의 모듈이다. 여기와 AssetTypeModules의 의존에 없는 타입이 레벨에 있으면
// 온전히 열리지 않아 묶지 않는다.
constexpr StringView LevelTypeModules[] = {"LevelMeshBatching", "Ai", "EnginePlume", "ScriptWorld"};
constexpr ContextId BatchingWorldContext{0x4d4553484241544full, 1};

} // namespace

} // namespace LevelMeshBatchRun_cpp

LevelMeshBatchRun::LevelMeshBatchRun(EditSession& session, const LevelMeshBatchArguments& arguments,
                                     CommandletOutput& output) noexcept
    : session_(session), arguments_(arguments), output_(output),
      allocator_(*session.context->allocator), targets_(allocator_) {
}

Result<int32> LevelMeshBatchRun::Run() noexcept {
    using Step = Result<int32> (LevelMeshBatchRun::*)() noexcept;
    const Step steps[] = {&LevelMeshBatchRun::LoadTypes, &LevelMeshBatchRun::ReadProjectSettings,
                          arguments_.updateOf.IsEmpty() ? &LevelMeshBatchRun::CollectGiven
                                                        : &LevelMeshBatchRun::CollectUsers};
    for (const Step step : steps) {
        auto code = (this->*step)();
        if (!code || code.Value() != ContinueCommand) {
            return code;
        }
    }

    int32 worst = 0;
    for (const Target& target : targets_) {
        auto code = BatchOne(target);
        if (!code) {
            return code;
        }

        if (code.Value() != 0) {
            worst = code.Value();
        }
    }

    if (!arguments_.isCheck) {
        if (auto flushed = FlushCache(output_, allocator_, LevelMeshBatchName, session_);
            !flushed) {
            return flushed;
        }
    }

    return Result<int32>::Success(worst);
}

Result<int32> LevelMeshBatchRun::LoadTypes() noexcept {
    using namespace LevelMeshBatchRun_cpp;
    for (const StringView module : LevelTypeModules) {
        const ModuleLoadReport loaded = session_.context->modules->Load(module);
        if (loaded.IsOk()) {
            continue;
        }

        const ErrorCode error =
            loaded.error != ErrorCode::None ? loaded.error : ErrorCode::Unsupported;
        return error == ErrorCode::OutOfMemory
                   ? Result<int32>::Failure(error)
                   : Fail(output_, allocator_, LevelMeshBatchName, LevelMeshBatchFailed,
                          "{}: {}: cannot start the module", ErrorCodeName(error), module);
    }

    return Result<int32>::Success(ContinueCommand);
}

Result<int32> LevelMeshBatchRun::ReadProjectSettings() noexcept {
    config::ConfigContext* settings = session_.context->settings;
    return settings == nullptr
               ? Result<int32>::Success(ContinueCommand)
               : ApplyProjectEngineSettings(output_, allocator_, LevelMeshBatchName, *settings,
                                            platform::PhysicalFileSystem(),
                                            session_.layout.ConfigDirectory());
}

Result<void> LevelMeshBatchRun::AddTarget(AssetId level, AssetId prefab, StringView name) noexcept {
    Target target(allocator_);
    target.level = level;
    target.prefab = prefab;
    if (auto named = target.name.TryAssign(name); !named) {
        return named;
    }

    return targets_.TryPushBack(Move(target));
}

Result<int32> LevelMeshBatchRun::CollectGiven() noexcept {
    AssetId level;
    auto code = Result<int32>::Success(LevelMeshBatchFailed);
    if (!ResolveAssetArgument(output_, allocator_, LevelMeshBatchName, session_, arguments_.level,
                              level, code)) {
        return code;
    }

    const StringView name = arguments_.prefab;
    AssetId prefab;
    auto path = session_.layout.ParsePath(name);
    if (path && session_.service->Index().FindByPath(path.Value()).Error() == ErrorCode::NotFound) {
        if (!arguments_.isCheck) {
            code = CreatePrefab(name, prefab);
            if (!code || code.Value() != ContinueCommand) {
                return code;
            }
        }
    } else if (!ResolveAssetArgument(output_, allocator_, LevelMeshBatchName, session_, name,
                                     prefab, code)) {
        return code;
    }

    auto added = AddTarget(level, prefab, name);
    return added ? Result<int32>::Success(ContinueCommand) : Result<int32>::Failure(added.Error());
}

Result<int32> LevelMeshBatchRun::CreatePrefab(StringView path, AssetId& id) noexcept {
    auto logical = session_.layout.ParsePath(path);
    auto fresh = AssetId::TryNew();
    if (!logical || !fresh) {
        return Result<int32>::Failure(logical ? fresh.Error() : logical.Error());
    }

    // 파일은 묶음을 저장할 때 생긴다.
    AssetDiagnostic failure;
    auto made = session_.service->Packages().Create(
        logical.Value(), GeneratedType<PrefabAsset>::Id(), fresh.Value(), &failure);
    if (!made) {
        return WriteFailure(output_, allocator_, LevelMeshBatchName, path, session_.diagnostics,
                            failure, made.Error());
    }

    id = fresh.Value();
    return Result<int32>::Success(ContinueCommand);
}

Result<int32> LevelMeshBatchRun::CollectUsers() noexcept {
    AssetId asset;
    auto code = Result<int32>::Success(LevelMeshBatchFailed);
    if (!ResolveAssetArgument(output_, allocator_, LevelMeshBatchName, session_,
                              arguments_.updateOf, asset, code)) {
        return code;
    }

    const AssetIndex& index = session_.service->Index();
    Array<AssetId> prefabs(allocator_);
    if (auto collected = CollectMeshBatchesOf(allocator_, index, asset, prefabs); !collected) {
        return Result<int32>::Failure(collected.Error());
    }

    for (const AssetId& prefab : prefabs) {
        auto entry = index.FindById(prefab);
        if (!entry) {
            return Fail(output_, allocator_, LevelMeshBatchName, LevelMeshBatchFailed,
                        "{}: {}: cannot read the prefab", ErrorCodeName(entry.Error()), prefab);
        }

        if (auto added =
                AddTarget(FindMeshBatchSource(index, prefab), prefab, entry.Value()->path.View());
            !added) {
            return Result<int32>::Failure(added.Error());
        }
    }

    if (!targets_.IsEmpty()) {
        return Result<int32>::Success(ContinueCommand);
    }

    // AssetId를 잘못 적었으면 쓰는 묶음이 없는 것과 다르다.
    if (auto entry = index.FindById(asset); !entry) {
        return Fail(output_, allocator_, LevelMeshBatchName, LevelMeshBatchFailed,
                    "{}: {}: no package", ErrorCodeName(entry.Error()), arguments_.updateOf);
    }

    StringBuilder<LineBytes> line(allocator_);
    if (auto formatted =
            line.TryAppendFormat("no level mesh batches use {}\n", arguments_.updateOf);
        !formatted) {
        return Result<int32>::Failure(formatted.Error());
    }

    return Write(output_, CommandletStream::Output, line.View(), 0);
}

Result<int32> LevelMeshBatchRun::BatchOne(const Target& target) noexcept {
    using namespace LevelMeshBatchRun_cpp;
    LevelMeshBatchInput input;
    input.sourceLevel = target.level;
    input.prefab = target.prefab;
    input.types = &session_.types.Types();
    input.names = &session_.types.Names();
    input.settings = session_.context->settings;
    input.context = BatchingWorldContext;
    input.force = arguments_.isForced;
    if (arguments_.isCheck) {
        return CheckOne(target, input);
    }

    MeshBatchReport report(allocator_);
    AssetDiagnostic failure;
    if (auto saved = SaveLevelMeshBatch(allocator_, session_.service->Packages(), session_.lock,
                                        input, report, &failure);
        !saved) {
        return WriteFailure(output_, allocator_, LevelMeshBatchName, target.name.View(),
                            session_.diagnostics, failure, saved.Error());
    }

    if (report.isUpToDate) {
        return Tell(target.name.View(), "up to date", 0);
    }

    StringBuilder<LineBytes> text(allocator_);
    if (auto formatted = text.TryAppendFormat(
            "{} instances in {} batches from {} components, {} left out", report.instances,
            report.batches, report.sourceComponents, report.skipped.Size());
        !formatted) {
        return Result<int32>::Failure(formatted.Error());
    }

    return Tell(target.name.View(), text.View(), 0);
}

Result<int32> LevelMeshBatchRun::CheckOne(const Target& target,
                                          const LevelMeshBatchInput& input) noexcept {
    if (target.prefab.IsNull()) {
        return Tell(target.name.View(), "not made yet", LevelMeshBatchFailed);
    }

    MeshBatchReport report(allocator_);
    AssetDiagnostic failure;
    auto current =
        IsLevelMeshBatchCurrent(allocator_, session_.service->Packages(), input, report, &failure);
    if (!current) {
        return WriteFailure(output_, allocator_, LevelMeshBatchName, target.name.View(),
                            session_.diagnostics, failure, current.Error());
    }

    return current.Value() ? Tell(target.name.View(), "up to date", 0)
                           : Tell(target.name.View(), "out of date", LevelMeshBatchFailed);
}

Result<int32> LevelMeshBatchRun::Tell(StringView name, StringView text, int32 code) noexcept {
    StringBuilder<LineBytes> line(allocator_);
    if (auto formatted = line.TryAppendFormat("{}: {}\n", name, text); !formatted) {
        return Result<int32>::Failure(formatted.Error());
    }

    return Write(output_, CommandletStream::Output, line.View(), code);
}

} // namespace rocks::commandlet_host
