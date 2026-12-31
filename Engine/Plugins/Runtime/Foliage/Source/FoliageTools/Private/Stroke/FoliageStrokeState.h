#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/HashMap.h>
#include <Core/Containers/Span.h>
#include <Core/Hash/TypeHash.h>
#include <Core/Math/IntVector.h>
#include <Core/Math/RandomStream.h>
#include <Core/Math/Vector3.h>
#include <Core/Result.h>
#include <Foliage/Cells/FoliageInstance.h>
#include <Foliage/FoliageAllocator.h>
#include <FoliageTools/Placement/FoliageTraceSegment.h>
#include <FoliageTools/Search/FoliageFoundInstance.h>
#include <FoliageTools/Search/FoliageInstanceGrid.h>
#include <FoliageTools/Stroke/FoliageStroke.h>
#include <FoliageTools/Surface/FoliageSurfaceHit.h>
#include <FoliageTools/Surface/FoliageSurfaceTracer.h>
#include <FoliageTools/Surface/FoliageTerrainWeights.h>
#include <FoliageTools/Surface/FoliageVertexColors.h>

#include "FoliageStrokeEdits.h"

namespace rocks {

// FoliageStroke의 내부다(Docs/Design/Foliage 9.7절).
struct FoliageStroke::State {
    // 규칙을 모두 지난 자리다.
    struct Candidate {
        FoliageSurfaceHit hit;
        // 기울기와 맞춤에 쓰는 법선이다. 둘레를 섞은 것일 수 있다.
        Vec3d normal{0.0, 0.0, 1.0};
        ObjectHandle level;
        // 가중치 묶음이다(FoliagePlacementRules::WeightBucket).
        usize bucket = 0;
    };

    // 이번에 뽑은 후보들의 자리다. 후보끼리 radius를 지킨다.
    struct CandidateSpacing {
        Vec3d origin{};
        FoliageInstanceGrid grid;
    };

    // 이미 찾은 칸이다.
    struct KnownCell {
        ObjectHandle level;
        IntVec2 cell{};
        // FoliageCellComponent다.
        ObjectHandle component;
    };

    struct BaseKey {
        ObjectHandle cell;
        uint32 base = 0;

        bool operator==(const BaseKey&) const noexcept = default;
    };

    struct BaseKeyHash {
        uint64 operator()(const BaseKey& key) const noexcept {
            return HashCombine(Hash<ObjectHandle>{}(key.cell), key.base);
        }
    };

    // 칸마다 모은 새 식생이다.
    struct NewInstances {
        ObjectHandle cell;
        Array<FoliageInstance> instances{FoliageAllocator()};
    };

    State(World& ownerWorld, FoliageChangeSink& changeSink, FoliageInstanceSearch& instanceSearch,
          FoliagePaintSettings&& paintSettings, uint64 seed) noexcept;

    // 고친 것을 되돌리고 만든 칸을 지운다.
    void Revert() noexcept;

    // --- 칠하기(FoliageStrokePaint.cpp) ---

    Result<FoliageStrokeOutcome> Paint(const FoliagePaintType& type,
                                       const FoliageBrush& brush) noexcept;
    Result<FoliageStrokeOutcome> PlaceOne(const FoliagePaintType& type,
                                          const FoliageBrush& brush) noexcept;
    // 붓 안에 desired개가 되도록 채운다. search는 이미 이 붓에 맞춰져 있고 existing은 붓 안의
    // 것이다.
    Result<FoliageStrokeOutcome> Fill(const FoliagePaintType& type, const FoliageBrush& brush,
                                      usize desired,
                                      Span<const FoliageFoundInstance> existing) noexcept;
    // segment에서 놓을 자리를 찾는다. 규칙에 맞지 않으면 거짓이다.
    Result<bool> FindCandidate(const FoliagePaintType& type, const FoliageTraceSegment& segment,
                               double spacing, CandidateSpacing& others, Candidate& out,
                               FoliageStrokeOutcome& outcome) noexcept;
    // 정점 색과 지형 가중치의 규칙이다. out의 bucket을 정한다.
    Result<bool> AcceptsPaintedValues(const FoliagePaintType& type, Candidate& out,
                                      FoliageStrokeOutcome& outcome) noexcept;
    // existing을 가중치 묶음마다 센다.
    Result<void> CountBuckets(const FoliagePaintType& type,
                              Span<const FoliageFoundInstance> existing,
                              Span<usize> counts) noexcept;
    // 후보마다 크기와 회전을 뽑아 칸에 더한다.
    Result<void> Place(const FoliagePaintType& type, Span<const Candidate> candidates,
                       FoliageStrokeOutcome& outcome) noexcept;
    // 후보 하나를 collected의 제 칸에 넣는다. 충돌 검사에서 떨어지면 넣지 않는다.
    Result<void> PlaceCandidate(const FoliagePaintType& type, const Candidate& candidate,
                                Array<NewInstances>& collected) noexcept;

    // --- 지우기(FoliageStrokeErase.cpp) ---

    Result<FoliageStrokeOutcome> Erase(const FoliagePaintType& type,
                                       const FoliageBrush& brush) noexcept;
    // found 가운데 count개를 무작위로 골라 지운다. 필터와 레벨이 허락하는 것만 고른다.
    Result<void> RemoveRandom(Span<const FoliageFoundInstance> found, usize count,
                              FoliageStrokeOutcome& outcome) noexcept;
    Result<void> RemoveAll(Span<const FoliageInstanceKey> keys) noexcept;

    // --- 칸과 바닥(FoliageStrokeCells.cpp) ---

    // hit에 놓는 식생이 들어갈 Level이다.
    ObjectHandle LevelFor(const FoliageSurfaceHit& hit) const noexcept;
    // position을 받는 칸의 FoliageCellComponent다. 없으면 만든다.
    Result<ObjectHandle> CellAt(ObjectHandle level, const Vec3d& position) noexcept;
    // base를 칸의 바닥 표에 넣고 번호를 준다. 바닥이 없으면 FoliageInstance::NoBase다.
    Result<uint32> BaseNumber(ObjectHandle cell, ObjectHandle level,
                              const FoliageSurfaceBase& base) noexcept;
    // 식생이 놓인 바닥의 컴포넌트다. 바닥이 없거나 찾지 못하면 null이다.
    Result<ObjectHandle> BaseOf(const FoliageInstanceKey& key) noexcept;

    World& world;
    FoliageChangeSink& sink;
    FoliageInstanceSearch& search;
    FoliagePaintSettings settings;
    RandomStream random;
    FoliageSurfaceTracer tracer;
    FoliageVertexColors colors;
    FoliageTerrainWeights weights;
    FoliageStrokeEdits edits;
    Array<KnownCell> cells{FoliageAllocator()};
    // 이 획이 만든 칸 Actor다.
    Array<ObjectHandle> spawnedCells{FoliageAllocator()};
    HashMap<BaseKey, ObjectHandle, BaseKeyHash> bases{FoliageAllocator()};
};

} // namespace rocks
