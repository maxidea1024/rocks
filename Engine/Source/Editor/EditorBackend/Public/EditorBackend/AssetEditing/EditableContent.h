#pragma once

#include <AssetDatabase/AssetMount.h>
#include <AssetDatabase/ProjectLayout.h>
#include <Core/Result.h>
#include <Object/AssetId.h>

namespace rocks {

class EditorPackageSet;

} // namespace rocks

namespace rocks::editor {

// 편집기에서 고쳐 저장할 수 있는 콘텐츠의 마운트인지다(Docs/Design/MaterialEditor 5.7절 ME1b4 —
// UE `UContentBrowserDataSubsystem::GetEditableFolderPermissionList`에 대응한다). 프로젝트 소유
// 마운트(`/Game`과 프로젝트 플러그인 — AssetSystem 4.8절 4)만 참이다. 엔진 소유 마운트(`/Engine`과
// 엔진 플러그인)는 원본과 임포트 도구로 만드는 콘텐츠라 에셋 창·레벨이 읽기 전용으로 연다(UE는
// 기본 목록이 비어 엔진 콘텐츠도 편집으로 연다 — 이것은 Rocks 결정이다). layout에 없는 마운트는
// 거짓이다. Asset Browser의 폴더 판정(새로 만들기·Import·Delete·Save All)과 같은 규칙이다.
//
// 사용 예:
//   if (!IsEditableContentMount(session.Layout(), info.mount)) { /* 읽기 전용으로 연다 */ }
inline bool IsEditableContentMount(const ProjectLayout& layout, AssetMount mount) noexcept {
    return layout.HasMount(mount) && !layout.IsEngineOwned(mount);
}

// 열린 패키지 id가 쓸 수 없는 콘텐츠(IsEditableContentMount 거짓)면 쓰기 보호한다
// (MaterialEditor 5.7절 ME1b4 세부 2·7 — 셸 에셋 창과 레벨 열기 공용). 문서·레벨 세션을 만들기
// 전에 부르면 그 문서·세션이 처음부터 읽기 전용이다(표시는 패키지가 열린 동안 유지 — 닫았다 다시
// 열면 새로 정한다). 반환은 쓸 수 없는 콘텐츠인지다(참이면 이제 쓰기 보호, 거짓이면 그대로).
// 표시는 EditorPackageSet::MarkWriteProtected다(MarkReadOnly가 아니다 — readOnly는 복제·굽기·
// 배치도 막는다). 문서·레벨 세션의 IsReadOnly가 쓰기 보호도 읽기 전용으로 본다.
// 이미 dirty였으면(편집기 밖 경로) 저장할 수 없다는 Warning을 남기고 그대로 표시한다. 오류: 열리지
// 않음 NotFound.
//
// 사용 예:
//   if (auto content = MarkReadOnlyContent(set, id); !content) { return content.Error(); }
ROCKS_EDITORBACKEND_API Result<bool> MarkReadOnlyContent(EditorPackageSet& set,
                                                         AssetId id) noexcept;

} // namespace rocks::editor
