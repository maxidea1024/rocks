#include "LevelNavigationCook.h"

#include <AssetRuntime/AssetDiagnosticCode.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <LevelAssets/LevelBody.h>
#include <LevelAssets/StreamingCellRecord.h>
#include <LevelAssetsEditor/LevelAssetsEditor.h>
#include <WorldBody/WorldBody.h>

namespace rocks::level_detail {

namespace level_navigation_cook {

constexpr LogCategory LogLevelNavigationCook{"LevelAssets"};

} // namespace level_navigation_cook

Result<void> LevelNavigationCook::Read(const LevelCookBody& stored,
                                       const Array<NavAgentFingerprint>* expected) noexcept {
    bytes_.Clear();
    if (stored.data.IsEmpty()) {
        return Result<void>::Success();
    }

    auto bulk = context_.bulkSource->ReadBulk(stored.data);
    Result<Span<const uint8>> decoded =
        bulk ? DecodeWorldBodyBytes(stored.codec, stored.rawBytes, MaxLevelBodyBytes, bulk.Value(),
                                    bytes_)
             : Result<Span<const uint8>>::Failure(bulk.Error());
    if (!decoded) {
        bytes_.Clear();
        if (decoded.Error() == ErrorCode::OutOfMemory) {
            return LevelCookFail(context_, AssetDiagnosticCode::None, decoded.Error());
        }

        WarnDropped(decoded.Error());
        return Result<void>::Success();
    }

    // 압축하지 않은 byte는 저장소의 것이라 다음 읽기까지만 유효하다(PackageBulkSource 계약).
    if (decoded.Value().Data() != bytes_.Data()) {
        bytes_.Clear();
        if (auto copied = bytes_.TryAppend(decoded.Value()); !copied) {
            return LevelCookFail(context_, AssetDiagnosticCode::None, copied.Error());
        }
    }

    if (expected == nullptr) {
        Log::Debug(level_navigation_cook::LogLevelNavigationCook,
                   "Level {Level} navigation data is not checked against the project navigation "
                   "settings (ConfigureLevelCookNavigation was not called)",
                   context_.entry->id.value);
        return Result<void>::Success();
    }

    if (auto warned = WarnUnusable(expected->View()); !warned) {
        return LevelCookFail(context_, AssetDiagnosticCode::None, warned.Error());
    }

    return Result<void>::Success();
}

// 실행 때 버려질 agent를 알린다: 열 수 없음(그 오류), 프로젝트에 없는 agent(NotFound), 지문
// 다름(Unsupported). 쿠킹 보고서의 오류 코드가 각 갈래다. 오류: 할당 실패.
Result<void> LevelNavigationCook::WarnUnusable(Span<const NavAgentFingerprint> expected) noexcept {
    const Guid& level = context_.entry->id.value;
    Array<NavUnusableLevelAgent> dropped(*context_.allocator);
    if (auto checked = FindUnusableLevelAgents(bytes_.View(), expected, dropped); !checked) {
        if (checked.Error() == ErrorCode::OutOfMemory) {
            return checked;
        }

        Log::Warning(level_navigation_cook::LogLevelNavigationCook,
                     "Level {Level} navigation data is unusable ({Error}); it is dropped at "
                     "runtime (rebuild and save the level's navigation data)",
                     level, ErrorCodeName(checked.Error()));
        return PushLevelCookWarning(context_, AssetDiagnosticCode::None, AssetId{},
                                    checked.Error());
    }

    for (const NavUnusableLevelAgent& agent : dropped) {
        if (agent.reason == ErrorCode::NotFound) {
            Log::Warning(level_navigation_cook::LogLevelNavigationCook,
                         "Level {Level} navigation data has agent '{Agent}' that is not a "
                         "supported agent of the project; it is dropped at runtime",
                         level, agent.name.View());
        } else {
            Log::Warning(level_navigation_cook::LogLevelNavigationCook,
                         "Level {Level} navigation data (agent '{Agent}') was built with different "
                         "navigation settings; it is dropped at runtime (rebuild and save the "
                         "level's navigation data)",
                         level, agent.name.View());
        }

        if (auto pushed =
                PushLevelCookWarning(context_, AssetDiagnosticCode::None, AssetId{}, agent.reason);
            !pushed) {
            return pushed;
        }
    }

    return Result<void>::Success();
}

Result<void> LevelNavigationCook::WarnOutdated() noexcept {
    Log::Warning(level_navigation_cook::LogLevelNavigationCook,
                 "Level {Level} was saved with navigation data that does not match it; the game "
                 "uses the old navmesh or none (rebuild and save the level's navigation data)",
                 context_.entry->id.value);
    return PushLevelCookWarning(context_, AssetDiagnosticCode::None, AssetId{},
                                ErrorCode::NotReady);
}

Result<void> LevelNavigationCook::WarnMissing(const LevelMapNavigation& map,
                                              Span<const NavAgentFingerprint> expected) noexcept {
    if (!map.enabled || bytes_.IsEmpty()) {
        return Result<void>::Success();
    }

    Array<String> missing(*context_.allocator);
    if (auto found = FindMissingLevelAgents(bytes_.View(), expected, map.agents.View(), missing);
        !found) {
        // 열 수 없는 데이터는 Read가 알렸다.
        return found.Error() == ErrorCode::OutOfMemory ? Result<void>::Failure(found.Error())
                                                       : Result<void>::Success();
    }

    for (const String& agent : missing) {
        Log::Warning(level_navigation_cook::LogLevelNavigationCook,
                     "Level {Level} navigation data has no data for agent '{Agent}' that the map "
                     "uses; that agent has no navmesh at runtime (rebuild and save the level's "
                     "navigation data)",
                     context_.entry->id.value, agent.View());
        if (auto pushed = PushLevelCookWarning(context_, AssetDiagnosticCode::None, AssetId{},
                                               ErrorCode::NotFound);
            !pushed) {
            return pushed;
        }
    }

    return Result<void>::Success();
}

Result<void> LevelNavigationCook::WarnSurfaceless(const LevelMapNavigation& map) noexcept {
    if (!map.enabled || map.strictlyStatic || bytes_.IsEmpty()) {
        return Result<void>::Success();
    }

    Array<String> surfaceless(*context_.allocator);
    if (auto found = FindSurfacelessLevelAgents(bytes_.View(), map.agents.View(), surfaceless);
        !found) {
        // 열 수 없는 데이터는 Read가 알렸다.
        return found.Error() == ErrorCode::OutOfMemory ? Result<void>::Failure(found.Error())
                                                       : Result<void>::Success();
    }

    for (const String& agent : surfaceless) {
        Log::Warning(level_navigation_cook::LogLevelNavigationCook,
                     "Level {Level} navigation data (agent '{Agent}') has no tile surfaces; its "
                     "navmesh does not follow obstacles and modifiers that change at runtime "
                     "(rebuild and save the level's navigation data)",
                     context_.entry->id.value, agent.View());
        if (auto pushed = PushLevelCookWarning(context_, AssetDiagnosticCode::None, AssetId{},
                                               ErrorCode::NotReady);
            !pushed) {
            return pushed;
        }
    }

    return Result<void>::Success();
}

void LevelNavigationCook::WarnDropped(ErrorCode error) const noexcept {
    Log::Warning(level_navigation_cook::LogLevelNavigationCook,
                 "Level {Level} navigation data could not be cooked ({Error}); the level is cooked "
                 "without navigation data",
                 context_.entry->id.value, ErrorCodeName(error));
}

Result<void> LevelNavigationCook::Place(const LevelStreamingSplitState& state, bool packBulk,
                                        CookChainedBulkSource& bulk, LevelCookBody& main,
                                        Array<StreamingCellRecord>& cells) noexcept {
    main = LevelCookBody{};
    // 스트리밍 레벨의 나누기가 버린 데이터는 싣지 않는다(원인은 나누기가 남겼다).
    if (state.navigation.Source().IsEmpty()) {
        return Result<void>::Success();
    }

    if (state.navigation.IsSplit()) {
        auto placed = PlaceSplit(state, packBulk, bulk, main, cells);
        return placed ? Result<void>::Success()
                      : LevelCookFail(context_, AssetDiagnosticCode::None, placed.Error());
    }

    auto placed = PlaceKept(Move(bytes_), packBulk, bulk);
    if (placed) {
        main = placed.Value();
        return Result<void>::Success();
    }

    if (placed.Error() == ErrorCode::OutOfMemory) {
        return LevelCookFail(context_, AssetDiagnosticCode::None, placed.Error());
    }

    WarnDropped(placed.Error());
    return Result<void>::Success();
}

Result<LevelCookBody> LevelNavigationCook::PlaceKept(Array<uint8>&& bytes, bool packBulk,
                                                     CookChainedBulkSource& bulk) noexcept {
    // 압축하면 압축한 것만, 아니면 받은 byte를 남긴다.
    Array<uint8> packed(*context_.allocator);
    if (auto pushed = kept_.TryPushBack(packBulk ? Move(packed) : Move(bytes)); !pushed) {
        return Result<LevelCookBody>::Failure(pushed.Error());
    }

    Array<uint8>& kept = kept_[kept_.Size() - 1];
    return PlaceLevelCookBody(packBulk ? bytes.View() : kept.View(), packBulk, kept, bulk);
}

Result<void> LevelNavigationCook::PlaceSplit(const LevelStreamingSplitState& state, bool packBulk,
                                             CookChainedBulkSource& bulk, LevelCookBody& main,
                                             Array<StreamingCellRecord>& cells) noexcept {
    auto mainData = state.navigation.MainData();
    if (!mainData) {
        return Result<void>::Failure(mainData.Error());
    }

    auto mainBody = PlaceKept(Move(mainData.Value()), packBulk, bulk);
    if (!mainBody) {
        return Result<void>::Failure(mainBody.Error());
    }

    main = mainBody.Value();
    usize largest = 0;
    usize largestBytes = 0;
    for (usize index = 0; index < cells.Size(); ++index) {
        auto data = state.navigation.CellData(state.NavigationRegions(index));
        if (!data) {
            return Result<void>::Failure(data.Error());
        }

        const usize size = data.Value().Size();
        if (size == 0) {
            continue;
        }

        auto body = PlaceKept(Move(data.Value()), packBulk, bulk);
        if (!body) {
            return Result<void>::Failure(body.Error());
        }

        StreamingCellRecord& cell = cells[index];
        cell.navigationData = body.Value().data;
        cell.navigationCodec = body.Value().codec;
        cell.navigationRawBytes = body.Value().rawBytes;
        if (size > largestBytes) {
            largest = index;
            largestBytes = size;
        }
    }

    Log::Info(level_navigation_cook::LogLevelNavigationCook,
              "Level {Level} navigation data was split into {Chunks} chunks; the cell with the "
              "most navigation data is {Cell} with {Bytes} bytes",
              context_.entry->id.value, state.navigation.Regions().Size(),
              cells[largest].name.View(), largestBytes);
    return Result<void>::Success();
}

} // namespace rocks::level_detail
