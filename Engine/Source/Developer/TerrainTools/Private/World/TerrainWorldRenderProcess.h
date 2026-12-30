#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Error.h>
#include <Core/Math/IntVector.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <Object/ObjectHandle.h>
#include <Terrain/Render/TerrainWeightmaps.h>
#include <Terrain/TerrainAllocator.h>
#include <Terrain/World/TerrainRenderRequests.h>
#include <TerrainTools/RenderData/TerrainComponentTexels.h>
#include <TerrainTools/World/TerrainRenderDataOutcome.h>

namespace rocks {

class TerrainWorldSubsystem;
class World;

// TerrainWorldRenderData::Process 한 번이 나누어 쓰는 값이다(Docs/Design/Terrain
// 3.10.3절·14.7.2절). heightmap은 TerrainWorldRenderData.cpp가, weightmap은
// TerrainWorldRenderWeightmaps.cpp가 다룬다.
struct TerrainRenderProcess {
    World& world;
    TerrainWorldSubsystem& subsystem;
    const Guid& guid;
    TerrainComponentTexels texels;
    // component 하나 크기의 mip 사슬과 LOD 오차를 계산하는 자리다(다시 쓴다).
    Array<uint8> chain;
    Array<double> deltas;
    // 정점 수만큼의 0이다(병합 결과에 없는 칠 layer의 weight).
    Array<uint8> zeroWeights;
    TerrainRenderRequests failed;
    TerrainRenderDataOutcome outcome;
    ErrorCode first = ErrorCode::None;
};

// weightmap을 만들 component 하나다.
struct TerrainRenderWeightMember {
    ObjectHandle component{};
    IntVec2 key{};
    // 부르는 쪽의 번호다(만드는 쪽은 순서를 바꾼다).
    usize index = 0;
    // 묶음을 새로 만든다. 이 component가 쓰던 텍스처는 다시 쓰지 않는다. 만드는 쪽이 필드의 배치가
    // 묶음과 다른 component도 참으로 바꾼다.
    bool changed = true;
    // 묶음을 새로 만들었다(거짓이면 weightmaps는 지금 묶음 그대로다).
    bool replaced = false;
    SharedPtr<const TerrainWeightmaps> weightmaps;
};

// proxy가 가진 component 하나다.
struct TerrainRenderListed {
    ObjectHandle component{};
    IntVec2 key{};
    // 병합한 높이가 있는지다. 없으면 그리지 않는다.
    bool present = false;
};

// proxy의 component 가운데 칸 테이블에 있는 것을 out에 채운다(색인이 거부한 것은 그리지 않는다).
Result<void> TerrainRenderListProxy(TerrainRenderProcess& state, ObjectHandle proxy,
                                    Array<TerrainRenderListed>& out) noexcept;

// component를 건너뛴 Warning이다.
void TerrainRenderNoteSkipped(TerrainRenderProcess& state, ObjectHandle component) noexcept;

// 처리하지 못한 예약 components를 list에 되돌려 두고 첫 오류를 남긴다. Error 로그는 object 이름으로
// 하나다.
void TerrainRenderFail(TerrainRenderProcess& state, Array<ObjectHandle>& list,
                       Span<const ObjectHandle> components, ObjectHandle object, StringView what,
                       ErrorCode error) noexcept;

// members의 weightmap 묶음을 만든다(행 우선으로 다시 놓는다). members는 한 proxy의 병합 결과가 있는
// component 전부여야 한다. 배치가 그대로인 component끼리만 쓰는 텍스처는 그 객체를 다시 쓰고,
// 나머지는 새 텍스처에 만든다. component에 넣지는 않는다. builtTextures는 새로 만든 장수다. 오류:
// component를 빌리지 못함, weight 평면의 크기가 틀림 CorruptData, 할당 실패(어느 component도 바뀌지
// 않았다).
Result<void> TerrainRenderBuildWeightmaps(TerrainRenderProcess& state,
                                          Array<TerrainRenderWeightMember>& members,
                                          uint32& builtTextures) noexcept;

// weight 예약을 처리한다: 배치가 바뀐 component가 있는 proxy는 그 component와 텍스처를 나누던
// 이웃의 weightmap을 다시 만들고, 배치가 그대로인 component는 텍스처의 내용만 갱신한다.
// components에는 heightmap 자리가 없거나 proxy 전체로 만든 component가 없어야 한다.
void TerrainRenderUpdateWeights(TerrainRenderProcess& state,
                                Span<const ObjectHandle> components) noexcept;

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
