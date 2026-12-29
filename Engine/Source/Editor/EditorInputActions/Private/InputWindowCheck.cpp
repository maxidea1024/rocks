#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "InputWindowCheck.h"

#include "EditorInputActionsLog.h"
#include "InputContextEditing.h"
#include "InputContextLayout.h"
#include "InputKeyBox.h"
#include "InputKeyListenButton.h"
#include "InputMappingRow.h"

#include <AssetDatabase/AssetIndex.h>
#include <AssetDatabase/AssetService.h>
#include <AssetDatabase/EditorPackageSet.h>
#include <AssetDatabase/LogicalPath.h>
#include <Core/Delegate.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <EditorBackend/AssetEditing/AssetOperationReport.h>
#include <EditorBackend/AssetEditing/EditorAssetSession.h>
#include <EditorBackend/Commands/CommandTypes.h>
#include <EditorBackend/Commands/EditCommands.h>
#include <EditorBackend/Documents/EditDocument.h>
#include <EditorFramework/Shell/PanelSelfCheckContext.h>
#include <Input/InputEvent.h>
#include <InputActions/Haptics/HapticEffectAsset.generated.h>
#include <InputActions/Haptics/HapticEffectAsset.h>
#include <InputActions/InputAction.generated.h>
#include <InputActions/InputAction.h>
#include <InputActions/InputContext.generated.h>
#include <InputActions/InputContext.h>
#include <Inspector/InspectorAssetEntryBox.h>
#include <Inspector/InspectorObjectEntryBox.h>
#include <Object/NativeClass.h>
#include <Object/ObjectRegistry.h>
#include <Object/PropertyPath.h>
#include <ToolElements/PropertyGrid/PropertyGrid.h>
#include <ToolElements/PropertyGrid/PropertyGridItem.h>
#include <ToolElements/PropertyGrid/PropertyGridSource.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Controls/Button.h>
#include <UiFramework/Controls/ComboButton.h>
#include <UiFramework/Layout/Frame.h>

namespace rocks::editor {

namespace {

constexpr StringView FirstActionPath = "/Game/SelfTest/IA_SelfTest";
constexpr StringView SecondActionPath = "/Game/SelfTest/IA_SelfTestFire";

constexpr StringView ActionCapture = "InputActionRules.ppm";
constexpr StringView HapticCapture = "HapticEffectChannel.ppm";
constexpr StringView MappingsCapture = "InputContextMappings.ppm";
constexpr StringView DragCapture = "InputContextDrag.ppm";
constexpr StringView KeyMenuCapture = "InputContextKeyMenu.ppm";
constexpr StringView ListenCapture = "InputContextListening.ppm";
constexpr StringView ChordCapture = "InputContextChord.ppm";

constexpr float HoldSeconds = 0.5f;
constexpr float RumbleSeconds = 0.4f;
// 끌기는 이만큼 움직인 뒤에 시작한다(끌기 시작 거리보다 넉넉하다).
constexpr float DragStartDistance = 24.0f;
// 놓을 줄 안의 자리다(높이 비율).
constexpr float UpperPart = 0.2f;
constexpr float LowerPart = 0.8f;

// root 아래에서 test를 지나는 첫 T다(자기부터 깊이 우선). 없으면 null이다.
template <class T, class Test>
T* FindBelow(ui::Element* root, const Test& test) noexcept {
    if (root == nullptr) {
        return nullptr;
    }

    if (T* self = ui::ElementCast<T>(root); self != nullptr && test(*self)) {
        return self;
    }

    for (usize index = 0; index < root->ChildCount(); ++index) {
        if (T* found = FindBelow<T>(root->ChildAt(index), test)) {
            return found;
        }
    }

    return nullptr;
}

template <class T>
T* FindFirst(ui::Element* root) noexcept {
    return FindBelow<T>(root, [](const T&) noexcept { return true; });
}

// key와 그 아래에서 필드 이름이 field인 첫 줄이다(깊이 우선). 없으면 0이다.
uint64 FindField(ui::PropertyGridSource& source, uint64 key, StringView field) noexcept {
    ui::PropertyGridItem item;
    if (source.Describe(key, item) && item.internalName == field) {
        return key;
    }

    for (uint32 index = 0; index < source.ChildCount(key); ++index) {
        if (const uint64 found = FindField(source, source.ChildKey(key, index), field)) {
            return found;
        }
    }

    return 0;
}

// 창의 객체에서 field 하나를 change로 고친다.
template <class T, class Change>
bool EditObject(const InputWindowCheckArgs& args, StringView field, const Change& change) noexcept {
    ObjectRegistry& registry = args.assets->Packages().Registry();
    const ObjectAccessContext access = args.assets->Packages().Access();
    PropertyPathBuffer path;
    if (!ParsePropertyPath(registry, access, args.object, field, path)) {
        return false;
    }

    const auto apply = [&](ObjectHandle object) noexcept -> Result<bool> {
        auto borrowed = registry.ResolveForWrite<T>(access, object);
        auto value = borrowed ? borrowed.Value().Get() : Result<T*>::Failure(borrowed.Error());
        if (!value) {
            return Result<bool>::Failure(value.Error());
        }

        const Result<void> changed = change(*value.Value());
        return changed ? Result<bool>::Success(true) : Result<bool>::Failure(changed.Error());
    };
    const Guid fields[] = {path.View().steps[0].fieldId};
    CommandHeader header;
    header.document = args.document->Id();
    return args.commands
        ->EditFields(header, Span<const ObjectHandle>(&args.object, 1), fields,
                     Delegate<Result<bool>(ObjectHandle, uint32)>::CreateLambda(
                         [&apply](ObjectHandle object, uint32) noexcept { return apply(object); }),
                     "Self Test")
        .IsSuccess();
}

} // namespace

InputWindowCheck::InputWindowCheck(ui::Element& content, const InputWindowCheckArgs& args,
                                   const PanelSelfCheckContext& context) noexcept
    : content_(content), args_(args), context_(context) {
}

bool InputWindowCheck::Run() noexcept {
    if (!context_.scratchProject || !context_.capture.IsBound() || !context_.drawFrames.IsBound()) {
        return true;
    }

    ObjectRegistry& registry = args_.assets->Packages().Registry();
    const ObjectAccessContext access = args_.assets->Packages().Access();
    if (args_.layout != nullptr) {
        CheckContext();
    } else if (registry.Resolve<input::InputAction>(access, args_.object)) {
        CheckAction();
    } else {
        CheckHaptic();
    }

    return passed_;
}

bool InputWindowCheck::Expect(bool condition, StringView what) noexcept {
    if (!condition) {
        Log::Error(LogEditorInputActions, "Input asset window self check failed: {Check}", what);
        passed_ = false;
    }

    return condition;
}

bool InputWindowCheck::Draw() noexcept {
    return context_.drawFrames.Execute();
}

void InputWindowCheck::Capture(StringView fileName) noexcept {
    (void)Expect(context_.capture.Execute(fileName), "the window can be captured");
}

void InputWindowCheck::ExpandAll() noexcept {
    auto* grid = FindFirst<ui::PropertyGrid>(&content_);
    (void)Expect(grid != nullptr && grid->ExpandAll() && Draw(), "the rows can be expanded");
}

template <class Box>
bool InputWindowCheck::ShowsBox(StringView field) noexcept {
    auto* grid = FindFirst<ui::PropertyGrid>(&content_);
    uint64 key = 0;
    for (uint32 index = 0; grid != nullptr && key == 0 && index < grid->Source().RootCount();
         ++index) {
        key = FindField(grid->Source(), grid->Source().RootKey(index), field);
    }

    // 강조 표시는 화면에 남기지 않는다.
    return key != 0 && grid->HighlightItem(key) && Draw() && grid->HighlightItem(0) && Draw() &&
           FindFirst<Box>(grid->RowElement(key)) != nullptr;
}

void InputWindowCheck::CheckAction() noexcept {
    const bool edited =
        EditObject<input::InputAction>(args_, "settings", [](input::InputAction& action) noexcept {
            input::InputTrigger trigger;
            trigger.type = input::InputTriggerType::Hold;
            trigger.holdTime = HoldSeconds;
            input::InputModifier modifier(action.settings.modifiers.GetAllocator());
            modifier.kind = input::InputModifierKind::ResponseCurveUser;
            const Result<void> added = action.settings.triggers.TryPushBack(trigger);
            return added ? action.settings.modifiers.TryPushBack(Move(modifier))
                         : Result<void>::Failure(added.Error());
        });
    if (!Expect(edited && Draw(), "the action gets a trigger and a modifier")) {
        return;
    }

    ExpandAll();
    (void)Expect(ShowsBox<InspectorObjectEntryBox>("responseX") &&
                     ShowsBox<InspectorObjectEntryBox>("responseY") &&
                     ShowsBox<InspectorObjectEntryBox>("responseZ"),
                 "the response curve modifier shows a curve asset box for each axis");
    Capture(ActionCapture);
}

void InputWindowCheck::CheckHaptic() noexcept {
    const bool edited = EditObject<input::HapticEffectAsset>(
        args_, "effect", [](input::HapticEffectAsset& asset) noexcept {
            input::HapticChannel channel(asset.effect.channels.GetAllocator());
            auto start = channel.curve.TryAddKey(0.0f, 1.0f);
            auto end = channel.curve.TryAddKey(RumbleSeconds, 0.0f);
            if (!start || !end) {
                return Result<void>::Failure(start ? end.Error() : start.Error());
            }

            return asset.effect.channels.TryPushBack(Move(channel));
        });
    if (!Expect(edited && Draw(), "the haptic effect gets a channel")) {
        return;
    }

    ExpandAll();
    (void)Expect(ShowsBox<InspectorObjectEntryBox>("curve"),
                 "the haptic channel shows its curve asset box");
    Capture(HapticCapture);
}

void InputWindowCheck::CheckContext() noexcept {
    const AssetId first = FindOrMakeAction(FirstActionPath);
    const AssetId second = FindOrMakeAction(SecondActionPath);
    if (!Expect(!first.IsNull() && !second.IsNull(), "the actions of the mappings exist") ||
        !Expect(FillContext(first, second) && Draw(), "the mappings can be added")) {
        return;
    }

    (void)Expect(FindKeyBox(0, first_) != nullptr && FindKeyBox(1, first_) != nullptr &&
                     FindKeyBox(0, second_) != nullptr,
                 "each mapping shows its key");
    Capture(MappingsCapture);
    CheckKeyDrag();
    CheckGroupDrag();
    CheckKeyMenu();
    CheckListening();
    CheckRemove();
    CheckChord();
}

bool InputWindowCheck::FillContext(AssetId first, AssetId second) noexcept {
    first_ = first.value;
    second_ = second.value;
    InputContextLayout& layout = *args_.layout;
    layout.AddMapping(BaseInputMappings, {});
    layout.ChangeAction(BaseInputMappings, {}, first);
    layout.AddMapping(BaseInputMappings, first_);
    layout.AddMapping(BaseInputMappings, {});
    layout.ChangeAction(BaseInputMappings, {}, second);
    layout.ChangeKey(BaseInputMappings, 0, input::InputKey::FromKey(input::Key::W));
    layout.ChangeKey(BaseInputMappings, 1,
                     input::InputKey::FromGamepadAxis(input::GamepadAxisKey::LeftY));
    layout.ChangeKey(BaseInputMappings, 2,
                     input::InputKey::FromMouseButton(input::MouseButton::Left));
    layout.AddProfile();
    layout.AddMapping(0, {});
    layout.ChangeAction(0, {}, first);
    // CheckChord가 볼 액션 칸이다.
    const bool hasChord =
        EditObject<input::InputContext>(args_, "data", [this](input::InputContext& value) noexcept {
            if (value.data.bindings.Size() != 3) {
                return Result<void>::Failure(ErrorCode::NotReady);
            }

            input::InputTrigger trigger;
            trigger.type = input::InputTriggerType::ChordAction;
            trigger.chordActionId = first_;
            return value.data.bindings[2].triggers.TryPushBack(trigger);
        });
    const auto bindings = Bindings();
    return hasChord && bindings.Size() == 3 && bindings[0].action == first_ &&
           bindings[1].action == first_ && bindings[2].action == second_;
}

void InputWindowCheck::CheckKeyDrag() noexcept {
    const InputMappingRow* moved = FindRow(false, 0, first_);
    const InputMappingRow* onto = FindRow(false, 1, first_);
    const bool dragged =
        moved != nullptr && onto != nullptr && Drag(*moved, *onto, true, DragCapture);
    (void)Expect(dragged && Bindings().Size() == 3 &&
                     KeyIs(0, input::InputKey::FromGamepadAxis(input::GamepadAxisKey::LeftY)) &&
                     KeyIs(1, input::InputKey::FromKey(input::Key::W)),
                 "dragging a mapping below the next one moves it");
}

void InputWindowCheck::CheckGroupDrag() noexcept {
    const InputMappingRow* moved = FindRow(true, 1, second_);
    const InputMappingRow* onto = FindRow(true, 0, first_);
    const bool dragged = moved != nullptr && onto != nullptr && Drag(*moved, *onto, false, {});
    (void)Expect(dragged && Bindings().Size() == 3 && Bindings()[0].action == second_,
                 "dragging an action above the first one moves its mappings");
}

void InputWindowCheck::CheckKeyMenu() noexcept {
    InputKeyBox* box = FindKeyBox(0, second_);
    ui::ComboButton* combo = box != nullptr ? box->Combo() : nullptr;
    const bool opened = combo != nullptr && Click(*combo) && combo->IsOpen();
    if (Expect(opened && box->Picker() != nullptr, "clicking a key opens the key list")) {
        Capture(KeyMenuCapture);
    }

    if (combo != nullptr) {
        combo->Close();
        (void)Expect(Draw() && !combo->IsOpen(), "the key list closes");
    }
}

void InputWindowCheck::CheckListening() noexcept {
    InputKeyBox* box = FindKeyBox(0, second_);
    InputKeyListenButton* listen = box != nullptr ? box->ListenButton() : nullptr;
    ui::Application* app = ui::Application::Find(content_);
    if (!Expect(app != nullptr && listen != nullptr && Click(*listen) && listen->IsListening(),
                "clicking the key icon listens for a key")) {
        return;
    }

    Capture(ListenCapture);
    const bool routed = app->RouteKey(0, input::InputEvent::KeyDown(input::Key::E)).IsOk() &&
                        app->RouteKey(0, input::InputEvent::KeyUp(input::Key::E)).IsOk();
    (void)Expect(routed && Draw() && KeyIs(0, input::InputKey::FromKey(input::Key::E)),
                 "the pressed key becomes the key of the mapping");
    // 다음 검사의 누름이 키로 들리지 않게 한다. 줄이 다시 지어졌을 수 있어 다시 찾는다.
    box = FindKeyBox(0, second_);
    listen = box != nullptr ? box->ListenButton() : nullptr;
    if (listen != nullptr && listen->IsListening()) {
        listen->StopListening();
    }
}

void InputWindowCheck::CheckRemove() noexcept {
    const InputMappingRow* row = FindRow(false, 0, second_);
    const bool clicked = row != nullptr && row->RemoveButton() && Click(*row->RemoveButton());
    (void)Expect(clicked && Bindings().Size() == 2 && FindRow(true, 0, second_) == nullptr,
                 "removing the only mapping removes its action");
    CommandHeader header;
    header.document = args_.document->Id();
    (void)Expect(clicked && args_.commands->Undo(header).IsSuccess() && Draw() &&
                     Bindings().Size() == 3 && FindRow(true, 0, second_) != nullptr,
                 "undo brings the mapping back");
}

void InputWindowCheck::CheckChord() noexcept {
    ExpandAll();
    (void)Expect(ShowsBox<InspectorAssetEntryBox>("chordActionId"),
                 "the chord trigger shows its action asset box");
    Capture(ChordCapture);
}

AssetId InputWindowCheck::FindOrMakeAction(StringView path) noexcept {
    auto logical = ParseLogicalPath(*args_.allocator, path);
    if (!logical) {
        return {};
    }

    if (auto found = args_.assets->Service().Index().FindByPath(logical.Value())) {
        return found.Value()->id;
    }

    AssetOperationReport report(*args_.allocator);
    return args_.assets->CreateAsset(path, ObjectTypeIdOf<input::InputAction>(), {}, report)
               ? report.id
               : AssetId{};
}

Span<const input::InputBinding> InputWindowCheck::Bindings() const noexcept {
    auto borrowed = args_.assets->Packages().Registry().Resolve<input::InputContext>(
        args_.assets->Packages().Access(), args_.object);
    auto value =
        borrowed ? borrowed.Value().Get() : Result<input::InputContext*>::Failure(borrowed.Error());
    return value ? value.Value()->data.bindings.View() : Span<const input::InputBinding>();
}

bool InputWindowCheck::KeyIs(uint32 index, input::InputKey key) const noexcept {
    const auto bindings = Bindings();
    return index < bindings.Size() && bindings[index].key.View() == input::InputKeyName(key);
}

InputMappingRow* InputWindowCheck::FindRow(bool isGroup, uint32 position,
                                           const Guid& action) const noexcept {
    return FindBelow<InputMappingRow>(&content_, [&](const InputMappingRow& row) noexcept {
        const InputMappingRowPlace& place = row.Place();
        return place.list == BaseInputMappings && place.isGroup == isGroup &&
               place.position == position && place.action == action;
    });
}

InputKeyBox* InputWindowCheck::FindKeyBox(uint32 position, const Guid& action) const noexcept {
    return FindFirst<InputKeyBox>(FindRow(false, position, action));
}

bool InputWindowCheck::Route(ui::PointerEventType type, Vec2 at) noexcept {
    ui::Application* app = ui::Application::Find(content_);
    ui::PointerEvent event{type, at};
    event.button = input::MouseButton::Left;
    return app != nullptr && app->RoutePointer(event).IsOk();
}

bool InputWindowCheck::Click(const ui::Element& element) noexcept {
    const auto bounds = element.GetGeometry().WindowBounds();
    if (!bounds) {
        return false;
    }

    const Vec2 center = bounds.Value().Center();
    return Route(ui::PointerEventType::Move, center) && Route(ui::PointerEventType::Down, center) &&
           Route(ui::PointerEventType::Up, center) && Draw();
}

bool InputWindowCheck::Drag(const InputMappingRow& moved, const InputMappingRow& onto, bool isBelow,
                            StringView fileName) noexcept {
    const auto handle = moved.Handle()->GetGeometry().WindowBounds();
    const auto target = onto.GetGeometry().WindowBounds();
    if (!handle || !target) {
        return false;
    }

    const Vec2 from = handle.Value().Center();
    const Box2<float>& box = target.Value();
    const float part = isBelow ? LowerPart : UpperPart;
    const Vec2 to{box.Center().x, box.min.y + (box.max.y - box.min.y) * part};
    // 끌기를 시작한 프레임에는 놓을 곳을 찾지 못한다(UiToolkit 29.3절). 그린 뒤에 옮긴다.
    bool routed = Route(ui::PointerEventType::Move, from) &&
                  Route(ui::PointerEventType::Down, from) &&
                  Route(ui::PointerEventType::Move, from + Vec2{DragStartDistance, 0.0f}) &&
                  Draw() && Route(ui::PointerEventType::Move, to);
    if (routed && !fileName.IsEmpty()) {
        Capture(fileName);
    }

    // 놓지 못한 끌기가 남지 않게 늘 뗀다.
    routed = Route(ui::PointerEventType::Up, to) && routed;
    return Draw() && routed;
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
