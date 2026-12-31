#pragma once

#include "AssetDatabaseInternal.h"

#include <AssetDatabase/AssetReimportObserver.h>

namespace rocks {

namespace asset_database_detail {

// 열린 채 재임포트가 이미 있던 객체를 쓰기 직전에 지나는 문이다(MeshEditor 10.10절 3): 저장할 수
// 있는 패키지인지 보고 observer에 알린다. 객체마다 한 번이다.
class OpenWriteGate final : public AssetReimportObserver {
public:
    OpenWriteGate(Allocator& allocator, const EditorPackageSet& set,
                  AssetReimportObserver& observer) noexcept
        : set_(set), observer_(observer), announced_(allocator) {
    }

    // 끊겨 있어도 쓰기를 막지 않을 참조다(ImportRun::lostOutputs — 문보다 오래 산다).
    void ApproveDrops(Span<const EditorApprovedDrop> approved) noexcept {
        approved_ = approved;
    }

    Result<void> OnBeforeWrite(AssetId package, ObjectHandle object) noexcept override {
        failure_ = AssetDiagnostic{};
        failure_.asset = package;
        for (AssetId one : announced_) {
            if (one == package) {
                return Result<void>::Success();
            }
        }

        Result<void> step = announced_.TryReserve(announced_.Size() + 1);
        if (step) {
            step = set_.CheckWritable(package, &failure_, approved_);
        }

        if (step) {
            step = observer_.OnBeforeWrite(package, object);
        }

        if (!step) {
            failure_.error = step.Error();
            if (!refused_) {
                refused_ = true;
                refusal_ = failure_;
            }

            return step;
        }

        (void)announced_.TryPushBack(package);
        return Result<void>::Success();
    }

    // 마지막 실패의 진단이다(asset = 거부된 패키지).
    const AssetDiagnostic& LastFailure() const noexcept {
        return failure_;
    }

    // 처음 거부의 진단이다(거부한 적이 없으면 null). 임포터나 hook이 거부를 삼키고 성공을 돌려줘도
    // 재임포트는 이것으로 실패한다.
    const AssetDiagnostic* Refusal() const noexcept {
        return refused_ ? &refusal_ : nullptr;
    }

private:
    const EditorPackageSet& set_;
    AssetReimportObserver& observer_;
    Array<AssetId> announced_;
    Span<const EditorApprovedDrop> approved_;
    AssetDiagnostic failure_;
    AssetDiagnostic refusal_;
    bool refused_ = false;
};

} // namespace asset_database_detail

} // namespace rocks
