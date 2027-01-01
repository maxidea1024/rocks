#include "LevelInstanceBounds.h"

#include <AssetRuntime/AssetDiagnosticCode.h>
#include <Base/Compiler.h>

#include <Core/Containers/HashSet.h>
#include <Core/Diagnostics/Log.h>
#include <LevelAssets/LevelAsset.generated.h>
#include <LevelAssets/LevelAsset.h>
#include <Object/ObjectAccessContext.h>
#include <World/LevelTransform.h>
#include <math.h>

#include "LevelCookParts.h"

// 따로 읽는 레벨 인스턴스의 행 상자다(Docs/Design/WorldStreaming 3.10절).
namespace rocks::level_detail {

namespace level_instance_bounds {

constexpr LogCategory LogLevelInstanceBounds{"LevelAssets"};

bool IsPoint(const Vec3d& low, const Vec3d& high) noexcept {
    return low.x == high.x && low.y == high.y && low.z == high.z;
}

double Smaller(double left, double right) noexcept {
    return left < right ? left : right;
}

double Larger(double left, double right) noexcept {
    return left > right ? left : right;
}

} // namespace level_instance_bounds

BoxSphereBounds<double> PlaceLevelBox(const Transform& transform, const Vec3d& low,
                                      const Vec3d& high) noexcept {
    const Vec3d scale(fabs(transform.scale.x), fabs(transform.scale.y), fabs(transform.scale.z));
    BoxSphereBounds<double> local;
    local.origin = (low + high) * 0.5;
    local.boxExtent = (high - low) * 0.5;
    Transform rigid = transform;
    rigid.scale = Vec3d(1.0, 1.0, 1.0);
    if (scale.x == scale.y && scale.y == scale.z) {
        rigid.scale = scale;
    } else {
        const double widest =
            level_instance_bounds::Larger(level_instance_bounds::Larger(scale.x, scale.y), scale.z);
        local.boxExtent = local.boxExtent * widest;
    }

    BoxSphereBounds<double> placed = TransformBoxSphereBounds(local, rigid.ToMatrix());
    placed.origin = transform.TransformPoint(local.origin);
    return placed;
}

void LevelInstanceBounds::Add(LevelBox& box, const Vec3d& low, const Vec3d& high) noexcept {
    using namespace level_instance_bounds;
    if (!box.filled) {
        box.low = low;
        box.high = high;
        box.filled = true;
        return;
    }

    box.low =
        Vec3d(Smaller(box.low.x, low.x), Smaller(box.low.y, low.y), Smaller(box.low.z, low.z));
    box.high =
        Vec3d(Larger(box.high.x, high.x), Larger(box.high.y, high.y), Larger(box.high.z, high.z));
}

Result<void> LevelInstanceBounds::Fail(AssetId level, AssetDiagnosticCode code,
                                       ErrorCode error) noexcept {
    Log::Error(level_instance_bounds::LogLevelInstanceBounds,
               "Level {Level} could not read level {Inner} to size its level instance: {Error}",
               outer_.entry->id.value, level.value, ErrorCodeName(error));
    return LevelCookFail(outer_, code, error, level);
}

Result<void> LevelInstanceBounds::Stale(AssetId level) noexcept {
    Log::Error(level_instance_bounds::LogLevelInstanceBounds,
               "Level {Level} cannot size its level instances: the saved streaming rows of level "
               "{Inner} are missing or out of date; resave that level",
               outer_.entry->id.value, level.value);
    return LevelCookFail(outer_, AssetDiagnosticCode::StreamingDescriptorsStale,
                         ErrorCode::CorruptData, level);
}

Result<void> LevelInstanceBounds::Widen(AssetId owner, Span<const LevelInstanceRow> instances,
                                        Span<StreamingActorDescriptor> rows) noexcept {
    if (instances.IsEmpty()) {
        return Result<void>::Success();
    }

    HashMap<Guid, uint32> numbers(allocator_);
    for (usize index = 0; index < rows.Size(); ++index) {
        if (auto added = numbers.Insert(rows[index].entity, static_cast<uint32>(index)); !added) {
            return Fail(owner, AssetDiagnosticCode::None, added.Error());
        }
    }

    // 상자를 이미 바꾼 행이다. 한 배치의 두 번째 인스턴스는 합친다.
    HashSet<Guid, SeededHash<Guid>> widened(allocator_);
    for (const LevelInstanceRow& instance : instances) {
        const uint32* number = numbers.Find(instance.entity);
        if (number == nullptr) {
            return Stale(owner);
        }

        if (!IsAcceptableLevelTransform(instance.transform)) {
            continue;
        }

        LevelBox inner;
        if (auto measured = BoxOf(owner, instance.level, inner); !measured) {
            return measured;
        }

        if (!inner.filled) {
            continue;
        }

        const BoxSphereBounds<double> placed =
            PlaceLevelBox(instance.transform, inner.low, inner.high);
        StreamingActorDescriptor& row = rows[*number];
        LevelBox box;
        if (widened.Contains(instance.entity) ||
            !level_instance_bounds::IsPoint(row.boundsMin, row.boundsMax)) {
            Add(box, row.boundsMin, row.boundsMax);
        }

        Add(box, placed.origin - placed.boxExtent, placed.origin + placed.boxExtent);
        row.boundsMin = box.low;
        row.boundsMax = box.high;
        if (auto noted = widened.Add(instance.entity); !noted) {
            return Fail(owner, AssetDiagnosticCode::None, noted.Error());
        }
    }

    return Result<void>::Success();
}

Result<bool> LevelInstanceBounds::NoteOnce(AssetId level) noexcept {
    if (warned_.Contains(level)) {
        return Result<bool>::Success(false);
    }

    if (auto added = warned_.Add(level); !added) {
        return Result<bool>::Failure(added.Error());
    }

    return Result<bool>::Success(true);
}

Result<void> LevelInstanceBounds::BoxOf(AssetId owner, AssetId level, LevelBox& out) noexcept {
    LevelBox* known = boxes_.Find(level);
    const bool outer = level == outer_.entry->id;
    if (outer || (known != nullptr && known->state == BoxState::Open)) {
        // 바깥 레벨은 늘 조상이라 건너뛴 결과가 어디서나 같다.
        if (!outer && known->depth < cut_) {
            cut_ = known->depth;
        }

        auto first = NoteOnce(level);
        if (!first) {
            return Fail(level, AssetDiagnosticCode::None, first.Error());
        }

        if (first.Value()) {
            Log::Warning(level_instance_bounds::LogLevelInstanceBounds,
                         "Level {Owner} has a level instance of level {Level}, which contains it; "
                         "the game does not load it, so it does not count for the streaming bounds",
                         owner.value, level.value);
        }

        return Result<void>::Success();
    }

    const bool top = depth_ == 0;
    if (known != nullptr &&
        (known->state == BoxState::Known || (known->state == BoxState::KnownAtTop && top))) {
        out = *known;
        return Result<void>::Success();
    }

    if (depth_ >= MaxLevelDepth) {
        return Fail(level, AssetDiagnosticCode::None, ErrorCode::CapacityExceeded);
    }

    LevelBox opened;
    opened.state = BoxState::Open;
    opened.depth = depth_;
    LevelBox kept;
    if (known != nullptr) {
        kept = *known;
        *known = opened;
    } else if (auto added = boxes_.Insert(level, opened); !added) {
        return Fail(level, AssetDiagnosticCode::None, added.Error());
    }

    const usize outerCut = cut_;
    cut_ = NoCut;
    LevelBox box;
    if (auto measured = Measure(owner, level, box); !measured) {
        return measured;
    }

    // 자기나 조상을 건너뛰었으면 고리에 든 레벨이다. 그 상자는 조상이 달라지면 달라진다.
    const bool cyclic = cut_ <= depth_;
    if (cut_ >= depth_ || outerCut < cut_) {
        cut_ = outerCut;
    }

    // 안쪽을 세는 동안 표가 다시 할당됐을 수 있어 새로 찾는다.
    LevelBox* stored = boxes_.Find(level);
    if (stored == nullptr) {
        return Fail(level, AssetDiagnosticCode::None, ErrorCode::NotFound);
    }

    if (!cyclic || top) {
        box.state = cyclic ? BoxState::KnownAtTop : BoxState::Known;
        *stored = box;
    } else {
        *stored = kept;
        ++cyclicMeasures_;
        if (cyclicMeasures_ > MaxCyclicMeasures) {
            return Fail(level, AssetDiagnosticCode::None, ErrorCode::CapacityExceeded);
        }
    }

    out = box;
    return Result<void>::Success();
}

Result<void> LevelInstanceBounds::Measure(AssetId owner, AssetId level, LevelBox& box) noexcept {
    LevelRows rows(allocator_);
    if (auto read = Read(level, rows); !read) {
        return read;
    }

    if (!rows.found) {
        return Result<void>::Success();
    }

    if (rows.streaming) {
        auto first = NoteOnce(level);
        if (!first) {
            return Fail(level, AssetDiagnosticCode::None, first.Error());
        }

        if (first.Value()) {
            Log::Warning(level_instance_bounds::LogLevelInstanceBounds,
                         "Level {Owner} has a level instance that loads level {Level} by itself, "
                         "but that level uses world streaming and the game only loads it as the "
                         "main level; embed the level instance or turn off its world streaming",
                         owner.value, level.value);
        }

        return Result<void>::Success();
    }

    // 저장한 레벨에는 WorldSettings 행이 늘 있다.
    if (rows.descriptors.IsEmpty()) {
        return Stale(level);
    }

    ++depth_;
    auto widened = Widen(level, rows.instances.View(), rows.descriptors.View());
    --depth_;
    if (!widened) {
        return widened;
    }

    for (const StreamingActorDescriptor& row : rows.descriptors) {
        // 크기 없는 항상 로드 행은 자리를 모르는 것일 수 있다(상자가 원점이다).
        if (row.spatiallyLoaded || !level_instance_bounds::IsPoint(row.boundsMin, row.boundsMax)) {
            Add(box, row.boundsMin, row.boundsMax);
        }
    }

    return Result<void>::Success();
}

Result<void> LevelInstanceBounds::Read(AssetId level, LevelRows& out) noexcept {
#if ROCKS_WITH_EDITOR_DATA
    auto indexed = outer_.index->FindById(level);
    if (!indexed) {
        // 저장과 쿠킹이 없는 대상을 이미 알린다. 실행 때는 그 인스턴스만 비어 있다.
        return indexed.Error() == ErrorCode::NotFound
                   ? Result<void>::Success()
                   : Fail(level, AssetDiagnosticCode::None, indexed.Error());
    }

    ObjectAccessScope scope(outer_.access);
    AssetDiagnostic failure;
    failure.code = AssetDiagnosticCode::MissingDependency;
    auto package = outer_.dependencies->Open(level, &failure);
    if (!package) {
        return Fail(level, failure.code, package.Error());
    }

    auto asset = outer_.registry->FindChild(outer_.access, package.Value(), StringView());
    if (!asset) {
        return Fail(level, AssetDiagnosticCode::CorruptPackage, asset.Error());
    }

    auto borrowed = outer_.registry->Resolve<LevelAsset>(outer_.access, asset.Value());
    if (!borrowed) {
        return Fail(level, AssetDiagnosticCode::TypeMismatch, borrowed.Error());
    }

    auto value = borrowed.Value().Get();
    if (!value) {
        return Fail(level, AssetDiagnosticCode::None, value.Error());
    }

    const LevelAsset& saved = *value.Value();
    auto copied = CopyStreamingDescriptors(saved.streamingDescriptors.View(), out.descriptors);
    if (copied) {
        copied = out.instances.TryAppend(saved.embeddedLevels.View());
    }

    if (copied) {
        copied = out.instances.TryAppend(saved.standaloneLevels.View());
    }

    if (!copied) {
        return Fail(level, AssetDiagnosticCode::None, copied.Error());
    }

    out.found = true;
    out.streaming = saved.streaming;
#else
    (void)level;
    (void)out;
#endif
    return Result<void>::Success();
}

} // namespace rocks::level_detail
