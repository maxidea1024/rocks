#pragma once

#include <AssetDatabase/AssetService.h>
#include <AssetDatabase/EditorPackageSet.h>
#include <Core/Containers/Array.h>
#include <EditorBackend/Transactions/StructuralStep.h>

namespace rocks::editor {

// 재임포트를 시작할 때 빠져 있던 패키지 하나다(EditorPackageInfo::withdrawn).
struct WithdrawnPackage {
    AssetId id{};
    // 빠진 뒤 사용자가 고친 것이었다.
    bool edited = false;
};

// 열린 채 재임포트가 바꾼 임포트 상태의 실행 취소 단계다(Docs/Design/MeshEditor 10.11절 2): 기록
// byte·owner·저장 순서를 이전 것과 이후 것으로 오간다. 객체 값은 같은 Transaction의 값 단계가
// 맡는다. 이번에 만든 출력은 되돌린 동안 빠짐으로 둔다(Docs/Design/AssetSystem 7.1절 32의 3.2).
// 집합은 기록부보다 오래 산다.
//
// 사용 예:
//   auto step = UniquePtr<ImportStateStep>::TryMake(allocator, allocator, set);
//   ... 재임포트가 성공하면(할당하지 않는다) ...
//   step.Value()->Assign(Move(result));
//   UniquePtr<StructuralStep> owned = Move(step.Value());
//   (void)history.RecordStructural(owned);
class ImportStateStep final : public StructuralStep {
public:
    ImportStateStep(Allocator& allocator, EditorPackageSet& set) noexcept;

    // 재임포트를 시작하기 전에 빠져 있던 패키지를 적어 둔다. 되돌리면 고친 것이었는지까지 그때로
    // 돌린다. 오류: 할당 실패.
    Result<void> KeepWithdrawn(Span<const WithdrawnPackage> packages) noexcept;

    // 서비스 결과의 상태 변화와 새 출력을 받는다(할당하지 않는다). 다른 칸은 그대로 둔다. 지금
    // 집합의 상태는 이후 것이어야 한다.
    void Assign(AssetReimportOpenResult& result) noexcept;

    // 기록하지 못했을 때 이전 상태를 집합에 되돌린다(할당하지 않는다). 그 뒤 이 단계는 쓰지 않는다.
    void Revert() noexcept;

    Result<void> CheckApply() const noexcept override;
    Result<void> Prepare() noexcept override;
    Result<void> Apply(bool toRedoSide) noexcept override;
    usize AppendChanged(Array<ObjectHandle>& revived,
                        Array<ObjectHandle>& removed) const noexcept override;
    bool Covers(ObjectHandle handle) const noexcept override;
    void VisitPackageAnchors(PackageAnchorVisitor& visitor) const noexcept override;
    bool TouchesObjects() const noexcept override;
    Result<bool> RemapObjects(const ObjectRemapTable& table) noexcept override;
    usize BoxCount() const noexcept override;

private:
    // 재임포트 전에 이미 빠져 있었고 고친 것이었는지다.
    bool WasEdited(AssetId id) const noexcept;

    EditorPackageSet& set_;
    Array<AssetImportStateChange> changes_;
    // Prepare가 만든 changes_의 사본이다. Apply가 한 방향의 것을 집합으로 옮긴다.
    Array<AssetImportStateChange> spare_;
    Array<AssetId> newOutputs_;
    Array<WithdrawnPackage> withdrawnBefore_;
    Allocator& allocator_;
    // 지금 집합이 이전 상태인지와 마지막 Apply가 바꾼 수다.
    bool redoSide_ = false;
    usize changed_ = 0;
};

} // namespace rocks::editor
