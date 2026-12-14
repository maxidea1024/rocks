#pragma once

#include <Ai/Eqs/EnvQueryTypes.h>
#include <Base/Guid.h>
#include <Meta/Annotations.h>

namespace rocks {

// 생성기·시험이 쓰는 방향 정의다(UE FEnvDirection — Docs/Design/AiRuntime 11.2절). context는 형식
// id(EnvQueryContext 파생 표지 struct의 TypeId — 11.5절)다. TwoPoints면 lineFrom → lineTo,
// Rotation이면 rotation context의 회전 방향이다.
//
// 사용 예:
//   EnvDirection line;
//   line.mode = EnvDirectionMode::TwoPoints;
//   line.lineFrom = TypeIdOf<EnvQueryContextQuerier>();
//   line.lineTo = TypeIdOf<EnvQueryContextItem>();
ROCKS_STRUCT()
struct ROCKS_AI_API EnvDirection {
    ROCKS_GENERATED_BODY()

    // 선의 시작 context다(UE LineFrom).
    ROCKS_PROPERTY(Edit, Category = "Direction", Help = "Context at the start of the line.")
    Guid lineFrom;
    // 선의 끝 context다(UE LineTo).
    ROCKS_PROPERTY(Edit, Category = "Direction", Help = "Context at the end of the line.")
    Guid lineTo;
    // 회전 방향 context다(UE Rotation).
    ROCKS_PROPERTY(Edit, Category = "Direction", Help = "Context whose rotation is the direction.")
    Guid rotation;
    // 방향을 정하는 방식이다(UE DirMode, 기본 TwoPoints).
    ROCKS_PROPERTY(Edit, Category = "Direction", Help = "How the direction is defined.")
    EnvDirectionMode mode = EnvDirectionMode::TwoPoints;
};

} // namespace rocks
