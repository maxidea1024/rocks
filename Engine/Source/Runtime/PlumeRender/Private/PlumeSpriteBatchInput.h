#pragma once

#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Matrix4.h>
#include <Core/Math/Vector3.h>
#include <Core/Text/StringView.h>
#include <PlumeRender/PlumeRendererState.h>
#include <RenderData/RenderIds.h>
#include <WorldIntegration/Rendering/RenderSceneSubsystem.h>

namespace rocks {

class PlumeSystemInstance;
struct PlumeSystemRuntimeData;

// 효과 하나의 입자 묶음 입력이다(Docs/Design/Plume/10-Renderers/10.18-Pu6cRenderData.ko.md
// 10.18.5절, Ribbon은 10.21-Pu7eRenderConnection.ko.md 10.21.4절). 장면 표현이 행·실효 그리기·
// 인스턴스(건너뛰기 1–3)를 본 뒤 채운다.
// - object: 실린 입자 행의 렌더러 물체.
// - data·instance: 인스턴스가 도는 실행 설정과 인스턴스(data는 renderers를 만든 것).
// - componentOrigin: 컴포넌트 world 원점(cm — world 공간 이미터의 기본 위치).
// - componentToWorld: 컴포넌트 월드 행렬(local 공간 이미터의 리본 시작·끝을 월드로 — PUD225).
// - buildSerial: 이번 장면 build 번호(지난 build 뒤 tick했는가 판정 — PUD430·PUD435).
// - scene·primitive: 행 자원(머티리얼·덮어쓰기 텍스처)을 묻는 렌더 장면과 입자 행(10.18.6절 —
//   scene이 null이면 머티리얼 없이 묶음을 낸다: 시험이 값 복사만 볼 때).
// - system: 경고에 쓰는 시스템 이름.
// - renderers: 렌더러 상태(덮어쓰기가 매개변수 번호를 풀어 둔다 — 그래서 쓸 수 있다).
//
// 수명: BuildParticles 한 번 동안만 쓴다(가리키는 것을 넘어 쥐지 않는다).
struct PlumeSpriteBatchInput {
    render::RenderInstanceId object;
    const PlumeSystemRuntimeData* data = nullptr;
    const PlumeSystemInstance* instance = nullptr;
    Span<PlumeRendererState> renderers;
    Vec3d componentOrigin{};
    Mat4d componentToWorld = Mat4d::Identity();
    uint64 buildSerial = 0;
    const RenderSceneSubsystem* scene = nullptr;
    RenderPrimitiveId primitive;
    StringView system;
};

} // namespace rocks
