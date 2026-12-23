#pragma once

#include "BakeMaterialBatch.h"
#include "BakeMaterialSlot.h"

#include <Base/NumericLimits.h>
#include <Core/Containers/Span.h>
#include <MaterialCompiler/MaterialIrValue.h>

// 평가 단계 상태다(Docs/Design/Ignis 14.9.2절 IG4a2b "단계"·"평가기가 채우는 문맥 값"). 평가기가
// 묶음마다 채우고, Interpolate·Extern 평가 함수가 읽는다.
namespace rocks::bake_material {

// 픽셀 TexCoord 채널 수다(원문 MATERIAL_MAX_TEXCOORDS — CustomizedUv0–7).
inline constexpr uint32 BakeMaterialTexCoordChannels = 8;

// 문맥 값 번호가 없음이다.
inline constexpr uint32 NoContextIndex = NumericLimits<uint32>::Max();

// 픽셀 단계 TexCoord의 출처다.
enum class BakeMaterialTexCoordSource : uint8 {
    // CustomizedUv 결과의 보간 값(원문 MaterialPassTexCoords — 표면 데이터 생성).
    Interpolated = 0,
    // 공급(IG4a2c WARP 하네스 pass를 본뜬다 — 그 pass는 MaterialPassTexCoord를 버퍼 읽기로
    // 정의한다).
    Supply = 1
};

struct BakeMaterialStageState {
    // 정점 단계를 평가하는 중인가다.
    bool vertexStage = false;
    // 꼭짓점 칸 수다(격자 묶음 3, 정점 묶음 1, 정점 단계가 없으면 0).
    uint32 cornerCount = 0;
    // 꼭짓점 c에서 평가한 정점 루트의 칸이다(값 번호로 찾는다 — 정점 루트만 words가 있다).
    Span<const BakeMaterialSlot> corners[BakeMaterialCorners];
    // 채널 k의 Vertex 결과 CustomizedUv k 값이다(없으면 NoIrValue).
    material::IrValueId customizedUvs[BakeMaterialTexCoordChannels] = {
        material::NoIrValue, material::NoIrValue, material::NoIrValue, material::NoIrValue,
        material::NoIrValue, material::NoIrValue, material::NoIrValue, material::NoIrValue};
    // 평가기가 이름으로 아는 문맥 값 번호다.
    uint32 texCoordContext = NoContextIndex;
    uint32 pixelNormalContext = NoContextIndex;
    uint32 reflectionContext = NoContextIndex;
    BakeMaterialTexCoordSource texCoordSource = BakeMaterialTexCoordSource::Interpolated;
    // 대표 노멀 칸이다(Float3 — PixelNormal도 ReflectionVector도 닿지 않으면 words가 null).
    BakeMaterialSlot pixelNormal;
    // 대표 노멀로 만든 반사 벡터 칸이다(Float3 — ReflectionVector가 닿지 않으면 words가 null).
    BakeMaterialSlot reflection;

    // 번호 context가 평가기가 채우는 칸이면 그 칸이다. 아니면 null이다.
    const BakeMaterialSlot* EvaluatorSlot(uint64 context) const noexcept {
        if (context == pixelNormalContext) {
            return &pixelNormal;
        }

        return context == reflectionContext ? &reflection : nullptr;
    }
};

} // namespace rocks::bake_material
