#include "LevelContentHash.h"

#include <LevelAssets/LevelAsset.generated.h>
#include <LevelAssets/StreamingCellRecord.generated.h>
#include <WorldBodyEditor/WorldBodyContentHash.h>

namespace rocks::level_detail {

namespace {

// 넣는 것이나 차례를 바꾸면 올린다. 레벨 처리기의 버전 Guid도 바꾼다(재사용한 항목은 옛 해시다).
constexpr uint32 LevelContentVersion = 1;

void WriteCell(NuggetKeyWriter& writer, const StreamingCellRecord& cell,
               const LevelRecodePart& part) noexcept {
    writer.WriteU32(cell.grid);
    writer.WriteBool(cell.spatial);
    writer.WriteU32(cell.hierarchyLevel);
    writer.WriteI64(cell.x);
    writer.WriteI64(cell.y);
    writer.WriteI64(cell.z);
    writer.WriteBool(cell.clientOnlyVisible);
    writer.WriteList(cell.layers.Size());
    for (const uint16 layer : cell.layers) {
        writer.WriteU32(layer);
    }

    // 표는 셀 기록으로 옮겨졌고 byte는 쿠킹 패키지를 다 쓸 때까지 parts에 있다.
    WriteWorldBodyContent(writer, part.body.bytes.View(), cell.bodyTypes.View(),
                          cell.bodySubobjects.View());
}

} // namespace

Result<ContentHash> HashLevelContent(const LevelContent& content) noexcept {
    if (content.cells.Size() != content.parts.Size()) {
        return Result<ContentHash>::Failure(ErrorCode::InvalidArgument);
    }

    NuggetKeyWriter writer;
    writer.WriteString("LevelContent");
    writer.WriteU32(LevelContentVersion);
    WriteWorldBodyContent(writer, content.main.bytes.View(), content.main.description.types.View(),
                          content.main.description.subobjects.View());
    writer.WriteList(content.entities.Size());
    for (const LevelEntityLevel& row : content.entities) {
        writer.WriteGuid(row.entity);
        writer.WriteGuid(row.level.asset.value);
    }

    writer.WriteList(content.layerTypes.Size());
    for (const WorldLayerType type : content.layerTypes) {
        writer.WriteU32(static_cast<uint32>(type));
    }

    // HLOD 셀은 수에서도 뺀다. 그래서 서버의 쿠킹과 같고, HLOD가 없는 레벨의 해시도 그대로다.
    usize count = 0;
    for (const StreamingCellRecord& cell : content.cells) {
        count += cell.hlod ? 0 : 1;
    }

    writer.WriteList(count);
    for (usize index = 0; index < content.cells.Size(); ++index) {
        if (!content.cells[index].hlod) {
            WriteCell(writer, content.cells[index], content.parts[index]);
        }
    }

    return writer.Finish();
}

} // namespace rocks::level_detail
