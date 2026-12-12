#include "LevelRecode.h"

#include <Core/Diagnostics/Log.h>
#include <LevelAssets/LevelDiagnostics.h>
#include <LevelAssetsEditor/LevelAssetsEditor.h>
#include <Object/ConstructionContext.h>
#include <Object/ObjectAccessContext.h>
#include <World/Level.generated.h>
#include <World/Level.h>

namespace rocks::level_detail {

namespace {

constexpr LogCategory LogLevelRecode{"LevelAssets"};

// level(임시 Registry의 Strip한 Level)의 배치 원소 payload 안 Soft 값 수다(같은 값은 하나로).
Result<usize> CountRecodedPlacementSoftValues(Allocator& allocator, ObjectRegistry& registry,
                                              const ObjectAccessContext& access, ObjectHandle level,
                                              const AssetTypeHookTable* hooks) noexcept {
    auto borrowed = registry.Resolve<Level>(access, level);
    if (!borrowed) {
        return Result<usize>::Failure(borrowed.Error());
    }

    auto owner = borrowed.Value().Get();
    if (!owner) {
        return Result<usize>::Failure(owner.Error());
    }

    Array<SoftObjectRef<>> values(allocator);
    if (auto collected =
            CollectLevelPlacementSoftValues(allocator, hooks, owner.Value()->Placements(), values);
        !collected) {
        return Result<usize>::Failure(collected.Error());
    }

    Array<WorldBodySoftUse> uses(allocator);
    if (auto merged = AddWorldBodyPlainSoftUses(values.View(), uses); !merged) {
        return Result<usize>::Failure(merged.Error());
    }

    return Result<usize>::Success(uses.Size());
}

} // namespace

Result<void> RecodeLevelBodyCooked(Allocator& allocator, ObjectRegistry& registry, AssetId asset,
                                   Span<const uint8> editorBytes, const WorldBodyTables& tables,
                                   ContextId context, StringView use, LevelBodyEncodeResult& out,
                                   LevelRecodeReport& report,
                                   const AssetTypeHookTable* placementSoftHooks) noexcept {
    report = LevelRecodeReport{};
    RegistryOptions options;
    options.names = registry.Names();
    ObjectRegistry temporary(allocator, registry.Types(), context, options);
    const ObjectAccessContext access = temporary.OwnerAccess();
    // 호출자가 다른 Registry의 접근 scope 안(예: Tryout World populate 동안 열린 Engine Registry
    // scope)에서 불러도
    // 임시 Registry의 객체 접근은 그 Registry 문맥으로 한다 — 바깥 scope가 남으면 WrongContext다.
    ObjectAccessScope scope(access);
    ErrorCode error = ErrorCode::None;
    {
        WorldBodyLoadOptions load;
        load.configuration = ClassDefaultsConfiguration::Editor;
        load.diagnostic = &report.code;
        auto stage = BeginLevelBody(allocator, temporary, registry.Types(), access, editorBytes,
                                    tables, load);
        if (!stage) {
            error = stage.Error();
        } else if (auto valid = ValidateWorldBody(*stage.Value()); !valid) {
            error = valid.Error();
        } else {
            ConstructionContext transaction(temporary, access);
            auto root = CommitLevelBody(*stage.Value(), transaction, {});
            // 쿠킹 검증(06-World 6.2·6.4절)은 Strip이 배열을 고치기 전에 한 번 돌리고 위반을
            // found로 돌려준다 — 그것을 에셋 진단으로 낸다.
            Array<LevelDiagnostic> found(allocator);
            Result<LevelStripResult> stripped =
                root ? StripEditorOnlyLevelObjects(temporary, access, root.Value().Handle(), found)
                     : Result<LevelStripResult>::Failure(root.Error());
            if (!root) {
                error = root.Error();
            } else if (!stripped) {
                if (stripped.Error() == ErrorCode::InvalidArgument && !found.IsEmpty()) {
                    LogLevelDiagnostics(asset, LevelCheckPoint::Cook, found.View());
                    report.code = LevelDiagnosticAssetCode(found[0].code);
                    report.violations = found.Size();
                } else {
                    Log::Error(LogLevelRecode,
                               "Level {Level} could not be checked and stripped for {Use}: "
                               "{Error}",
                               asset.value, use, ErrorCodeName(stripped.Error()));
                }

                error = stripped.Error();
            } else {
                report.stripped = stripped.Value();
                if (stripped.Value().removedActors != 0 ||
                    stripped.Value().removedComponents != 0) {
                    Log::Info(LogLevelRecode,
                              "Level {Level} body {Use} removed {Actors} editor-only actors and "
                              "{Components} editor-only components",
                              asset.value, use, stripped.Value().removedActors,
                              stripped.Value().removedComponents);
                }

                if (auto encoded =
                        EncodeLevelBody(allocator, temporary, registry.Types(), access,
                                        root.Value().Handle(), LevelSaveConfig::Cooked, out);
                    !encoded) {
                    error = encoded.Error();
                } else if (placementSoftHooks != nullptr) {
                    auto counted = CountRecodedPlacementSoftValues(
                        allocator, temporary, access, root.Value().Handle(), placementSoftHooks);
                    // 세기는 흔적(경고)용이다 — 걷지 못한 payload는 Error 로그 뒤 계속한다(할당
                    // 실패만 오류다).
                    if (counted) {
                        report.placementSoftValues = counted.Value();
                    } else if (counted.Error() == ErrorCode::OutOfMemory) {
                        error = counted.Error();
                    } else {
                        Log::Error(LogLevelRecode,
                                   "Level {Level} placement soft references could not be counted "
                                   "for {Use}: {Error}",
                                   asset.value, use, ErrorCodeName(counted.Error()));
                    }
                }
            }
        }
    }

    if (auto closed = temporary.Shutdown(access); !closed && error == ErrorCode::None) {
        error = closed.Error();
    }

    return error == ErrorCode::None ? Result<void>::Success() : Result<void>::Failure(error);
}

} // namespace rocks::level_detail
