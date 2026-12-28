#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "CurveRow.h"

#include "EditorCurvesLog.h"
#include "ExternalCurve.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Move.h>

namespace rocks::editor {

namespace {

constexpr StringView CurveRowKind = "Curve";

} // namespace

CurveRow::CurveRow(Allocator& allocator, const InspectorUiContext& ui,
                   SharedPtr<CurveBinding> binding) noexcept
    : ui_(ui), binding_(Move(binding)), window_(allocator, binding_) {
    binding_->onOpen = Delegate<void(const ui::Element&, Vec2)>::CreateLambda(
        [this](const ui::Element& element, Vec2 at) noexcept { Open(element, at); });
}

CurveRow::~CurveRow() noexcept {
    // 창의 화면이 끌고 있던 편집은 원본이 이미 취소했다. 끊은 뒤에 닫아야 다시 읽지 않는다.
    binding_->Detach();
    window_.Close();
}

Result<CurveRow*> CurveRow::FindOrMake(const InspectorValueArgs& args) noexcept {
    using Row = Result<CurveRow*>;
    if (InspectorRowCompanion* companion = args.handle.Companion(); companion != nullptr) {
        return companion->Kind() == CurveRowKind ? Row::Success(static_cast<CurveRow*>(companion))
                                                 : Row::Failure(ErrorCode::AlreadyExists);
    }

    auto binding = SharedPtr<CurveBinding>::TryMake(args.allocator, args.allocator,
                                                    CurveCellParts(args.handle.Type().type));
    if (!binding) {
        return Row::Failure(binding.Error());
    }

    if (auto made = binding.Value()->Initialize(); !made) {
        return Row::Failure(made.Error());
    }

    auto row =
        UniquePtr<CurveRow>::TryMake(args.allocator, args.allocator, args.ui, binding.Value());
    if (!row) {
        return Row::Failure(row.Error());
    }

    CurveRow* const shown = row.Value().Get();
    auto set = args.handle.SetCompanion(Move(row.Value()));
    return set ? Row::Success(shown) : Row::Failure(set.Error());
}

StringView CurveRow::Kind() const noexcept {
    return CurveRowKind;
}

Result<void> CurveRow::Refresh(const InspectorValueArgs& args) noexcept {
    auto shown = binding_->Show(args);
    if (binding_->Display() != CurveDisplay::Internal) {
        window_.Close();
    }

    return shown;
}

void CurveRow::Open(const ui::Element& element, Vec2 at) noexcept {
    if (binding_->Display() == CurveDisplay::External) {
        auto edited = binding_->Handle().Child(ExternalCurveMember).EditAsset();
        if (!edited) {
            Log::Warning(LogEditorCurves, "The external curve could not be opened ({Error})",
                         ErrorCodeName(edited.Error()));
        }

        return;
    }

    if (binding_->Display() != CurveDisplay::Internal) {
        return;
    }

    if (auto opened = window_.Open(element, at, ui_); !opened) {
        Log::Warning(LogEditorCurves, "The curve window could not open ({Error})",
                     ErrorCodeName(opened.Error()));
    }
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
