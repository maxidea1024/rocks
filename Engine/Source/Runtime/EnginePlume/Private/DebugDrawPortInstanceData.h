#pragma once

#include "DebugDrawPortLine.h"
#include "DebugDrawPortShape.h"
#include "DebugDrawPortShapeKey.h"

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <World/Debug/LineBatcher.h>

namespace rocks {

class PlumeDebugLineSource;
class PlumeSystemInstance;

// DebugDrawPort 인스턴스 하나의 값이다(Docs/Design/Plume/09-DataPorts/
// 09.19-Pu8g2DebugDrawPort.ko.md 9.19.5절 — UE FNDIDebugDrawInstanceData_GameThread).
// InitInstance가 묶음의 블록에 만들고 DestroyInstance가 없앤다. 게임 스레드의 tick과 한 스레드 VM
// 함수(즉시 함수는 flag RequiresSerial)만 쓴다.
// - lines: 이번 tick에 모으는 선(시뮬레이션 좌표). 앞 tick이 비운다(용량은 남긴다).
// - submitted: 마지막 뒤 tick이 넘긴 선(World 좌표 — 9.19.8절). World 공급자가 packet마다 읽는다.
// - shapeKeys: 결합이 더한 지속 도형 key. shapes: 찾은 지속 도형(resolvedShapes가 참일 때).
// - maxLines: tick 하나의 선 상한(0이면 상한 없음).
// - source: 등록한 World 공급자(없으면 null). 인스턴스 수명 동안 살아 있다(9.19.8절).
// - warned*: 이 초기화에서 그 경고를 남겼는가(PUD337 — 초기화마다 한 번). warnedUnknownSpace는
//   모르는 좌표 공간 값(UE "Unknown space!" 경고 — 값은 바꾸지 않는다)이다.
// - instance: 경고 글의 시스템 이름과 World를 찾는 인스턴스(인스턴스 수명 동안 주소가 그대로다).
struct DebugDrawPortInstanceData {
    explicit DebugDrawPortInstanceData(Allocator& allocator) noexcept
        : lines(allocator), submitted(allocator), shapeKeys(allocator), shapes(allocator) {
    }

    Array<DebugDrawPortLine> lines;
    Array<BatchedLine> submitted;
    Array<DebugDrawPortShapeKey> shapeKeys;
    Array<DebugDrawPortShape> shapes;
    bool resolvedShapes = false;
    uint32 maxLines = 0;
    PlumeDebugLineSource* source = nullptr;
    bool warnedNoWorld = false;
    bool warnedNoLineBatch = false;
    bool warnedOutOfMemory = false;
    bool warnedNonFinite = false;
    bool warnedUnknownSpace = false;
    const PlumeSystemInstance* instance = nullptr;
};

static_assert(alignof(DebugDrawPortInstanceData) <= 16, "port instance data is 16 byte aligned");

} // namespace rocks
