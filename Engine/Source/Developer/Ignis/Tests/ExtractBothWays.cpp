#include "ExtractBothWays.h"

#include "../Private/Extract/ExtractGameLane.h"
#include "../Private/Extract/ExtractScene.h"
#include "TestWorker.h"

#include <Core/CancelToken.h>

#include <Core/Memory/SystemAllocator.h>
#include <Ignis/BakeSceneExtract.h>
#include <IgnisCore/Scene/BakeSceneFile.h>
#include <TestSupport/Test.h>
#include <stdio.h>

namespace rocks::ignis_extract_test {

namespace {

namespace extract_both_ways_cpp {

// 다르면 이름을 적는다.
bool Check(bool same, const char* name) noexcept {
    if (!same) {
        fprintf(stderr, "extraction differs: %s\n", name);
    }

    return same;
}

template <typename T, typename Equal>
bool SameArray(const Array<T>& left, const Array<T>& right, const char* name,
               Equal&& equal) noexcept {
    bool same = left.Size() == right.Size();
    for (usize index = 0; same && index < left.Size(); ++index) {
        same = equal(left[index], right[index]);
    }

    return Check(same, name);
}

template <typename T>
bool SameArray(const Array<T>& left, const Array<T>& right, const char* name) noexcept {
    return SameArray(left, right, name,
                     [](const T& one, const T& other) noexcept { return one == other; });
}

bool SameReference(const EntityRef& left, const EntityRef& right) noexcept {
    return left.entity == right.entity && left.subPath.View() == right.subPath.View();
}

bool SameDiagnostic(const BakeDiagnostic& left, const BakeDiagnostic& right) noexcept {
    return left.code == right.code && left.severity == right.severity &&
           SameReference(left.object, right.object) && left.objectKey == right.objectKey &&
           left.detail == right.detail && left.asset == right.asset && left.node == right.node;
}

bool SameScene(const BakeScene& left, const BakeScene& right) noexcept {
    const auto one = BakeSceneRevision(left);
    const auto other = BakeSceneRevision(right);
    // 막힌 장면은 파일로 쓸 수 없을 수 있다.
    const bool same = one.IsOk() == other.IsOk() && (!one || one.Value() == other.Value());
    return Check(same, "scene");
}

} // namespace extract_both_ways_cpp

} // namespace

using namespace extract_both_ways_cpp;

Result<void> ExtractInBackground(World& world, const BakeExtractOptions& options,
                                 BakeExtractResult& out,
                                 const BeforeExtractItem& beforeItem) noexcept {
    SystemAllocator allocator;
    auto stop = CancelSource::CreateLinked(allocator, options.cancel);
    if (!stop) {
        return Result<void>::Failure(stop.Error());
    }

    BakeExtractOptions inner = options;
    inner.cancel = stop.Value().Token();
    bake_extract::ExtractGameLane lane(world, *options.packages, Move(stop.Value()));
    if (auto opened = lane.Open(); !opened) {
        return opened;
    }

    Result<void> result = Result<void>::Failure(ErrorCode::Cancelled);
    usize served = 0;
    {
        TestWorker worker(
            [&]() noexcept { result = bake_extract::ExtractScene(lane, inner, out); });
        CHECK(worker.HasStarted());
        while (worker.HasStarted() && !worker.IsDone()) {
            if (!lane.HasWork() || lane.IsClosed()) {
                platform::YieldThread();
                continue;
            }

            if (beforeItem.IsBound()) {
                beforeItem.Execute(served, lane);
            }

            // 예산이 0이면 한 항목만 한다.
            CHECK(lane.Serve(0));
            ++served;
        }
    }

    return result;
}

bool SameExtraction(const BakeExtractResult& left, const BakeExtractResult& right) noexcept {
    bool same = Check(left.status == right.status, "status");
    same = SameScene(left.scene, right.scene) && same;
    same = SameArray(left.diagnostics, right.diagnostics, "diagnostics", SameDiagnostic) && same;
    same = SameArray(left.instanceLevels, right.instanceLevels, "instanceLevels") && same;
    same = SameArray(left.instanceOwners, right.instanceOwners, "instanceOwners") && same;
    same = SameArray(left.lightLevels, right.lightLevels, "lightLevels") && same;
    same = SameArray(left.volumeLevels, right.volumeLevels, "volumeLevels") && same;
    same = Check(left.surfaceStats.surfaces == right.surfaceStats.surfaces, "surfaces") && same;
    same =
        SameArray(left.instanceFingerprints, right.instanceFingerprints, "instanceFingerprints") &&
        same;
    same = SameArray(left.lightFingerprints, right.lightFingerprints, "lightFingerprints") && same;
    same = SameArray(left.levelFingerprints, right.levelFingerprints, "levelFingerprints") && same;
    same = Check(left.bakeFingerprint == right.bakeFingerprint, "bakeFingerprint") && same;
    same = SameArray(left.bakedObjects, right.bakedObjects, "bakedObjects", SameReference) && same;
    same = SameArray(left.allocationObjects, right.allocationObjects, "allocationObjects") && same;
    same = SameArray(left.allocationGroups, right.allocationGroups, "allocationGroups") && same;
    same = SameArray(left.bakedLevels, right.bakedLevels, "bakedLevels") && same;
    same = SameArray(left.bakedLevelInstances, right.bakedLevelInstances, "bakedLevelInstances") &&
           same;
    same = Check(left.mainLevel == right.mainLevel, "mainLevel") && same;
    same = SameArray(left.publishLevels, right.publishLevels, "publishLevels") && same;
    return SameArray(left.levels, right.levels, "levels") && same;
}

Result<void> ExtractBothWays(World& world, const BakeExtractOptions& options,
                             BakeExtractResult& out) noexcept {
    auto direct = ExtractBakeScene(world, options, out);
    BakeExtractResult other;
    auto background = ExtractInBackground(world, options, other);
    CHECK(direct.IsOk() == background.IsOk());
    CHECK(direct || background || direct.Error() == background.Error());
    CHECK(SameExtraction(out, other));
    return direct;
}

} // namespace rocks::ignis_extract_test
