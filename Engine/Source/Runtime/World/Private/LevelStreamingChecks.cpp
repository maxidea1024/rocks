#include "LevelStreamingChecks.h"

#include <Base/Compiler.h>
#include <Core/Math/MathUtility.h>
#include <Core/Text/NamePool.h>
#include <Core/Text/StringBuilder.h>
#include <World/Actor.generated.h>
#include <World/WorldSettings.generated.h>
#include <World/WorldSettings.h>

namespace rocks::detail {

namespace {

// 진단 필드 경로 한 줄을 만드는 칸이다("streaming.additionalGrids[4294967295].loadingRange"보다
// 길다).
constexpr usize StreamingFieldPathBytes = 96;

// 설정 하나를 검사하며 위반을 모은다.
class StreamingSettingsChecker {
public:
    StreamingSettingsChecker(ObjectHandle settings, Array<LevelDiagnostic>& out) noexcept
        : settings_(settings), out_(out) {
    }

    // 이름을 비운 주 격자의 이름 토큰을 정한다(다른 격자가 그 이름을 쓰는지 비교한다). 아무도 쓰지
    // 않은 이름은 pool에 없으므로 겹칠 수 없다.
    Result<void> ResolveMainName(const NamePool* names, const StreamingGrid& mainGrid) noexcept {
        mainName_ = mainGrid.name;
        if (!mainName_.IsNone() || names == nullptr) {
            return Result<void>::Success();
        }

        auto found = names->TryFind(DefaultStreamingGridName);
        if (found) {
            mainName_ = found.Value();
            return Result<void>::Success();
        }

        return found.Error() == ErrorCode::NotFound ? Result<void>::Success()
                                                    : Result<void>::Failure(found.Error());
    }

    Result<void> Check(const WorldStreamingSettings& streaming) noexcept {
        if (auto checked = CheckGrid(streaming.mainGrid, "streaming.mainGrid", nullptr); !checked) {
            return checked;
        }

        for (usize index = 0; index < streaming.additionalGrids.Size(); ++index) {
            const StreamingGrid& grid = streaming.additionalGrids[index];
            if (grid.name.IsNone() || HasEarlierName(streaming, index)) {
                if (auto added = Add("streaming.additionalGrids", &index, ".name"); !added) {
                    return added;
                }
            }

            if (auto checked = CheckGrid(grid, "streaming.additionalGrids", &index); !checked) {
                return checked;
            }
        }

#if ROCKS_WITH_EDITOR_DATA
        if (streaming.navigationChunkSize < MinStreamingNavigationChunkSize) {
            if (auto added = Add("streaming", nullptr, ".navigationChunkSize"); !added) {
                return added;
            }
        }
#endif

        if (auto checked = CheckLayers(streaming); !checked) {
            return checked;
        }

        return CheckBaseNavigationLayers(streaming);
    }

private:
    // index 격자의 이름을 주 격자나 앞 격자가 이미 쓰는지다.
    bool HasEarlierName(const WorldStreamingSettings& streaming, usize index) const noexcept {
        const Name name = streaming.additionalGrids[index].name;
        if (!mainName_.IsNone() && name == mainName_) {
            return true;
        }

        for (usize earlier = 0; earlier < index; ++earlier) {
            if (streaming.additionalGrids[earlier].name == name) {
                return true;
            }
        }

        return false;
    }

    Result<void> CheckGrid(const StreamingGrid& grid, StringView base,
                           const usize* index) noexcept {
        if (grid.cellSize <= 0) {
            if (auto added = Add(base, index, ".cellSize"); !added) {
                return added;
            }
        }

        if (grid.loadingRange <= 0) {
            if (auto added = Add(base, index, ".loadingRange"); !added) {
                return added;
            }
        }

        if (!math::IsFinite(grid.origin.x) || !math::IsFinite(grid.origin.y) ||
            !math::IsFinite(grid.origin.z)) {
            return Add(base, index, ".origin");
        }

        return Result<void>::Success();
    }

    Result<void> CheckLayers(const WorldStreamingSettings& streaming) noexcept {
        for (usize index = 0; index < streaming.layers.Size(); ++index) {
            const WorldLayerEntry& entry = streaming.layers[index];
            bool usable = !entry.layer.asset.IsNull();
            for (usize earlier = 0; earlier < index && usable; ++earlier) {
                usable = streaming.layers[earlier].layer.asset != entry.layer.asset;
            }

            if (!usable) {
                if (auto added = Add("streaming.layers", &index, ".layer"); !added) {
                    return added;
                }
            }

            // 부모가 늘 앞 원소라 순환이 없다.
            const bool rooted = entry.parent == NoWorldLayerParent;
            if (!rooted && (entry.parent < 0 || static_cast<usize>(entry.parent) >= index)) {
                if (auto added = Add("streaming.layers", &index, ".parent"); !added) {
                    return added;
                }
            }
        }

        return Result<void>::Success();
    }

    // 저장 navmesh에 넣을 층은 이 맵의 층이어야 한다(Docs/Design/Navigation 8.8절).
    Result<void> CheckBaseNavigationLayers(const WorldStreamingSettings& streaming) noexcept {
#if ROCKS_WITH_EDITOR_DATA
        for (usize index = 0; index < streaming.baseNavigationLayers.Size(); ++index) {
            const AssetId layer = streaming.baseNavigationLayers[index].asset;
            bool listed = false;
            for (const WorldLayerEntry& entry : streaming.layers) {
                listed = listed || (!layer.IsNull() && entry.layer.asset == layer);
            }

            if (listed) {
                continue;
            }

            if (auto added = Add("streaming.baseNavigationLayers", &index, ""); !added) {
                return added;
            }
        }
#else
        (void)streaming;
#endif
        return Result<void>::Success();
    }

    Result<void> Add(StringView base, const usize* index, StringView field) noexcept {
        char storage[StreamingFieldPathBytes];
        FixedStringBuilder path{Span<char>(storage)};
        auto formatted = index != nullptr ? path.TryAppendFormat("{}[{}]{}", base,
                                                                 static_cast<uint64>(*index), field)
                                          : path.TryAppendFormat("{}{}", base, field);
        if (!formatted) {
            return formatted;
        }

        LevelDiagnostic diagnostic(out_.GetAllocator());
        diagnostic.code = LevelDiagnosticCode::InvalidStreamingSettings;
        diagnostic.object = settings_;
        if (auto assigned = diagnostic.fieldPath.TryAssign(path.View()); !assigned) {
            return assigned;
        }

        return out_.TryPushBack(Move(diagnostic));
    }

    ObjectHandle settings_;
    Array<LevelDiagnostic>& out_;
    Name mainName_;
};

} // namespace

Result<void> CheckWorldStreamingSettings(ObjectRegistry& registry,
                                         const ObjectAccessContext& access, ObjectHandle settings,
                                         Array<LevelDiagnostic>& out) noexcept {
    auto borrowed = registry.Resolve<WorldSettings>(access, settings);
    if (!borrowed) {
        return Result<void>::Failure(borrowed.Error());
    }

    auto value = borrowed.Value().Get();
    if (!value) {
        return Result<void>::Failure(value.Error());
    }

    const WorldStreamingSettings& streaming = value.Value()->streaming;
    if (!streaming.enabled) {
        return Result<void>::Success();
    }

    StreamingSettingsChecker checker(settings, out);
    if (auto resolved = checker.ResolveMainName(registry.Names(), streaming.mainGrid); !resolved) {
        return resolved;
    }

    return checker.Check(streaming);
}

} // namespace rocks::detail
