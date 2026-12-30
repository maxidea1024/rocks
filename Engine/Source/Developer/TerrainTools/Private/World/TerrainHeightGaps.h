#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "TerrainVertexSource.h"

#include <Base/Guid.h>
#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Math/IntVector.h>
#include <Core/Math/Rect.h>
#include <Core/Result.h>
#include <Terrain/TerrainAllocator.h>
#include <TerrainTools/Files/TerrainSampleImage.h>

namespace rocks {

class TerrainEditData;
class TerrainWorldEdit;

// 높이 그림에서 component가 없는 정점을 가장 가까운 component의 끝 값으로
// 채운다(Docs/Design/Terrain 8.9.8절 "빈 칸의 값"). 그림이 지형의 일부여도 지형 전체를 읽은 것과
// 같은 값이다.
//
// 사용 예:
//   auto gaps = TerrainHeightGaps::Create(edit);
//   auto filled = gaps.Value().Fill(edit.Data(), layerGuid, vertices, image);
//
// 수명: 칸 목록은 복사한다. 지형의 component가 바뀌면 다시 만든다. 이동만 된다.
class TerrainHeightGaps {
public:
    // 오류: component가 없으면 InvalidArgument, 할당 실패 OutOfMemory.
    static Result<TerrainHeightGaps> Create(const TerrainWorldEdit& edit) noexcept;

    // image는 vertices(max는 들지 않는다)를 읽은 것이고, component가 있는 정점의 값은 들어 있다.
    // layerGuid가 null이면 병합한 높이다. 오류: 할당 실패와 TerrainEditData::ReadHeights의 오류.
    Result<void> Fill(const TerrainEditData& data, const Guid* layerGuid, const IntRect& vertices,
                      TerrainHeightImage& image) noexcept;

private:
    static constexpr int32 NoSlot = -1;

    TerrainHeightGaps(TerrainVertexSource&& source, int32 quads) noexcept;

    usize VerticesPerComponent() const noexcept {
        return static_cast<usize>(quads_ + 1) * static_cast<usize>(quads_ + 1);
    }

    // 그림 밖에 있는 정점의 값이다. component의 값은 처음 물을 때 읽는다.
    Result<uint16> ReadOutside(const TerrainEditData& data, const Guid* layerGuid,
                               const TerrainVertexPlace& place) noexcept;
    void ForgetOutside() noexcept;

    TerrainVertexSource source_;
    int32 quads_ = 1;
    Array<IntVec2> keys_{TerrainAllocator()};
    // component마다 outside_의 몇 번째인지다. 읽지 않았으면 NoSlot이다.
    Array<int32> slots_{TerrainAllocator()};
    // 읽은 component의 번호와 그 값(component마다 VerticesPerComponent()개)이다.
    Array<int32> outsideComponents_{TerrainAllocator()};
    Array<uint16> outside_{TerrainAllocator()};
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
