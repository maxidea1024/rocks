#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "CurveBinding.h"

#include "EditorCurvesLog.h"
#include "ExternalCurve.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <CurveAssets/ColorCurveSource.generated.h>
#include <CurveAssets/ColorCurveSource.h>
#include <CurveAssets/CurveAsset.generated.h>
#include <CurveAssets/CurveAsset.h>
#include <Inspector/InspectorValueEditors.h>
#include <ToolElements/PropertyGrid/PropertyGridItem.h>

namespace rocks::editor {

CurveBinding::CurveBinding(Allocator& allocator, Span<const CurveCellPart> parts) noexcept
    : allocator_(allocator), parts_(parts), sources_(allocator), changed_(allocator) {
}

Result<void> CurveBinding::Initialize() noexcept {
    if (!sources_.IsEmpty()) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    if (parts_.IsEmpty()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    Array<UniquePtr<CurveCellSource>> sources(allocator_);
    if (auto reserved = sources.TryReserve(parts_.Size()); !reserved) {
        return reserved;
    }

    for (usize part = 0; part < parts_.Size(); ++part) {
        auto source =
            UniquePtr<CurveCellSource>::TryMake(allocator_, allocator_, parts_[part].color);
        if (!source) {
            return Result<void>::Failure(source.Error());
        }

        source.Value()->name = Text::FromValue(parts_[part].name);
        source.Value()->onChanged =
            Delegate<void()>::CreateLambda([this, part]() noexcept { Write(part); });
        // 예약한 자리라 실패하지 않는다.
        (void)sources.TryPushBack(Move(source.Value()));
    }

    sources_ = Move(sources);
    // 색 원천의 칸은 그라데이션부터 보인다(UE FCurveColorCustomization).
    cellState.showsCurves = !IsColor();
    cellState.showsGradient = IsColor();
    return Result<void>::Success();
}

bool CurveBinding::IsColor() const noexcept {
    return parts_.Data() == CurveCellParts(GeneratedType<ColorCurveSource>::Id()).Data();
}

Result<void> CurveBinding::Show(const InspectorValueArgs& args) noexcept {
    if (sources_.IsEmpty()) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    handle_ = args.handle;
    // 원본이 다시 지으며 끌기를 취소했다. 떨어진 창은 그 뒤에도 끌고 있을 수 있다. 이어지는 쓰기가
    // 되돌리기를 하나씩 남기지 않게 이 편집은 여기서 끝난 것으로 본다.
    editing_ = editing_ && handle_.IsDragging();
    locked_ = args.item.readOnly || !args.item.enabled;
    propertyName_ = args.item.displayName.text.Clone();
    for (usize part = 0; part < parts_.Size(); ++part) {
        if (parts_[part].name.IsEmpty()) {
            sources_[part]->name = propertyName_.Clone();
        }
    }

    return ReadAndTell();
}

void CurveBinding::Detach() noexcept {
    editing_ = false;
    handle_ = {};
    locked_ = true;
    onOpen = {};
    for (const UniquePtr<CurveCellSource>& source : sources_) {
        source->SetReadOnly(true);
    }
}

bool CurveBinding::BeginEdit(StringView title) noexcept {
    if (editing_ || !handle_.IsValid()) {
        return false;
    }

    writeFailed_ = false;
    auto begun = handle_.BeginEdit(title);
    editing_ = begun && begun.Value().IsSuccess();
    if (!begun) {
        Log::Warning(LogEditorCurves, "The curve edit could not start ({Error})",
                     ErrorCodeName(begun.Error()));
    }

    return editing_;
}

void CurveBinding::EndEdit(bool applied) noexcept {
    if (editing_) {
        editing_ = false;
        auto ended = handle_.EndEdit(applied && !writeFailed_);
        // 끄는 동안 원본이 행을 다시 지었으면 이미 취소했다(WrongContext).
        if (!ended && ended.Error() != ErrorCode::WrongContext) {
            Log::Warning(LogEditorCurves, "The curve edit could not end ({Error})",
                         ErrorCodeName(ended.Error()));
        }
    }

    // 쓰지 못한 값을 화면에 남기지 않는다. 고친 키를 화면이 따라가게 바뀐 것이 없어도 알린다.
    dirty_ = true;
    Reload();
}

void CurveBinding::Reload() noexcept {
    if (editing_ || !handle_.IsValid()) {
        return;
    }

    if (auto read = ReadAndTell(); !read) {
        Log::Warning(LogEditorCurves, "The curve could not be read after an edit ({Error})",
                     ErrorCodeName(read.Error()));
    }
}

Result<DelegateHandle> CurveBinding::AddOnChanged(ChangedHandler&& handler) noexcept {
    return changed_.TryAdd(Move(handler));
}

void CurveBinding::RemoveOnChanged(DelegateHandle handle) noexcept {
    (void)changed_.Remove(handle);
}

Result<void> CurveBinding::ReadAndTell() noexcept {
    auto read = Read();
    if (dirty_) {
        dirty_ = false;
        changed_.Broadcast();
    }

    return read;
}

Result<void> CurveBinding::Read() noexcept {
    // 고치는 동안에는 작업 사본이 앞선다.
    if (editing_) {
        return Result<void>::Success();
    }

    if (handle_.TargetCount() > 1) {
        SetDisplay(CurveDisplay::Multiple, {});
        return Result<void>::Success();
    }

    auto reference = handle_.Child(ExternalCurveMember).ReadReference();
    if (!reference) {
        return Result<void>::Failure(reference.Error());
    }

    const ObjectHandle asset = reference.Value().object;
    if (asset.IsNull() && !reference.Value().isMissing) {
        auto followed = FollowInside();
        if (followed) {
            SetDisplay(CurveDisplay::Internal, {});
        }

        return followed;
    }

    const CurveAsset* external = FindExternalCurve(handle_, asset);
    if (external == nullptr) {
        SetDisplay(CurveDisplay::MissingAsset, asset);
        return Result<void>::Success();
    }

    auto followed = FollowAsset(*external);
    if (followed) {
        SetDisplay(CurveDisplay::External, asset);
    }

    return followed;
}

void CurveBinding::SetDisplay(CurveDisplay display, ObjectHandle asset) noexcept {
    const bool faded = display == CurveDisplay::External;
    const bool readOnly = locked_ || display != CurveDisplay::Internal;
    for (const UniquePtr<CurveCellSource>& source : sources_) {
        dirty_ = dirty_ || source->faded != faded || source->IsReadOnly() != readOnly;
        source->faded = faded;
        source->SetReadOnly(readOnly);
    }

    dirty_ = dirty_ || display_ != display || asset_ != asset;
    display_ = display;
    asset_ = asset;
}

Result<void> CurveBinding::Follow(usize part, const TangentCurve& stored) noexcept {
    TangentCurve& shown = sources_[part]->curve;
    if (shown.IsIdenticalTo(stored)) {
        return Result<void>::Success();
    }

    auto copied = shown.TryCopyFrom(stored);
    dirty_ = dirty_ || copied.IsOk();
    return copied;
}

Result<void> CurveBinding::FollowInside() noexcept {
    // delegate는 주소 하나만 담는다(안쪽 저장소 크기 안).
    struct Visit {
        CurveBinding& binding;
        usize part = 0;
        Result<void> result = Result<void>::Success();
    };

    Visit visit{.binding = *this};
    for (usize part = 0; part < parts_.Size(); ++part) {
        visit.part = part;
        auto visited = handle_.VisitMember(
            parts_[part].member, parts_[part].type,
            InspectorMemberVisitor::CreateLambda([&visit](const void* value, uint32) noexcept {
                const CurveCellPart& shown = visit.binding.parts_[visit.part];
                visit.result = visit.binding.Follow(visit.part, shown.read(value));
            }));
        if (!visited) {
            return visited;
        }

        if (!visit.result) {
            return Move(visit.result);
        }
    }

    return Result<void>::Success();
}

Result<void> CurveBinding::FollowAsset(const CurveAsset& asset) noexcept {
    for (usize part = 0; part < sources_.Size() && part < asset.ChannelCount(); ++part) {
        if (auto followed = Follow(part, asset.Channel(part)); !followed) {
            return followed;
        }
    }

    return Result<void>::Success();
}

void CurveBinding::PollAsset() noexcept {
    const bool external = display_ == CurveDisplay::External;
    if ((!external && display_ != CurveDisplay::MissingAsset) || !handle_.IsValid()) {
        return;
    }

    // 에셋은 다른 문서라 바뀌거나 사라지거나 돌아와도 이 행을 다시 보이지 않는다. 읽지 못하면 앞
    // 값이 남고 다음 프레임에 다시 한다.
    const CurveAsset* asset = external ? FindExternalCurve(handle_, asset_) : nullptr;
    if (asset == nullptr) {
        (void)ReadAndTell();
        return;
    }

    (void)FollowAsset(*asset);

    if (dirty_) {
        dirty_ = false;
        changed_.Broadcast();
    }
}

void CurveBinding::Write(usize part) noexcept {
    if (!editing_) {
        return;
    }

    struct Copy {
        const CurveCellPart& part;
        const TangentCurve& shown;
    };

    const Copy copy{.part = parts_[part], .shown = sources_[part]->curve};
    auto written = handle_.EditMember(
        copy.part.member, copy.part.type,
        InspectorMemberEditor::CreateLambda([&copy](void* value, uint32) noexcept {
            using Written = Result<bool>;
            TangentCurve& stored = copy.part.write(value);
            if (stored.IsIdenticalTo(copy.shown)) {
                return Written::Success(false);
            }

            auto copied = stored.TryCopyFrom(copy.shown);
            return copied ? Written::Success(true) : Written::Failure(copied.Error());
        }));
    const bool failed = !written || !written.Value().IsSuccess();
    // 명령이 거절한 까닭은 Inspector가 이미 적었다.
    if (!written && !writeFailed_) {
        Log::Warning(LogEditorCurves, "The curve edit could not be written ({Error})",
                     ErrorCodeName(written.Error()));
    }

    writeFailed_ = writeFailed_ || failed;
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
