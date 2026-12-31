#include <PlatformWindowTestFixtures/AccessibilityClient.h>

#include "Win64AccessibilityEvents.h"

#include <Base/InitializerList.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <Platform/Sync.h>
#include <Platform/Thread.h>
#include <Platform/Win64/ComRef.h>
#include <Platform/Win64/WideString.h>

#include <Platform/Win64/WindowsHeadersBegin.h>

#include <Windows.h>
#include <UIAutomation.h>
#include <objbase.h>

#include <Platform/Win64/WindowsHeadersEnd.h>

namespace rocks::platform::testing {

namespace {

using windows::ComRef;

constexpr LogCategory LogAccessibilityClient{"PlatformWindow.AccessibilityClient"};

// OS 호출과 이벤트를 기다리는 한도다. 부하가 큰 기계에서도 시험이 시간으로 갈리지 않게 넉넉히 둔다.
constexpr uint32 ClientTimeoutMs = 60'000;
// 창 스레드가 한 번에 쉬는 시간이다. 메시지나 요청이 오면 바로 깬다.
constexpr uint32 FrameWaitMs = 10;
constexpr StringView ClientFrameworkName = "Rocks";

// 요소를 읽을 때 한 번에 받아 오는 속성이다.
constexpr PROPERTYID CachedProperties[] = {
    UIA_ControlTypePropertyId,
    UIA_NamePropertyId,
    UIA_HelpTextPropertyId,
    UIA_ClassNamePropertyId,
    UIA_FrameworkIdPropertyId,
    UIA_BoundingRectanglePropertyId,
    UIA_IsEnabledPropertyId,
    UIA_IsKeyboardFocusablePropertyId,
    UIA_HasKeyboardFocusPropertyId,
    UIA_IsOffscreenPropertyId,
    UIA_IsPasswordPropertyId,
    UIA_IsDialogPropertyId,
    UIA_LevelPropertyId,
    UIA_PositionInSetPropertyId,
    UIA_SizeOfSetPropertyId,
    UIA_IsInvokePatternAvailablePropertyId,
    UIA_IsTogglePatternAvailablePropertyId,
    UIA_IsExpandCollapsePatternAvailablePropertyId,
    UIA_IsValuePatternAvailablePropertyId,
    UIA_IsRangeValuePatternAvailablePropertyId,
    UIA_IsSelectionPatternAvailablePropertyId,
    UIA_IsSelectionItemPatternAvailablePropertyId,
    UIA_IsScrollItemPatternAvailablePropertyId,
    UIA_ToggleToggleStatePropertyId,
    UIA_ExpandCollapseExpandCollapseStatePropertyId,
    UIA_ValueValuePropertyId,
    UIA_ValueIsReadOnlyPropertyId,
    UIA_RangeValueValuePropertyId,
    UIA_RangeValueIsReadOnlyPropertyId,
    UIA_RangeValueMinimumPropertyId,
    UIA_RangeValueMaximumPropertyId,
    UIA_RangeValueSmallChangePropertyId,
    UIA_SelectionCanSelectMultiplePropertyId,
    UIA_SelectionItemIsSelectedPropertyId,
};

struct RoleOfControlType {
    CONTROLTYPEID type;
    AccessibilityRole role;
};

// OS 종류를 역할로 되돌리는 대응이다. RadioGroup은 OS에서 Group과 같아 Group으로 읽힌다.
constexpr RoleOfControlType ControlTypeRoles[] = {
    {UIA_WindowControlTypeId, AccessibilityRole::Window},
    {UIA_GroupControlTypeId, AccessibilityRole::Group},
    {UIA_TextControlTypeId, AccessibilityRole::Text},
    {UIA_ButtonControlTypeId, AccessibilityRole::Button},
    {UIA_CheckBoxControlTypeId, AccessibilityRole::CheckBox},
    {UIA_RadioButtonControlTypeId, AccessibilityRole::RadioButton},
    {UIA_HyperlinkControlTypeId, AccessibilityRole::Link},
    {UIA_SliderControlTypeId, AccessibilityRole::Slider},
    {UIA_SpinnerControlTypeId, AccessibilityRole::SpinBox},
    {UIA_ProgressBarControlTypeId, AccessibilityRole::ProgressBar},
    {UIA_ScrollBarControlTypeId, AccessibilityRole::ScrollBar},
    {UIA_EditControlTypeId, AccessibilityRole::TextEdit},
    {UIA_ComboBoxControlTypeId, AccessibilityRole::ComboBox},
    {UIA_ImageControlTypeId, AccessibilityRole::Image},
    {UIA_ListControlTypeId, AccessibilityRole::List},
    {UIA_ListItemControlTypeId, AccessibilityRole::ListItem},
    {UIA_TreeControlTypeId, AccessibilityRole::Tree},
    {UIA_TreeItemControlTypeId, AccessibilityRole::TreeItem},
    {UIA_TabControlTypeId, AccessibilityRole::TabList},
    {UIA_TabItemControlTypeId, AccessibilityRole::TabItem},
    {UIA_ToolBarControlTypeId, AccessibilityRole::Toolbar},
    {UIA_MenuControlTypeId, AccessibilityRole::Menu},
    {UIA_MenuItemControlTypeId, AccessibilityRole::MenuItem},
    {UIA_ToolTipControlTypeId, AccessibilityRole::ToolTip},
    {UIA_PaneControlTypeId, AccessibilityRole::Dialog},
    {UIA_SeparatorControlTypeId, AccessibilityRole::Separator},
};

// 읽은 값을 놓치지 않고 푸는 VARIANT다.
class PropertyValue {
public:
    PropertyValue(IUIAutomationElement* element, PROPERTYID property) noexcept {
        VariantInit(&value_);
        (void)element->GetCachedPropertyValueEx(property, TRUE, &value_);
    }

    ~PropertyValue() {
        VariantClear(&value_);
    }

    PropertyValue(const PropertyValue&) = delete;
    PropertyValue& operator=(const PropertyValue&) = delete;

    bool Flag() const noexcept {
        return value_.vt == VT_BOOL && value_.boolVal != VARIANT_FALSE;
    }

    int32 Integer() const noexcept {
        return value_.vt == VT_I4 ? static_cast<int32>(value_.lVal) : 0;
    }

    double Number() const noexcept {
        return value_.vt == VT_R8 ? value_.dblVal : 0.0;
    }

    bool CopyText(String& out) const noexcept {
        windows::Utf8String utf8;
        if (value_.vt != VT_BSTR || SysStringLen(value_.bstrVal) == 0) {
            return true;
        }

        return utf8.AssignWide(value_.bstrVal, SysStringLen(value_.bstrVal)) &&
               out.TryAssign(StringView(utf8.Value(), utf8.Bytes()));
    }

private:
    VARIANT value_;
};

bool Flag(IUIAutomationElement* element, PROPERTYID property) noexcept {
    return PropertyValue(element, property).Flag();
}

uint32 Count(IUIAutomationElement* element, PROPERTYID property) noexcept {
    return static_cast<uint32>(PropertyValue(element, property).Integer());
}

double Number(IUIAutomationElement* element, PROPERTYID property) noexcept {
    return PropertyValue(element, property).Number();
}

bool IsRocksElement(IUIAutomationElement* element) noexcept {
    BSTR framework = nullptr;
    windows::Utf8String utf8;
    const bool read = SUCCEEDED(element->get_CachedFrameworkId(&framework)) && framework &&
                      utf8.AssignWide(framework, SysStringLen(framework));
    SysFreeString(framework);
    return read && StringView(utf8.Value(), utf8.Bytes()) == ClientFrameworkName;
}

ErrorCode ErrorOf(HRESULT result) noexcept {
    switch (static_cast<uint32>(result)) {
    case UIA_E_ELEMENTNOTAVAILABLE:
        return ErrorCode::NotFound;
    case UIA_E_ELEMENTNOTENABLED:
        return ErrorCode::Busy;
    case UIA_E_INVALIDOPERATION:
    case UIA_E_NOTSUPPORTED:
        return ErrorCode::Unsupported;
    default:
        return ErrorCode::DependencyFailed;
    }
}

Result<void> ToResult(HRESULT result) noexcept {
    return SUCCEEDED(result) ? Result<void>::Success() : Result<void>::Failure(ErrorOf(result));
}

// 클라이언트를 만드는 구간을 프로세스에서 하나씩만 지나게 한다. 여러 스레드가 UI Automation을
// 동시에 처음 쓰면 OS의 CreateCacheRequest가 먼저 온 하나 말고는 E_FAIL을 돌려준다(엔진 없는
// 프로그램으로도 같다). 마지막 클라이언트와 MTA가 끝나면 OS가 다시 처음 상태로 돌아가므로, 한 번
// 준비해 두는 것으로는 부족하고 만들 때마다 잡아야 한다. 만든 뒤의 읽기와 동작은 잠그지 않는다.
constinit Mutex clientStartMutex;

class Win64AccessibilityClient final : public AccessibilityClient {
public:
    Win64AccessibilityClient(Allocator& allocator, HWND window) noexcept
        : allocator_(allocator), window_(window) {
    }

    ~Win64AccessibilityClient() {
        if (events_) {
            (void)automation_->RemoveAllEventHandlers();
            events_->Close();
        }
    }

    Win64AccessibilityClient(const Win64AccessibilityClient&) = delete;
    Win64AccessibilityClient& operator=(const Win64AccessibilityClient&) = delete;

    Result<void> Start() noexcept {
        LockGuard lock(clientStartMutex);
        HRESULT made = S_OK;
        StringView call;
        // 앞 호출이 실패했으면 부르지 않는다. call에는 마지막으로 부른 것이 남는다.
        const auto run = [&](StringView name, auto&& invoke) noexcept {
            if (SUCCEEDED(made)) {
                call = name;
                made = invoke();
            }
        };
        run("CoCreateInstance", [&]() noexcept {
            return CoCreateInstance(__uuidof(CUIAutomation8), nullptr, CLSCTX_INPROC_SERVER,
                                    IID_PPV_ARGS(automation_.Out()));
        });
        // 초점을 스스로 옮기지 않게 한다(시험이 창을 앞으로 가져오지 않는다).
        run("put_AutoSetFocus", [&]() noexcept { return automation_->put_AutoSetFocus(FALSE); });
        run("put_ConnectionTimeout",
            [&]() noexcept { return automation_->put_ConnectionTimeout(ClientTimeoutMs); });
        run("put_TransactionTimeout",
            [&]() noexcept { return automation_->put_TransactionTimeout(ClientTimeoutMs); });
        run("CreateCacheRequest",
            [&]() noexcept { return automation_->CreateCacheRequest(cache_.Out()); });
        for (const PROPERTYID property : CachedProperties) {
            run("AddProperty", [&]() noexcept { return cache_->AddProperty(property); });
        }

        run("get_RawViewWalker",
            [&]() noexcept { return automation_->get_RawViewWalker(walker_.Out()); });
        if (FAILED(made)) {
            // 부른 쪽은 DependencyFailed만 받으므로 OS가 준 까닭을 여기서 남긴다.
            Log::Error(LogAccessibilityClient,
                       "The UI Automation client failed to start in {Call} (HRESULT 0x{Result:x})",
                       call, static_cast<uint32>(made));
        }

        return ToResult(made);
    }

    Result<void> ReadTree(Array<AccessibilityNode>& nodes) noexcept override {
        ComRef<IUIAutomationElement> root;
        if (auto found = Root(root); !found) {
            return found;
        }

        return ReadBranch(root.Get(), IndexNone, nodes);
    }

    Result<AccessibilityNode> Read(StringView name) noexcept override {
        ComRef<IUIAutomationElement> element;
        if (auto found = Find(name, element); !found) {
            return Result<AccessibilityNode>::Failure(found.Error());
        }

        return ReadNode(element.Get());
    }

    Result<AccessibilityNode> ReadFocused() noexcept override {
        Array<AccessibilityNode> nodes(allocator_);
        if (auto read = ReadTree(nodes); !read) {
            return Result<AccessibilityNode>::Failure(read.Error());
        }

        for (AccessibilityNode& node : nodes) {
            if (node.focused) {
                return Result<AccessibilityNode>::Success(Move(node));
            }
        }

        return Result<AccessibilityNode>::Failure(ErrorCode::NotFound);
    }

    Result<void> ReadSelection(StringView list, Array<String>& names) noexcept override {
        ComRef<IUIAutomationElement> element;
        if (auto found = Find(list, element); !found) {
            return found;
        }

        ComRef<IUIAutomationSelectionPattern> pattern;
        ComRef<IUIAutomationElementArray> items;
        HRESULT read =
            element->GetCurrentPatternAs(UIA_SelectionPatternId, IID_PPV_ARGS(pattern.Out()));
        if (SUCCEEDED(read) && !pattern) {
            return Result<void>::Failure(ErrorCode::Unsupported);
        }

        read = SUCCEEDED(read) ? pattern->GetCurrentSelection(items.Out()) : read;
        int count = 0;
        read = SUCCEEDED(read) && items ? items->get_Length(&count) : read;
        for (int i = 0; SUCCEEDED(read) && i < count; ++i) {
            ComRef<IUIAutomationElement> item;
            ComRef<IUIAutomationElement> cached;
            read = items->GetElement(i, item.Out());
            read = SUCCEEDED(read) ? item->BuildUpdatedCache(cache_.Get(), cached.Out()) : read;
            if (FAILED(read)) {
                break;
            }

            String name(allocator_);
            if (!PropertyValue(cached.Get(), UIA_NamePropertyId).CopyText(name) ||
                !names.TryPushBack(Move(name))) {
                return Result<void>::Failure(ErrorCode::OutOfMemory);
            }
        }

        return ToResult(read);
    }

    Result<void> ReadText(StringView name, String& text) noexcept override {
        ComRef<IUIAutomationTextPattern2> pattern;
        if (auto found = FindText(name, pattern); !found) {
            return found;
        }

        ComRef<IUIAutomationTextRange> range;
        const HRESULT read = pattern->get_DocumentRange(range.Out());
        return FAILED(read) ? ToResult(read) : CopyText(range.Get(), text);
    }

    Result<void> ReadVisibleText(StringView name, String& text) noexcept override {
        ComRef<IUIAutomationTextPattern2> pattern;
        if (auto found = FindText(name, pattern); !found) {
            return found;
        }

        ComRef<IUIAutomationTextRangeArray> ranges;
        const HRESULT read = pattern->GetVisibleRanges(ranges.Out());
        return FAILED(read) ? ToResult(read) : CopyFirst(ranges.Get(), text);
    }

    Result<void> ReadSelectedText(StringView name, String& text) noexcept override {
        ComRef<IUIAutomationTextPattern2> pattern;
        if (auto found = FindText(name, pattern); !found) {
            return found;
        }

        ComRef<IUIAutomationTextRangeArray> ranges;
        const HRESULT read = pattern->GetSelection(ranges.Out());
        return FAILED(read) ? ToResult(read) : CopyFirst(ranges.Get(), text);
    }

    Result<void> ReadAtCaret(StringView name, AccessibilityTextUnit unit, int32 steps,
                             String& text) noexcept override {
        ComRef<IUIAutomationTextPattern2> pattern;
        if (auto found = FindText(name, pattern); !found) {
            return found;
        }

        BOOL active = FALSE;
        int moved = 0;
        ComRef<IUIAutomationTextRange> range;
        HRESULT read = pattern->GetCaretRange(&active, range.Out());
        read = SUCCEEDED(read) ? range->Move(ToTextUnit(unit), steps, &moved) : read;
        read = SUCCEEDED(read) ? range->ExpandToEnclosingUnit(ToTextUnit(unit)) : read;
        return FAILED(read) ? ToResult(read) : CopyText(range.Get(), text);
    }

    Result<void> ReadTextAt(StringView name, IntVec2 clientPoint, AccessibilityTextUnit unit,
                            String& text) noexcept override {
        ComRef<IUIAutomationTextPattern2> pattern;
        if (auto found = FindText(name, pattern); !found) {
            return found;
        }

        POINT point{clientPoint.x, clientPoint.y};
        ComRef<IUIAutomationTextRange> range;
        HRESULT read =
            ClientToScreen(window_, &point) ? pattern->RangeFromPoint(point, range.Out()) : E_FAIL;
        read = SUCCEEDED(read) ? range->ExpandToEnclosingUnit(ToTextUnit(unit)) : read;
        return FAILED(read) ? ToResult(read) : CopyText(range.Get(), text);
    }

    Result<void> ReadTextBounds(StringView name, StringView part,
                                Array<IntRect>& boxes) noexcept override {
        ComRef<IUIAutomationElement> element;
        if (auto found = Find(name, element); !found) {
            return found;
        }

        ComRef<IUIAutomationTextRange> range;
        SAFEARRAY* values = nullptr;
        RECT* rectangles = nullptr;
        int count = 0;
        HRESULT read = FindPart(element.Get(), part, range);
        read = SUCCEEDED(read) ? range->GetBoundingRectangles(&values) : read;
        read = SUCCEEDED(read)
                   ? automation_->SafeArrayToRectNativeArray(values, &rectangles, &count)
                   : read;
        POINT origin{0, 0};
        (void)ClientToScreen(window_, &origin);
        bool stored = true;
        for (int i = 0; SUCCEEDED(read) && i < count; ++i) {
            const RECT& box = rectangles[i];
            stored = stored && boxes.TryPushBack({{box.left - origin.x, box.top - origin.y},
                                                  {box.right - origin.x, box.bottom - origin.y}});
        }

        CoTaskMemFree(rectangles);
        SafeArrayDestroy(values);
        return stored ? ToResult(read) : Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    Result<void> Perform(StringView name, AccessibilityAction action, StringView text,
                         double number) noexcept override {
        ComRef<IUIAutomationElement> element;
        if (auto found = Find(name, element); !found) {
            return found;
        }

        return ToResult(PerformOn(element.Get(), action, text, number));
    }

    Result<void> Hold(StringView name) noexcept override {
        return Find(name, held_);
    }

    bool IsHeldAlive() noexcept override {
        // 지금 값을 물으면 사라진 요소는 UIA_E_ELEMENTNOTAVAILABLE이다.
        CONTROLTYPEID type = 0;
        return held_ && SUCCEEDED(held_->get_CurrentControlType(&type));
    }

    Result<void> Listen() noexcept override {
        ComRef<IUIAutomationElement> root;
        if (auto found = Root(root); !found) {
            return found;
        }

        events_.Attach(Win64AccessibilityEvents::Create(allocator_));
        if (!events_) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }

        HRESULT added = S_OK;
        for (const EVENTID event : {UIA_SelectionItem_ElementSelectedEventId, UIA_MenuOpenedEventId,
                                    UIA_ToolTipOpenedEventId, UIA_Text_TextChangedEventId,
                                    UIA_Text_TextSelectionChangedEventId}) {
            added = SUCCEEDED(added)
                        ? automation_->AddAutomationEventHandler(
                              event, root.Get(), TreeScope_Subtree, cache_.Get(), events_.Get())
                        : added;
        }

        PROPERTYID properties[] = {UIA_NamePropertyId,
                                   UIA_ValueValuePropertyId,
                                   UIA_RangeValueValuePropertyId,
                                   UIA_ToggleToggleStatePropertyId,
                                   UIA_ExpandCollapseExpandCollapseStatePropertyId,
                                   UIA_IsEnabledPropertyId};
        added = SUCCEEDED(added) ? automation_->AddPropertyChangedEventHandlerNativeArray(
                                       root.Get(), TreeScope_Subtree, cache_.Get(), events_.Get(),
                                       properties, static_cast<int>(ARRAYSIZE(properties)))
                                 : added;
        added = SUCCEEDED(added) ? automation_->AddStructureChangedEventHandler(
                                       root.Get(), TreeScope_Subtree, cache_.Get(), events_.Get())
                                 : added;
        added = SUCCEEDED(added)
                    ? automation_->AddFocusChangedEventHandler(cache_.Get(), events_.Get())
                    : added;
        ComRef<IUIAutomation5> notifications;
        added = SUCCEEDED(added) ? automation_.TryQueryAs(notifications) : added;
        added = SUCCEEDED(added) ? notifications->AddNotificationEventHandler(
                                       root.Get(), TreeScope_Subtree, cache_.Get(), events_.Get())
                                 : added;
        return ToResult(added);
    }

    Result<void> WaitForEvent(AccessibilityClientEvent event, StringView name) noexcept override {
        if (!events_) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        return events_->Wait(event, name, ClientTimeoutMs)
                   ? Result<void>::Success()
                   : Result<void>::Failure(ErrorCode::NotReady);
    }

private:
    Result<void> Root(ComRef<IUIAutomationElement>& root) noexcept {
        const HRESULT found =
            automation_->ElementFromHandleBuildCache(window_, cache_.Get(), root.Out());
        return root ? Result<void>::Success()
                    : Result<void>::Failure(FAILED(found) ? ErrorOf(found) : ErrorCode::NotFound);
    }

    // 이름이 같은 첫 요소를 앞선 순서로 찾는다.
    Result<void> Find(StringView name, ComRef<IUIAutomationElement>& out) noexcept {
        ComRef<IUIAutomationElement> root;
        if (auto found = Root(root); !found) {
            return found;
        }

        if (name.IsEmpty()) {
            out = Move(root);
            return Result<void>::Success();
        }

        windows::WideString wide;
        if (!wide.AssignUtf8(name.Data(), name.ByteCount())) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        VARIANT value;
        VariantInit(&value);
        value.vt = VT_BSTR;
        value.bstrVal = SysAllocStringLen(wide.Value(), static_cast<UINT>(wide.Units()));
        ComRef<IUIAutomationCondition> condition;
        HRESULT found = value.bstrVal ? automation_->CreatePropertyCondition(UIA_NamePropertyId,
                                                                             value, condition.Out())
                                      : E_OUTOFMEMORY;
        VariantClear(&value);
        found = SUCCEEDED(found) ? root->FindFirstBuildCache(TreeScope_Subtree, condition.Get(),
                                                             cache_.Get(), out.Out())
                                 : found;
        if (FAILED(found)) {
            return ToResult(found);
        }

        return out ? Result<void>::Success() : Result<void>::Failure(ErrorCode::NotFound);
    }

    Result<void> ReadBranch(IUIAutomationElement* element, usize parent,
                            Array<AccessibilityNode>& nodes) noexcept {
        auto node = ReadNode(element);
        if (!node) {
            return Result<void>::Failure(node.Error());
        }

        const usize index = nodes.Size();
        node.Value().parent = parent;
        if (auto added = nodes.TryPushBack(Move(node.Value())); !added) {
            return added;
        }

        ComRef<IUIAutomationElement> child;
        HRESULT read = walker_->GetFirstChildElementBuildCache(element, cache_.Get(), child.Out());
        while (SUCCEEDED(read) && child) {
            if (IsRocksElement(child.Get())) {
                if (auto branch = ReadBranch(child.Get(), index, nodes); !branch) {
                    return branch;
                }
            }

            ComRef<IUIAutomationElement> next;
            read = walker_->GetNextSiblingElementBuildCache(child.Get(), cache_.Get(), next.Out());
            child = Move(next);
        }

        return ToResult(read);
    }

    Result<AccessibilityNode> ReadNode(IUIAutomationElement* element) noexcept {
        AccessibilityNode node(allocator_);
        const int32 type = PropertyValue(element, UIA_ControlTypePropertyId).Integer();
        for (const RoleOfControlType& mapping : ControlTypeRoles) {
            node.role = mapping.type == type ? mapping.role : node.role;
        }

        if (!PropertyValue(element, UIA_NamePropertyId).CopyText(node.name) ||
            !PropertyValue(element, UIA_HelpTextPropertyId).CopyText(node.description) ||
            !PropertyValue(element, UIA_ValueValuePropertyId).CopyText(node.text)) {
            return Result<AccessibilityNode>::Failure(ErrorCode::OutOfMemory);
        }

        RECT screen{};
        POINT origin{0, 0};
        if (SUCCEEDED(element->get_CachedBoundingRectangle(&screen)) &&
            (screen.right > screen.left || screen.bottom > screen.top) &&
            ClientToScreen(window_, &origin)) {
            node.bounds = {{screen.left - origin.x, screen.top - origin.y},
                           {screen.right - origin.x, screen.bottom - origin.y}};
        }

        node.enabled = Flag(element, UIA_IsEnabledPropertyId);
        node.focusable = Flag(element, UIA_IsKeyboardFocusablePropertyId);
        node.focused = Flag(element, UIA_HasKeyboardFocusPropertyId);
        node.offscreen = Flag(element, UIA_IsOffscreenPropertyId);
        node.password = Flag(element, UIA_IsPasswordPropertyId);
        node.level = Count(element, UIA_LevelPropertyId);
        node.position = Count(element, UIA_PositionInSetPropertyId);
        node.setSize = Count(element, UIA_SizeOfSetPropertyId);
        ReadPatterns(element, node);
        return Result<AccessibilityNode>::Success(Move(node));
    }

    static void ReadPatterns(IUIAutomationElement* element, AccessibilityNode& node) noexcept {
        if (Flag(element, UIA_IsInvokePatternAvailablePropertyId)) {
            node.actions.Add(AccessibilityAction::Invoke);
        }

        if (Flag(element, UIA_IsScrollItemPatternAvailablePropertyId)) {
            node.actions.Add(AccessibilityAction::ScrollIntoView);
        }

        if (Flag(element, UIA_IsTogglePatternAvailablePropertyId)) {
            const int32 state = PropertyValue(element, UIA_ToggleToggleStatePropertyId).Integer();
            node.toggle = state == ToggleState_On    ? AccessibilityToggle::On
                          : state == ToggleState_Off ? AccessibilityToggle::Off
                                                     : AccessibilityToggle::Mixed;
        }

        if (Flag(element, UIA_IsExpandCollapsePatternAvailablePropertyId)) {
            const int32 state =
                PropertyValue(element, UIA_ExpandCollapseExpandCollapseStatePropertyId).Integer();
            node.expansion = state == ExpandCollapseState_Expanded
                                 ? AccessibilityExpansion::Expanded
                                 : AccessibilityExpansion::Collapsed;
        }

        if (Flag(element, UIA_IsValuePatternAvailablePropertyId)) {
            node.valueKind = AccessibilityValueKind::Text;
            node.readOnly = Flag(element, UIA_ValueIsReadOnlyPropertyId);
        } else if (Flag(element, UIA_IsRangeValuePatternAvailablePropertyId)) {
            node.valueKind = AccessibilityValueKind::Number;
            node.readOnly = Flag(element, UIA_RangeValueIsReadOnlyPropertyId);
            node.number = Number(element, UIA_RangeValueValuePropertyId);
            node.minimum = Number(element, UIA_RangeValueMinimumPropertyId);
            node.maximum = Number(element, UIA_RangeValueMaximumPropertyId);
            node.step = Number(element, UIA_RangeValueSmallChangePropertyId);
        }

        if (Flag(element, UIA_IsSelectionPatternAvailablePropertyId)) {
            node.selectionMode = Flag(element, UIA_SelectionCanSelectMultiplePropertyId)
                                     ? AccessibilitySelectionMode::Multiple
                                     : AccessibilitySelectionMode::Single;
        }

        node.selectable = Flag(element, UIA_IsSelectionItemPatternAvailablePropertyId);
        node.selected = node.selectable && Flag(element, UIA_SelectionItemIsSelectedPropertyId);
    }

    // 요소의 패턴을 얻어 call을 부른다. 패턴이 없으면 UIA_E_NOTSUPPORTED다.
    template <class Pattern, class Call>
    static HRESULT WithPattern(IUIAutomationElement* element, PATTERNID id, Call&& call) noexcept {
        ComRef<Pattern> pattern;
        const HRESULT got = element->GetCurrentPatternAs(id, IID_PPV_ARGS(pattern.Out()));
        if (FAILED(got)) {
            return got;
        }

        return pattern ? call(*pattern.Get()) : static_cast<HRESULT>(UIA_E_NOTSUPPORTED);
    }

    static HRESULT PerformOn(IUIAutomationElement* element, AccessibilityAction action,
                             StringView text, double number) noexcept {
        switch (action) {
        case AccessibilityAction::Focus:
            return element->SetFocus();
        case AccessibilityAction::Invoke:
            return WithPattern<IUIAutomationInvokePattern>(
                element, UIA_InvokePatternId,
                [](IUIAutomationInvokePattern& pattern) noexcept { return pattern.Invoke(); });
        case AccessibilityAction::Toggle:
            return WithPattern<IUIAutomationTogglePattern>(
                element, UIA_TogglePatternId,
                [](IUIAutomationTogglePattern& pattern) noexcept { return pattern.Toggle(); });
        case AccessibilityAction::Expand:
        case AccessibilityAction::Collapse:
            return WithPattern<IUIAutomationExpandCollapsePattern>(
                element, UIA_ExpandCollapsePatternId,
                [action](IUIAutomationExpandCollapsePattern& pattern) noexcept {
                    return action == AccessibilityAction::Expand ? pattern.Expand()
                                                                 : pattern.Collapse();
                });
        case AccessibilityAction::SetText:
            return SetText(element, text);
        case AccessibilityAction::SetNumber:
            return WithPattern<IUIAutomationRangeValuePattern>(
                element, UIA_RangeValuePatternId,
                [number](IUIAutomationRangeValuePattern& pattern) noexcept {
                    return pattern.SetValue(number);
                });
        case AccessibilityAction::Select:
        case AccessibilityAction::AddToSelection:
        case AccessibilityAction::RemoveFromSelection:
            return WithPattern<IUIAutomationSelectionItemPattern>(
                element, UIA_SelectionItemPatternId,
                [action](IUIAutomationSelectionItemPattern& pattern) noexcept {
                    return action == AccessibilityAction::Select ? pattern.Select()
                           : action == AccessibilityAction::AddToSelection
                               ? pattern.AddToSelection()
                               : pattern.RemoveFromSelection();
                });
        case AccessibilityAction::ScrollIntoView:
            return WithPattern<IUIAutomationScrollItemPattern>(
                element, UIA_ScrollItemPatternId,
                [](IUIAutomationScrollItemPattern& pattern) noexcept {
                    return pattern.ScrollIntoView();
                });
        case AccessibilityAction::SelectText:
        case AccessibilityAction::RevealText:
            return PerformOnText(element, action, text);
        }

        return E_INVALIDARG;
    }

    static TextUnit ToTextUnit(AccessibilityTextUnit unit) noexcept {
        switch (unit) {
        case AccessibilityTextUnit::Character:
            return TextUnit_Character;
        case AccessibilityTextUnit::Word:
            return TextUnit_Word;
        case AccessibilityTextUnit::Line:
            return TextUnit_Line;
        case AccessibilityTextUnit::Paragraph:
            return TextUnit_Paragraph;
        case AccessibilityTextUnit::Document:
            break;
        }

        return TextUnit_Document;
    }

    // 요소의 Text 패턴이다. 없으면 Unsupported다.
    Result<void> FindText(StringView name, ComRef<IUIAutomationTextPattern2>& pattern) noexcept {
        ComRef<IUIAutomationElement> element;
        if (auto found = Find(name, element); !found) {
            return found;
        }

        const HRESULT got =
            element->GetCurrentPatternAs(UIA_TextPattern2Id, IID_PPV_ARGS(pattern.Out()));
        return FAILED(got) || pattern ? ToResult(got)
                                      : Result<void>::Failure(ErrorCode::Unsupported);
    }

    static Result<void> CopyText(IUIAutomationTextRange* range, String& text) noexcept {
        BSTR value = nullptr;
        windows::Utf8String utf8;
        if (const HRESULT read = range->GetText(-1, &value); FAILED(read)) {
            return ToResult(read);
        }

        const UINT length = SysStringLen(value);
        const bool copied = length == 0 || utf8.AssignWide(value, length);
        SysFreeString(value);
        if (!copied) {
            return Result<void>::Failure(ErrorCode::CorruptData);
        }

        return text.TryAssign(StringView(utf8.Value(), utf8.Bytes()));
    }

    // 범위가 하나인 배열에서 그 글을 읽는다.
    static Result<void> CopyFirst(IUIAutomationTextRangeArray* ranges, String& text) noexcept {
        int count = 0;
        ComRef<IUIAutomationTextRange> range;
        if (!ranges || FAILED(ranges->get_Length(&count)) || count != 1 ||
            FAILED(ranges->GetElement(0, range.Out()))) {
            return Result<void>::Failure(ErrorCode::DependencyFailed);
        }

        return CopyText(range.Get(), text);
    }

    // 글에서 part를 찾는다. 없으면 UIA_E_ELEMENTNOTAVAILABLE이다.
    static HRESULT FindPart(IUIAutomationElement* element, StringView part,
                            ComRef<IUIAutomationTextRange>& range) noexcept {
        BSTR value = MakeString(part);
        if (!value) {
            return E_OUTOFMEMORY;
        }

        const HRESULT found = WithPattern<IUIAutomationTextPattern>(
            element, UIA_TextPatternId, [&](IUIAutomationTextPattern& pattern) noexcept {
                ComRef<IUIAutomationTextRange> document;
                const HRESULT read = pattern.get_DocumentRange(document.Out());
                return SUCCEEDED(read) ? document->FindText(value, FALSE, FALSE, range.Out())
                                       : read;
            });
        SysFreeString(value);
        return SUCCEEDED(found) && !range ? static_cast<HRESULT>(UIA_E_ELEMENTNOTAVAILABLE) : found;
    }

    static HRESULT PerformOnText(IUIAutomationElement* element, AccessibilityAction action,
                                 StringView part) noexcept {
        ComRef<IUIAutomationTextRange> range;
        const HRESULT found = FindPart(element, part, range);
        if (FAILED(found)) {
            return found;
        }

        return action == AccessibilityAction::SelectText ? range->Select()
                                                         : range->ScrollIntoView(TRUE);
    }

    // UTF-8을 BSTR로 바꾼다. 실패하면 null이다.
    static BSTR MakeString(StringView text) noexcept {
        windows::WideString wide;
        return wide.AssignUtf8(text.Data(), text.ByteCount())
                   ? SysAllocStringLen(wide.Value(), static_cast<UINT>(wide.Units()))
                   : nullptr;
    }

    static HRESULT SetText(IUIAutomationElement* element, StringView text) noexcept {
        BSTR value = MakeString(text);
        if (!value) {
            return E_OUTOFMEMORY;
        }

        const HRESULT set = WithPattern<IUIAutomationValuePattern>(
            element, UIA_ValuePatternId, [value](IUIAutomationValuePattern& pattern) noexcept {
                return pattern.SetValue(value);
            });
        SysFreeString(value);
        return set;
    }

    Allocator& allocator_;
    HWND window_;
    ComRef<IUIAutomation2> automation_;
    ComRef<IUIAutomationCacheRequest> cache_;
    ComRef<IUIAutomationTreeWalker> walker_;
    ComRef<IUIAutomationElement> held_;
    ComRef<Win64AccessibilityEvents> events_;
};

// 클라이언트 스레드 하나의 몫이다.
struct ClientWork {
    Allocator* allocator = nullptr;
    AccessibilityScript* script = nullptr;
    HWND window = nullptr;
    Thread thread{};
    ErrorCode error = ErrorCode::None;
    Atomic<bool> done{false};
};

void RunClientScript(ClientWork& work) noexcept {
    // 자기 프로세스의 창을 읽는 클라이언트는 창 스레드가 아닌 MTA 스레드에 두어야 한다(UIA 규칙).
    const HRESULT entered = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    if (FAILED(entered)) {
        work.error = ErrorCode::DependencyFailed;
        return;
    }

    {
        Win64AccessibilityClient client(*work.allocator, work.window);
        if (auto started = client.Start(); started) {
            work.script->Execute(client);
        } else {
            work.error = started.Error();
        }
    }

    CoUninitialize();
}

void ClientMain(void* context) noexcept {
    auto& work = *static_cast<ClientWork*>(context);
    RunClientScript(work);
    work.done.Store<MemoryOrder::Release>(true);
    WakeMessageWait();
}

} // namespace

Result<void> RunAccessibilityClient(Allocator& allocator, Window& window,
                                    AccessibilityScript&& script, Delegate<void()>&& frame,
                                    usize clients) noexcept {
    if (clients == 0 || clients > MaxAccessibilityClients || !script.IsBound()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    ClientWork works[MaxAccessibilityClients];
    ErrorCode error = ErrorCode::None;
    usize started = 0;
    for (; started < clients; ++started) {
        ClientWork& work = works[started];
        work.allocator = &allocator;
        work.script = &script;
        work.window = static_cast<HWND>(window.NativeHandle().window);
        if (work.thread.Start(&ClientMain, &work, {.name = "AccessibilityClient"}) !=
            ThreadStatus::Success) {
            error = ErrorCode::DependencyFailed;
            break;
        }
    }

    for (usize i = 0; i < started; ++i) {
        while (!works[i].done.Load<MemoryOrder::Acquire>()) {
            PumpMessages();
            if (frame.IsBound()) {
                frame.Execute();
            }

            WaitForMessages(FrameWaitMs);
        }

        (void)works[i].thread.Join();
        error = error == ErrorCode::None ? works[i].error : error;
    }

    return error == ErrorCode::None ? Result<void>::Success() : Result<void>::Failure(error);
}

Result<void> HoldClosedAccessibilityEvents(Allocator& allocator,
                                           Delegate<void()>&& whileHeld) noexcept {
    ComRef<Win64AccessibilityEvents> events;
    events.Attach(Win64AccessibilityEvents::Create(allocator));
    BSTR text = SysAllocString(L"Held");
    if (!events || !text) {
        SysFreeString(text);
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    (void)events->HandleNotificationEvent(nullptr, NotificationKind_Other,
                                          NotificationProcessing_All, text, nullptr);
    SysFreeString(text);
    // 적히지 않았으면 볼 것이 없다(기다리지 않고 확인만 한다).
    if (!events->Wait(AccessibilityClientEvent::Announcement, "Held", 0)) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    events->Close();
    if (whileHeld.IsBound()) {
        whileHeld.Execute();
    }

    return Result<void>::Success();
}

} // namespace rocks::platform::testing
