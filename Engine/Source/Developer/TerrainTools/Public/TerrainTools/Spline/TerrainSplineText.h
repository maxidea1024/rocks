#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Base/Types.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>
#include <Terrain/Splines/TerrainSplineNetwork.h>

namespace rocks {

class NamePool;

// 복사한 spline을 클립보드에 넣는 글이다(Docs/Design/Terrain 8.12.6절 — UE
// FLandscapeSplineTextObjectFactory). 사람이 읽고 고칠 수 있는 JSON이다.
//
//   {"terrainSplines": 1,
//    "points": [{"location": [0, 0, 100], "rotation": [0, 90, 0], "width": 300, ...}, ...],
//    "segments": [{"start": 0, "end": 1, "layerName": "Road", ...}, ...]}
//
// 자리와 회전(pitch, yaw, roll)은 spline 좌표다. segment는 점을 글 안의 번호로 가리킨다.
//
// 사용 예:
//   auto text = TerrainSplineText::Write(copied, world.Objects().Names());
//   ...
//   if (TerrainSplineText::IsSplineText(pasted)) {
//       usize dropped = 0;
//       auto network = TerrainSplineText::Read(pasted, world.Objects().Names(), dropped);
//   }
struct ROCKS_TERRAINTOOLS_API TerrainSplineText {
    // 읽는 글의 상한이다.
    static constexpr usize MaxBytes = usize{16} << 20;
    // 점과 segment를 합친 수의 상한이다.
    static constexpr usize MaxObjects = 65536;

    // 앞부분만 보고 spline의 글인지 답한다. 참이어도 Read가 실패할 수 있다.
    static bool IsSplineText(StringView text) noexcept;

    // names는 segment의 칠 layer 이름이 든 pool이다. 오류: 없는 점이나 잘못된 segment가 든
    // network와 유한하지 않은 값 InvalidArgument, MaxObjects나 MaxBytes를 넘는 network
    // CapacityExceeded, 할당 실패 OutOfMemory.
    static Result<String> Write(const TerrainSplineNetwork& network, NamePool& names) noexcept;

    // 글을 읽는다. 빠진 키는 기본값이다. 두 끝이 모두 있지 않거나 같은 점이거나, 앞의 것과 같은 두
    // 점을 잇는 segment는 버리고 그 수를 droppedSegments에 준다. 칠 layer 이름은 names에 넣는다.
    // 오류: spline의 글이 아니거나, 모르는 판이나 키, 형식이 다르거나 범위 밖의 값 CorruptData,
    // MaxObjects나 MaxBytes를 넘는 글 CapacityExceeded, 할당 실패 OutOfMemory.
    static Result<TerrainSplineNetwork> Read(StringView text, NamePool& names,
                                             usize& droppedSegments) noexcept;
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
