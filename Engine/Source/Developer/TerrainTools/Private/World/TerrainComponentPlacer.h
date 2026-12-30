#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "TerrainNewComponent.h"

#include <Base/Guid.h>
#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/IntVector.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <Object/ObjectHandle.h>

namespace rocks {

class TerrainChangeSink;
class TerrainInfo;
class TerrainWorldSubsystem;
class World;

// 등록된 지형에 component들을 놓는다(Docs/Design/Terrain 9.8.2절, 9.8.3절). 격자 크기가 0이면 주인
// Terrain에, 아니면 component가 든 칸의 region에 넣는다. region이 없으면 만든다. 새 지형, component
// 더하기, 격자 바꾸기, 크기 바꾸기가 함께 쓴다.
//
// 사용 예:
//   TerrainComponentPlacer placer(world, *subsystem, terrainGuid, sink);
//   if (auto placed = placer.Place(gridSize, components.View()); !placed) {
//       Log::Error(…, "could not {What}: {Error}", placer.Step(), …);
//   }
class TerrainComponentPlacer {
public:
    // 칸에 이미 region이 있을 때 할 일이다.
    enum class Regions : uint8 {
        // 있는 region에 넣는다.
        Reuse,
        // 있어도 새로 만든다. 격자의 크기를 바꿀 때 쓴다. 옛 region은 옛 칸의 이름과 값을 가져서,
        // sectionBase가 새 칸과 우연히 같아도 다시 쓰지 않는다. 옛 region은 부르는 쪽이 없앤다.
        AlwaysNew
    };

    // 하던 일과 그 component 칸이다. 준비 단계가 함께 쓴다.
    struct Progress {
        StringView what{"find the terrain owner"};
        IntVec2 key{};
    };

    TerrainComponentPlacer(World& world, const TerrainWorldSubsystem& subsystem,
                           const Guid& terrainGuid, TerrainChangeSink& sink) noexcept
        : world_(&world), subsystem_(&subsystem), sink_(&sink), terrainGuid_(terrainGuid) {
    }

    // components를 놓는다. 편집 소스와 필드 값을 가져간다. 모두 sink의 구조 함수로 만들고, 색인이
    // 받았는지 확인한다. 병합 예약은 부르는 쪽이 한다. 있는 Actor에 넣을 것을 sink 호출 하나로 먼저
    // 더하고, 새 region을 칸의 행 우선 차례로 호출 하나에 만든다(undo 단계는 둘을 넘지 않는다).
    // 만든 component의 handle을 각 항목의 component에 적는다.
    //
    // 오류: 주인이 없으면 NotFound, 색인이 받지 않으면 InvalidArgument, 그 밖에는 sink와 할당의
    // 오류다. 로그는 남기지 않고 실패한 일을 Step()이 준다. 실패한 호출이 만든 것은 남지 않지만, 앞
    // 호출이 더한 것은 남고 handle도 적혀 있다. 부르는 쪽이 Transaction을 취소한다.
    Result<void> Place(int32 gridSize, Span<TerrainNewComponent> components,
                       Regions regions = Regions::Reuse) noexcept;

    // 마지막으로 하던 일이다("could not {Step}").
    StringView Step() const noexcept {
        return progress_.what;
    }

    // Step()의 일이 다룬 component 칸이다.
    IntVec2 StepKey() const noexcept {
        return progress_.key;
    }

private:
    // region 칸과 components 번호다.
    struct Entry {
        IntVec2 cell;
        usize index = 0;
    };

    // 있는 Actor에 넣을 component다.
    struct Target {
        ObjectHandle proxy{};
        IntVec2 proxySectionBase;
        TerrainNewComponent* source = nullptr;
    };

    static bool EntryLess(const Entry& left, const Entry& right) noexcept;

    const TerrainInfo* Info() const noexcept;
    Result<void> AddTo(Span<const Target> targets) noexcept;
    // runs는 entries를 region마다 자른 것이다.
    Result<void> SpawnRegions(int32 gridSize, Span<TerrainNewComponent> components,
                              Span<const Span<const Entry>> runs) noexcept;

    World* world_ = nullptr;
    const TerrainWorldSubsystem* subsystem_ = nullptr;
    TerrainChangeSink* sink_ = nullptr;
    Guid terrainGuid_;
    Progress progress_;
};

// 지형의 격자 크기다(주인의 gridSizeInComponents). 주인이 없으면 그 읽기의 오류다.
Result<int32> TerrainReadGridSize(World& world, const TerrainInfo& info) noexcept;

// candidates 가운데 component가 하나도 남지 않은 region을 sink로 없앤다. 주인과 null은 건너뛴다.
// 오류는 목록 할당과 sink의 오류다(로그는 부르는 쪽이 남긴다).
Result<void> TerrainDestroyEmptyRegions(World& world, const TerrainInfo& info,
                                        Span<const ObjectHandle> candidates,
                                        TerrainChangeSink& sink) noexcept;

// 지형의 주인과 region을 sink 호출 하나로 모두 없앤다. 오류는 목록 할당과 sink의 오류다(로그는
// 부르는 쪽이 남긴다). 하나라도 없앨 수 없으면 모두 그대로 있다.
Result<void> TerrainDestroyActors(World& world, const TerrainInfo& info,
                                  TerrainChangeSink& sink) noexcept;

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
