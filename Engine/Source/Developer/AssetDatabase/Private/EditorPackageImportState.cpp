#include "EditorPackageReferences.h"
#include "EditorPackageSetInternal.h"

#include <AssetDatabase/EditorPackageSet.h>
#include <AssetRuntime/AssetDiagnosticCode.h>
#include <Core/Containers/HashMap.h>
#include <Core/FileError.h>
#include <Core/Hash/TypeHash.h>

// 열린 패키지의 임포트 상태와 저장 순서다(Docs/Design/MeshEditor 10.10절 4·5).
namespace rocks {

Result<void> EditorImportState::TryAssign(const EditorImportState& other) noexcept {
    if (this == &other) {
        return Result<void>::Success();
    }

    // 셋을 모두 만든 뒤 바꾼다(실패하면 그대로다).
    Array<uint8> newRecord(record.GetAllocator());
    Array<PackageDependencyEntry> newOwner(record.GetAllocator());
    Array<AssetId> newFirst(record.GetAllocator());
    Result<void> step = newRecord.TryAppend(other.record.View());
    if (step) {
        step = newOwner.TryAppend(other.importOwner.View());
    }

    if (step) {
        step = newFirst.TryAppend(other.saveFirst.View());
    }

    if (!step) {
        return step;
    }

    record = Move(newRecord);
    importOwner = Move(newOwner);
    saveFirst = Move(newFirst);
    return Result<void>::Success();
}

Result<void> EditorPackageSet::CollectOpen(Array<AssetId>& out) const noexcept {
    out.Clear();
    if (auto reserved = out.TryReserve(open_.Size()); !reserved) {
        return reserved;
    }

    for (const EditorPackageInfo& info : open_) {
        (void)out.TryPushBack(info.id);
    }

    return Result<void>::Success();
}

Result<void> EditorPackageSet::CopyImportState(AssetId id, EditorImportState& out) const noexcept {
    const EditorPackageInfo* info = Find(id);
    if (info == nullptr) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    EditorImportState copy(*allocator_);
    Result<void> step = copy.record.TryAppend(info->importRecord.View());
    if (step) {
        step = copy.importOwner.TryAppend(info->importOwner.View());
    }

    if (step) {
        step = copy.saveFirst.TryAppend(info->saveFirst.View());
    }

    if (step) {
        out = Move(copy);
    }

    return step;
}

Result<void> EditorPackageSet::SetImportState(AssetId id, EditorImportState&& state) noexcept {
    const usize at = LowerBound(id);
    if (at == open_.Size() || !(open_[at].id == id)) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    EditorPackageInfo& info = open_[at];
    info.importRecord = Move(state.record);
    info.importOwner = Move(state.importOwner);
    info.saveFirst = Move(state.saveFirst);
    return Result<void>::Success();
}

Result<void> EditorPackageSet::PendingSaves(AssetId id, Array<AssetId>& out,
                                            usize* mutual) const noexcept {
    out.Clear();
    if (mutual != nullptr) {
        *mutual = 0;
    }

    const EditorPackageInfo* root = Find(id);
    if (root == nullptr || root->saveFirst.IsEmpty()) {
        return Result<void>::Success();
    }

    // 서로 가리키는 패키지를 한 묶음(강한 연결 요소)으로 보고, 다른 묶음을 기다리지 않는 묶음부터
    // out에 넣는다(Tarjan). 묶음 안은 깊이 우선으로 끝난 순서다. id의 묶음은 늘 마지막이다.
    struct Node {
        AssetId id{};
        usize next = 0;
        // 여기서 닿는 아직 넣지 않은 패키지의 가장 작은 번호다.
        usize low = 0;
        bool emitted = false;
    };

    Array<Node> nodes(*allocator_);
    HashMap<AssetId, usize, SeededHash<AssetId>> numbers(*allocator_);
    Array<usize> stack(*allocator_);
    Array<usize> finished(*allocator_);
    const auto visit = [&](AssetId target) noexcept -> Result<void> {
        const usize number = nodes.Size();
        if (auto added = numbers.Insert(target, number); !added) {
            return Result<void>::Failure(added.Error());
        }

        if (auto pushed = nodes.TryPushBack(Node{target, 0, number, false}); !pushed) {
            return pushed;
        }

        return stack.TryPushBack(number);
    };
    Result<void> step = visit(id);
    while (step && !stack.IsEmpty()) {
        const usize number = stack[stack.Size() - 1];
        // 넣을 때 열려 있음을 봤고, 이 함수는 표를 바꾸지 않는다.
        const EditorPackageInfo& info = *Find(nodes[number].id);
        if (nodes[number].next < info.saveFirst.Size()) {
            const AssetId next = info.saveFirst[nodes[number].next++];
            const EditorPackageInfo* target = Find(next);
            if (target == nullptr || !target->dirty) {
                continue;
            }

            if (const usize* known = numbers.Find(next); known == nullptr) {
                step = visit(next);
            } else if (!nodes[*known].emitted && *known < nodes[number].low) {
                nodes[number].low = *known;
            }

            continue;
        }

        (void)stack.TryRemoveAt(stack.Size() - 1);
        if (!stack.IsEmpty()) {
            Node& parent = nodes[stack[stack.Size() - 1]];
            parent.low = nodes[number].low < parent.low ? nodes[number].low : parent.low;
        }

        step = finished.TryPushBack(number);
        if (!step || nodes[number].low != number) {
            continue;
        }

        // number가 묶음의 처음이다: 끝난 것 가운데 번호가 number 이상인 끝부분이 그 묶음이다.
        usize first = finished.Size();
        while (first > 0 && finished[first - 1] >= number) {
            --first;
        }

        const usize before = out.Size();
        for (usize at = first; step && at < finished.Size(); ++at) {
            Node& node = nodes[finished[at]];
            node.emitted = true;
            if (!(node.id == id)) {
                step = out.TryPushBack(node.id);
            }
        }

        while (finished.Size() > first) {
            (void)finished.TryRemoveAt(finished.Size() - 1);
        }

        if (step && number == 0 && mutual != nullptr) {
            *mutual = out.Size() - before;
        }
    }

    if (!step) {
        out.Clear();
    }

    return step;
}

Result<void>
EditorPackageSet::CheckWritable(AssetId id, AssetDiagnostic* failure,
                                Span<const EditorApprovedDrop> approved) const noexcept {
    return CheckPackageFile(id, true, approved, failure);
}

Result<void> EditorPackageSet::CheckReplaceable(AssetId id,
                                                AssetDiagnostic* failure) const noexcept {
    return CheckPackageFile(id, false, {}, failure);
}

Result<void> EditorPackageSet::CheckPackageFile(AssetId id, bool writesReferences,
                                                Span<const EditorApprovedDrop> approved,
                                                AssetDiagnostic* failure) const noexcept {
    const auto fail = [failure, id](AssetDiagnosticCode code, ErrorCode error,
                                    AssetId related = {}) noexcept {
        AssetDiagnostic diagnostic = editor_package_detail::EditorDiagnostic(code, error, id);
        diagnostic.related = related;
        return editor_package_detail::EditorFail<void>(failure, diagnostic);
    };
    const EditorPackageInfo* info = Find(id);
    if (info == nullptr) {
        return fail(AssetDiagnosticCode::None, ErrorCode::NotFound);
    }

    // 저장(PlanSave)과 같은 순서·진단이다.
    if (info->readOnly) {
        return fail(AssetDiagnosticCode::NewerVersion, ErrorCode::Unsupported);
    }

    if (info->writeProtected) {
        return fail(AssetDiagnosticCode::None, ErrorCode::PermissionDenied);
    }

    if (writesReferences) {
        AssetDiagnostic diagnostic;
        if (auto checked = editor_package_detail::CheckReferences(*allocator_, *registry_, Access(),
                                                                  *info, approved, diagnostic);
            !checked) {
            return editor_package_detail::EditorFail<void>(failure, diagnostic);
        }
    }

    if (info->unsaved) {
        return Result<void>::Success();
    }

    String target(*allocator_);
    auto checked = ProbeFile(*info, target);
    if (!checked) {
        return fail(AssetDiagnosticCode::None, checked.Error());
    }

    // 사라졌다고 표시한 패키지는 파일이 없는 것이 맞다(다음 저장이 새로 쓴다).
    const EditorFileCheck expected =
        info->missing ? EditorFileCheck::Missing : EditorFileCheck::Same;
    if (checked.Value() != expected) {
        return fail(AssetDiagnosticCode::ExternalModification, ErrorCode::StaleHandle);
    }

    if (info->missing) {
        return Result<void>::Success();
    }

    platform::FileInfo file;
    if (const platform::FileStatus stat =
            config_.files->Stat(target.View().Data(), target.View().ByteCount(), file);
        !stat) {
        return fail(AssetDiagnosticCode::None, FileErrorCode(stat));
    }

    return file.readOnly ? fail(AssetDiagnosticCode::None, ErrorCode::PermissionDenied)
                         : Result<void>::Success();
}

} // namespace rocks
