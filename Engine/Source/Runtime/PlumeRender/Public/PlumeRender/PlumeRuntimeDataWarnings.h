#pragma once

#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Plume/PlumeMeshWarnedSet.h>

namespace rocks {

struct PlumeSystemRuntimeData;

// 실행 설정 하나에 한 번만 낼 장면 경고의 표지다(Docs/Design/Plume/10-Renderers/
// 10.21-Pu7eRenderConnection.ko.md 10.21.2·10.21.5절 — 효과 컴포넌트가 N개여도 같은 경고는 한
// 번). PlumeSceneSubsystem이 장면 표현이 쓰는 실행 설정마다 하나 가지고, 그 실행 설정을 쓰는
// 표현이 없어지면 지운다(쥐고 있어도 실행 설정 수명을 늘리지 않는다 — 표현이 먼저 쥔다).
// - data: 키인 실행 설정이다. 표지가 있으면 아직 그리지 않는 종류(Mesh·Light — PU7e4·e6 전)
//   렌더러를 이미 알렸다.
// - meshWarned: 그 실행 설정의 메시 목록 풀이 경고 목록이다(10.21.5절 — 메시·객체마다 한 번).
//
// 수명: PlumeSceneSubsystem이 가진다. 이동만 된다.
struct PlumeRuntimeDataWarnings {
    explicit PlumeRuntimeDataWarnings(Allocator& allocator) noexcept : meshWarned(allocator) {
    }

    SharedPtr<const PlumeSystemRuntimeData> data;
    PlumeMeshWarnedSet meshWarned;
};

} // namespace rocks
