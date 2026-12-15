#include <Base/Compiler.h>
#include <Core/Algorithms.h>
#include <Core/Diagnostics/Log.h>
#include <LevelAssets/LevelAdopt.h>
#include <LevelAssets/LevelDiagnostics.h>
#include <LevelAssetsEditor/TryoutLevelCopy.h>
#include <Object/NativeEditData.h>
#include <World/Actor.generated.h>
#include <World/Level.generated.h>
#include <World/LevelExpandedReference.h>
#include <World/LevelSaveChecks.h>
#include <World/LevelStrip.h>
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

#if ROCKS_WITH_EDITOR_DATA

// level의 Actor handle을 복사한다(borrow 밖에서 노드를 고른다).
Result<void> CopyLevelActors(ObjectRegistry& registry, const ObjectAccessContext& access,
                             ObjectHandle level, Array<ObjectHandle>& out) noexcept {
    auto borrowed = registry.Resolve<Level>(access, level);
    if (!borrowed) {
        return Result<void>::Failure(borrowed.Error());
    }

    auto owner = borrowed.Value().Get();
    if (!owner) {
        return Result<void>::Failure(owner.Error());
    }

    return out.TryAppend(owner.Value()->Actors());
}

// candidate가 native 노드인지다: write hook이 있고 쿠킹이 빼지 않는다(40.8절 4).
Result<bool> IsTryoutNativeNode(World& edit, ObjectHandle candidate) noexcept {
    auto hooked = HasNativeEditData(edit.Objects(), edit.Access(), candidate);
    if (!hooked || !hooked.Value()) {
        return hooked;
    }

    auto stripped = IsUnderEditorOnlyClass(edit.Objects(), edit.Access(), candidate);
    if (!stripped) {
        return stripped;
    }

    return Result<bool>::Success(!stripped.Value());
}

// level의 본문 Actor와 그 Inner에서 native 노드를 Actor 순서·깊이 우선으로 모으고 EntityRef와
// 블록을 out에 채운다(40.8절 4 — 배치로 펼친 Actor는 본문에 없어 빼다).
Result<void> EncodeTryoutNativeData(Allocator& allocator, World& edit, ObjectHandle level,
                                    TryoutLevelBody& out) noexcept {
    Array<ObjectHandle> actors(allocator);
    if (auto copied = CopyLevelActors(edit.Objects(), edit.Access(), level, actors); !copied) {
        return copied;
    }

    Array<ObjectHandle> nodes(allocator);
    Array<ObjectHandle> inners(allocator);
    for (const ObjectHandle actor : actors) {
        if (actor.IsNull()) {
            continue;
        }

        // EditorOnly Actor는 쿠킹이 Actor째 뺀다.
        auto strippedActor = IsUnderEditorOnlyClass(edit.Objects(), edit.Access(), actor);
        if (!strippedActor) {
            return Result<void>::Failure(strippedActor.Error());
        }

        if (strippedActor.Value()) {
            continue;
        }

        inners.Clear();
        if (auto pushed = inners.TryPushBack(actor); !pushed) {
            return pushed;
        }

        if (auto collected =
                edit.Objects().CollectInners(edit.Access(), actor, InnerOrder::DepthFirst, inners);
            !collected) {
            return collected;
        }

        for (const ObjectHandle candidate : inners) {
            auto native = IsTryoutNativeNode(edit, candidate);
            if (!native) {
                return Result<void>::Failure(native.Error());
            }

            if (!native.Value()) {
                continue;
            }

            if (auto pushed = nodes.TryPushBack(candidate); !pushed) {
                return pushed;
            }
        }
    }

    if (nodes.IsEmpty()) {
        return Result<void>::Success();
    }

    if (auto reserved = out.nativeNodes.TryReserve(nodes.Size()); !reserved) {
        return reserved;
    }

    for (const ObjectHandle node : nodes) {
        auto ref = edit.MakeEntityRef(out.nativeNodes.GetAllocator(), node, level);
        if (!ref) {
            Log::Error(LogTryoutLevelCopy,
                       "Level {Level} object #{Slot} with native edit data cannot be named for "
                       "tryout: {Error}",
                       out.level.value, node.slot, ErrorCodeName(ref.Error()));
            return Result<void>::Failure(ref.Error());
        }

        (void)out.nativeNodes.TryPushBack(Move(ref.Value()));
    }

    return AppendNativeEditData(edit.Objects(), edit.Access(), nodes.View(), out.nativeData,
                                NativeEditDataPurpose::Tryout);
}

// 본문 Actor 하나의 같은 레벨 entityGuid다(정렬 표 — 노드 찾기).
struct TryoutEntityActor {
    Guid entity;
    ObjectHandle actor;
};

bool TryoutEntityActorLess(const TryoutEntityActor& left, const TryoutEntityActor& right) noexcept {
    return GuidLess(left.entity, right.entity);
}

// Tryout 편입 전 native 편집 데이터 읽기 문맥이다(LevelBodyLoaded user — 40.8절 6).
struct TryoutNativeRead {
    Allocator& allocator;
    World& tryout;
    const TryoutLevelBody& body;
    ErrorCode error = ErrorCode::None;
};

// actor 아래로 path를 이름마다 내려간다(World 장부 전이라 Registry FindChild — World::Resolve와
// 같은 규칙). 없으면 null이다.
ObjectHandle DescendTryoutPath(World& tryout, ObjectHandle actor, StringView path) noexcept {
    ObjectHandle current = actor;
    usize start = 0;
    const char separator = World::EntityRefPathSeparator.Data()[0];
    while (start < path.ByteCount()) {
        usize end = start;
        while (end < path.ByteCount() && path.Data()[end] != separator) {
            ++end;
        }

        auto child = tryout.Objects().FindChild(tryout.Access(), current,
                                                path.SliceBytes(start, end - start));
        if (!child || child.Value().IsNull()) {
            return ObjectHandle{};
        }

        current = child.Value();
        start = end + 1;
    }

    return current;
}

// level의 본문 Actor 표를 만든다(entityGuid 순).
Result<void> BuildTryoutEntityTable(World& tryout, ObjectHandle level,
                                    Array<TryoutEntityActor>& out) noexcept {
    Array<ObjectHandle> actors(out.GetAllocator());
    if (auto copied = CopyLevelActors(tryout.Objects(), tryout.Access(), level, actors); !copied) {
        return copied;
    }

    if (auto reserved = out.TryReserve(actors.Size()); !reserved) {
        return reserved;
    }

    for (const ObjectHandle actor : actors) {
        if (actor.IsNull()) {
            continue;
        }

        auto borrowed = tryout.Objects().Resolve<Actor>(tryout.Access(), actor);
        if (!borrowed) {
            return Result<void>::Failure(borrowed.Error());
        }

        auto value = borrowed.Value().Get();
        if (!value) {
            return Result<void>::Failure(value.Error());
        }

        (void)out.TryPushBack(TryoutEntityActor{value.Value()->GetEntityGuid(), actor});
    }

    algo::Sort(out.View(), &TryoutEntityActorLess);
    return Result<void>::Success();
}

// 편입 전 콜백이다: 노드를 찾아 native 편집 데이터를 읽는다(40.8절 6).
void ReadTryoutNativeData(void* user, ObjectHandle level) noexcept {
    TryoutNativeRead& read = *static_cast<TryoutNativeRead*>(user);
    const TryoutLevelBody& body = read.body;
    ObjectAccessScope scope(read.tryout.Access());
    Array<TryoutEntityActor> table(read.allocator);
    Array<ObjectHandle> nodes(read.allocator);
    Result<void> built = BuildTryoutEntityTable(read.tryout, level, table);
    if (built) {
        built = nodes.TryReserve(body.nativeNodes.Size());
    }

    if (!built) {
        Log::Error(LogTryoutLevelCopy,
                   "Level {Level} native edit data could not be read for tryout: {Error}",
                   body.level.value, ErrorCodeName(built.Error()));
        read.error = built.Error();
        return;
    }

    for (usize index = 0; index < body.nativeNodes.Size(); ++index) {
        const EntityRef& ref = body.nativeNodes[index];
        const usize at = algo::LowerBound(table.View(), TryoutEntityActor{ref.entity, {}},
                                          &TryoutEntityActorLess);
        ObjectHandle node{};
        if (at < table.Size() && table[at].entity == ref.entity) {
            node = DescendTryoutPath(read.tryout, table[at].actor, ref.subPath.View());
        }

        if (node.IsNull()) {
            Log::Error(LogTryoutLevelCopy,
                       "Native edit data node {Index} (entity {High}:{Low}, path '{Path}') is "
                       "not in the tryout level {Level}",
                       index, ref.entity.high, ref.entity.low, ref.subPath.View(),
                       body.level.value);
            read.error = read.error == ErrorCode::None ? ErrorCode::NotFound : read.error;
        }

        (void)nodes.TryPushBack(node);
    }

    if (auto applied =
            ApplyNativeEditData(read.tryout.Objects(), read.tryout.Access(), nodes.View(),
                                body.nativeData.View(), NativeEditDataPurpose::Tryout);
        !applied && read.error == ErrorCode::None) {
        read.error = applied.Error();
    }
}

#endif

} // namespace

Result<void> EncodeLevelForTryout(Allocator& allocator, World& edit, ObjectHandle level,
                                  TryoutLevelBody& out) noexcept {
    out.level = AssetId{};
    out.bytes.Clear();
    out.types.Clear();
    out.subobjects.Clear();
    out.actorCount = 0;
    out.nativeData.Clear();
    out.nativeNodes.Clear();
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

#if ROCKS_WITH_EDITOR_DATA
    // 리플렉션 밖 native 편집 데이터(40.8절 4). 실패하면 본문을 비운다(Tryout 시작 실패).
    if (auto native = EncodeTryoutNativeData(allocator, edit, level, out); !native) {
        Log::Error(LogTryoutLevelCopy,
                   "Level {Level} native edit data could not be copied for tryout: {Error}",
                   out.level.value, ErrorCodeName(native.Error()));
        out.nativeData.Clear();
        out.nativeNodes.Clear();
        return native;
    }
#endif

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
    // 편입(등록) 전에 native 편집 데이터를 읽는다(40.8절 6).
    LevelBodyLoaded loaded;
#if ROCKS_WITH_EDITOR_DATA
    TryoutNativeRead native{allocator, tryout, body};
    if (!body.nativeNodes.IsEmpty()) {
        loaded.function = &ReadTryoutNativeData;
        loaded.user = &native;
    }
#endif

    auto adopted = AdoptLevelBody(allocator, tryout, *stage.Value(), Move(adopt), checks, loaded);
    if (!adopted) {
        Log::Error(LogTryoutLevelCopy, "Level {Level} could not be adopted for tryout: {Error}",
                   body.level.value, ErrorCodeName(adopted.Error()));
        return Result<TryoutLevelAdoption>::Failure(adopted.Error());
    }

    TryoutLevelAdoption result;
    result.adopted = adopted.Value();
    result.removedActors = report.stripped.removedActors;
    result.removedComponents = report.stripped.removedComponents;
    result.nativeDataNodes = static_cast<uint32>(body.nativeNodes.Size());
#if ROCKS_WITH_EDITOR_DATA
    result.nativeDataError = native.error;
#endif
    return Result<TryoutLevelAdoption>::Success(result);
}

} // namespace rocks
