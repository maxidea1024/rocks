#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Math/Vector4.h>
#include <Core/Memory/Allocator.h>
#include <Plume/PlumeRibbonInfo.h>

namespace rocks {

// Ribbon 렌더러 하나가 한 프레임에 CPU로 만든 정점 자료다(UE FNiagaraRibbonCPUGeneratedVertexData
// — Docs/Design/Plume/10-Renderers/10.15-Pu7bRibbonVertexData.ko.md 10.15.2·10.15.5절).
// PlumeGenerateRibbonVertexData가 채운다. "순 번호"는 sortedIndices의 번호다.
// - segments: 구간의 시작 순 번호(리본마다 이어져 있다).
// - sortedIndices: 리본마다 머리에서 꼬리로 놓은 입자 번호.
// - ribbonIndices: 순 번호마다 리본 번호(리본 번호 열이 없으면 비어 있다).
// - tangentsAndDistances: 순 번호마다 접선 xyz와 리본 시작부터의 거리 w.
// - ribbons: 리본마다 정보(리본 번호 오름차순).
// - totalSegmentLength·average…: 구간 통계(PlumeUpdateRibbonTessellationSmoothing이 평균값을
//   정규화한다).
//
// 사용 예:
//   PlumeRibbonVertexData data(allocator);
//   auto made = PlumeGenerateRibbonVertexData(input, data);
//   if (made && made.Value()) { PlumeUpdateRibbonTessellationSmoothing(data, hasTwist, smoothing);
//   }
//
// 수명: 배열은 allocator에서 빌린다. 같은 객체를 프레임마다 다시 쓰면 용량이 남아 할당이 없다.
// 이동만 된다.
class ROCKS_PLUME_API PlumeRibbonVertexData {
public:
    explicit PlumeRibbonVertexData(Allocator& allocator) noexcept;

    Array<uint32> segments;
    Array<uint32> sortedIndices;
    Array<uint32> ribbonIndices;
    Array<Vec4> tangentsAndDistances;
    Array<PlumeRibbonInfo> ribbons;
    float totalSegmentLength = 0.0f;
    float averageSegmentLength = 0.0f;
    float averageSegmentAngle = 0.0f;
    float averageTwistAngle = 0.0f;
    float averageWidth = 0.0f;

    // 배열을 비우고 통계를 0으로 둔다(용량은 둔다).
    void Clear() noexcept;

private:
    friend struct PlumeRibbonGenerator;

    // 리본 나누기 임시 배열이다(입자 번호와 정렬 키 — UE FMemStack).
    Array<uint32> scratchOrder_;
    Array<uint64> scratchKeys_;
};

} // namespace rocks
