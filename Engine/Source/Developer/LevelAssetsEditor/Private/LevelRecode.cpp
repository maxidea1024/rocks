#include "LevelRecode.h"

#include <Core/Diagnostics/Log.h>
#include <LevelAssets/LevelDiagnostics.h>
#include <Object/ConstructionContext.h>

namespace rocks::level_detail {

namespace {

constexpr LogCategory LogLevelRecode{"LevelAssets"};

// 편집 본문을 해석하는 임시 Registry의 문맥 값이다.
constexpr ContextId LevelRecodeRegistryContext{0x4c45564c434f4f4bull, 1};

} // namespace

Result<void> RecodeLevelBodyCooked(Allocator& allocator, ObjectRegistry& registry, AssetId asset,
                                   Span<const uint8> editorBytes, const WorldBodyTables& tables,
                                   StringView use, LevelBodyEncodeResult& out,
                                   LevelRecodeReport& report) noexcept {
    report = LevelRecodeReport{};
    RegistryOptions options;
    options.names = registry.Names();
    ObjectRegistry temporary(allocator, registry.Types(), LevelRecodeRegistryContext, options);
    const ObjectAccessContext access = temporary.OwnerAccess();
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
                              "Level body {Use} removed {Actors} editor-only actors and "
                              "{Components} editor-only components",
                              use, stripped.Value().removedActors,
                              stripped.Value().removedComponents);
                }

                if (auto encoded =
                        EncodeLevelBody(allocator, temporary, registry.Types(), access,
                                        root.Value().Handle(), LevelSaveConfig::Cooked, out);
                    !encoded) {
                    error = encoded.Error();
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
