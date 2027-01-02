#pragma once

#include <Base/Types.h>
#include <Config/CVar.h>
#include <Core/Result.h>

namespace rocks {

namespace config {
class ConfigContext;
} // namespace config

// EnginePlume 모듈의 CVar다.
namespace engine_plume_variables {

// DebugDrawPort 그리기를 켜고 끈다(UE fx.Niagara.DebugDraw.Enabled — Docs/Design/Plume/
// 09-DataPorts/09.19-Pu8g2DebugDrawPort.ko.md 9.19.5절). 0이면 즉시 함수와 지속 도형이 선을 더하지
// 않고, 뒤 tick이 넘긴 선을 비운다.
extern ROCKS_ENGINEPLUME_API CVar<int32> DebugDrawEnabledVar;

// StaticMesh 포트가 메모리에 있는(inline) LOD만 읽게 한다(UE fx.Niagara.NDIStaticMesh.
// UseInlineLODsOnly — Docs/Design/Plume/09-DataPorts/09.20-Pu8g3StaticMeshPort.ko.md 9.20.4절). 0은
// 제한 없음, 1은 늘 inline LOD, 2는 포트 allowSamplingFromStreamingLods가 거짓일 때만 inline LOD다.
extern ROCKS_ENGINEPLUME_API CVar<int32> StaticMeshUseInlineLodsOnlyVar;

// 참이면 모든 StaticMesh 포트 초기화가 실패한다(UE fx.Niagara.FailStaticMeshDataInterface —
// 시험용).
extern ROCKS_ENGINEPLUME_API CVar<bool> StaticMeshFailPortVar;

// CollisionQuery 포트의 CPU 질의를 켜고 끈다(UE fx.Niagara.Collision.CPUEnabled —
// Docs/Design/Plume/ 09-DataPorts/09.22-Pu8g5CollisionQueryPort.ko.md 9.22.6절). 0이면 동기 함수는
// hit 없음이고 비동기 함수는 쌓지 않는다(번호 0). 이미 쌓은 질의와 지난 결과 읽기는 그대로다.
// 호출할 때 읽는다.
extern ROCKS_ENGINEPLUME_API CVar<int32> CollisionCpuEnabledVar;

extern ROCKS_ENGINEPLUME_API CVar<bool> CollectionsPublishEveryPhaseVar;

// 참이면 enforceTickGroupReadWriteOrder 채널의 늦은 쓰기에 (채널, 쓴 단계)마다 한 번 Warning을
// 낸다(UE fx.Niagara.DataChannels.WarnOnLateWrites — Docs/Design/Plume/12-GameplayIntegration/
// 12.14-Pu11b1ChannelCore.ko.md 12.14.6절). 기본은 Release 구성이 아니면 참이다. 소비할 때 읽는다.
extern ROCKS_ENGINEPLUME_API CVar<bool> ChannelsWarnOnLateWritesVar;

// 콘솔 영역 `plume`과 위의 CVar들을 등록한다. 모듈의 RegisterSettings가 부른다. 오류: 등록 오류
// 그대로.
ROCKS_ENGINEPLUME_API Result<void> Register(config::ConfigContext& context) noexcept;

} // namespace engine_plume_variables
} // namespace rocks
