#pragma once

#include <Core/Containers/Array.h>
#include <Core/Text/StringView.h>
#include <Object/ObjectHandle.h>
#include <Plume/PlumeMeshBoundsLookup.h>
#include <Plume/PlumeRendererBindingContext.h>

namespace rocks {

// 렌더러 경계 서술 함수(PlumeRendererProperties::MakeBoundsCalculator)의
// 입력이다(Docs/Design/Plume/ 10-Renderers/10.14-Pu7RibbonMeshLight.ko.md 10.14.2·10.14.6절).
// - context: binding 이름 풀이(이미터 고유 이름·프로젝트 렌더 기본값).
// - localSpace: 이미터가 local 공간인가(Mesh pivot offset Simulation 공간 규칙).
// - meshBounds: 메시 경계 찾기. 메시 원소가 있는 Mesh 렌더러는 null이면 InvalidArgument다.
// - label: 경고에 쓰는 렌더러 이름("<시스템>.<이미터>").
// - warnedMeshes: 찾지 못한 메시 경고를 한 번만 내려고 이미 경고한 메시를 모으는 자리다(실행 설정
//   읽기 하나가 가진다). null이면 찾지 못할 때마다 경고한다.
//
// 사용 예:
//   PlumeRendererBoundsInput input;
//   input.context = context;
//   input.localSpace = emitter.localSpace;
//   input.meshBounds = &lookup;
//
// 수명: 포인터·StringView는 부르는 동안만 빌린다.
struct PlumeRendererBoundsInput {
    PlumeRendererBindingContext context;
    bool localSpace = false;
    const PlumeMeshBoundsLookup* meshBounds = nullptr;
    StringView label;
    Array<ObjectHandle>* warnedMeshes = nullptr;
};

} // namespace rocks
