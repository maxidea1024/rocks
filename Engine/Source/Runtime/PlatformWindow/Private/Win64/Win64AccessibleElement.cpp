#include "Win64AccessibleElement.h"

#include "Win64AccessibleTextProvider.h"
#include "Win64AutomationValues.h"

#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <Platform/Win64/ComRef.h>
#include <Platform/Win64/WideString.h>

#include <Platform/Win64/WindowsHeadersBegin.h>

#include <objbase.h>

#include <Platform/Win64/WindowsHeadersEnd.h>

namespace rocks::platform {

namespace {

// 판독기가 창이 어느 UI로 만들어졌는지 구분하는 이름이다(UIA_FrameworkIdPropertyId).
constexpr StringView AutomationFrameworkName = "Rocks";
// 번호를 창 안 고유 번호로 쓰는 runtime id의 길이다({UiaAppendRuntimeId, 노드 번호}).
constexpr ULONG RuntimeIdLength = 2;

// 노드가 UIA 패턴을 받는지다.
bool SupportsPattern(const AccessibilityNode& node, PATTERNID pattern) noexcept {
    switch (pattern) {
    case UIA_InvokePatternId:
        return node.actions.Contains(AccessibilityAction::Invoke);
    case UIA_TogglePatternId:
        return node.toggle != AccessibilityToggle::None;
    case UIA_ExpandCollapsePatternId:
        return node.expansion != AccessibilityExpansion::None;
    case UIA_ValuePatternId:
        return node.valueKind == AccessibilityValueKind::Text;
    case UIA_RangeValuePatternId:
        return node.valueKind == AccessibilityValueKind::Number;
    case UIA_SelectionPatternId:
        return node.selectionMode != AccessibilitySelectionMode::None;
    case UIA_SelectionItemPatternId:
        return node.selectable;
    case UIA_ScrollItemPatternId:
        return node.actions.Contains(AccessibilityAction::ScrollIntoView);
    case UIA_TextPatternId:
    case UIA_TextPattern2Id:
        return static_cast<bool>(node.document);
    default:
        return false;
    }
}

VARIANT CountVariant(uint32 count) noexcept {
    return MakeAutomationVariant(static_cast<long>(count));
}

VARIANT EmptyVariant() noexcept {
    VARIANT value;
    VariantInit(&value);
    return value;
}

// 속성 하나의 답이다. 모르는 속성은 VT_EMPTY(UIA 기본값을 쓰라는 뜻)다.
VARIANT PropertyOf(const AccessibilityNode& node, PROPERTYID property) noexcept {
    switch (property) {
    case UIA_ControlTypePropertyId:
        // 창 노드는 모달 창(Dialog)이어도 OS 창이다. 대화상자임은 IsDialog가 알린다.
        return MakeAutomationVariant(static_cast<long>(
            node.parent == IndexNone ? UIA_WindowControlTypeId : AutomationControlType(node.role)));
    case UIA_NamePropertyId:
        // 창 이름은 비어 있으면 답하지 않는다(OS 창 provider가 제목을 준다).
        return node.name.IsEmpty() && node.parent == IndexNone
                   ? EmptyVariant()
                   : MakeAutomationVariant(node.name.View());
    case UIA_HelpTextPropertyId:
        return node.description.IsEmpty() ? EmptyVariant()
                                          : MakeAutomationVariant(node.description.View());
    case UIA_ClassNamePropertyId:
        return node.className.IsEmpty() ? EmptyVariant() : MakeAutomationVariant(node.className);
    case UIA_FrameworkIdPropertyId:
        return MakeAutomationVariant(AutomationFrameworkName);
    case UIA_ProcessIdPropertyId:
        return MakeAutomationVariant(static_cast<long>(GetCurrentProcessId()));
    case UIA_IsEnabledPropertyId:
        return MakeAutomationVariant(node.enabled);
    case UIA_IsKeyboardFocusablePropertyId:
        return MakeAutomationVariant(node.focusable);
    case UIA_HasKeyboardFocusPropertyId:
        return MakeAutomationVariant(node.focused);
    case UIA_IsOffscreenPropertyId:
        return MakeAutomationVariant(node.offscreen);
    case UIA_IsPasswordPropertyId:
        return MakeAutomationVariant(node.password);
    case UIA_IsControlElementPropertyId:
        return MakeAutomationVariant(true);
    case UIA_IsContentElementPropertyId:
        // 스크롤 막대와 구분선은 조작 요소일 뿐 읽을 내용이 아니다(UIA 기본 컨트롤과 같다).
        return MakeAutomationVariant(node.role != AccessibilityRole::ScrollBar &&
                                     node.role != AccessibilityRole::Separator);
    case UIA_IsDialogPropertyId:
        return MakeAutomationVariant(node.role == AccessibilityRole::Dialog);
    case UIA_LevelPropertyId:
        return node.level == 0 ? EmptyVariant() : CountVariant(node.level);
    case UIA_PositionInSetPropertyId:
        return node.position == 0 ? EmptyVariant() : CountVariant(node.position);
    case UIA_SizeOfSetPropertyId:
        return node.setSize == 0 ? EmptyVariant() : CountVariant(node.setSize);
    default:
        return EmptyVariant();
    }
}

uint32 IdAt(const AccessibilitySnapshot& snapshot, usize index) noexcept {
    return index == IndexNone ? 0 : snapshot.Nodes()[index].id;
}

uint32 NeighborOf(const AccessibilitySnapshot& snapshot, const AccessibilityNode& node,
                  NavigateDirection direction) noexcept {
    switch (direction) {
    case NavigateDirection_Parent:
        return IdAt(snapshot, node.parent);
    case NavigateDirection_NextSibling:
        return IdAt(snapshot, node.next);
    case NavigateDirection_PreviousSibling:
        return IdAt(snapshot, node.previous);
    case NavigateDirection_FirstChild:
        return IdAt(snapshot, node.firstChild);
    case NavigateDirection_LastChild:
        return IdAt(snapshot, node.lastChild);
    }

    return 0;
}

bool ScreenToClientPoint(HWND window, double x, double y, IntVec2& client) noexcept {
    int32 left = 0;
    int32 top = 0;
    if (!math::TryFloorToInt32(x, left) || !math::TryFloorToInt32(y, top)) {
        return false;
    }

    POINT point{left, top};
    if (!ScreenToClient(window, &point)) {
        return false;
    }

    client = {point.x, point.y};
    return true;
}

} // namespace

Win64AccessibleElement* Win64AccessibleElement::Create(Win64AccessibilityLink& link,
                                                       uint32 node) noexcept {
    void* memory = CoTaskMemAlloc(sizeof(Win64AccessibleElement));
    return memory ? ::new (memory) Win64AccessibleElement(link, node) : nullptr;
}

Win64AccessibleElement::Win64AccessibleElement(Win64AccessibilityLink& link, uint32 node) noexcept
    : link_(link), node_(node) {
    link_.AddRef();
}

Win64AccessibleElement::~Win64AccessibleElement() {
    link_.Release();
}

HRESULT STDMETHODCALLTYPE Win64AccessibleElement::QueryInterface(REFIID id, void** object) {
    if (!object) {
        return E_POINTER;
    }

    *object = nullptr;
    if (IsEqualIID(id, __uuidof(IUnknown)) || IsEqualIID(id, __uuidof(IRawElementProviderSimple))) {
        *object = static_cast<IRawElementProviderSimple*>(this);
    } else if (IsEqualIID(id, __uuidof(IRawElementProviderFragment))) {
        *object = static_cast<IRawElementProviderFragment*>(this);
    } else if (IsEqualIID(id, __uuidof(IRawElementProviderFragmentRoot))) {
        if (node_ == AccessibilitySnapshot::RootId) {
            *object = static_cast<IRawElementProviderFragmentRoot*>(this);
        }
    } else if (IsEqualIID(id, __uuidof(IInvokeProvider))) {
        *object = static_cast<IInvokeProvider*>(this);
    } else if (IsEqualIID(id, __uuidof(IToggleProvider))) {
        *object = static_cast<IToggleProvider*>(this);
    } else if (IsEqualIID(id, __uuidof(IExpandCollapseProvider))) {
        *object = static_cast<IExpandCollapseProvider*>(this);
    } else if (IsEqualIID(id, __uuidof(IValueProvider))) {
        *object = static_cast<IValueProvider*>(this);
    } else if (IsEqualIID(id, __uuidof(IRangeValueProvider))) {
        *object = static_cast<IRangeValueProvider*>(this);
    } else if (IsEqualIID(id, __uuidof(ISelectionProvider))) {
        *object = static_cast<ISelectionProvider*>(this);
    } else if (IsEqualIID(id, __uuidof(ISelectionItemProvider))) {
        *object = static_cast<ISelectionItemProvider*>(this);
    } else if (IsEqualIID(id, __uuidof(IScrollItemProvider))) {
        *object = static_cast<IScrollItemProvider*>(this);
    }

    if (!*object) {
        return E_NOINTERFACE;
    }

    AddRef();
    return S_OK;
}

ULONG STDMETHODCALLTYPE Win64AccessibleElement::AddRef() {
    return references_.FetchAdd<MemoryOrder::Relaxed>(1) + 1;
}

ULONG STDMETHODCALLTYPE Win64AccessibleElement::Release() {
    const uint32 left = references_.FetchSub<MemoryOrder::AcquireRelease>(1) - 1;
    if (left == 0) {
        this->~Win64AccessibleElement();
        CoTaskMemFree(this);
    }

    return left;
}

HRESULT Win64AccessibleElement::Request(AccessibilityAction action) noexcept {
    return link_.Request({.node = node_, .action = action});
}

HRESULT Win64AccessibleElement::MakeFragment(uint32 node,
                                             IRawElementProviderFragment** target) noexcept {
    *target = nullptr;
    if (node == 0) {
        return S_OK;
    }

    *target = Create(link_, node);
    return *target ? S_OK : E_OUTOFMEMORY;
}

HRESULT STDMETHODCALLTYPE Win64AccessibleElement::get_ProviderOptions(ProviderOptions* options) {
    if (!options) {
        return E_POINTER;
    }

    // UseComThreading을 켜면 질의가 창 스레드의 메시지 처리로 와서 스냅샷을 쓰는 뜻이 없다.
    *options = ProviderOptions_ServerSideProvider;
    return S_OK;
}

HRESULT STDMETHODCALLTYPE Win64AccessibleElement::GetPatternProvider(PATTERNID pattern,
                                                                     IUnknown** provider) {
    if (!provider) {
        return E_POINTER;
    }

    *provider = nullptr;
    bool supported = false;
    const HRESULT read = link_.ReadNode(
        node_, [&](const AccessibilitySnapshot&, const AccessibilityNode& node, HWND) noexcept {
            supported = SupportsPattern(node, pattern);
            return S_OK;
        });
    if (FAILED(read) || !supported) {
        return read;
    }

    if (pattern == UIA_TextPatternId || pattern == UIA_TextPattern2Id) {
        // 글의 GetSelection은 목록의 것과 이름이 같아 따로 만든 provider가 답한다.
        *provider = static_cast<ITextProvider2*>(Win64AccessibleTextProvider::Create(link_, node_));
        return *provider ? S_OK : E_OUTOFMEMORY;
    }

    *provider = static_cast<IRawElementProviderSimple*>(this);
    AddRef();
    return S_OK;
}

HRESULT STDMETHODCALLTYPE Win64AccessibleElement::GetPropertyValue(PROPERTYID property,
                                                                   VARIANT* value) {
    if (!value) {
        return E_POINTER;
    }

    VariantInit(value);
    return link_.ReadNode(
        node_, [&](const AccessibilitySnapshot&, const AccessibilityNode& node, HWND) noexcept {
            *value = PropertyOf(node, property);
            if (value->vt != VT_ERROR) {
                return S_OK;
            }

            const HRESULT failed = value->scode;
            VariantInit(value);
            return failed;
        });
}

HRESULT STDMETHODCALLTYPE
Win64AccessibleElement::get_HostRawElementProvider(IRawElementProviderSimple** provider) {
    if (!provider) {
        return E_POINTER;
    }

    *provider = nullptr;
    if (node_ != AccessibilitySnapshot::RootId) {
        return S_OK;
    }

    HWND window = nullptr;
    const HRESULT read = link_.ReadNode(
        node_, [&](const AccessibilitySnapshot&, const AccessibilityNode&, HWND owner) noexcept {
            window = owner;
            return S_OK;
        });
    // OS 함수는 잠금 밖에서 부른다. 그 사이 창이 사라져도 이 함수가 실패로 답한다.
    return FAILED(read) ? read : UiaHostProviderFromHwnd(window, provider);
}

HRESULT STDMETHODCALLTYPE Win64AccessibleElement::Navigate(NavigateDirection direction,
                                                           IRawElementProviderFragment** target) {
    if (!target) {
        return E_POINTER;
    }

    *target = nullptr;
    uint32 found = 0;
    const HRESULT read = link_.ReadNode(node_, [&](const AccessibilitySnapshot& snapshot,
                                                   const AccessibilityNode& node, HWND) noexcept {
        found = NeighborOf(snapshot, node, direction);
        return S_OK;
    });
    return FAILED(read) ? read : MakeFragment(found, target);
}

HRESULT STDMETHODCALLTYPE Win64AccessibleElement::GetRuntimeId(SAFEARRAY** id) {
    if (!id) {
        return E_POINTER;
    }

    // 창 노드의 번호는 OS 창 provider가 준다(UIA 규칙).
    *id = nullptr;
    if (node_ == AccessibilitySnapshot::RootId) {
        return S_OK;
    }

    SAFEARRAY* values = SafeArrayCreateVector(VT_I4, 0, RuntimeIdLength);
    if (!values) {
        return E_OUTOFMEMORY;
    }

    const int parts[RuntimeIdLength] = {UiaAppendRuntimeId, static_cast<int>(node_)};
    for (LONG i = 0; i < static_cast<LONG>(RuntimeIdLength); ++i) {
        int part = parts[i];
        const HRESULT put = SafeArrayPutElement(values, &i, &part);
        if (FAILED(put)) {
            SafeArrayDestroy(values);
            return put;
        }
    }

    *id = values;
    return S_OK;
}

HRESULT STDMETHODCALLTYPE Win64AccessibleElement::get_BoundingRectangle(UiaRect* rectangle) {
    if (!rectangle) {
        return E_POINTER;
    }

    *rectangle = {};
    return link_.ReadNode(node_, [&](const AccessibilitySnapshot&, const AccessibilityNode& node,
                                     HWND window) noexcept {
        // 보이지 않는 노드는 빈 사각형이다(UIA 규칙).
        POINT corner{node.bounds.min.x, node.bounds.min.y};
        if (node.offscreen || node.bounds.IsEmpty() || !ClientToScreen(window, &corner)) {
            return S_OK;
        }

        const IntVec2 size = node.bounds.Size();
        *rectangle = {.left = static_cast<double>(corner.x),
                      .top = static_cast<double>(corner.y),
                      .width = static_cast<double>(size.x),
                      .height = static_cast<double>(size.y)};
        return S_OK;
    });
}

HRESULT STDMETHODCALLTYPE Win64AccessibleElement::GetEmbeddedFragmentRoots(SAFEARRAY** roots) {
    if (!roots) {
        return E_POINTER;
    }

    *roots = nullptr;
    return S_OK;
}

HRESULT STDMETHODCALLTYPE Win64AccessibleElement::SetFocus() {
    return Request(AccessibilityAction::Focus);
}

HRESULT STDMETHODCALLTYPE
Win64AccessibleElement::get_FragmentRoot(IRawElementProviderFragmentRoot** root) {
    if (!root) {
        return E_POINTER;
    }

    *root = Create(link_, AccessibilitySnapshot::RootId);
    return *root ? S_OK : E_OUTOFMEMORY;
}

HRESULT STDMETHODCALLTYPE Win64AccessibleElement::ElementProviderFromPoint(
    double x, double y, IRawElementProviderFragment** element) {
    if (!element) {
        return E_POINTER;
    }

    *element = nullptr;
    uint32 found = 0;
    const HRESULT read = link_.ReadNode(node_, [&](const AccessibilitySnapshot& snapshot,
                                                   const AccessibilityNode&, HWND window) noexcept {
        IntVec2 client{};
        found = ScreenToClientPoint(window, x, y, client) ? snapshot.NodeAt(client) : 0;
        return S_OK;
    });
    return FAILED(read) ? read : MakeFragment(found, element);
}

HRESULT STDMETHODCALLTYPE Win64AccessibleElement::GetFocus(IRawElementProviderFragment** element) {
    if (!element) {
        return E_POINTER;
    }

    *element = nullptr;
    uint32 focused = 0;
    const HRESULT read = link_.ReadNode(
        node_, [&](const AccessibilitySnapshot& snapshot, const AccessibilityNode&, HWND) noexcept {
            focused = snapshot.FocusedId();
            return S_OK;
        });
    return FAILED(read) ? read : MakeFragment(focused, element);
}

HRESULT STDMETHODCALLTYPE Win64AccessibleElement::Invoke() {
    return Request(AccessibilityAction::Invoke);
}

HRESULT STDMETHODCALLTYPE Win64AccessibleElement::Toggle() {
    return Request(AccessibilityAction::Toggle);
}

HRESULT STDMETHODCALLTYPE Win64AccessibleElement::get_ToggleState(ToggleState* state) {
    if (!state) {
        return E_POINTER;
    }

    return link_.ReadNode(
        node_, [&](const AccessibilitySnapshot&, const AccessibilityNode& node, HWND) noexcept {
            *state = AutomationToggleState(node.toggle);
            return S_OK;
        });
}

HRESULT STDMETHODCALLTYPE Win64AccessibleElement::Expand() {
    return Request(AccessibilityAction::Expand);
}

HRESULT STDMETHODCALLTYPE Win64AccessibleElement::Collapse() {
    return Request(AccessibilityAction::Collapse);
}

HRESULT STDMETHODCALLTYPE
Win64AccessibleElement::get_ExpandCollapseState(ExpandCollapseState* state) {
    if (!state) {
        return E_POINTER;
    }

    return link_.ReadNode(
        node_, [&](const AccessibilitySnapshot&, const AccessibilityNode& node, HWND) noexcept {
            *state = AutomationExpandState(node.expansion);
            return S_OK;
        });
}

HRESULT STDMETHODCALLTYPE Win64AccessibleElement::SetValue(LPCWSTR text) {
    if (!text) {
        return E_INVALIDARG;
    }

    Win64AccessibilityCall call{.node = node_, .action = AccessibilityAction::SetText};
    if (!call.text.AssignWide(text, static_cast<usize>(lstrlenW(text)))) {
        return E_INVALIDARG;
    }

    return link_.Request(Move(call));
}

HRESULT STDMETHODCALLTYPE Win64AccessibleElement::get_Value(BSTR* text) {
    if (!text) {
        return E_POINTER;
    }

    *text = nullptr;
    return link_.ReadNode(
        node_, [&](const AccessibilitySnapshot&, const AccessibilityNode& node, HWND) noexcept {
            // 비밀번호 칸의 text는 스냅샷이 늘 비워 둔다.
            *text = MakeAutomationString(node.text.View());
            return *text ? S_OK : E_OUTOFMEMORY;
        });
}

HRESULT STDMETHODCALLTYPE Win64AccessibleElement::get_IsReadOnly(BOOL* readOnly) {
    if (!readOnly) {
        return E_POINTER;
    }

    return link_.ReadNode(
        node_, [&](const AccessibilitySnapshot&, const AccessibilityNode& node, HWND) noexcept {
            *readOnly = node.readOnly ? TRUE : FALSE;
            return S_OK;
        });
}

HRESULT STDMETHODCALLTYPE Win64AccessibleElement::SetValue(double number) {
    return link_.Request(
        {.node = node_, .action = AccessibilityAction::SetNumber, .number = number});
}

HRESULT STDMETHODCALLTYPE Win64AccessibleElement::get_Value(double* number) {
    if (!number) {
        return E_POINTER;
    }

    return link_.ReadNode(
        node_, [&](const AccessibilitySnapshot&, const AccessibilityNode& node, HWND) noexcept {
            *number = node.number;
            return S_OK;
        });
}

HRESULT STDMETHODCALLTYPE Win64AccessibleElement::get_Maximum(double* number) {
    if (!number) {
        return E_POINTER;
    }

    return link_.ReadNode(
        node_, [&](const AccessibilitySnapshot&, const AccessibilityNode& node, HWND) noexcept {
            *number = node.maximum;
            return S_OK;
        });
}

HRESULT STDMETHODCALLTYPE Win64AccessibleElement::get_Minimum(double* number) {
    if (!number) {
        return E_POINTER;
    }

    return link_.ReadNode(
        node_, [&](const AccessibilitySnapshot&, const AccessibilityNode& node, HWND) noexcept {
            *number = node.minimum;
            return S_OK;
        });
}

HRESULT STDMETHODCALLTYPE Win64AccessibleElement::get_LargeChange(double* number) {
    // 크게 움직이는 양을 따로 두는 부품이 없다. 작게 움직이는 양으로 답한다(UE와 같다).
    return get_SmallChange(number);
}

HRESULT STDMETHODCALLTYPE Win64AccessibleElement::get_SmallChange(double* number) {
    if (!number) {
        return E_POINTER;
    }

    return link_.ReadNode(
        node_, [&](const AccessibilitySnapshot&, const AccessibilityNode& node, HWND) noexcept {
            *number = node.step;
            return S_OK;
        });
}

HRESULT STDMETHODCALLTYPE Win64AccessibleElement::GetSelection(SAFEARRAY** selection) {
    if (!selection) {
        return E_POINTER;
    }

    *selection = nullptr;
    return link_.ReadNode(
        node_,
        [&](const AccessibilitySnapshot& snapshot, const AccessibilityNode& node,
            HWND) noexcept -> HRESULT {
            const usize owner = snapshot.IndexOf(node.id);
            const Span<const AccessibilityNode> nodes = snapshot.Nodes();
            auto selectedHere = [&](usize index) noexcept {
                return nodes[index].selected && snapshot.SelectionOwner(index) == owner;
            };
            ULONG count = 0;
            for (usize i = owner + 1; i < nodes.Size(); ++i) {
                count += selectedHere(i) ? 1 : 0;
            }

            SAFEARRAY* items = SafeArrayCreateVector(VT_UNKNOWN, 0, count);
            if (!items) {
                return E_OUTOFMEMORY;
            }

            LONG written = 0;
            for (usize i = owner + 1; i < nodes.Size(); ++i) {
                if (!selectedHere(i)) {
                    continue;
                }

                windows::ComRef<Win64AccessibleElement> item;
                item.Attach(Create(link_, nodes[i].id));
                const HRESULT put =
                    item ? SafeArrayPutElement(items, &written,
                                               static_cast<IRawElementProviderSimple*>(item.Get()))
                         : E_OUTOFMEMORY;
                if (FAILED(put)) {
                    SafeArrayDestroy(items);
                    return put;
                }

                ++written;
            }

            *selection = items;
            return S_OK;
        });
}

HRESULT STDMETHODCALLTYPE Win64AccessibleElement::get_CanSelectMultiple(BOOL* multiple) {
    if (!multiple) {
        return E_POINTER;
    }

    return link_.ReadNode(
        node_, [&](const AccessibilitySnapshot&, const AccessibilityNode& node, HWND) noexcept {
            *multiple = node.selectionMode == AccessibilitySelectionMode::Multiple ? TRUE : FALSE;
            return S_OK;
        });
}

HRESULT STDMETHODCALLTYPE Win64AccessibleElement::get_IsSelectionRequired(BOOL* required) {
    if (!required) {
        return E_POINTER;
    }

    *required = FALSE;
    return S_OK;
}

HRESULT STDMETHODCALLTYPE Win64AccessibleElement::Select() {
    return Request(AccessibilityAction::Select);
}

HRESULT STDMETHODCALLTYPE Win64AccessibleElement::AddToSelection() {
    return Request(AccessibilityAction::AddToSelection);
}

HRESULT STDMETHODCALLTYPE Win64AccessibleElement::RemoveFromSelection() {
    return Request(AccessibilityAction::RemoveFromSelection);
}

HRESULT STDMETHODCALLTYPE Win64AccessibleElement::get_IsSelected(BOOL* selected) {
    if (!selected) {
        return E_POINTER;
    }

    return link_.ReadNode(
        node_, [&](const AccessibilitySnapshot&, const AccessibilityNode& node, HWND) noexcept {
            *selected = node.selected ? TRUE : FALSE;
            return S_OK;
        });
}

HRESULT STDMETHODCALLTYPE
Win64AccessibleElement::get_SelectionContainer(IRawElementProviderSimple** container) {
    if (!container) {
        return E_POINTER;
    }

    *container = nullptr;
    uint32 owner = 0;
    const HRESULT read = link_.ReadNode(node_, [&](const AccessibilitySnapshot& snapshot,
                                                   const AccessibilityNode& node, HWND) noexcept {
        owner = IdAt(snapshot, snapshot.SelectionOwner(snapshot.IndexOf(node.id)));
        return S_OK;
    });
    if (FAILED(read) || owner == 0) {
        return read;
    }

    *container = Create(link_, owner);
    return *container ? S_OK : E_OUTOFMEMORY;
}

HRESULT STDMETHODCALLTYPE Win64AccessibleElement::ScrollIntoView() {
    return Request(AccessibilityAction::ScrollIntoView);
}

} // namespace rocks::platform
