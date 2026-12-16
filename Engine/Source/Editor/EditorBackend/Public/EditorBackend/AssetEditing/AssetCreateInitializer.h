#pragma once

#include <AssetDatabase/EditorPackageSet.h>
#include <AssetRuntime/AssetDiagnostic.h>
#include <Core/Delegate.h>
#include <Core/Result.h>
#include <Object/AssetId.h>
#include <Object/ObjectHandle.h>

namespace rocks::editor {

// 새 에셋 만들기의 init이 받는 인자다(Docs/Design/MaterialEditor 5.8절 끝 — UE UFactory::
// FactoryCreateNew). asset은 새 패키지(대표 에셋) id, object는 새 대표 객체다. packages는 그
// 패키지가 든 편집 패키지 집합이다 — bulk·저장 필드는 StageBulk·WriteSaveFields로 둔다. failure는
// 진단 자리이고 null일 수 있다. 인자는 init 호출 동안만 유효하다.
struct AssetCreateInitArgs {
    AssetId asset{};
    ObjectHandle object{};
    EditorPackageSet& packages;
    AssetDiagnostic* failure = nullptr;
};

// 새 대표 객체의 내용을 채운다(예: 머티리얼이 결과 노드 하나의 그래프를 만든다). 패키지 쓰기 구간
// 안·첫 저장 전에 한 번 불린다. 대표 객체에 직접 쓴다(편집 문서가 아니라 기록이 없다). 실패하면
// 만들기 전체가 그 오류로 실패하고 새 패키지는 집합에서 닫힌다(파일·색인에 남지 않는다).
using AssetCreateInitializer = Delegate<Result<void>(const AssetCreateInitArgs&)>;

} // namespace rocks::editor
