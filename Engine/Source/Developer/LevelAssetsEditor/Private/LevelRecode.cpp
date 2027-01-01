#include "LevelRecode.h"

#include <AssetRuntime/AssetDiagnosticCode.h>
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
#include <WorldBody/WorldBodyRegistryBinding.h>

namespace rocks::level_detail {

namespace {

constexpr LogCategory LogLevelRecode{"LevelAssets"};

// level(임시 Registry의 Strip한 Level)의 배치 원소 payload 안 Soft 쓰임·Entity 값을 placements가
// 준 배열에 모은다(null 배열은 건너뛴다).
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
    if (placements.softUses != nullptr) {
        if (auto collected = CollectLevelPlacementSoftValues(
                allocator, registry.Types(), placements.hooks, held, *placements.softUses);
            !collected) {
            return collected;
        }
    }

    if (placements.classTypes != nullptr) {
        if (auto collected = CollectLevelPlacementTypes(allocator, placements.hooks, held,
                                                        *placements.classTypes);
            !collected) {
            return collected;
        }

        if (auto collected = CollectLevelPlacementClassUses(
                allocator, placements.hooks, registry.Types(), held, *placements.classTypes);
            !collected) {
            return collected;
        }
    }

    if (placements.sources != nullptr) {
        if (auto collected =
                CollectLevelPlacementSources(placements.hooks, held, *placements.sources);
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

// 배치 값까지 모아 level 하나를 config 구성 본문으로 인코딩한다.
Result<void> EncodeRecodedLevel(Allocator& allocator, ObjectRegistry& registry,
                                const ObjectAccessContext& access, ObjectHandle level,
                                AssetId asset, StringView use, LevelSaveConfig config,
                                const LevelRecodePlacements* placements, StringView profileId,
                                LevelBodyEncodeResult& out) noexcept {
    if (auto encoded = EncodeLevelBody(allocator, registry, registry.Types(), access, level, config,
                                       out, {}, nullptr, profileId);
        !encoded) {
        return encoded;
    }

    if (placements == nullptr ||
        (placements->softUses == nullptr && placements->entityValues == nullptr &&
         placements->classTypes == nullptr && placements->sources == nullptr)) {
        return Result<void>::Success();
    }

    auto collected = CollectRecodedPlacementValues(allocator, registry, access, level, *placements);
    if (!collected) {
        Log::Error(LogLevelRecode,
                   "Level {Level} placement references could not be collected for {Use}: {Error}",
                   asset.value, use, ErrorCodeName(collected.Error()));
    }

    return collected;
}

// 나눈 본문이 자기 Actor만 담는지 본다. 인코딩은 강한 참조로 닿는 객체를 모두 담으므로, 셀을 넘는
// 참조가 있으면 다른 본문의 Actor나 Level이 딸려 온다.
Result<void> CheckRecodedPart(ObjectRegistry& registry, const ObjectAccessContext& access,
                              const LevelBodyEncodeResult& body, AssetId asset, StringView use,
                              LevelRecodeReport& report) noexcept {
    uint32 actors = 0;
    uint32 levels = 0;
    for (const ObjectHandle node : body.nodes) {
        auto type = registry.AcquireType(access, node);
        if (!type) {
            return Result<void>::Failure(type.Error());
        }

        actors += type.Value().IsA(ObjectTypeIdOf<Actor>()) ? 1 : 0;
        levels += type.Value().IsA(ObjectTypeIdOf<Level>()) ? 1 : 0;
    }

    if (levels == 1 && actors == body.actorCount) {
        return Result<void>::Success();
    }

    Log::Error(LogLevelRecode,
               "Level {Level} body for {Use} holds {Actors} actors and {Levels} levels, but it "
               "owns {Owned} actors; an actor holds a strong reference to its level or to another "
               "streaming cell; remove references to the level object and resave the level",
               asset.value, use, actors, levels, body.actorCount);
    report.code = AssetDiagnosticCode::StreamingDescriptorsStale;
    return Result<void>::Failure(ErrorCode::CorruptData);
}

// 셀 Level 하나를 검증하고 part에 인코딩한다.
Result<void> EncodeRecodedCell(Allocator& allocator, ObjectRegistry& registry,
                               const ObjectAccessContext& access, ObjectHandle cell, AssetId asset,
                               StringView use, const LevelRecodePlacements* placements,
                               StringView profileId, LevelRecodeReport& report,
                               LevelRecodePart& part) noexcept {
    Array<LevelDiagnostic> found(allocator);
    if (auto valid = ValidateLevelForSave(registry, registry.Types(), access, cell,
                                          LevelCheckPoint::CookedCell, found);
        !valid) {
        if (!found.IsEmpty()) {
            LogLevelDiagnostics(asset, LevelCheckPoint::CookedCell, found.View());
            report.code = LevelDiagnosticAssetCode(found[0].code);
            report.violations = found.Size();
        }

        return valid;
    }

    // Soft 값은 본문마다 나누고 Entity 값은 레벨 전체로 모은다.
    LevelRecodePlacements own;
    if (placements != nullptr) {
        own = *placements;
        own.softUses = placements->softUses != nullptr ? &part.placementSoft : nullptr;
        own.classTypes = placements->classTypes != nullptr ? &part.placementTypes : nullptr;
    }

    if (auto encoded = EncodeRecodedLevel(
            allocator, registry, access, cell, asset, use, LevelSaveConfig::Cooked,
            placements != nullptr ? &own : nullptr, profileId, part.body);
        !encoded) {
        return encoded;
    }

    return CheckRecodedPart(registry, access, part.body, asset, use, report);
}

// 인코딩한 본문 하나의 노드를 cells의 콜백에 넘긴다.
Result<void> VisitRecodedNodes(ObjectRegistry& registry, const ObjectAccessContext& access,
                               const LevelRecodeCells& cells,
                               const LevelBodyEncodeResult& body) noexcept {
    return cells.visitNodes != nullptr
               ? cells.visitNodes(registry, access, body.nodes.View(), cells.visitUser)
               : Result<void>::Success();
}

// 셀 본문을 모두 만들어 options.parts에 두고 nodes에 모든 본문의 노드를 잇는다(main = 이미
// 인코딩한 주 본문).
Result<void> EncodeRecodedCells(Allocator& allocator, ObjectRegistry& registry,
                                const ObjectAccessContext& access,
                                const Array<RootRef<Level>>& cells, AssetId asset, StringView use,
                                const LevelRecodePlacements* placements, StringView profileId,
                                const LevelRecodeCells& options, const LevelBodyEncodeResult& main,
                                LevelRecodeReport& report, Array<ObjectHandle>& nodes) noexcept {
    Array<LevelRecodePart>& parts = *options.parts;
    if (auto checked = CheckRecodedPart(registry, access, main, asset, use, report); !checked) {
        return checked;
    }

    if (auto reserved = parts.TryReserve(cells.Size()); !reserved) {
        return reserved;
    }

    if (auto copied = nodes.TryAppend(main.nodes.View()); !copied) {
        return copied;
    }

    for (const RootRef<Level>& cell : cells) {
        LevelRecodePart part(allocator);
        if (auto encoded = EncodeRecodedCell(allocator, registry, access, cell.Handle(), asset, use,
                                             placements, profileId, report, part);
            !encoded) {
            return encoded;
        }

        if (auto copied = nodes.TryAppend(part.body.nodes.View()); !copied) {
            return copied;
        }

        if (auto visited = VisitRecodedNodes(registry, access, options, part.body); !visited) {
            return visited;
        }

        // 노드 handle은 임시 Registry와 함께 끝난다.
        part.body.nodes.Clear();
        (void)parts.TryPushBack(Move(part));
    }

    return Result<void>::Success();
}

} // namespace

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

Result<void> RecodeLevelBodyCooked(Allocator& allocator, ObjectRegistry& registry, AssetId asset,
                                   Span<const uint8> editorBytes, const WorldBodyTables& tables,
                                   ContextId context, StringView use, LevelBodyEncodeResult& out,
                                   LevelRecodeReport& report,
                                   const LevelRecodePlacements* placements,
                                   const LevelRecodeNodeCheck* nodeCheck,
                                   const LevelRecodeComponentData* componentData,
                                   const LevelRecodeCells* cells, StringView profileId) noexcept {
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
    WorldBodyRegistryBinding binding("Level", asset.value, use);
    if (auto bindResult = binding.Bind(temporary); !bindResult) {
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
                if (auto locatedRows =
                        componentData->locate(temporary, access, root.Value().Handle(),
                                              *stage.Value(), componentData->user);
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

                // 레벨 인스턴스의 안쪽 레벨을 합친다(WorldStreaming 3.8절).
                if (error == ErrorCode::None && cells != nullptr && cells->embed != nullptr) {
                    if (auto embedded = cells->embed(temporary, access, level, cells->embedUser);
                        !embedded) {
                        error = embedded.Error();
                    }
                }

                // 셀 Level은 임시 Registry를 닫기 전에 놓는다.
                Array<RootRef<Level>> cellLevels(allocator);
                Array<ObjectHandle> allNodes(allocator);
                if (error == ErrorCode::None && cells != nullptr && cells->split != nullptr) {
                    if (auto split =
                            cells->split(temporary, access, level, cellLevels, cells->user);
                        !split) {
                        error = split.Error();
                    }
                }

                const bool encodes = cells == nullptr || !cells->splitOnly;
                if (error == ErrorCode::None && encodes) {
                    const LevelSaveConfig config =
                        cells != nullptr ? cells->config : LevelSaveConfig::Cooked;
                    if (auto encoded =
                            EncodeRecodedLevel(allocator, temporary, access, level, asset, use,
                                               config, placements, profileId, out);
                        !encoded) {
                        error = encoded.Error();
                    }

                    if (error == ErrorCode::None && cells != nullptr) {
                        if (auto visited = VisitRecodedNodes(temporary, access, *cells, out);
                            !visited) {
                            error = visited.Error();
                        }
                    }

                    if (error == ErrorCode::None && !cellLevels.IsEmpty()) {
                        if (auto encoded = EncodeRecodedCells(
                                allocator, temporary, access, cellLevels, asset, use, placements,
                                profileId, *cells, out, report, allNodes);
                            !encoded) {
                            error = encoded.Error();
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
                        const Span<const ObjectHandle> nodes =
                            cellLevels.IsEmpty() ? out.nodes.View() : allNodes.View();
                        if (auto cooked = componentData->cook(temporary, access, level, nodes,
                                                              componentData->user);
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

    binding.Release(closed.IsOk());

    return error == ErrorCode::None ? Result<void>::Success() : Result<void>::Failure(error);
}

} // namespace rocks::level_detail
