#pragma once

#include "PlumeOpFold.h"
#include "PlumeOpForm.h"

#include <Core/Containers/Span.h>
#include <Core/Text/StringView.h>
#include <PlumeVm/PlumeVmOpcode.h>

// 단계 스크립트 번역기(PlumeScriptTranslator) 내부 자료다. 모듈 밖에 보이지 않는다.
namespace rocks::plume_compiler_detail {

// 연산 하나의 낮추기 항목이다(Docs/Design/Plume/06-ScriptGraphAndCompile.ko.md 6.12.5절 낮추기
// 표). 연산 표(PlumeOps)의 이름으로 찾는다. VM 연산 칸의 Done은 "없음"이다(그 꼴이 없다).
struct PlumeOpLowering {
    StringView name;
    PlumeOpForm form = PlumeOpForm::Map;
    // 실수 꼴·정수 꼴·논리 연산이다.
    PlumeVmOp floatOp = PlumeVmOp::Done;
    PlumeVmOp intOp = PlumeVmOp::Done;
    PlumeVmOp boolOp = PlumeVmOp::Done;
    // 꼴이 쓰는 float 상수다(ConstantLeft의 왼쪽 값, 배율, Constant 값, Angle·InverseAngle의 2π).
    float constant = 0.0f;
    // Row 번호, SeededRandom 변형(PlumeSeeded*)이다.
    uint8 index = 0;
    // 입력을 [−1, 1]로 자른 뒤 계산한다(UE asin·acos 식의 clamp).
    bool clampUnit = false;
    // static 접기 종류다(None이면 접지 않는다).
    PlumeOpFold fold = PlumeOpFold::None;
};

// 보간 계수 연산 이름이다(보간 생성이 아니면 상수 1, link 문맥은 자리 값 — Docs/Design/Plume/
// 08-Simulation/08.18-Pu5dSpawnDetails.ko.md 8.18.3절).
inline constexpr StringView PlumeSpawnInterpolationOpName = "Util::SpawnInterpolation";

// seed 난수 rand4의 성분 수다(rand3은 앞 셋만 쓴다).
inline constexpr usize PlumeOpRandLanes = 4;

// SeededRandom 변형이다(PlumeOpLowering::index 값): SeededRand·SeededRand Integer·SeededRand
// Float.
inline constexpr uint8 PlumeSeededPlain = 0;
inline constexpr uint8 PlumeSeededInteger = 1;
inline constexpr uint8 PlumeSeededFloat = 2;

// 이름의 낮추기 항목이다. 없으면 nullptr이다.
ROCKS_PLUMECOMPILER_API const PlumeOpLowering* FindPlumeOpLowering(StringView name) noexcept;

// 낮추기 표 전체다(시험이 연산 표를 덮는지 본다 — 시험이 쓰므로 내보낸다).
ROCKS_PLUMECOMPILER_API Span<const PlumeOpLowering> PlumeOpLowerings() noexcept;

} // namespace rocks::plume_compiler_detail
