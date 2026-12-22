#pragma once

#include <Core/Containers/Array.h>
#include <Object/ObjectAccessContext.h>
#include <Object/ObjectRegistry.h>
#include <World/LevelSaveChecks.h>

// 스트리밍 설정의 저장 검증이다(Docs/Design/WorldStreaming 2.1절 규칙 2 — ValidateLevelForSave의
// 일부, 공개 API 아님).
namespace rocks::detail {

// settings(WorldSettings)의 streaming이 enabled면 값을 검사해 위반마다 InvalidStreamingSettings
// 하나를 out 끝에 더한다(object는 settings, fieldPath는 "streaming.additionalGrids[1].name" 꼴).
// 규칙: 더한 격자의 이름이 비지 않고 서로·주 격자와 다름, cellSize·loadingRange > 0, 원점이 유한,
// 층 에셋이 비지 않고 서로 다름, 층 부모가 없거나 앞 원소. 오류: 객체 접근 오류, 이름 조회 오류,
// 할당 실패.
Result<void> CheckWorldStreamingSettings(ObjectRegistry& registry,
                                         const ObjectAccessContext& access, ObjectHandle settings,
                                         Array<LevelDiagnostic>& out) noexcept;

} // namespace rocks::detail
