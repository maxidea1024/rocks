#include "Win64AccessibleTextRange.h"

#include "Win64AccessibleElement.h"

#include <Base/NumericLimits.h>
#include <Core/Math/MathUtility.h>
#include <Platform/Win64/ComRef.h>

#include <Platform/Win64/WindowsHeadersBegin.h>

#include <objbase.h>

#include <Platform/Win64/WindowsHeadersEnd.h>

namespace rocks::platform {

namespace {

// 사각형 하나를 이루는 수(왼쪽·위·폭·높이)다.
constexpr LONG RectangleParts = 4;

// 받지 않는 단위는 다음으로 큰 단위로 본다(UIA 규칙).
AccessibilityTextUnit ToTextUnit(TextUnit unit) noexcept {
    switch (unit) {
    case TextUnit_Character:
        return AccessibilityTextUnit::Character;
    case TextUnit_Format:
    case TextUnit_Word:
        return AccessibilityTextUnit::Word;
    case TextUnit_Line:
        return AccessibilityTextUnit::Line;
    case TextUnit_Paragraph:
        return AccessibilityTextUnit::Paragraph;
    case TextUnit_Page:
    case TextUnit_Document:
        break;
    }

    return AccessibilityTextUnit::Document;
}

// 다른 provider가 만든 범위면 null이다.
windows::ComRef<Win64AccessibleTextRange> ToOwnRange(ITextRangeProvider* range) noexcept {
    windows::ComRef<Win64AccessibleTextRange> own;
    if (range) {
        (void)range->QueryInterface(__uuidof(Win64AccessibleTextRange),
                                    reinterpret_cast<void**>(own.Out()));
    }

    return own;
}

uint32 EndpointOf(AccessibilityTextRange range, TextPatternRangeEndpoint endpoint) noexcept {
    return endpoint == TextPatternRangeEndpoint_Start ? range.begin : range.end;
}

// 창 안에 보이는 정수 사각형이다. 보이지 않으면 거짓이다.
bool VisiblePart(const Box2<float>& box, const IntRect& visible, IntRect& part) noexcept {
    int32 left = 0;
    int32 top = 0;
    int32 right = 0;
    int32 bottom = 0;
    if (!math::TryRoundToInt32(box.min.x, left) || !math::TryRoundToInt32(box.min.y, top) ||
        !math::TryRoundToInt32(box.max.x, right) || !math::TryRoundToInt32(box.max.y, bottom)) {
        return false;
    }

    part = {{math::Max(left, visible.min.x), math::Max(top, visible.min.y)},
            {math::Min(right, visible.max.x), math::Min(bottom, visible.max.y)}};
    return part.min.x < part.max.x && part.min.y < part.max.y;
}

} // namespace

Win64AccessibleTextRange* Win64AccessibleTextRange::Create(Win64AccessibilityLink& link,
                                                           uint32 node, Win64AccessibleText& text,
                                                           AccessibilityTextRange range) noexcept {
    void* memory = CoTaskMemAlloc(sizeof(Win64AccessibleTextRange));
    return memory ? ::new (memory) Win64AccessibleTextRange(link, node, text, range) : nullptr;
}

Win64AccessibleTextRange::Win64AccessibleTextRange(Win64AccessibilityLink& link, uint32 node,
                                                   Win64AccessibleText& text,
                                                   AccessibilityTextRange range) noexcept
    : link_(link), node_(node), text_(text), range_(range) {
    link_.AddRef();
    text_.AddRef();
}

Win64AccessibleTextRange::~Win64AccessibleTextRange() {
    text_.Release();
    link_.Release();
}

HRESULT STDMETHODCALLTYPE Win64AccessibleTextRange::QueryInterface(REFIID id, void** object) {
    if (!object) {
        return E_POINTER;
    }

    *object = nullptr;
    if (IsEqualIID(id, __uuidof(IUnknown)) || IsEqualIID(id, __uuidof(ITextRangeProvider))) {
        *object = static_cast<ITextRangeProvider*>(this);
    } else if (IsEqualIID(id, __uuidof(Win64AccessibleTextRange))) {
        *object = this;
    } else {
        return E_NOINTERFACE;
    }

    AddRef();
    return S_OK;
}

ULONG STDMETHODCALLTYPE Win64AccessibleTextRange::AddRef() {
    return references_.FetchAdd<MemoryOrder::Relaxed>(1) + 1;
}

ULONG STDMETHODCALLTYPE Win64AccessibleTextRange::Release() {
    const uint32 left = references_.FetchSub<MemoryOrder::AcquireRelease>(1) - 1;
    if (left == 0) {
        this->~Win64AccessibleTextRange();
        CoTaskMemFree(this);
    }

    return left;
}

AccessibilityTextRange Win64AccessibleTextRange::Range() const noexcept {
    LockGuard lock(mutex_);
    return range_;
}

void Win64AccessibleTextRange::SetEndpoint(TextPatternRangeEndpoint endpoint,
                                           uint32 offset) noexcept {
    if (endpoint == TextPatternRangeEndpoint_Start) {
        range_ = {offset, math::Max(offset, range_.end)};
    } else {
        range_ = {math::Min(offset, range_.begin), offset};
    }
}

HRESULT STDMETHODCALLTYPE Win64AccessibleTextRange::Clone(ITextRangeProvider** range) {
    if (!range) {
        return E_POINTER;
    }

    *range = Create(link_, node_, text_, Range());
    return *range ? S_OK : E_OUTOFMEMORY;
}

HRESULT STDMETHODCALLTYPE Win64AccessibleTextRange::Compare(ITextRangeProvider* range, BOOL* same) {
    if (!same) {
        return E_POINTER;
    }

    *same = FALSE;
    const auto other = ToOwnRange(range);
    if (!other) {
        return E_INVALIDARG;
    }

    const AccessibilityTextRange mine = Range();
    const AccessibilityTextRange theirs = other->Range();
    const bool equal =
        other->node_ == node_ &&
        CompareTextOffsets(text_.View(), mine.begin, other->text_.View(), theirs.begin) == 0 &&
        CompareTextOffsets(text_.View(), mine.end, other->text_.View(), theirs.end) == 0;
    *same = equal ? TRUE : FALSE;
    return S_OK;
}

HRESULT STDMETHODCALLTYPE Win64AccessibleTextRange::CompareEndpoints(
    TextPatternRangeEndpoint endpoint, ITextRangeProvider* target,
    TextPatternRangeEndpoint targetEndpoint, int* order) {
    if (!order) {
        return E_POINTER;
    }

    *order = 0;
    const auto other = ToOwnRange(target);
    if (!other || other->node_ != node_) {
        return E_INVALIDARG;
    }

    *order = CompareTextOffsets(text_.View(), EndpointOf(Range(), endpoint), other->text_.View(),
                                EndpointOf(other->Range(), targetEndpoint));
    return S_OK;
}

HRESULT STDMETHODCALLTYPE Win64AccessibleTextRange::ExpandToEnclosingUnit(TextUnit unit) {
    LockGuard lock(mutex_);
    range_ = text_.View().Expand(ToTextUnit(unit), range_.begin);
    return S_OK;
}

HRESULT STDMETHODCALLTYPE Win64AccessibleTextRange::FindAttribute(TEXTATTRIBUTEID, VARIANT, BOOL,
                                                                  ITextRangeProvider** found) {
    if (!found) {
        return E_POINTER;
    }

    // 서식 속성이 없다. 찾지 못한 것은 null이다(UIA 규칙).
    *found = nullptr;
    return S_OK;
}

HRESULT STDMETHODCALLTYPE Win64AccessibleTextRange::FindText(BSTR text, BOOL backward,
                                                             BOOL ignoreCase,
                                                             ITextRangeProvider** found) {
    if (!found) {
        return E_POINTER;
    }

    *found = nullptr;
    const UINT length = SysStringLen(text);
    const AccessibilityTextRange range = Range();
    const uint32 size = range.end - range.begin;
    if (length == 0) {
        return E_INVALIDARG;
    }

    if (length > size) {
        return S_OK;
    }

    const auto* source = reinterpret_cast<const wchar_t*>(text_.View().text.Data() + range.begin);
    const int at =
        FindStringOrdinal(backward ? FIND_FROMEND : FIND_FROMSTART, source, static_cast<int>(size),
                          text, static_cast<int>(length), ignoreCase);
    if (at < 0) {
        return S_OK;
    }

    const uint32 begin = range.begin + static_cast<uint32>(at);
    *found = Create(link_, node_, text_, {begin, begin + length});
    return *found ? S_OK : E_OUTOFMEMORY;
}

HRESULT STDMETHODCALLTYPE Win64AccessibleTextRange::GetAttributeValue(TEXTATTRIBUTEID,
                                                                      VARIANT* value) {
    if (!value) {
        return E_POINTER;
    }

    VariantInit(value);
    const HRESULT got = UiaGetReservedNotSupportedValue(&value->punkVal);
    if (SUCCEEDED(got)) {
        value->vt = VT_UNKNOWN;
    }

    return got;
}

HRESULT STDMETHODCALLTYPE Win64AccessibleTextRange::GetBoundingRectangles(SAFEARRAY** rectangles) {
    if (!rectangles) {
        return E_POINTER;
    }

    *rectangles = nullptr;
    IntRect visible{};
    HWND window = nullptr;
    const HRESULT read =
        link_.ReadNode(node_, [&](const AccessibilitySnapshot&, const AccessibilityNode& node,
                                  HWND owner) noexcept {
            visible = node.offscreen ? IntRect{} : node.bounds;
            window = owner;
            return S_OK;
        });
    POINT origin{0, 0};
    if (FAILED(read) || !ClientToScreen(window, &origin)) {
        return FAILED(read) ? read : UIA_E_ELEMENTNOTAVAILABLE;
    }

    const AccessibilityTextRange range = Range();
    const AccessibilityTextView& view = text_.View();
    // 보이는 줄의 상자마다 visit을 부른다.
    const auto visitBoxes = [&](auto&& visit) noexcept {
        for (usize line = view.LineIndex(range.begin);
             line < view.lines.Size() && view.lines[line].begin < range.end; ++line) {
            IntRect part{};
            const Optional<Box2<float>> box = view.LineBox(line, range);
            if (box && VisiblePart(*box, visible, part)) {
                visit(part);
            }
        }
    };
    ULONG count = 0;
    visitBoxes([&count](const IntRect&) noexcept { ++count; });
    SAFEARRAY* values = SafeArrayCreateVector(VT_R8, 0, count * RectangleParts);
    if (!values) {
        return E_OUTOFMEMORY;
    }

    LONG written = 0;
    HRESULT put = S_OK;
    visitBoxes([&](const IntRect& part) noexcept {
        const IntVec2 size = part.Size();
        double parts[RectangleParts] = {static_cast<double>(origin.x) + part.min.x,
                                        static_cast<double>(origin.y) + part.min.y,
                                        static_cast<double>(size.x), static_cast<double>(size.y)};
        for (double& value : parts) {
            put = SUCCEEDED(put) ? SafeArrayPutElement(values, &written, &value) : put;
            ++written;
        }
    });
    if (FAILED(put)) {
        SafeArrayDestroy(values);
        return put;
    }

    *rectangles = values;
    return S_OK;
}

HRESULT STDMETHODCALLTYPE
Win64AccessibleTextRange::GetEnclosingElement(IRawElementProviderSimple** element) {
    if (!element) {
        return E_POINTER;
    }

    *element = Win64AccessibleElement::Create(link_, node_);
    return *element ? S_OK : E_OUTOFMEMORY;
}

HRESULT STDMETHODCALLTYPE Win64AccessibleTextRange::GetText(int maxLength, BSTR* text) {
    if (!text) {
        return E_POINTER;
    }

    *text = nullptr;
    if (maxLength < -1) {
        return E_INVALIDARG;
    }

    const AccessibilityTextRange range = Range();
    uint32 length = range.end - range.begin;
    if (maxLength >= 0) {
        length = math::Min(length, static_cast<uint32>(maxLength));
    }

    const auto* source = reinterpret_cast<const wchar_t*>(text_.View().text.Data() + range.begin);
    *text = SysAllocStringLen(length == 0 ? L"" : source, length);
    return *text ? S_OK : E_OUTOFMEMORY;
}

HRESULT STDMETHODCALLTYPE Win64AccessibleTextRange::Move(TextUnit unit, int count, int* moved) {
    if (!moved) {
        return E_POINTER;
    }

    LockGuard lock(mutex_);
    int32 steps = 0;
    range_ = text_.View().MoveRange(ToTextUnit(unit), range_, count, steps);
    *moved = steps;
    return S_OK;
}

HRESULT STDMETHODCALLTYPE Win64AccessibleTextRange::MoveEndpointByUnit(
    TextPatternRangeEndpoint endpoint, TextUnit unit, int count, int* moved) {
    if (!moved) {
        return E_POINTER;
    }

    LockGuard lock(mutex_);
    int32 steps = 0;
    SetEndpoint(endpoint, text_.View().MoveOffset(ToTextUnit(unit), EndpointOf(range_, endpoint),
                                                  count, steps));
    *moved = steps;
    return S_OK;
}

HRESULT STDMETHODCALLTYPE Win64AccessibleTextRange::MoveEndpointByRange(
    TextPatternRangeEndpoint endpoint, ITextRangeProvider* target,
    TextPatternRangeEndpoint targetEndpoint) {
    const auto other = ToOwnRange(target);
    if (!other || other->node_ != node_) {
        return E_INVALIDARG;
    }

    // 상대가 자신일 수 있어 먼저 읽고 잠근다. 다른 발행의 글이면 같은 문서 자리로 옮긴다.
    const uint32 offset = ConvertTextOffset(
        other->text_.View(), EndpointOf(other->Range(), targetEndpoint), text_.View());
    LockGuard lock(mutex_);
    SetEndpoint(endpoint, offset);
    return S_OK;
}

HRESULT Win64AccessibleTextRange::Request(AccessibilityAction action) noexcept {
    const AccessibilityTextRange range = Range();
    return link_.Request(
        {.node = node_,
         .action = action,
         .span = {.firstLine = text_.View().firstLine, .begin = range.begin, .end = range.end}});
}

HRESULT STDMETHODCALLTYPE Win64AccessibleTextRange::Select() {
    return Request(AccessibilityAction::SelectText);
}

HRESULT STDMETHODCALLTYPE Win64AccessibleTextRange::AddToSelection() {
    // 고른 글은 하나뿐이다(SupportedTextSelection_Single).
    return UIA_E_INVALIDOPERATION;
}

HRESULT STDMETHODCALLTYPE Win64AccessibleTextRange::RemoveFromSelection() {
    return UIA_E_INVALIDOPERATION;
}

HRESULT STDMETHODCALLTYPE Win64AccessibleTextRange::ScrollIntoView(BOOL) {
    // 가장 적게 움직여 보이게 한다. 위에 맞추라는 뜻은 권고라 따르지 않는다.
    return Request(AccessibilityAction::RevealText);
}

HRESULT STDMETHODCALLTYPE Win64AccessibleTextRange::GetChildren(SAFEARRAY** children) {
    if (!children) {
        return E_POINTER;
    }

    *children = SafeArrayCreateVector(VT_UNKNOWN, 0, 0);
    return *children ? S_OK : E_OUTOFMEMORY;
}

} // namespace rocks::platform
