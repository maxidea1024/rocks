#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <TerrainTools/Edit/TerrainEditAccess.h>
#include <TerrainTools/Edit/TerrainVertexRect.h>

namespace rocks {

// 정점 사각형의 값을 16 bit로 읽는 소스다. 높이와 칠 layer의 weight가 도구 격자
// (TerrainHeightGrid)를 채우는 코드를 함께 쓰게 한다(TerrainGridReading.h).
//
// 사용 예:
//   const TerrainEditHeightReader reader(edit, layerGuid, TerrainHeightReadKind::Layer);
//   auto read = reader.Read({IntVec2(0, 0), IntVec2(7, 7)}, values.View());
class TerrainGridReader {
public:
    // rect(끝 정점을 넣는다)의 값을 행 우선으로 out에 담는다. component가 없는 정점은 바꾸지 않고
    // 그 수를 센다. 오류는 TerrainEditData 읽기의 것이다.
    virtual Result<TerrainEditAccess> Read(const TerrainVertexRect& rect,
                                           Span<uint16> out) const noexcept = 0;

    // 칠하거나 고치지 않은 정점의 값이다. 이어 받을 이웃도 없는 정점이 이 값이 된다.
    virtual uint16 Background() const noexcept = 0;

protected:
    ~TerrainGridReader() = default;
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
