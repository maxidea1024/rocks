#include <AssetRuntime/AssetDiagnosticCode.h>
#include <Base/Compiler.h>
#include <Core/Diagnostics/Log.h>
#include <LevelAssets/LevelDiagnostics.h>

namespace rocks {

namespace {

constexpr LogCategory LogLevelChecks{"LevelAssets"};

StringView LevelCheckPointName(LevelCheckPoint point) noexcept {
    switch (point) {
    case LevelCheckPoint::EditorSave:
        return "editor save";
    case LevelCheckPoint::Cook:
        return "cook";
    case LevelCheckPoint::CookedLoad:
        return "cooked load";
    case LevelCheckPoint::CookedCell:
        return "cooked cell";
    }

    return "unknown";
}

} // namespace

AssetDiagnosticCode LevelDiagnosticAssetCode(LevelDiagnosticCode code) noexcept {
    switch (code) {
    case LevelDiagnosticCode::CrossLevelReference:
        return AssetDiagnosticCode::CrossLevelReference;
    case LevelDiagnosticCode::DuplicateLevelScript:
        return AssetDiagnosticCode::DuplicateLevelScript;
    case LevelDiagnosticCode::LevelScriptNotInLevel:
        return AssetDiagnosticCode::LevelScriptNotInLevel;
    case LevelDiagnosticCode::EditorOnlyAttachment:
        return AssetDiagnosticCode::EditorOnlyAttachment;
    case LevelDiagnosticCode::EditorOnlyRoot:
        return AssetDiagnosticCode::EditorOnlyRoot;
    case LevelDiagnosticCode::EditorOnlyStrongReference:
        return AssetDiagnosticCode::EditorOnlyStrongReference;
    case LevelDiagnosticCode::ExpandedPrefabReference:
        return AssetDiagnosticCode::ExpandedPrefabReference;
    case LevelDiagnosticCode::MissingWorldSettings:
        return AssetDiagnosticCode::MissingWorldSettings;
    case LevelDiagnosticCode::DuplicateWorldSettings:
        return AssetDiagnosticCode::DuplicateWorldSettings;
    case LevelDiagnosticCode::WorldSettingsNotFirst:
        return AssetDiagnosticCode::WorldSettingsNotFirst;
    case LevelDiagnosticCode::LevelScriptCollider:
        return AssetDiagnosticCode::LevelScriptCollider;
    case LevelDiagnosticCode::InvalidStreamingSettings:
        return AssetDiagnosticCode::InvalidStreamingSettings;
    }

    return AssetDiagnosticCode::None;
}

void LogLevelDiagnostics(AssetId level, LevelCheckPoint point,
                         Span<const LevelDiagnostic> found) noexcept {
    for (const LevelDiagnostic& diagnostic : found) {
        Log::Error(LogLevelChecks,
                   "Level {Level} failed the {Point} check: {Code} at object #{Object} field "
                   "'{Field}'",
                   level.value, LevelCheckPointName(point),
                   LevelDiagnosticCodeName(diagnostic.code), diagnostic.object.slot,
                   diagnostic.fieldPath.View());
    }
}

} // namespace rocks
