#include <Inspector/InspectorSinglePropertyView.h>

#include "InspectorLog.h"
#include "InspectorSource.h"

#include <Core/Diagnostics/Log.h>
#include <EditorBackend/Documents/EditDocument.h>
#include <ToolElements/Controls/ResetToDefaultButton.h>
#include <ToolElements/PropertyGrid/PropertyGridItem.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Application/UiTimer.h>
#include <UiFramework/Layout/HorizontalStack.h>
#include <UiFramework/Text/PlainLabel.h>
#include <UiFramework/Text/TextLabel.h>

namespace rocks::editor {

namespace {

// 줄 칸 여백이다(UE SSingleProperty — 이름·값 칸 좌우 4, 되돌리기 화살표 사방 2).
constexpr float SinglePropertyCellPadding = 4.0f;
constexpr float SinglePropertyResetPadding = 2.0f;
// 키보드 초점을 보는 사용자다(편집기는 사용자 하나).
constexpr uint32 SinglePropertyFocusUser = 0;

} // namespace

InspectorSinglePropertyView::InspectorSinglePropertyView(Allocator& allocator,
                                                         SharedPtr<ui::TextShaper> shaper,
                                                         ui::Platform platform) noexcept
    : Element(allocator), allocator_(allocator), shaper_(Move(shaper)), platform_(platform),
      field_(allocator), text_(allocator) {
}

InspectorSinglePropertyView::~InspectorSinglePropertyView() noexcept {
    frameTimer_.Reset();
    if (watched_ != nullptr) {
        watched_->RemoveListener(*this);
    }

    // 값 칸은 원본보다 먼저 떼어 낸다(값 칸 콜백이 원본을 가리킨다).
    ClearRow();
    if (source_) {
        source_->ClearTargets();
    }
}

Result<void>
InspectorSinglePropertyView::Initialize(const InspectorSinglePropertyArgs& args) noexcept {
    if (initialized_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    if (!shaper_ || args.editors == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto source = UniquePtr<InspectorSource>::TryMake(allocator_, allocator_);
    if (!source) {
        return Result<void>::Failure(source.Error());
    }

    source_ = Move(source.Value());
    source_->SetValueEditors(args.editors, InspectorUiContext{.shaper = shaper_,
                                                              .platform = platform_,
                                                              .fontSize = InspectorValueFontSize});
    source_->SetPlatform(platform_);
    source_->SetPreferences(args.preferences);
    source_->SetEditGate(args.editGate);
    nameOverride_ = args.name.Clone();
    namePlacement_ = args.namePlacement;
    showReset_ = args.showReset;
    initialized_ = true;
    return Result<void>::Success();
}

Result<void>
InspectorSinglePropertyView::SetObject(const InspectorSinglePropertyTarget& target) noexcept {
    if (!initialized_) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    ClearRow();
    rereadPending_ = false;
    if (auto copied = field_.TryAssign(target.field); !copied) {
        source_->ClearTargets();
        Watch(nullptr);
        return copied;
    }

    // null 객체는 빈 보기다(UE SetObject(nullptr)).
    if (target.object.IsNull() || target.document == nullptr) {
        source_->ClearTargets();
        Watch(nullptr);
        return Result<void>::Success();
    }

    const ObjectHandle objects[] = {target.object};
    if (auto set = source_->SetTargets(
            {.document = target.document, .commands = target.commands, .objects = objects});
        !set) {
        source_->ClearTargets();
        Watch(nullptr);
        return set;
    }

    Watch(target.document);
    return Bind();
}

void InspectorSinglePropertyView::ForgetDocument() noexcept {
    // 문서는 이미 사라졌다 — 구독을 풀지 않는다.
    watched_ = nullptr;
    rereadPending_ = false;
    // 원본을 먼저 비운다 — 값 칸 소멸이 끌기 취소로 사라진 문서에 명령을 보내지 않게.
    if (source_) {
        source_->ForgetDocument();
    }

    ClearRow();
}

bool InspectorSinglePropertyView::HasValidProperty() const noexcept {
    return key_ != 0;
}

FieldHandle InspectorSinglePropertyView::Handle() noexcept {
    return source_ && key_ != 0 ? source_->Handle(key_) : FieldHandle{};
}

void InspectorSinglePropertyView::SetOnValueChanged(Delegate<void()>&& callback) noexcept {
    valueChanged_ = Move(callback);
}

void InspectorSinglePropertyView::FlushPending() noexcept {
    if (rereadPending_) {
        Reread();
    }
}

ui::TextLabel* InspectorSinglePropertyView::NameLabel() const noexcept {
    return name_.Get();
}

ui::Element* InspectorSinglePropertyView::ValueElement() const noexcept {
    return value_.Get();
}

ui::ResetToDefaultButton* InspectorSinglePropertyView::ResetButton() const noexcept {
    return reset_.Get();
}

Result<void> InspectorSinglePropertyView::Bind() noexcept {
    ClearRow();
    const uint64 key = source_->FindTopFieldRow(field_.View());
    if (key == 0) {
        return Result<void>::Success();
    }

    ui::PropertyGridItem item;
    if (!source_->Describe(key, item)) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    auto row = SharedPtr<ui::HorizontalStack>::TryMake(allocator_, allocator_);
    if (!row) {
        return Result<void>::Failure(row.Error());
    }

    auto value = source_->MakeValueElement(item, allocator_);
    if (!value) {
        return Result<void>::Failure(value.Error());
    }

    SharedPtr<ui::TextLabel> name;
    if (namePlacement_ != InspectorPropertyNamePlacement::Hidden) {
        // 덮어쓰기가 없으면 행 표시 이름 Text다(Docs/Design/Localization 6.2절 "LZ5a3 구현
        // 규칙" — 언어를 바꾸면 다시 푼다).
        auto made = ui::MakePlainLabel(allocator_, shaper_,
                                       nameOverride_.IsEmpty() ? item.displayName.text.Clone()
                                                               : nameOverride_.Clone(),
                                       InspectorValueFontSize);
        if (!made) {
            return Result<void>::Failure(made.Error());
        }

        name = made.Value();
        name->SetColor(ui::ColorRef::FromTheme(ui::ThemeSlot::Foreground));
    }

    SharedPtr<ui::ResetToDefaultButton> reset;
    if (showReset_) {
        auto made = SharedPtr<ui::ResetToDefaultButton>::TryMake(allocator_, allocator_, shaper_);
        if (!made) {
            return Result<void>::Failure(made.Error());
        }

        if (auto ready = made.Value()->Initialize(); !ready) {
            return ready;
        }

        reset = made.Value();
        InspectorSource* source = source_.Get();
        reset->SetOnReset(Delegate<void()>::CreateLambda(
            [source, key]() noexcept { source->OnResetToDefault(key); }));
    }

    const ui::StackSlot nameSlot{.rule = ui::StackSizeRule::Auto,
                                 .before = SinglePropertyCellPadding,
                                 .after = SinglePropertyCellPadding,
                                 .alignment = ui::StackAlignment::Center};
    Result<void> built = Result<void>::Success();
    if (name && namePlacement_ == InspectorPropertyNamePlacement::Left) {
        built = row.Value()->TryAddSlot(name, nameSlot);
    }

    if (built) {
        built = row.Value()->TryAddSlot(value.Value(),
                                        ui::StackSlot{.rule = ui::StackSizeRule::Fill,
                                                      .before = SinglePropertyCellPadding,
                                                      .after = SinglePropertyCellPadding,
                                                      .alignment = ui::StackAlignment::Center});
    }

    if (built && name && namePlacement_ == InspectorPropertyNamePlacement::Right) {
        built = row.Value()->TryAddSlot(name, nameSlot);
    }

    if (built && reset) {
        built =
            row.Value()->TryAddSlot(reset, ui::StackSlot{.rule = ui::StackSizeRule::Auto,
                                                         .before = SinglePropertyResetPadding,
                                                         .after = SinglePropertyResetPadding,
                                                         .crossBefore = SinglePropertyResetPadding,
                                                         .crossAfter = SinglePropertyResetPadding,
                                                         .alignment = ui::StackAlignment::Center});
    }

    if (built) {
        built = TryAddChild(row.Value());
    }

    if (!built) {
        return built;
    }

    row_ = row.Value();
    name_ = Move(name);
    value_ = value.Value();
    reset_ = Move(reset);
    key_ = key;
    ReadText(text_, hasText_);
    UpdateReset();
    InvalidateLayout();
    return Result<void>::Success();
}

void InspectorSinglePropertyView::ClearRow() noexcept {
    if (row_) {
        (void)RemoveChild(*row_);
        InvalidateLayout();
    }

    row_.Reset();
    name_.Reset();
    value_.Reset();
    reset_.Reset();
    key_ = 0;
    hasText_ = false;
}

void InspectorSinglePropertyView::UpdateReset() noexcept {
    if (!reset_ || key_ == 0) {
        return;
    }

    ui::PropertyGridItem item;
    reset_->SetDiffers(source_->Describe(key_, item) && item.differsFromDefault);
}

void InspectorSinglePropertyView::ReadText(String& out, bool& has) const noexcept {
    has = false;
    if (key_ == 0) {
        return;
    }

    auto read = source_->CopyText(key_, out);
    has = read.IsOk();
}

void InspectorSinglePropertyView::Watch(EditDocument* document) noexcept {
    if (document == watched_) {
        return;
    }

    if (watched_ != nullptr) {
        watched_->RemoveListener(*this);
        watched_ = nullptr;
    }

    if (document == nullptr) {
        return;
    }

    if (auto added = document->AddListener(*this); !added) {
        Log::Warning(LogInspector,
                     "The single property view could not watch the document; edits elsewhere "
                     "will show after the object changes ({Error})",
                     ErrorCodeName(added.Error()));
        return;
    }

    watched_ = document;
}

void InspectorSinglePropertyView::OnRevisionChanged(const EditDocument&, uint64) noexcept {
    if (!initialized_) {
        return;
    }

    rereadPending_ = true;
    auto started = StartFrameWork();
    if (started) {
        return;
    }

    // 화면 트리에 붙지 않았으면 합칠 프레임이 없다 — 바로 다시 읽는다.
    if (started.Error() != ErrorCode::NotReady) {
        Log::Warning(LogInspector,
                     "The single property view could not defer its reread; rereading now "
                     "({Error})",
                     ErrorCodeName(started.Error()));
    }

    Reread();
}

void InspectorSinglePropertyView::OnFocusWithinChanged(uint32 user, bool within) noexcept {
    Element::OnFocusWithinChanged(user, within);
    if (within || !initialized_ || !source_->HasSkippedCells()) {
        return;
    }

    // 초점을 옮기는 중이라 바로 다시 읽지 않는다. 프레임이 없으면 FlushPending이나 다음 revision이
    // 다시 읽는다.
    rereadPending_ = true;
    if (auto started = StartFrameWork(); !started && started.Error() != ErrorCode::NotReady) {
        Log::Warning(LogInspector, "The single property view could not defer its reread ({Error})",
                     ErrorCodeName(started.Error()));
    }
}

Result<void> InspectorSinglePropertyView::StartFrameWork() noexcept {
    if (frameTimer_) {
        return Result<void>::Success();
    }

    ui::Application* app = ui::Application::Find(*this);
    const SharedPtr<ui::Element> self = Parent() ? Parent()->FindChild(this) : SharedPtr<Element>{};
    if (app == nullptr || !self) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    auto timer = app->StartFrameTimer(
        self, Delegate<void(double)>::CreateLambda([this](double) noexcept { RunFrameWork(); }));
    if (!timer) {
        return Result<void>::Failure(timer.Error());
    }

    frameTimer_ = Move(timer.Value());
    return Result<void>::Success();
}

void InspectorSinglePropertyView::RunFrameWork() noexcept {
    if (rereadPending_) {
        Reread();
    }

    if (!rereadPending_) {
        frameTimer_.Reset();
    }
}

void InspectorSinglePropertyView::Reread() noexcept {
    // 자기 끌기 중이면 기다린다(끝난 뒤 revision에서 맞춘다).
    if (source_->DragKey() != 0) {
        rereadPending_ = false;
        return;
    }

    rereadPending_ = false;
    if (source_->Document() == nullptr) {
        return;
    }

    // 객체가 지워졌으면 빈 보기다(UE RemoveDeletedObjects → SetObject(nullptr)).
    if (source_->HasMissingTargets()) {
        ClearRow();
        source_->ClearTargets();
        Watch(nullptr);
        return;
    }

    source_->ReadValues();
    if (source_->StructureChanged()) {
        // 행 모양이 바뀌었다(Optional set·Instanced 형 등) — 다시 짓는다.
        if (auto rebuilt = source_->Rebuild(); !rebuilt) {
            Log::Warning(LogInspector, "The single property view could not rebuild ({Error})",
                         ErrorCodeName(rebuilt.Error()));
        }

        const bool had = hasText_;
        String before(allocator_);
        (void)before.TryAssign(text_.View());
        if (auto bound = Bind(); !bound) {
            Log::Warning(LogInspector,
                         "The single property view could not rebuild its row ({Error})",
                         ErrorCodeName(bound.Error()));
        }

        if (had != hasText_ || before.View() != text_.View()) {
            valueChanged_.ExecuteIfBound();
        }

        return;
    }

    source_->SyncCells(FocusedElement());
    UpdateReset();
    String now(allocator_);
    bool has = false;
    ReadText(now, has);
    // 글자를 읽지 못하는 행(섞임·읽기 실패)은 바뀜을 견줄 수 없어 revision마다 알린다.
    const bool changed = !has || !hasText_ || now.View() != text_.View();
    if (has) {
        if (auto kept = text_.TryAssign(now.View()); !kept) {
            Log::Warning(LogInspector,
                         "The single property view could not keep its value text ({Error})",
                         ErrorCodeName(kept.Error()));
            has = false;
        }
    }

    hasText_ = has;
    if (changed && key_ != 0) {
        valueChanged_.ExecuteIfBound();
    }
}

const ui::Element* InspectorSinglePropertyView::FocusedElement() const noexcept {
    const ui::Application* app = ui::Application::Find(*this);
    return app != nullptr ? app->GetFocus(SinglePropertyFocusUser).Get() : nullptr;
}

Vec2 InspectorSinglePropertyView::ComputeDesiredSize(float) const noexcept {
    return row_ ? row_->GetDesiredSize() : Vec2{};
}

Result<void> InspectorSinglePropertyView::Arrange(const ui::Geometry& geometry) noexcept {
    SetGeometry(geometry);
    if (!row_) {
        return Result<void>::Success();
    }

    return row_->ArrangeIfNeeded(geometry.MakeChild(geometry.size, {1, 0, 0, 1, 0, 0}, {}, {}));
}

} // namespace rocks::editor
