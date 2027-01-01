#include "LevelPlacementCook.h"

#include <AssetRuntime/AssetDiagnosticCode.h>
#include <Core/Diagnostics/Log.h>
#include <Object/ObjectAccessContext.h>

#include "LevelCookParts.h"

namespace rocks::level_detail {

namespace level_placement_cook {

constexpr LogCategory LogLevelPlacementCook{"LevelAssets"};

// 저장 때 적은 배치 bounds와 참조가 낡았을 수 있음을 한 줄로 알린다. 저장을 권하지 않는다: 저장은
// 아직 배치의 revision을 새로 적지 않아(Docs/Design/Prefab/38-Pf10Stages.ko.md 16.45.16절) 다시
// 저장해도 알림이 남는다. 오류: 할당 실패.
Result<void> WarnStalePlacements(const LevelPlacementCookRun& run) noexcept {
    if (run.stale == 0) {
        return Result<void>::Success();
    }

    Log::Warning(LogLevelPlacementCook,
                 "Level {Level} has {Count} placements recorded against an older revision of their "
                 "asset (first: instance {Instance} of asset {Asset}); their streaming cells may "
                 "be wrong",
                 run.context->entry->id.value, run.stale, run.firstStale.instance,
                 run.firstStale.asset.value);
    return PushLevelCookWarning(*run.context, AssetDiagnosticCode::StreamingPlacementStale,
                                run.firstStale.asset, ErrorCode::None);
}

} // namespace level_placement_cook

Result<void> CookLevelPlacements(Array<InstancedStruct<>>& placements, void* user) noexcept {
    LevelPlacementCookRun& run = *static_cast<LevelPlacementCookRun*>(user);
    CookContext& context = *run.context;
    Array<TypeId> unhandled(*context.allocator);
    for (InstancedStruct<>& element : placements) {
        if (element.IsEmpty()) {
            continue;
        }

        const TypeId type = element.Type().Id();
        const LevelPlacementCooker* cooker = nullptr;
        for (const LevelPlacementCookerRow& row : run.cookers) {
            if (row.type == type) {
                cooker = row.cooker;
                break;
            }
        }

        if (cooker == nullptr) {
            bool seen = false;
            for (const TypeId& known : unhandled) {
                seen = seen || known == type;
            }

            if (!seen) {
                if (auto pushed = unhandled.TryPushBack(type); !pushed) {
                    return pushed;
                }
            }

            continue;
        }

        // 재인코드는 임시 Registry 접근 scope 안에서 이 dispatch를 부른다. 쿠커는 편집기 Registry
        // (context.registry)를 쓰므로 그 문맥 scope를 연다.
        ObjectAccessScope scope(context.access);
        if (run.countStale) {
            auto stale = cooker->FindStalePlacement(context, element);
            if (!stale) {
                return Result<void>::Failure(stale.Error());
            }

            if (!stale.Value().asset.IsNull()) {
                if (run.stale == 0) {
                    run.firstStale = stale.Value();
                }

                ++run.stale;
            }
        }

        if (auto cooked = cooker->CookPlacement(context, element); !cooked) {
            return cooked;
        }
    }

    for (const TypeId& type : unhandled) {
        Log::Warning(level_placement_cook::LogLevelPlacementCook,
                     "Level {Level} placements of type {Type} have no placement cooker; they are "
                     "copied as saved and a cooked game may not spawn them",
                     context.entry->id.value, type);
    }

    return level_placement_cook::WarnStalePlacements(run);
}

} // namespace rocks::level_detail
