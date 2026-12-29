#pragma once

#include <AssetDatabase/EditorPackageSet.h>
#include <Core/Containers/Array.h>
#include <Core/Delegate.h>
#include <Core/Result.h>
#include <Object/AssetId.h>
#include <Object/ObjectHandle.h>

namespace rocks::editor {

// 저장 전 hook이 받는 인자다(Docs/Design/MaterialEditor 5.4절 — UE UObject::PreSave). asset은
// 저장할 에셋, object는 그 대표 객체다. packages는 그 에셋이 든 편집 패키지 집합이다 — 의존 열기
// (EditorDependencyOpener)를 hook이 이 집합 위에 만들고, 연 패키지는 닫지 않는다(닫으면 기록부가
// 비워진다). warnings는 저장 경고와 같은 목록이고 null일 수 있다(null이면 hook은 경고를 Warning
// 로그로만 남긴다). 인자는 hook 호출 동안만 유효하다.
struct AssetPreSaveArgs {
    AssetId asset{};
    ObjectHandle object{};
    EditorPackageSet& packages;
    Array<EditorWarning>* warnings = nullptr;
    // 이 저장이 버려도 되는 끊긴 참조다(EditorSaveOptions::approvedDrops). 저장이 끝나야 뜻이 있는
    // 알림은 packages.FirstUnresolved(info, approvedDrops)가 null일 때만 한다. 아니면 저장이
    // 거부되고, 사용자가 답한 뒤 hook이 다시 불린다.
    Span<const EditorApprovedDrop> approvedDrops{};
};

// 대표 객체의 파생 값을 저장 직전에 맞추는 hook이다(예: 머티리얼이 그래프에서 참조 목록을 다시
// 만든다). 대표 객체에는 기록하지 않는 편집(BeginUnrecorded)으로 쓴다 — 파생 값이라 undo 대상이
// 아니다. 실패하면 그 저장이 그 오류로 실패한다(아무것도 쓰지 않는다 — 조용히 낡은 값으로 저장하지
// 않는다).
using AssetPreSaveHook = Delegate<Result<void>(const AssetPreSaveArgs&)>;

} // namespace rocks::editor
