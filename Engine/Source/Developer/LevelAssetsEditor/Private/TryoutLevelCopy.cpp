#include <AssetRuntime/AssetDiagnosticCode.h>
#include <Base/Compiler.h>
#include <Core/Diagnostics/Log.h>
#include <LevelAssets/LevelAdopt.h>
#include <LevelAssets/LevelDiagnostics.h>
#include <LevelAssetsEditor/LevelAssetsEditor.h>
#include <LevelAssetsEditor/TryoutLevelCopy.h>
#include <Object/NativeEditData.h>
#include <World/Level.generated.h>
#include <World/LevelExpandedReference.h>
#include <World/LevelSaveChecks.h>
#include <World/LevelStrip.h>
#include <Meta/TypeSchema.h>

#include "LevelRecode.h"
#include "TryoutLevelPrepare.h"

// Tryout 레벨 복제다(Docs/Design/RocksStrata/35-Tryout.ko.md STD176 — ST10b1).
namespace rocks {

namespace {

constexpr LogCategory LogTryoutLevelCopy{"LevelAssets"};

using level_detail::TryoutLevelCopyUse;
using level_detail::TryoutLevelRegistryContext;

// 편집 쪽 native 노드 확인 다시 쓰기의 임시 Registry 문맥 값이다("LEVLTRYN" — 40.8절 4).
constexpr ContextId TryoutNativeCheckContext{0x4c45564c5452594eull, 1};
// Tryout 복제가 쓰지 않는 필드다(ReflectionExtensions 9.1절 — Tryout 복제 = DuplicateTransient,
// NonTryoutDuplicateTransient는 남긴다. UE PPF_DuplicateForPIE).
constexpr uint32 TryoutSkippedFieldFlags = static_cast<uint32>(FieldFlags::DuplicateTransient);

// 실행 중에 있을 수 있는 클래스다: 본문 타입, 본문 값이 고른 클래스, 배치가 더하는 노드 타입과 고른
// 클래스(저장이 Level.BodyType 태그에 담는 것과 같다). 배치가 펼치는 에셋은 sources에 담는다.
Result<void> CollectTryoutClassTypes(Allocator& allocator, World& edit, ObjectHandle level,
                                     const LevelBodyEncodeResult& encoded,
                                     const AssetTypeHookTable* hooks, Array<TypeId>& out,
                                     Array<AssetId>& sources) noexcept {
    if (hooks != nullptr) {
        auto placed = edit.With<Level>(level, [&](Level& owner) noexcept -> Result<void> {
            if (auto types = CollectLevelPlacementTypes(allocator, hooks, owner.Placements(), out);
                !types) {
                return types;
            }

            if (auto uses = CollectLevelPlacementClassUses(allocator, hooks, edit.Objects().Types(),
                                                           owner.Placements(), out);
                !uses) {
                return uses;
            }

            return CollectLevelPlacementSources(hooks, owner.Placements(), sources);
        });
        if (!placed) {
            return placed;
        }
    }

    for (const WorldBodyType& row : encoded.description.types) {
        if (auto pushed = out.TryPushBack(row.type); !pushed) {
            return pushed;
        }
    }

    if (auto added = out.TryAppend(encoded.classUses.View()); !added) {
        return added;
    }

    SortLevelTypes(out);
    return Result<void>::Success();
}

#if ROCKS_WITH_EDITOR_DATA

// candidate가 native 노드 후보인지다: write hook이 있고 EditorOnly 클래스 아래가 아니다(40.8절 4).
// 판정 오류는 노드와 함께 Error 로그다.
Result<bool> IsTryoutNativeNode(World& edit, ObjectHandle candidate, AssetId level) noexcept {
    auto native = HasNativeEditData(edit.Objects(), edit.Access(), candidate);
    if (native && native.Value()) {
        auto stripped = IsUnderEditorOnlyClass(edit.Objects(), edit.Access(), candidate);
        native = stripped ? Result<bool>::Success(!stripped.Value())
                          : Result<bool>::Failure(stripped.Error());
    }

    if (!native) {
        Log::Error(LogTryoutLevelCopy,
                   "Level {Level} object #{Slot} could not be checked for native edit data: "
                   "{Error}",
                   level.value, candidate.slot, ErrorCodeName(native.Error()));
    }

    return native;
}

// node의 이름 경로를 만들고 편집 World에서 같은 노드로 돌아오는지 본다(40.8절 4 — 지금 이름
// 규칙으로는 늘 돌아온다. 규칙이 바뀌어도 다른 객체에 조용히 읽히지 않게 하는 검사다).
Result<EntityRef> NameTryoutNativeNode(Allocator& allocator, World& edit, ObjectHandle node,
                                       ObjectHandle level, AssetId asset) noexcept {
    auto ref = edit.MakeEntityRef(allocator, node, level);
    if (!ref) {
        Log::Error(LogTryoutLevelCopy,
                   "Level {Level} object #{Slot} with native edit data cannot be named for "
                   "tryout: {Error}",
                   asset.value, node.slot, ErrorCodeName(ref.Error()));
        return ref;
    }

    const ObjectHandle back = edit.Resolve(ref.Value(), level);
    if (back != node) {
        Log::Error(LogTryoutLevelCopy,
                   "Level {Level} object #{Slot} with native edit data cannot be named for "
                   "tryout: its path '{Path}' leads to object #{Other}, not back to it",
                   asset.value, node.slot, ref.Value().subPath.View(), back.slot);
        return Result<EntityRef>::Failure(ErrorCode::InvalidArgument);
    }

    return ref;
}

// Tryout에 실리는 본문 노드 중 native 노드를 본문 노드 순서로 고르고 EntityRef와 블록을 out에
// 채운다(40.8절 4). 후보는 편집 구성 본문(encoded)의 노드다 — 후보가 없으면 더 하지 않는다. 있으면
// 그 본문을 Tryout과 같은 다시 쓰기(Strip·쿠킹 구성)로 돌려 실리는 후보만 남긴다.
Result<void> EncodeTryoutNativeData(Allocator& allocator, World& edit, ObjectHandle level,
                                    const LevelBodyEncodeResult& encoded,
                                    TryoutLevelBody& out) noexcept {
    Array<ObjectHandle> candidates(allocator);
    for (const ObjectHandle candidate : encoded.nodes) {
        auto native = IsTryoutNativeNode(edit, candidate, out.level);
        if (!native) {
            return Result<void>::Failure(native.Error());
        }

        if (!native.Value()) {
            continue;
        }

        if (auto pushed = candidates.TryPushBack(candidate); !pushed) {
            return pushed;
        }
    }

    if (candidates.IsEmpty()) {
        return Result<void>::Success();
    }

    Array<EntityRef> refs(out.nativeNodes.GetAllocator());
    if (auto reserved = refs.TryReserve(candidates.Size()); !reserved) {
        return reserved;
    }

    for (const ObjectHandle candidate : candidates) {
        auto ref = NameTryoutNativeNode(refs.GetAllocator(), edit, candidate, level, out.level);
        if (!ref) {
            return Result<void>::Failure(ref.Error());
        }

        (void)refs.TryPushBack(Move(ref.Value()));
    }

    Array<uint8> carried(allocator);
    const level_detail::LevelRecodeNodeCheck check{refs.View(), &carried};
    LevelBodyEncodeResult cooked(allocator);
    level_detail::LevelRecodeReport report;
    if (auto recoded = level_detail::RecodeLevelBodyCooked(
            allocator, edit.Objects(), out.level, encoded.bytes.View(),
            WorldBodyTables{encoded.description.types.View(),
                            encoded.description.subobjects.View()},
            TryoutNativeCheckContext, TryoutLevelCopyUse, cooked, report, nullptr, &check, nullptr,
            nullptr);
        !recoded) {
        Log::Error(LogTryoutLevelCopy,
                   "Level {Level} native edit data nodes could not be checked against the tryout "
                   "body: {Error}",
                   out.level.value, ErrorCodeName(recoded.Error()));
        return recoded;
    }

    Array<ObjectHandle> nodes(allocator);
    if (auto reserved = nodes.TryReserve(candidates.Size()); !reserved) {
        return reserved;
    }

    if (auto reserved = out.nativeNodes.TryReserve(candidates.Size()); !reserved) {
        return reserved;
    }

    usize dropped = 0;
    for (usize index = 0; index < candidates.Size(); ++index) {
        if (carried[index] == 0) {
            ++dropped;
            continue;
        }

        (void)nodes.TryPushBack(candidates[index]);
        (void)out.nativeNodes.TryPushBack(Move(refs[index]));
    }

    if (dropped != 0) {
        // 쿠킹 발견이 따라가지 않는 객체(EditorOnly 필드로만 닿음)는 Tryout World에 없다 — 실을
        // 곳이 없다.
        Log::Info(LogTryoutLevelCopy,
                  "Level {Level}: {Count} object(s) with native edit data are not in the tryout "
                  "body (only editor-only fields reach them); their data stays in the editor",
                  out.level.value, dropped);
    }

    if (nodes.IsEmpty()) {
        return Result<void>::Success();
    }

    if (auto reserved = out.nativeData.TryReserve(nodes.Size()); !reserved) {
        return reserved;
    }

    for (const ObjectHandle node : nodes) {
        Array<uint8> block(out.nativeData.GetAllocator());
        if (auto written = AppendNativeEditData(edit.Objects(), edit.Access(),
                                                Span<const ObjectHandle>(&node, 1), block,
                                                NativeEditDataPurpose::Tryout);
            !written) {
            return written;
        }

        (void)out.nativeData.TryPushBack(Move(block));
    }

    return Result<void>::Success();
}

// Tryout 편입 전 native 편집 데이터 읽기 문맥이다(LevelBodyLoaded user — 40.8절 6).
struct TryoutNativeRead {
    Allocator& allocator;
    World& tryout;
    const TryoutLevelBody& body;
    // 읽을 body.nativeNodes 번호다.
    Span<const uint32> nodes;
    ErrorCode error = ErrorCode::None;
};

// 편입 전 콜백이다: 노드를 찾아 native 편집 데이터를 읽는다(40.8절 6 — World 장부 전이라 Registry만
// 본다, 다시 쓰기의 노드 확인과 같은 찾기). 실패는 read.error에 기록하고 성공을 돌려준다(복제가
// 알린다).
Result<void> ReadTryoutNativeData(void* user, ObjectHandle level) noexcept {
    TryoutNativeRead& read = *static_cast<TryoutNativeRead*>(user);
    const TryoutLevelBody& body = read.body;
    ObjectAccessScope scope(read.tryout.Access());
    Array<LevelEntityActor> table(read.allocator);
    if (auto built =
            BuildLevelEntityTable(read.tryout.Objects(), read.tryout.Access(), level, table);
        !built) {
        Log::Error(LogTryoutLevelCopy,
                   "Level {Level} native edit data could not be read for tryout: {Error}",
                   body.level.value, ErrorCodeName(built.Error()));
        read.error = built.Error();
        return Result<void>::Success();
    }

    const auto note = [&read](ErrorCode error) noexcept {
        read.error = read.error == ErrorCode::None ? error : read.error;
    };
    for (const uint32 index : read.nodes) {
        const EntityRef& ref = body.nativeNodes[index];
        const ObjectHandle node =
            FindLevelEntityNode(read.tryout.Objects(), read.tryout.Access(), table.View(), ref);
        if (node.IsNull()) {
            Log::Error(LogTryoutLevelCopy,
                       "Native edit data node {Index} (entity {High}:{Low}, path '{Path}') is "
                       "not in the tryout level {Level}",
                       index, ref.entity.high, ref.entity.low, ref.subPath.View(),
                       body.level.value);
            note(ErrorCode::NotFound);
            continue;
        }

        if (auto applied = ApplyNativeEditData(
                read.tryout.Objects(), read.tryout.Access(), Span<const ObjectHandle>(&node, 1),
                body.nativeData[index].View(), NativeEditDataPurpose::Tryout);
            !applied) {
            note(applied.Error());
        }
    }

    return Result<void>::Success();
}

#endif

// level의 본문을 encoded에 뜨고 out에 그 밖의 값을 채운다.
Result<void> EncodeTryoutBody(Allocator& allocator, World& edit, ObjectHandle level,
                              LevelBodyEncodeResult& encoded, TryoutLevelBody& out) noexcept {
    out.level = AssetId{};
    out.lightingData = AssetId{};
    out.levelTransform = Transform{};
    out.levelInstanceGuid = Guid{};
    out.bytes.Clear();
    out.types.Clear();
    out.subobjects.Clear();
    out.classTypes.Clear();
    out.placedSources.Clear();
    out.actorCount = 0;
    out.main = false;
    out.nativeData.Clear();
    out.nativeNodes.Clear();
    out.streaming.Clear();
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
    auto lighting = edit.GetLevelLightingData(level);
    out.lightingData = lighting ? lighting.Value() : AssetId{};
    auto levelTransform = edit.GetLevelTransform(level);
    if (!levelTransform) {
        Log::Error(LogTryoutLevelCopy,
                   "Tryout level copy could not read the level transform: {Error}",
                   ErrorCodeName(levelTransform.Error()));
        return Result<void>::Failure(levelTransform.Error());
    }

    out.levelTransform = levelTransform.Value();
    auto instanceGuid = edit.GetLevelInstanceGuid(level);
    if (!instanceGuid) {
        Log::Error(LogTryoutLevelCopy,
                   "Tryout level copy could not read the level instance GUID: {Error}",
                   ErrorCodeName(instanceGuid.Error()));
        return Result<void>::Failure(instanceGuid.Error());
    }

    out.levelInstanceGuid = instanceGuid.Value();
    out.main = edit.MainLevel() == level;
    // 저장 길과 같은 안전 지점이다(06-World 6.3절) — 정리는 SyncLevelsForTryout이 한다.
    if (!edit.IsSettled()) {
        Log::Warning(LogTryoutLevelCopy,
                     "Level {Level} cannot be copied for tryout while the world has pending edits "
                     "or destroys; call SyncLevelsForTryout first",
                     out.level.value);
        return Result<void>::Failure(ErrorCode::Busy);
    }

#if ROCKS_WITH_EDITOR_DATA
    if (auto notified = edit.NotifyLevelSaving(level); !notified) {
        Log::Error(LogTryoutLevelCopy,
                   "Level {Level} components could not prepare the tryout copy: {Error}",
                   out.level.value, ErrorCodeName(notified.Error()));
        return notified;
    }
#endif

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

    if (auto made =
            EncodeLevelBody(allocator, edit.Objects(), edit.Objects().Types(), edit.Access(), level,
                            LevelSaveConfig::Editor, encoded, {}, &references);
        !made) {
        Log::Error(LogTryoutLevelCopy, "Level {Level} could not be encoded for tryout: {Error}",
                   out.level.value, ErrorCodeName(made.Error()));
        return made;
    }

    return Result<void>::Success();
}

void TakeEncodedBody(LevelBodyEncodeResult& encoded, TryoutLevelBody& out) noexcept {
    out.bytes = Move(encoded.bytes);
    out.types = Move(encoded.description.types);
    out.subobjects = Move(encoded.description.subobjects);
    out.actorCount = encoded.actorCount;
}

} // namespace

Result<void> CopyTryoutLevelBody(const TryoutLevelBody& from, TryoutLevelBody& out) noexcept {
    out.level = from.level;
    out.lightingData = from.lightingData;
    out.levelTransform = from.levelTransform;
    out.levelInstanceGuid = from.levelInstanceGuid;
    out.actorCount = from.actorCount;
    out.main = from.main;
    out.streaming.enabled = from.streaming.enabled;
    out.streaming.hooks = from.streaming.hooks;
    Allocator& allocator = out.bytes.GetAllocator();
    Result<void> copied = Result<void>::Success();
    const auto copy = [&copied](const auto& source, auto& target) noexcept {
        target.Clear();
        if (copied) {
            copied = target.TryAppend(source.View());
        }
    };
    copy(from.bytes, out.bytes);
    copy(from.types, out.types);
    copy(from.subobjects, out.subobjects);
    copy(from.classTypes, out.classTypes);
    copy(from.placedSources, out.placedSources);
    copy(from.streaming.layers, out.streaming.layers);
    copy(from.streaming.navigation, out.streaming.navigation);
    out.streaming.descriptors.Clear();
    if (copied) {
        copied =
            CopyStreamingDescriptors(from.streaming.descriptors.View(), out.streaming.descriptors);
    }

    out.nativeData.Clear();
    for (const Array<uint8>& block : from.nativeData) {
        Array<uint8> bytes(allocator);
        copy(block, bytes);
        if (copied) {
            copied = out.nativeData.TryPushBack(Move(bytes));
        }
    }

    out.nativeNodes.Clear();
    for (const EntityRef& node : from.nativeNodes) {
        EntityRef ref(allocator);
        ref.entity = node.entity;
        if (copied) {
            copied = ref.subPath.TryAssign(node.subPath.View());
        }

        if (copied) {
            copied = out.nativeNodes.TryPushBack(Move(ref));
        }
    }

    return copied;
}

Result<void> EncodeLevelForTryout(Allocator& allocator, World& edit, ObjectHandle level,
                                  TryoutLevelBody& out, const AssetTypeHookTable* hooks) noexcept {
    LevelBodyEncodeResult encoded(allocator);
    if (auto made = EncodeTryoutBody(allocator, edit, level, encoded, out); !made) {
        return made;
    }

    Array<TypeId> classTypes(allocator);
    Array<AssetId> placedSources(allocator);
    if (auto collected = CollectTryoutClassTypes(allocator, edit, level, encoded, hooks, classTypes,
                                                 placedSources);
        !collected) {
        Log::Error(LogTryoutLevelCopy,
                   "Level {Level} classes could not be listed for tryout: {Error}", out.level.value,
                   ErrorCodeName(collected.Error()));
        return collected;
    }

#if ROCKS_WITH_EDITOR_DATA
    // 리플렉션 밖 native 편집 데이터(40.8절 4). 실패하면 본문을 비운다(Tryout 시작 실패).
    if (auto native = EncodeTryoutNativeData(allocator, edit, level, encoded, out); !native) {
        Log::Error(LogTryoutLevelCopy,
                   "Level {Level} native edit data could not be copied for tryout: {Error}",
                   out.level.value, ErrorCodeName(native.Error()));
        out.nativeData.Clear();
        out.nativeNodes.Clear();
        return native;
    }
#endif

    TakeEncodedBody(encoded, out);
    out.classTypes = Move(classTypes);
    out.placedSources = Move(placedSources);
    return Result<void>::Success();
}

namespace level_detail {

Result<void> EncodeTryoutLevelBody(Allocator& allocator, World& edit, ObjectHandle level,
                                   TryoutLevelBody& out) noexcept {
    LevelBodyEncodeResult encoded(allocator);
    if (auto made = EncodeTryoutBody(allocator, edit, level, encoded, out); !made) {
        return made;
    }

    TakeEncodedBody(encoded, out);
    return Result<void>::Success();
}

LevelAdoptOptions TryoutLevelAdoptOptions(const TryoutLevelBody& body) noexcept {
    LevelAdoptOptions adopt;
    adopt.levelAsset = body.level;
    adopt.lightingData = body.lightingData;
    adopt.levelTransform = body.levelTransform;
    adopt.levelInstanceGuid = body.levelInstanceGuid;
    adopt.main = body.main;
    return adopt;
}

Result<PreparedLevel> PrepareTryoutCookedBody(Allocator& allocator, World& tryout,
                                              const TryoutLevelBody& body,
                                              const TryoutCookedBody& cooked,
                                              LevelAdoptOptions&& adopt, ErrorCode& nativeError,
                                              AssetDiagnosticCode* diagnostic) noexcept {
    nativeError = ErrorCode::None;
    // 1. Tryout World Registry로 해석·검증(LevelLoader와 같은 Cooked 구성 — 모르는 타입은 다시
    // 쓰기에서 이미 걸렀다).
    AssetDiagnosticCode code = AssetDiagnosticCode::None;
    WorldBodyLoadOptions options;
    options.configuration = ClassDefaultsConfiguration::Cooked;
    options.diagnostic = &code;
    options.skippedFlags = TryoutSkippedFieldFlags;
    auto stage = BeginLevelBody(allocator, tryout.Objects(), tryout.Objects().Types(),
                                tryout.Access(), cooked.bytes, cooked.tables, options);
    Result<void> valid =
        stage ? ValidateWorldBody(*stage.Value()) : Result<void>::Failure(stage.Error());
    if (diagnostic != nullptr) {
        *diagnostic = code;
    }

    if (!valid) {
        Log::Error(LogTryoutLevelCopy,
                   "Level {Level} tryout body could not be read: {Error} (diagnostic {Code})",
                   body.level.value, ErrorCodeName(valid.Error()), AssetDiagnosticName(code));
        return Result<PreparedLevel>::Failure(valid.Error());
    }

    // 2. 편입 전 준비(Commit·쿠킹 본문 검사). Entity Guid는 다시 매기지 않는다(WE-D4).
    LevelBodyAdoptChecks checks;
    checks.cookedLoad = true;
    checks.cell = adopt.streamingCell != NoStreamingCell;
    checks.level = body.level;
    // 편입(등록) 전에 native 편집 데이터를 읽는다(40.8절 6).
    LevelBodyLoaded loaded;
#if ROCKS_WITH_EDITOR_DATA
    TryoutNativeRead native{allocator, tryout, body, cooked.nativeNodes};
    if (!cooked.nativeNodes.IsEmpty()) {
        loaded.function = &ReadTryoutNativeData;
        loaded.user = &native;
    }
#endif

    auto prepared =
        PrepareLevelBody(allocator, tryout, *stage.Value(), Move(adopt), checks, loaded);
    if (!prepared) {
        Log::Error(LogTryoutLevelCopy, "Level {Level} could not be adopted for tryout: {Error}",
                   body.level.value, ErrorCodeName(prepared.Error()));
        return prepared;
    }

#if ROCKS_WITH_EDITOR_DATA
    nativeError = native.error;
#endif
    return prepared;
}

} // namespace level_detail

Result<PreparedLevel> PrepareTryoutLevel(Allocator& allocator, World& tryout,
                                         const TryoutLevelBody& body, TryoutLevelAdoption& report,
                                         AssetDiagnosticCode* diagnostic) noexcept {
    report = TryoutLevelAdoption{};
    if (diagnostic != nullptr) {
        *diagnostic = AssetDiagnosticCode::None;
    }

    if (tryout.Kind() != WorldKind::Tryout) {
        Log::Error(LogTryoutLevelCopy,
                   "Tryout level adoption needs a tryout world; world kind {Kind} is not one",
                   WorldKindName(tryout.Kind()));
        return Result<PreparedLevel>::Failure(ErrorCode::InvalidArgument);
    }

    // 1. 편집 본문 → tryout 타입으로 임시 Registry → EditorOnly
    // 빼기 → Cooked 본문(쿠커와 같다).
    LevelBodyEncodeResult cooked(allocator);
    level_detail::LevelRecodeReport recode;
    if (auto recoded = level_detail::RecodeLevelBodyCooked(
            allocator, tryout.Objects(), body.level, body.bytes.View(),
            WorldBodyTables{body.types.View(), body.subobjects.View()}, TryoutLevelRegistryContext,
            TryoutLevelCopyUse, cooked, recode, nullptr, nullptr, nullptr, nullptr);
        !recoded) {
        if (diagnostic != nullptr) {
            *diagnostic = recode.code;
        }

        Log::Error(LogTryoutLevelCopy,
                   "Level {Level} could not be prepared for tryout: {Error} (diagnostic {Code})",
                   body.level.value, ErrorCodeName(recoded.Error()),
                   AssetDiagnosticName(recode.code));
        return Result<PreparedLevel>::Failure(recoded.Error());
    }

    // 2. 나누지 않으므로 native 노드가 모두 이 본문에 있다.
    Array<uint32> nodes(allocator);
    if (auto sized = nodes.TryResize(body.nativeNodes.Size()); !sized) {
        return Result<PreparedLevel>::Failure(sized.Error());
    }

    for (usize index = 0; index < nodes.Size(); ++index) {
        nodes[index] = static_cast<uint32>(index);
    }

    level_detail::TryoutCookedBody ready;
    ready.bytes = cooked.bytes.View();
    ready.tables =
        WorldBodyTables{cooked.description.types.View(), cooked.description.subobjects.View()};
    ready.nativeNodes = nodes.View();
    ErrorCode nativeError = ErrorCode::None;
    auto prepared = level_detail::PrepareTryoutCookedBody(
        allocator, tryout, body, ready, level_detail::TryoutLevelAdoptOptions(body), nativeError,
        diagnostic);
    if (!prepared) {
        return prepared;
    }

    report.removedActors = recode.stripped.removedActors;
    report.removedComponents = recode.stripped.removedComponents;
    report.nativeDataNodes = static_cast<uint32>(nodes.Size());
    report.nativeDataError = nativeError;
    return prepared;
}

Result<void> AdoptPreparedTryoutLevel(World& tryout, PreparedLevel&& prepared,
                                      TryoutLevelAdoption& report) noexcept {
    const AssetId level = prepared.Asset();
    auto adopted = AdoptPreparedLevel(tryout, Move(prepared));
    if (!adopted) {
        Log::Error(LogTryoutLevelCopy, "Level {Level} could not be adopted for tryout: {Error}",
                   level.value, ErrorCodeName(adopted.Error()));
        return Result<void>::Failure(adopted.Error());
    }

    report.adopted = adopted.Value();
    return Result<void>::Success();
}

Result<TryoutLevelAdoption> AdoptTryoutLevel(Allocator& allocator, World& tryout,
                                             const TryoutLevelBody& body,
                                             AssetDiagnosticCode* diagnostic) noexcept {
    TryoutLevelAdoption report;
    auto prepared = PrepareTryoutLevel(allocator, tryout, body, report, diagnostic);
    if (!prepared) {
        return Result<TryoutLevelAdoption>::Failure(prepared.Error());
    }

    if (auto adopted = AdoptPreparedTryoutLevel(tryout, Move(prepared.Value()), report); !adopted) {
        return Result<TryoutLevelAdoption>::Failure(adopted.Error());
    }

    return Result<TryoutLevelAdoption>::Success(report);
}

} // namespace rocks
