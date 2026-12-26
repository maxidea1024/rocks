#pragma once

#include <AssetCooker/CookProcessor.h>
#include <AssetCooker/EditorDependencyOpener.h>
#include <Object/AssetId.h>

namespace rocks::editor {

class AppliedAssetReader;

// 적용한 판으로 의존을 여는 길이다(Docs/Design/MaterialEditor 15.1절 MED118). 다른 창에서 고쳤지만
// 적용하지 않은 에셋이면 적용한 상태를 담은 임시 패키지를, 아니면 열린 패키지를 준다. 머티리얼
// 편집기의 진단·미리 보기·인스턴스 목록이 쓴다. 저장·쿠킹은 EditorDependencyOpener를 쓴다.
//
// self는 이 창이 고치는 에셋이다 — 늘 열린 패키지(적용하지 않은 편집까지)를 준다. applied가
// null이면 (사람 없는 실행, 시험) EditorDependencyOpener와 같다.
//
// 사용 예:
//   uint64 opens = 0;
//   AppliedDependencyOpener opener(packages, opens, args.appliedEdits, asset);
//   const MaterialCookGatherContext gather{&registry, access, &opener, &catalog.Nodes()};
//
// 스레드: 셸 UI 스레드 전용이다. 수명: 생성자 인자보다 오래 쓰지 않는다. 준 임시 패키지는 그 에셋의
// 다음 적용·저장까지 산다.
class ROCKS_EDITORFRAMEWORK_API AppliedDependencyOpener final : public CookDependencyOpener {
public:
    AppliedDependencyOpener(EditorPackageSet& packages, uint64& opens, AppliedAssetReader* applied,
                            AssetId self) noexcept;

    Result<ObjectHandle> Open(AssetId id, AssetDiagnostic* failure) noexcept override;
    PackageBulkSource* BulkSource(AssetId id) noexcept override;
    Result<ObjectHandle> Substitute(ObjectHandle asset) noexcept override;

private:
    EditorPackageSet& packages_;
    EditorDependencyOpener opened_;
    AppliedAssetReader* applied_;
    AssetId self_;
};

} // namespace rocks::editor
