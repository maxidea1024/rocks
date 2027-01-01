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

#if ROCKS_WITH_EDITOR_DATA
// 자동 HLOD 격자의 이름 앞부분이다. 뒤에 단계 번호가 붙는다(Docs/Design/Hlod 2.2절).
constexpr StringView AutomaticHlodGridPrefix = "Hlod";

char LowerAscii(char character) noexcept {
    return character >= 'A' && character <= 'Z' ? static_cast<char>(character - 'A' + 'a')
                                                : character;
}

// "Hlod<숫자>" 꼴인지다. Name처럼 대소문자를 가리지 않는다.
bool IsAutomaticHlodGridName(StringView name) noexcept {
    const usize prefix = AutomaticHlodGridPrefix.ByteCount();
    if (name.ByteCount() <= prefix) {
        return false;
    }

    for (usize index = 0; index < prefix; ++index) {
        if (LowerAscii(name.Data()[index]) != LowerAscii(AutomaticHlodGridPrefix.Data()[index])) {
            return false;
        }
    }

    for (usize index = prefix; index < name.ByteCount(); ++index) {
        if (name.Data()[index] < '0' || name.Data()[index] > '9') {
            return false;
        }
    }

    return true;
}
#endif

// 설정 하나를 검사하며 위반을 모은다.
class StreamingSettingsChecker {
public:
    // names는 격자 이름의 글자를 읽는 pool이다. 이름을 쓰지 않는 Registry면 null이다.
    StreamingSettingsChecker(ObjectHandle settings, NamePool* names,
                             Array<LevelDiagnostic>& out) noexcept
        : settings_(settings), names_(names), out_(out) {
    }

    // 이름을 비운 주 격자의 이름 토큰을 정한다(다른 격자가 그 이름을 쓰는지 비교한다). 아무도 쓰지
    // 않은 이름은 pool에 없으므로 겹칠 수 없다.
    Result<void> ResolveMainName(const StreamingGrid& mainGrid) noexcept {
        mainName_ = mainGrid.name;
        if (!mainName_.IsNone() || names_ == nullptr) {
            return Result<void>::Success();
        }

        auto found = names_->TryFind(DefaultStreamingGridName);
        if (found) {
            mainName_ = found.Value();
            return Result<void>::Success();
        }

        return found.Error() == ErrorCode::NotFound ? Result<void>::Success()
                                                    : Result<void>::Failure(found.Error());
    }

    Result<void> Check(const WorldStreamingSettings& streaming) noexcept {
        auto mainSeparated = HasSeparator(streaming.mainGrid.name);
        if (!mainSeparated) {
            return Result<void>::Failure(mainSeparated.Error());
        }

        if (mainSeparated.Value()) {
            if (auto added = Add("streaming.mainGrid", nullptr, ".name"); !added) {
                return added;
            }
        }

        if (auto checked = CheckGrid(streaming.mainGrid, "streaming.mainGrid", nullptr); !checked) {
            return checked;
        }

        for (usize index = 0; index < streaming.additionalGrids.Size(); ++index) {
            const StreamingGrid& grid = streaming.additionalGrids[index];
            auto separated = HasSeparator(grid.name);
            if (!separated) {
                return Result<void>::Failure(separated.Error());
            }

            if (grid.name.IsNone() || separated.Value() || HasEarlierName(streaming, index)) {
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

        if (auto checked = CheckBaseNavigationLayers(streaming); !checked) {
            return checked;
        }

        return CheckHlodGrids(streaming);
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

    // HlodGridNameSeparator가 든 이름인지다. 그 글자가 든 보통 격자의 셀 이름은 HLOD 셀의 이름과
    // 겹칠 수 있다(Docs/Design/Hlod 2.2절).
    Result<bool> HasSeparator(Name name) noexcept {
        if (name.IsNone() || names_ == nullptr) {
            return Result<bool>::Success(false);
        }

        auto lease = names_->Acquire(name);
        if (!lease) {
            return Result<bool>::Failure(lease.Error());
        }

        return Result<bool>::Success(ContainsSeparator(lease.Value().View()));
    }

    static bool ContainsSeparator(StringView name) noexcept {
        for (usize index = 0; index < name.ByteCount(); ++index) {
            if (name.Data()[index] == HlodGridNameSeparator) {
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

    // HLOD 격자의 이름, 소스 격자, 층, 크기다(Docs/Design/Hlod 2.2절). 층의 부모까지 봐야 아는
    // 잘못은 굽기가 본다.
    Result<void> CheckHlodGrids(const WorldStreamingSettings& streaming) noexcept {
#if ROCKS_WITH_EDITOR_DATA
        constexpr StringView base = "streaming.hlodGrids";
        for (usize index = 0; index < streaming.hlodGrids.Size(); ++index) {
            const HlodGridSettings& grid = streaming.hlodGrids[index];
            auto named = IsHlodGridNameUsable(streaming, index);
            if (!named) {
                return Result<void>::Failure(named.Error());
            }

            if (!named.Value()) {
                if (auto added = Add(base, &index, ".name"); !added) {
                    return added;
                }
            }

            if (!IsStreamingGrid(streaming, SourceGridOf(grid))) {
                if (auto added = Add(base, &index, ".sourceGrid"); !added) {
                    return added;
                }
            }

            if (!AreHlodLayersUsable(streaming, index)) {
                if (auto added = Add(base, &index, ".layers"); !added) {
                    return added;
                }
            }

            if (grid.cellSize <= 0) {
                if (auto added = Add(base, &index, ".cellSize"); !added) {
                    return added;
                }
            }

            if (grid.loadingRange <= 0) {
                if (auto added = Add(base, &index, ".loadingRange"); !added) {
                    return added;
                }
            }
        }
#else
        (void)streaming;
#endif
        return Result<void>::Success();
    }

#if ROCKS_WITH_EDITOR_DATA
    // grid가 대신하는 격자의 정한 이름이다. 빈 값과 이름이 빈 주 격자의 기본 이름이 같아진다.
    Name SourceGridOf(const HlodGridSettings& grid) const noexcept {
        return grid.sourceGrid.IsNone() ? mainName_ : grid.sourceGrid;
    }

    bool IsStreamingGrid(const WorldStreamingSettings& streaming, Name name) const noexcept {
        if (name == mainName_) {
            return true;
        }

        for (const StreamingGrid& grid : streaming.additionalGrids) {
            if (grid.name == name) {
                return true;
            }
        }

        return false;
    }

    Result<bool> IsHlodGridNameUsable(const WorldStreamingSettings& streaming,
                                      usize index) noexcept {
        const HlodGridSettings& grid = streaming.hlodGrids[index];
        if (grid.name.IsNone()) {
            return Result<bool>::Success(false);
        }

        for (usize earlier = 0; earlier < index; ++earlier) {
            const HlodGridSettings& other = streaming.hlodGrids[earlier];
            if (other.name == grid.name && SourceGridOf(other) == SourceGridOf(grid)) {
                return Result<bool>::Success(false);
            }
        }

        if (names_ == nullptr) {
            return Result<bool>::Success(true);
        }

        auto lease = names_->Acquire(grid.name);
        if (!lease) {
            return Result<bool>::Failure(lease.Error());
        }

        const StringView text = lease.Value().View();
        return Result<bool>::Success(!ContainsSeparator(text) && !IsAutomaticHlodGridName(text));
    }

    // 층이 비지 않았고, 같은 소스 격자에서 한 번만 나오는지다.
    bool AreHlodLayersUsable(const WorldStreamingSettings& streaming, usize index) const noexcept {
        const HlodGridSettings& grid = streaming.hlodGrids[index];
        for (usize at = 0; at < grid.layers.Size(); ++at) {
            const AssetId layer = grid.layers[at].asset;
            if (layer.IsNull() || HasLayer(grid, at, layer)) {
                return false;
            }

            for (usize earlier = 0; earlier < index; ++earlier) {
                const HlodGridSettings& other = streaming.hlodGrids[earlier];
                if (SourceGridOf(other) == SourceGridOf(grid) &&
                    HasLayer(other, other.layers.Size(), layer)) {
                    return false;
                }
            }
        }

        return true;
    }

    // grid의 앞 count개 층 가운데 layer가 있는지다.
    static bool HasLayer(const HlodGridSettings& grid, usize count, AssetId layer) noexcept {
        for (usize at = 0; at < count; ++at) {
            if (grid.layers[at].asset == layer) {
                return true;
            }
        }

        return false;
    }
#endif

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
    NamePool* names_;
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

    StreamingSettingsChecker checker(settings, registry.Names(), out);
    if (auto resolved = checker.ResolveMainName(streaming.mainGrid); !resolved) {
        return resolved;
    }

    return checker.Check(streaming);
}

} // namespace rocks::detail
