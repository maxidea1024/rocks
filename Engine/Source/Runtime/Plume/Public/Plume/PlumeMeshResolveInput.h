#pragma once

#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <Core/Text/StringView.h>

namespace rocks {

class PlumeMeshRenderInfoLookup;
class PlumeMeshWarnedSet;
class PlumeParameterStore;
class PlumeUserObjectReader;
struct PlumeMeshRendererSettings;

// 메시 목록 풀이 입력이다(PlumeResolveMeshEntries — Docs/Design/Plume/10-Renderers/
// 10.17-Pu7dMeshPrep.ko.md 10.17.6절).
// - settings·lookup: 반드시 있어야 한다(null이면 Fatal).
// - userObjects·users·userIndices: 실행 설정 리더, 인스턴스 User 저장소, 그 저장소로 푼 번호다.
//   userObjects가 null이면 User 객체를 읽지 않는다. userObjects가 있으면 userIndices는 그 리더
//   Count()개여야 한다(아니면 Fatal — users는 null이어도 된다).
// - label: 경고 이름이다(예: "Sky.Sparks").
// - warned: 객체마다 경고 한 번을 지키는 목록이다(null이면 부를 때마다 경고).
//
// 사용 예:
//   PlumeMeshResolveInput input;
//   input.settings = &mesh.settings;
//   input.lookup = &lookup;
//
// 수명: 가리키는 것은 풀이 동안만 유효하면 된다.
struct PlumeMeshResolveInput {
    const PlumeMeshRendererSettings* settings = nullptr;
    const PlumeUserObjectReader* userObjects = nullptr;
    const PlumeParameterStore* users = nullptr;
    Span<const int32> userIndices;
    const PlumeMeshRenderInfoLookup* lookup = nullptr;
    StringView label;
    PlumeMeshWarnedSet* warned = nullptr;
};

} // namespace rocks
