#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "CurveCell.h"

#include "EditorCurvesLog.h"

#include <AssetDatabase/EditorPackageSet.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <Core/Text/String.h>
#include <CurveAssets/CurveAsset.generated.h>
#include <CurveAssets/CurveAsset.h>
#include <EditorBackend/AssetEditing/EditorAssetSession.h>
#include <Inspector/InspectorValueEditors.h>
#include <Localization/Loc.h>
#include <Object/ObjectRegistry.h>
#include <ToolElements/Curves/CurveView.h>
#include <ToolElements/PropertyGrid/PropertyGridItem.h>
#include <ToolElements/Time/TimeFormat.h>
#include <UiCore/Styles/StyleBrush.h>
#include <UiFramework/Layout/SizeBox.h>
#include <UiFramework/Layout/StackPanel.h>
#include <UiFramework/Text/PlainLabel.h>
#include <UiFramework/Text/TextLabel.h>

namespace rocks::editor {

namespace {

constexpr TextLiteral MultipleNotice =
    Loc("CurveCell.Multiple", "Multiple Curves - unable to modify",
        {.note = "Shown instead of the curve when several objects are selected."});
constexpr TextLiteral MissingNotice =
    Loc("CurveCell.MissingAsset", "External curve is not available",
        {.note = "Shown instead of the curve when the external curve asset cannot be read."});

// 외부 곡선 참조의 멤버 도구 이름이다.
constexpr StringView AssetMember = "asset";
// UE FCurveStructCustomization의 DesiredSize와 처음 가로 범위다.
constexpr float CurveCellDesiredWidth = 300.0f;
constexpr float CurveCellHeight = 150.0f;
constexpr Interval<double> InitialTime{0.0, 5.0};
constexpr Interval<double> InitialValue{0.0, 1.0};

} // namespace

CurveCell::CurveCell(Allocator& allocator, SharedPtr<ui::TextShaper> shaper,
                     Span<const CurveCellPart> parts) noexcept
    : Frame(allocator), allocator_(allocator), shaper_(Move(shaper)), parts_(parts),
      curves_(allocator) {
}

CurveCell::~CurveCell() noexcept {
    closing_ = true;
    if (view_) {
        // 창이 화면을 더 오래 쥘 수 있다. 끄는 중이면 화면이 취소하고 묶음을 닫는다.
        for (const Curve& curve : curves_) {
            view_->RemoveCurve(curve.id);
        }
    }
}

Result<void> CurveCell::Initialize(float fontSize) noexcept {
    if (view_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    if (parts_.IsEmpty()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto view = SharedPtr<ui::CurveView>::TryMake(allocator_, allocator_, shaper_);
    auto box = SharedPtr<ui::SizeBox>::TryMake(allocator_, allocator_);
    auto column =
        SharedPtr<ui::StackPanel>::TryMake(allocator_, allocator_, ui::StackDirection::Vertical);
    auto notice = ui::MakePlainLabel(allocator_, shaper_, MultipleNotice, fontSize);
    if (!view || !box || !column) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    if (!notice) {
        return Result<void>::Failure(notice.Error());
    }

    auto built = view.Value()->Initialize({.fontSize = fontSize,
                                           .listener = this,
                                           .timeFormat = {.display = ui::TimeDisplay::Number}});
    if (built) {
        built = curves_.TryReserve(parts_.Size());
    }

    for (usize part = 0; built && part < parts_.Size(); ++part) {
        auto source =
            UniquePtr<CurveCellSource>::TryMake(allocator_, allocator_, parts_[part].color);
        if (!source) {
            return Result<void>::Failure(source.Error());
        }

        source.Value()->name = Text::FromValue(parts_[part].name);
        source.Value()->onChanged =
            Delegate<void()>::CreateLambda([this, part]() noexcept { Write(part); });
        auto added = view.Value()->AddCurve(*source.Value());
        if (!added) {
            return Result<void>::Failure(added.Error());
        }

        // 예약한 자리라 실패하지 않는다.
        (void)curves_.TryPushBack({.source = Move(source.Value()), .id = added.Value()});
    }

    if (built) {
        // 화면이 새 값을 물을 때마다 한 번이면 되므로 첫 곡선에만 단다.
        curves_[0].source->onPoll =
            Delegate<void()>::CreateLambda([this]() noexcept { PollAsset(); });
        built = box.Value()->SetWidthOverride(CurveCellDesiredWidth);
    }

    if (built) {
        built = box.Value()->SetHeightOverride(CurveCellHeight);
    }

    if (built) {
        built = box.Value()->TryAddChild(view.Value());
    }

    if (built) {
        built = column.Value()->TryAddSlot(box.Value(), {});
    }

    if (built) {
        built = column.Value()->TryAddSlot(notice.Value(), {});
    }

    if (built) {
        built = SetStyleBrush(ui::StyleBrush::None());
    }

    if (built) {
        built = TryAddChild(column.Value());
    }

    if (!built) {
        for (const Curve& curve : curves_) {
            view.Value()->RemoveCurve(curve.id);
        }

        return built;
    }

    notice.Value()->SetVisibility(ui::Visibility::Collapsed);
    fontSize_ = fontSize;
    box_ = Move(box.Value());
    view_ = Move(view.Value());
    notice_ = Move(notice.Value());
    return Result<void>::Success();
}

ui::CurveId CurveCell::CurveAt(usize part) const noexcept {
    return curves_[part].id;
}

CurveCellSource& CurveCell::SourceAt(usize part) const noexcept {
    return *curves_[part].source;
}

Result<void> CurveCell::Show(const InspectorValueArgs& args) noexcept {
    if (!view_) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    handle_ = args.handle;
    locked_ = args.item.readOnly || !args.item.enabled;
    for (usize part = 0; part < parts_.Size(); ++part) {
        if (parts_[part].name.IsEmpty()) {
            curves_[part].source->name = args.item.displayName.text.Clone();
        }
    }

    auto reloaded = Reload();
    // 화면이 다음 타이머까지 앞 곡선의 키로 답하지 않게 한다. 바뀐 것이 없으면 하는 일이 없다.
    view_->Refresh();
    return reloaded;
}

Result<void> CurveCell::Reload() noexcept {
    // 고치는 동안에는 작업 사본이 앞선다.
    if (editing_) {
        return Result<void>::Success();
    }

    auto reference = handle_.Child(AssetMember).ReadReference();
    if (!reference) {
        return Result<void>::Failure(reference.Error());
    }

    const ObjectHandle asset = reference.Value().object;
    const bool internal = asset.IsNull() && !reference.Value().isMissing;
    // delegate는 주소 하나만 담는다(안쪽 저장소 크기 안).
    struct Read {
        CurveCell& cell;
        usize part = 0;
        bool copies = false;
        uint32 targets = 0;
        Result<void> result = Result<void>::Success();
    };

    Read read{.cell = *this, .copies = internal};
    for (usize part = 0; part < parts_.Size() && read.targets <= 1; ++part) {
        read.part = part;
        read.targets = 0;
        auto visited = handle_.VisitMember(
            parts_[part].member, parts_[part].type,
            InspectorMemberVisitor::CreateLambda([&read](const void* value, uint32) noexcept {
                ++read.targets;
                if (read.copies && read.targets == 1 && read.result) {
                    read.result =
                        read.cell.Follow(read.part, read.cell.parts_[read.part].read(value));
                }
            }));
        if (!visited) {
            return visited;
        }

        if (!read.result) {
            return Move(read.result);
        }
    }

    if (read.targets > 1) {
        return ApplyDisplay(Display::Multiple, {});
    }

    if (internal) {
        return ApplyDisplay(Display::Internal, {});
    }

    const CurveAsset* external = ReadAsset(asset);
    if (external == nullptr) {
        return ApplyDisplay(Display::MissingAsset, asset);
    }

    if (auto followed = FollowAsset(*external); !followed) {
        return followed;
    }

    return ApplyDisplay(Display::External, asset);
}

Result<void> CurveCell::ApplyDisplay(Display display, ObjectHandle asset) noexcept {
    const bool external = display == Display::External;
    for (const Curve& curve : curves_) {
        curve.source->SetReadOnly(locked_ || display != Display::Internal);
        if (curve.source->faded != external) {
            curve.source->faded = external;
            view_->InvalidatePaint();
        }
    }

    if (display_ == display && asset_ == asset) {
        return Result<void>::Success();
    }

    const bool showsCurves = external || display == Display::Internal;
    if (!showsCurves) {
        const Text text(display == Display::Multiple ? MultipleNotice : MissingNotice);
        if (auto bound = ui::BindPlainLabel(*notice_, shaper_, text, fontSize_); !bound) {
            return bound;
        }
    }

    box_->SetVisibility(showsCurves ? ui::Visibility::Visible : ui::Visibility::Collapsed);
    notice_->SetVisibility(showsCurves ? ui::Visibility::Collapsed : ui::Visibility::Visible);
    display_ = display;
    asset_ = asset;
    if (showsCurves) {
        ResetRange();
    }

    return Result<void>::Success();
}

void CurveCell::ResetRange() noexcept {
    // 고정된 유한 범위라 실패하지 않는다.
    (void)view_->SetView(InitialTime, InitialValue);
    for (const Curve& curve : curves_) {
        if (curve.source->curve.KeyCount() > 0) {
            // 맞춤은 화면이 읽은 키를 쓴다.
            view_->Refresh();
            view_->FitAll();
            return;
        }
    }
}

Result<void> CurveCell::Follow(usize part, const TangentCurve& stored) noexcept {
    TangentCurve& shown = curves_[part].source->curve;
    return shown.IsIdenticalTo(stored) ? Result<void>::Success() : shown.TryCopyFrom(stored);
}

const CurveAsset* CurveCell::ReadAsset(ObjectHandle asset) const noexcept {
    EditorAssetSession* assets = handle_.AssetContext().assets;
    if (assets == nullptr || asset.IsNull()) {
        return nullptr;
    }

    EditorPackageSet& packages = assets->Packages();
    auto borrowed = packages.Registry().Resolve<CurveAsset>(packages.Access(), asset);
    if (!borrowed) {
        return nullptr;
    }

    auto value = borrowed.Value().Get();
    return value ? value.Value() : nullptr;
}

Result<void> CurveCell::FollowAsset(const CurveAsset& asset) noexcept {
    for (usize part = 0; part < curves_.Size() && part < asset.ChannelCount(); ++part) {
        if (auto followed = Follow(part, asset.Channel(part)); !followed) {
            return followed;
        }
    }

    return Result<void>::Success();
}

void CurveCell::PollAsset() noexcept {
    if (display_ != Display::External) {
        return;
    }

    // 에셋은 다른 문서라 바뀌어도 이 행을 다시 보이지 않는다. 할당에 실패하면 앞 값이 남고 다음
    // 프레임에 다시 한다.
    if (const CurveAsset* asset = ReadAsset(asset_); asset != nullptr) {
        (void)FollowAsset(*asset);
    }
}

void CurveCell::BeginEdit(const Text& label) noexcept {
    writeFailed_ = false;
    String title(allocator_);
    if (auto resolved = view_->ResolveDisplayText(label, title); !resolved) {
        // 이름 없이도 편집은 기록한다("Edit {이름}").
        title.Clear();
    }

    auto begun = handle_.BeginEdit(title.View());
    editing_ = begun && begun.Value().IsSuccess();
    if (!begun) {
        Log::Warning(LogEditorCurves, "The curve edit could not start ({Error})",
                     ErrorCodeName(begun.Error()));
    }
}

void CurveCell::EndEdit(bool applied) noexcept {
    if (editing_) {
        editing_ = false;
        auto ended = handle_.EndEdit(applied && !writeFailed_);
        // 끄는 동안 원본이 행을 다시 지었으면 이미 취소했다(WrongContext).
        if (!ended && ended.Error() != ErrorCode::WrongContext) {
            Log::Warning(LogEditorCurves, "The curve edit could not end ({Error})",
                         ErrorCodeName(ended.Error()));
        }
    }

    if (closing_) {
        return;
    }

    // 쓰지 못한 값을 화면에 남기지 않는다.
    if (auto reloaded = Reload(); !reloaded) {
        Log::Warning(LogEditorCurves, "The curve could not be read after an edit ({Error})",
                     ErrorCodeName(reloaded.Error()));
    }
}

void CurveCell::Write(usize part) noexcept {
    if (!editing_) {
        return;
    }

    struct Copy {
        const CurveCellPart& part;
        const TangentCurve& shown;
    };

    const Copy copy{.part = parts_[part], .shown = curves_[part].source->curve};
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
