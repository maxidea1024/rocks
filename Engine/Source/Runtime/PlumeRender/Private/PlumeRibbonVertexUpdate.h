#pragma once

#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <PlumeRender/PlumeRendererState.h>

// Ribbon 정점 자료 다시 만들기다(Docs/Design/Plume/10-Renderers/10.21-Pu7eRenderConnection.ko.md
// 10.21.4절 — UE FNiagaraRendererRibbons::GenerateDynamicData NIR:1006–1086). 장면 build가 렌더러
// 묶음 건너뛰기보다 먼저 부른다: 읽은 tick 번호가 바뀐 Ribbon만 다시 만든다(일시정지 중에는 앞
// 자료를 그리고 평활도 멈춘다).
namespace rocks {

class ParticleBuffer;
class PlumeSystemInstance;
struct PlumeRuntimeRibbonRenderer;
struct PlumeSystemRuntimeData;

// Ribbon 렌더러 하나의 정점 자료를 particles(그 이미터의 현재 입자 버퍼 — null이면 입자 없음)로
// 다시 만들고 generatedTickSerial을 tickSerial로 둔다. 입력 조건이 맞지 않으면(입자 2개 미만·위치
// 열·잇기 순서 없음 — UE NIR:1033·1067) 자료를 지우고 평활은 그대로 둔다. 만들었으면 평활을
// 갱신한다(구간이 없으면 평활이 0으로 돌아간다 — UE와 같다). system·renderer는 경고에 쓰는 시스템
// 이름과 Ribbon 렌더러 번호다. 실행 설정과 입자 버퍼가 맞지 않아 만들지 못하면 자료를 지우고
// 인스턴스마다 Warning 한 번이다(그 리본은 그리지 않는다). 앞 자료가 다른 인스턴스(tick 표지 위
// 32bit)의 것이면 먼저 평활과 경고 표지를 새로 시작한다. 오류: OutOfMemory(자료는 지우고
// generatedTickSerial은 앞 값으로 되돌린다 — 같은 tick의 다음 build가 다시 만든다).
ROCKS_PLUMERENDER_API Result<void> PlumeRegenerateRibbon(const PlumeRuntimeRibbonRenderer& ribbon,
                                                         const ParticleBuffer* particles,
                                                         uint64 tickSerial, StringView system,
                                                         uint32 renderer,
                                                         PlumeRibbonRendererState& state) noexcept;

// states(data로 만든 장면 표현의 렌더러 상태) 가운데 Ribbon마다, generatedTickSerial이 tickSerial
// (장면 표현이 값을 읽은 인스턴스 tick 표지)과 다르고 인스턴스·이미터가 완료가 아니면
// PlumeRegenerateRibbon을 부른다. 오류: OutOfMemory(실패한 렌더러와 남은 렌더러는 다음 build에
// 만든다).
Result<void> PlumeUpdateRibbonVertexData(const PlumeSystemRuntimeData& data,
                                         const PlumeSystemInstance& instance, uint64 tickSerial,
                                         Span<PlumeRendererState> states) noexcept;

} // namespace rocks
