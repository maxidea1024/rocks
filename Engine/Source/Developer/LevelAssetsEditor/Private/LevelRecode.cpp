#include "LevelRecode.h"

#include <Core/Algorithms.h>
#include <Core/Diagnostics/Log.h>
#include <LevelAssets/LevelDiagnostics.h>
#include <LevelAssetsEditor/LevelAssetsEditor.h>
#include <Object/ConstructionContext.h>
#include <Object/ObjectAccessContext.h>
#include <World/Actor.generated.h>
#include <World/Level.generated.h>
#include <World/Level.h>
#include <World/LevelStrip.h>
#include <World/World.h>

#include "LevelScriptBind.h"

namespace rocks::level_detail {

namespace {

constexpr LogCategory LogLevelRecode{"LevelAssets"};

// level(임시 Registry의 Strip한 Level)의 배치 기록을 꺼내 placements.cook으로 고친 뒤 다시 넣는다.
// 고치기가 실패해도 기록은 다시 넣는다(임시 Registry는 버리지만 Level 상태를 섞지 않는다).
Result<void> CookRecodedPlacements(Allocator& allocator, ObjectRegistry& registry,
                                   const ObjectAccessContext& access, ObjectHandle level,
                                   const LevelRecodePlacements& placements) noexcept {
    Array<InstancedStruct<>> held(allocator);
    if (auto taken = ExchangeUnadoptedLevelPlacements(registry, access, level, held); !taken) {
        return taken;
    }

    ErrorCode cooked = ErrorCode::None;
    if (!held.IsEmpty()) {
        if (auto done = placements.cook(held, placements.user); !done) {
            cooked = done.Error();
        }
    }

    if (auto put = ExchangeUnadoptedLevelPlacements(registry, access, level, held); !put) {
        return put;
    }

    return cooked == ErrorCode::None ? Result<void>::Success() : Result<void>::Failure(cooked);
}

// level(임시 Registry의 Strip한 Level)의 배치 원소 payload 안 Soft 값·Entity 값을 placements가
// 준 배열 끝에 모은다(null 배열은 건너뛴다).
Result<void> CollectRecodedPlacementValues(Allocator& allocator, ObjectRegistry& registry,
                                           const ObjectAccessContext& access, ObjectHandle level,
                                           const LevelRecodePlacements& placements) noexcept {
    auto borrowed = registry.Resolve<Level>(access, level);
    if (!borrowed) {
        return Result<void>::Failure(borrowed.Error());
    }

    auto owner = borrowed.Value().Get();
    if (!owner) {
        return Result<void>::Failure(owner.Error());
    }

    const Span<const InstancedStruct<>> held = owner.Value()->Placements();
    if (placements.softValues != nullptr) {
        if (auto collected = CollectLevelPlacementSoftValues(allocator, placements.hooks, held,
                                                             *placements.softValues);
            !collected) {
            return collected;
        }
    }

    if (placements.entityValues != nullptr) {
        Array<LevelPlacementEntityValue> values(allocator);
        if (auto collected =
                CollectLevelPlacementEntityValues(allocator, placements.hooks, held, values);
            !collected) {
            return collected;
        }

        if (auto reserved = placements.entityValues->TryReserve(placements.entityValues->Size() +
                                                                values.Size());
            !reserved) {
            return reserved;
        }

        for (const LevelPlacementEntityValue& value : values) {
            (void)placements.entityValues->TryPushBack(value.value);
        }
    }

    return Result<void>::Success();
}

// check의 노드가 level(임시 Registry의 다시 쓴 Level)의 Cooked 본문 노드(nodes)에 있는지 carried에
// 둔다. 임시 Registry에서 풀리지 않는 노드는 InvalidArgument다(Error 로그).
Result<void> CheckRecodedNodes(Allocator& allocator, ObjectRegistry& registry,
                               const ObjectAccessContext& access, ObjectHandle level,
                               Span<const ObjectHandle> nodes, AssetId asset, StringView use,
                               const LevelRecodeNodeCheck& check) noexcept {
    Array<uint8>& carried = *check.carried;
    carried.Clear();
    Array<LevelEntityActor> table(allocator);
    Array<ObjectHandle> sorted(allocator);
    if (auto built = BuildLevelEntityTable(registry, access, level, table); !built) {
        return built;
    }

    if (auto copied = sorted.TryAppend(nodes); !copied) {
        return copied;
    }

    if (auto reserved = carried.TryReserve(check.nodes.Size()); !reserved) {
        return reserved;
    }

    algo::Sort(sorted.View(), &ObjectHandleLess);
    for (usize index = 0; index < check.nodes.Size(); ++index) {
        const EntityRef& ref = check.nodes[index];
        const ObjectHandle node = FindLevelEntityNode(registry, access, table.View(), ref);
        if (node.IsNull()) {
            Log::Error(LogLevelRecode,
                       "Level {Level} body for {Use} has no object at entity {High}:{Low} path "
                       "'{Path}' (node {Index})",
                       asset.value, use, ref.entity.high, ref.entity.low, ref.subPath.View(),
                       index);
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        const usize at = algo::LowerBound(sorted.View(), node, &ObjectHandleLess);
        (void)carried.TryPushBack(at < sorted.Size() && sorted[at] == node ? 1 : 0);
    }

    return Result<void>::Success();
}

} // namespace

Result<void> RecodeLevelBodyCooked(Allocator& allocator, ObjectRegistry& registry, AssetId asset,
                                   Span<const uint8> editorBytes, const WorldBodyTables& tables,
                                   ContextId context, StringView use, LevelBodyEncodeResult& out,
                                   LevelRecodeReport& report,
                                   const LevelRecodePlacements* placements,
                                   const LevelRecodeNodeCheck* nodeCheck,
                                   const LevelRecodeComponentData* componentData,
                                   const LevelScriptRegistryBinder* binder) noexcept {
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
    // Sparks 클래스 객체를 만들 수 있게 runtime을 묶는다(03-SaveLoad.ko.md 3.7절 LP8a).
    bool bound = false;
    if (auto bindResult = BindLevelScriptRegistry(binder, temporary, asset, use, bound);
        !bindResult) {
        error = bindResult.Error();
    }

    if (error == ErrorCode::None) {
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
            // componentData 행의 노드는 Strip 전에 찾는다(07-ComponentData.ko.md 7.4절 — Strip
            // 뒤에는 "Strip이 뺐다"와 "원래 없다"를 가를 수 없다).
            ErrorCode located = ErrorCode::None;
            if (root && componentData != nullptr && componentData->locate != nullptr) {
                if (auto locatedRows = componentData->locate(
                        temporary, access, root.Value().Handle(), componentData->user);
                    !locatedRows) {
                    located = locatedRows.Error();
                }
            }

            // 쿠킹 검증(06-World 6.2·6.4절)은 Strip이 배열을 고치기 전에 한 번 돌리고 위반을
            // found로 돌려준다 — 그것을 에셋 진단으로 낸다.
            Array<LevelDiagnostic> found(allocator);
            Result<LevelStripResult> stripped =
                !root ? Result<LevelStripResult>::Failure(root.Error())
                : located != ErrorCode::None
                    ? Result<LevelStripResult>::Failure(located)
                    : StripEditorOnlyLevelObjects(temporary, access, root.Value().Handle(), found);
            if (!root) {
                error = root.Error();
            } else if (located != ErrorCode::None) {
                error = located;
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

                const ObjectHandle level = root.Value().Handle();
                if (placements != nullptr && placements->cook != nullptr) {
                    if (auto cooked =
                            CookRecodedPlacements(allocator, temporary, access, level, *placements);
                        !cooked) {
                        Log::Error(LogLevelRecode,
                                   "Level {Level} placements could not be prepared for {Use}: "
                                   "{Error}",
                                   asset.value, use, ErrorCodeName(cooked.Error()));
                        error = cooked.Error();
                    }
                }

                if (error == ErrorCode::None) {
                    if (auto encoded = EncodeLevelBody(allocator, temporary, registry.Types(),
                                                       access, level, LevelSaveConfig::Cooked, out);
                        !encoded) {
                        error = encoded.Error();
                    } else if (placements != nullptr && (placements->softValues != nullptr ||
                                                         placements->entityValues != nullptr)) {
                        if (auto collected = CollectRecodedPlacementValues(
                                allocator, temporary, access, level, *placements);
                            !collected) {
                            Log::Error(LogLevelRecode,
                                       "Level {Level} placement references could not be "
                                       "collected for {Use}: {Error}",
                                       asset.value, use, ErrorCodeName(collected.Error()));
                            error = collected.Error();
                        }
                    }

                    // 노드가 Cooked 본문에 실리는지 본다(40.8절 4).
                    if (error == ErrorCode::None && nodeCheck != nullptr &&
                        nodeCheck->carried != nullptr) {
                        if (auto checked =
                                CheckRecodedNodes(allocator, temporary, access, level,
                                                  out.nodes.View(), asset, use, *nodeCheck);
                            !checked) {
                            error = checked.Error();
                        }
                    }

                    // componentData 행 쿠킹(07-ComponentData.ko.md 7.4절 — 임시 Registry가 살아
                    // 있는 동안, 실린 노드만).
                    if (error == ErrorCode::None && componentData != nullptr &&
                        componentData->cook != nullptr) {
                        if (auto cooked = componentData->cook(
                                temporary, access, level, out.nodes.View(), componentData->user);
                            !cooked) {
                            error = cooked.Error();
                        }
                    }
                }
            }
        }
    }

    auto closed = temporary.Shutdown(access);
    if (!closed && error == ErrorCode::None) {
        error = closed.Error();
    }

    ReleaseLevelScriptRegistry(binder, temporary, bound, closed.IsOk(), asset, use);

    return error == ErrorCode::None ? Result<void>::Success() : Result<void>::Failure(error);
}

} // namespace rocks::level_detail
