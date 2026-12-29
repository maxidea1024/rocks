#pragma once

#include <Base/Types.h>

namespace rocks {

// 걸러진 섹션 무리 안 섹션 하나다(UE FNDISectionInfo — Docs/Design/Plume/09-DataPorts/
// 09.20.8-Pu8g3SampleTables.ko.md "포트의 섹션 정보"). probability·alias는 무리 섹션 alias 표의
// 칸이다(면적 가중이 아니면 1과 자기 차례).
struct StaticMeshPortSectionInfo {
    int32 firstTriangle = 0;
    int32 triangleCount = 0;
    float probability = 1.0f;
    int32 alias = 0;
};

} // namespace rocks
