#include <Core/Diagnostics/Log.h>
#include <LevelAssets/LevelAdopt.h>
#include <LevelAssets/LevelDiagnostics.h>
#include <LevelAssetsEditor/TryoutLevelCopy.h>
#include <World/LevelExpandedReference.h>
#include <World/LevelSaveChecks.h>
#include <Meta/TypeSchema.h>

#include "LevelRecode.h"

// Tryout 레벨 복제다(Docs/Design/RocksStrata/35-Tryout.ko.md STD176 — ST10b1).
namespace rocks {

namespace {

constexpr LogCategory LogTryoutLevelCopy{"LevelAssets"};

// 복제 로그와 본문 다시 쓰기에 쓰는 용도 이름이다.
constexpr StringView TryoutLevelCopyUse = "tryout";
// 편집 본문을 해석하는 Tryout 임시 Registry의 문맥 값이다("LEVLTRYO").
constexpr ContextId TryoutLevelRegistryContext{0x4c45564c5452594full, 1};
// Tryout 복제가 쓰지 않는 필드다(ReflectionExtensions 9.1절 — Tryout 복제 = DuplicateTransient,
// NonTryoutDuplicateTransient는 남긴다. UE PPF_DuplicateForPIE).
constexpr uint32 TryoutSkippedFieldFlags = static_cast<uint32>(FieldFlags::DuplicateTransient);

} // namespace

Result<void> EncodeLevelForTryout(Allocator& allocator, World& edit, ObjectHandle level,
                                  TryoutLevelBody& out) noexcept {
    out.level = AssetId{};
    out.bytes.Clear();
    out.types.Clear();
    out.subobjects.Clear();
    out.actorCount = 0;
    if (edit.Kind() != WorldKind::Editor) {
        Log::Error(LogTryoutLevelCopy,
                   "Tryout level copy needs an editor world; world kind {Kind} is not one",
                   WorldKindName(edit.Kind()));
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto asset = edit.GetLevelAsset(level);
    if (!asset) {
        Log::Error(LogTryoutLevelCopy, "Tryout level copy could not find the level: {Error}",
                   ErrorCodeName(asset.Error()));
        return Result<void>::Failure(asset.Error());
    }

    out.level = asset.Value();
    // 저장 길과 같은 안전 지점이다(06-World 6.3절) — 정리는 SyncLevelsForTryout이 한다.
    if (!edit.IsSettled()) {
        Log::Warning(LogTryoutLevelCopy,
                     "Level {Level} cannot be copied for tryout while the world has pending edits "
                     "or destroys; call SyncLevelsForTryout first",
                     out.level.value);
        return Result<void>::Failure(ErrorCode::Busy);
    }

    // 배치 기록을 펼친 인스턴스에서 다시 만든다(저장 길과 같다 — Prefab 14.9절 PF5g2). 앞선
    // SyncLevelsForTryout 뒤에 바뀐 편집도 담는다.
    if (auto synced = edit.SyncLevelPlacements(level, LevelPlacementSyncPurpose::Tryout); !synced) {
        Log::Error(LogTryoutLevelCopy,
                   "Level {Level} placements could not be synchronized for tryout: {Error}",
                   out.level.value, ErrorCodeName(synced.Error()));
        return synced;
    }

    // 저장 검증(6.4절)이 펼친 노드 참조 행도 만든다(Prefab 14.8절 — 인코딩이 그 행을 쓴다).
    Array<LevelExpandedReference> references(allocator);
    {
        Array<LevelDiagnostic> found(allocator);
        auto checked = ValidateLevelForSave(edit.Objects(), edit.Objects().Types(), edit.Access(),
                                            level, LevelCheckPoint::EditorSave, found, &references);
        if (!checked) {
            if (checked.Error() == ErrorCode::InvalidArgument && !found.IsEmpty()) {
                LogLevelDiagnostics(out.level, LevelCheckPoint::EditorSave, found.View());
            } else {
                Log::Error(LogTryoutLevelCopy, "Level {Level} tryout copy check failed: {Error}",
                           out.level.value, ErrorCodeName(checked.Error()));
            }

            return checked;
        }
    }

    LevelBodyEncodeResult encoded(allocator);
    if (auto made =
            EncodeLevelBody(allocator, edit.Objects(), edit.Objects().Types(), edit.Access(), level,
                            LevelSaveConfig::Editor, encoded, {}, &references);
        !made) {
        Log::Error(LogTryoutLevelCopy, "Level {Level} could not be encoded for tryout: {Error}",
                   out.level.value, ErrorCodeName(made.Error()));
        return made;
    }

    out.bytes = Move(encoded.bytes);
    out.types = Move(encoded.description.types);
    out.subobjects = Move(encoded.description.subobjects);
    out.actorCount = encoded.actorCount;
    return Result<void>::Success();
}

Result<TryoutLevelAdoption> AdoptTryoutLevel(Allocator& allocator, World& tryout,
                                             const TryoutLevelBody& body,
                                             AssetDiagnosticCode* diagnostic) noexcept {
    if (diagnostic != nullptr) {
        *diagnostic = AssetDiagnosticCode::None;
    }

    if (tryout.Kind() != WorldKind::Tryout) {
        Log::Error(LogTryoutLevelCopy,
                   "Tryout level adoption needs a tryout world; world kind {Kind} is not one",
                   WorldKindName(tryout.Kind()));
        return Result<TryoutLevelAdoption>::Failure(ErrorCode::InvalidArgument);
    }

    // 1. 편집 본문 → tryout 타입으로 임시 Registry → EditorOnly 빼기 → Cooked 본문(쿠커와 같다).
    LevelBodyEncodeResult cooked(allocator);
    level_detail::LevelRecodeReport report;
    if (auto recoded = level_detail::RecodeLevelBodyCooked(
            allocator, tryout.Objects(), body.level, body.bytes.View(),
            WorldBodyTables{body.types.View(), body.subobjects.View()}, TryoutLevelRegistryContext,
            TryoutLevelCopyUse, cooked, report);
        !recoded) {
        if (diagnostic != nullptr) {
            *diagnostic = report.code;
        }

        Log::Error(LogTryoutLevelCopy,
                   "Level {Level} could not be prepared for tryout: {Error} (diagnostic {Code})",
                   body.level.value, ErrorCodeName(recoded.Error()),
                   AssetDiagnosticName(report.code));
        return Result<TryoutLevelAdoption>::Failure(recoded.Error());
    }

    // 2. Tryout World Registry로 해석·검증(LevelLoader와 같은 Cooked 구성 — 모르는 타입은 다시
    // 쓰기에서 이미 걸렀다).
    AssetDiagnosticCode code = AssetDiagnosticCode::None;
    WorldBodyLoadOptions options;
    options.configuration = ClassDefaultsConfiguration::Cooked;
    options.diagnostic = &code;
    options.skippedFlags = TryoutSkippedFieldFlags;
    auto stage = BeginLevelBody(
        allocator, tryout.Objects(), tryout.Objects().Types(), tryout.Access(), cooked.bytes.View(),
        WorldBodyTables{cooked.description.types.View(), cooked.description.subobjects.View()},
        options);
    Result<void> valid =
        stage ? ValidateWorldBody(*stage.Value()) : Result<void>::Failure(stage.Error());
    if (!valid) {
        if (diagnostic != nullptr) {
            *diagnostic = code;
        }

        Log::Error(LogTryoutLevelCopy,
                   "Level {Level} tryout body could not be read: {Error} (diagnostic {Code})",
                   body.level.value, ErrorCodeName(valid.Error()), AssetDiagnosticName(code));
        return Result<TryoutLevelAdoption>::Failure(valid.Error());
    }

    // 3. 편입(쿠킹 본문 검사 포함). Entity Guid는 다시 매기지 않는다(WE-D4).
    LevelAdoptOptions adopt;
    adopt.levelAsset = body.level;
    LevelBodyAdoptChecks checks;
    checks.cookedLoad = true;
    checks.level = body.level;
    auto adopted = AdoptLevelBody(allocator, tryout, *stage.Value(), Move(adopt), checks);
    if (!adopted) {
        Log::Error(LogTryoutLevelCopy, "Level {Level} could not be adopted for tryout: {Error}",
                   body.level.value, ErrorCodeName(adopted.Error()));
        return Result<TryoutLevelAdoption>::Failure(adopted.Error());
    }

    TryoutLevelAdoption result;
    result.adopted = adopted.Value();
    result.removedActors = report.stripped.removedActors;
    result.removedComponents = report.stripped.removedComponents;
    return Result<TryoutLevelAdoption>::Success(result);
}

} // namespace rocks
