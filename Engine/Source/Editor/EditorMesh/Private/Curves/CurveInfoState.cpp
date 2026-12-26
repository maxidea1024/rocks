#include "CurveInfoState.h"

#include "../EditorMeshLog.h"
#include "CurveInfoAccess.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <Core/Text/NamePool.h>
#include <Core/Text/StringView.h>
#include <EditorBackend/Documents/EditDocument.h>
#include <EditorBackend/Transactions/TransactionHistory.h>
#include <Object/ObjectRegistry.h>

namespace rocks::editor {

namespace curve_info_state_file {

namespace {

// 대소문자만 다른 두 커브는 겹친 이름이라 함께 있지 않다.
bool IsBefore(const CurveInfoItem& left, const CurveInfoItem& right) noexcept {
    return CompareIgnoringAsciiCase(left.text.View(), right.text.View()) < 0;
}

bool HasName(const Array<CurveInfoItem>& items, Name name) noexcept {
    for (const CurveInfoItem& item : items) {
        if (item.info.name == name) {
            return true;
        }
    }

    return false;
}

Result<void> AddSorted(const SkeletonCurveInfo& curve, NamePool& names,
                       Array<CurveInfoItem>& out) noexcept {
    // 앞의 것이 이긴다. 이름이 없는 것은 고칠 수도 부를 수도 없다.
    if (curve.name.IsNone() || HasName(out, curve.name)) {
        return Result<void>::Success();
    }

    CurveInfoItem item(out.GetAllocator());
    const auto text = names.Acquire(curve.name);
    if (!text) {
        return Result<void>::Failure(text.Error());
    }

    auto copied = CopyCurveInfo(curve, item.info);
    if (copied) {
        copied = item.text.TryAssign(text.Value().View());
    }

    if (!copied) {
        return copied;
    }

    usize index = out.Size();
    while (index > 0 && IsBefore(item, out[index - 1])) {
        --index;
    }

    return out.TryInsert(Move(item), index);
}

bool IsSameList(const Array<CurveInfoItem>& left, const Array<CurveInfoItem>& right) noexcept {
    bool same = left.Size() == right.Size();
    for (usize index = 0; same && index < left.Size(); ++index) {
        same = IsSameCurveInfo(left[index].info, right[index].info);
    }

    return same;
}

} // namespace

} // namespace curve_info_state_file

using namespace curve_info_state_file;

CurveInfoState::CurveInfoState(Allocator& allocator) noexcept
    : allocator_(allocator), curves_(allocator), selected_(allocator), curvesChanged_(allocator),
      picked_(allocator) {
}

CurveInfoState::~CurveInfoState() noexcept {
    Release();
}

Result<void> CurveInfoState::Start(const StartArgs& args) noexcept {
    // 문서는 자기 패키지의 편집만 알린다. 다른 패키지의 에셋이면 목록이 낡는다.
    if (args.document == nullptr || !args.document->Contains(args.owner)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (document_ != nullptr) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    if (auto listening = args.document->AddListener(*this); !listening) {
        return listening;
    }

    document_ = args.document;
    owner_ = args.owner;
    Refresh();
    return Result<void>::Success();
}

void CurveInfoState::Release() noexcept {
    if (document_ != nullptr) {
        document_->RemoveListener(*this);
        document_ = nullptr;
    }
}

void CurveInfoState::OnRevisionChanged(const EditDocument& document, uint64 revision) noexcept {
    (void)document;
    (void)revision;
    Refresh();
}

Result<void> CurveInfoState::Read(Array<CurveInfoItem>& out) const noexcept {
    TransactionHistory& history = document_->History();
    NamePool* const names = history.Registry().Names();
    if (names == nullptr) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    return ReadCurveInfos(
        history, owner_,
        CurveInfoReader::CreateLambda(
            [names, &out](const Array<SkeletonCurveInfo>& curves) noexcept -> Result<void> {
                for (const SkeletonCurveInfo& curve : curves) {
                    if (auto added = AddSorted(curve, *names, out); !added) {
                        return added;
                    }
                }

                return Result<void>::Success();
            }));
}

void CurveInfoState::Refresh() noexcept {
    Array<CurveInfoItem> next(allocator_);
    const auto read = Read(next);
    if (!read) {
        if (!readFailed_) {
            Log::Warning(LogEditorMesh, "The curve metadata could not be read: {Error}",
                         ErrorCodeName(read.Error()));
        }

        next.Clear();
    }

    readFailed_ = !read;
    if (IsSameList(curves_, next)) {
        return;
    }

    curves_ = Move(next);
    KeepKnown(selected_);
    curvesChanged_.Broadcast();
}

const CurveInfoItem* CurveInfoState::Find(Name curve) const noexcept {
    for (const CurveInfoItem& item : curves_) {
        if (item.info.name == curve) {
            return &item;
        }
    }

    return nullptr;
}

// ---- 고르기 ----

void CurveInfoState::KeepKnown(Array<Name>& names) const noexcept {
    usize kept = 0;
    for (const Name name : names) {
        if (const CurveInfoItem* const item = Find(name); item != nullptr) {
            names[kept++] = item->info.name;
        }
    }

    // 줄이기는 실패하지 않는다.
    (void)names.TryResize(kept);
}

bool CurveInfoState::IsSelected(Name curve) const noexcept {
    for (const Name name : selected_) {
        if (name == curve) {
            return true;
        }
    }

    return false;
}

void CurveInfoState::Select(Array<Name>&& curves) noexcept {
    selected_ = Move(curves);
    KeepKnown(selected_);
    picked_.Broadcast();
}

Result<void> CurveInfoState::SelectOne(Name curve) noexcept {
    Array<Name> picked(allocator_);
    if (auto added = picked.TryPushBack(curve); !added) {
        return added;
    }

    Select(Move(picked));
    return Result<void>::Success();
}

} // namespace rocks::editor
