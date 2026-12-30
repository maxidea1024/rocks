#include "Win64AccessibleTextProvider.h"

#include "Win64AccessibleTextRange.h"

#include <Core/Math/MathUtility.h>
#include <Platform/Win64/ComRef.h>

#include <Platform/Win64/WindowsHeadersBegin.h>

#include <objbase.h>

#include <Platform/Win64/WindowsHeadersEnd.h>

namespace rocks::platform {

namespace {

// 세로로 visible에 걸친 줄들의 글이다. 없으면 처음의 빈 범위다.
AccessibilityTextRange VisibleRange(const AccessibilityTextView& view,
                                    const IntRect& visible) noexcept {
    AccessibilityTextRange range{};
    if (visible.min.x >= visible.max.x || visible.min.y >= visible.max.y) {
        return range;
    }

    bool found = false;
    for (usize line = 0; line < view.lines.Size(); ++line) {
        if (view.lines[line].bottom <= static_cast<float>(visible.min.y) ||
            view.lines[line].top >= static_cast<float>(visible.max.y)) {
            continue;
        }

        range.begin = found ? range.begin : view.lines[line].begin;
        range.end = view.Expand(AccessibilityTextUnit::Line, view.lines[line].begin).end;
        found = true;
    }

    return range;
}

} // namespace

Win64AccessibleTextProvider* Win64AccessibleTextProvider::Create(Win64AccessibilityLink& link,
                                                                 uint32 node) noexcept {
    void* memory = CoTaskMemAlloc(sizeof(Win64AccessibleTextProvider));
    return memory ? ::new (memory) Win64AccessibleTextProvider(link, node) : nullptr;
}

Win64AccessibleTextProvider::Win64AccessibleTextProvider(Win64AccessibilityLink& link,
                                                         uint32 node) noexcept
    : link_(link), node_(node) {
    link_.AddRef();
}

Win64AccessibleTextProvider::~Win64AccessibleTextProvider() {
    link_.Release();
}

HRESULT STDMETHODCALLTYPE Win64AccessibleTextProvider::QueryInterface(REFIID id, void** object) {
    if (!object) {
        return E_POINTER;
    }

    *object = nullptr;
    if (!IsEqualIID(id, __uuidof(IUnknown)) && !IsEqualIID(id, __uuidof(ITextProvider)) &&
        !IsEqualIID(id, __uuidof(ITextProvider2))) {
        return E_NOINTERFACE;
    }

    *object = static_cast<ITextProvider2*>(this);
    AddRef();
    return S_OK;
}

ULONG STDMETHODCALLTYPE Win64AccessibleTextProvider::AddRef() {
    return references_.FetchAdd<MemoryOrder::Relaxed>(1) + 1;
}

ULONG STDMETHODCALLTYPE Win64AccessibleTextProvider::Release() {
    const uint32 left = references_.FetchSub<MemoryOrder::AcquireRelease>(1) - 1;
    if (left == 0) {
        this->~Win64AccessibleTextProvider();
        CoTaskMemFree(this);
    }

    return left;
}

template <class RangeOf>
HRESULT Win64AccessibleTextProvider::MakeRange(ITextRangeProvider** range,
                                               RangeOf&& rangeOf) noexcept {
    if (!range) {
        return E_POINTER;
    }

    *range = nullptr;
    windows::ComRef<Win64AccessibleText> text;
    if (const HRESULT acquired = link_.AcquireText(node_, text.Out()); FAILED(acquired)) {
        return acquired;
    }

    *range = Win64AccessibleTextRange::Create(link_, node_, *text.Get(), rangeOf(*text.Get()));
    return *range ? S_OK : E_OUTOFMEMORY;
}

HRESULT Win64AccessibleTextProvider::ToArray(ITextRangeProvider* range,
                                             SAFEARRAY** ranges) noexcept {
    SAFEARRAY* items = SafeArrayCreateVector(VT_UNKNOWN, 0, 1);
    if (!items) {
        return E_OUTOFMEMORY;
    }

    LONG index = 0;
    if (const HRESULT put = SafeArrayPutElement(items, &index, range); FAILED(put)) {
        SafeArrayDestroy(items);
        return put;
    }

    *ranges = items;
    return S_OK;
}

HRESULT STDMETHODCALLTYPE Win64AccessibleTextProvider::GetSelection(SAFEARRAY** ranges) {
    if (!ranges) {
        return E_POINTER;
    }

    // 고른 글이 없으면 caret 자리의 빈 범위다(UIA 규칙).
    *ranges = nullptr;
    windows::ComRef<ITextRangeProvider> range;
    const HRESULT made = MakeRange(
        range.Out(), [](const Win64AccessibleText& text) noexcept { return text.Selection(); });
    return FAILED(made) ? made : ToArray(range.Get(), ranges);
}

HRESULT STDMETHODCALLTYPE Win64AccessibleTextProvider::GetVisibleRanges(SAFEARRAY** ranges) {
    if (!ranges) {
        return E_POINTER;
    }

    *ranges = nullptr;
    IntRect visible{};
    const HRESULT read = link_.ReadNode(
        node_, [&](const AccessibilitySnapshot&, const AccessibilityNode& node, HWND) noexcept {
            visible = node.offscreen ? IntRect{} : node.bounds;
            return S_OK;
        });
    if (FAILED(read)) {
        return read;
    }

    windows::ComRef<ITextRangeProvider> range;
    const HRESULT made = MakeRange(range.Out(), [&](const Win64AccessibleText& text) noexcept {
        return VisibleRange(text.View(), visible);
    });
    return FAILED(made) ? made : ToArray(range.Get(), ranges);
}

HRESULT STDMETHODCALLTYPE Win64AccessibleTextProvider::RangeFromChild(IRawElementProviderSimple*,
                                                                      ITextRangeProvider** range) {
    if (!range) {
        return E_POINTER;
    }

    // 글 안에 요소가 없다.
    *range = nullptr;
    return E_INVALIDARG;
}

HRESULT STDMETHODCALLTYPE Win64AccessibleTextProvider::RangeFromPoint(UiaPoint point,
                                                                      ITextRangeProvider** range) {
    if (!range) {
        return E_POINTER;
    }

    *range = nullptr;
    HWND window = nullptr;
    const HRESULT read = link_.ReadNode(
        node_, [&](const AccessibilitySnapshot&, const AccessibilityNode&, HWND owner) noexcept {
            window = owner;
            return S_OK;
        });
    POINT origin{0, 0};
    if (FAILED(read) || !ClientToScreen(window, &origin)) {
        return FAILED(read) ? read : UIA_E_ELEMENTNOTAVAILABLE;
    }

    if (!math::IsFinite(point.x) || !math::IsFinite(point.y)) {
        return E_INVALIDARG;
    }

    const Vec2 client{static_cast<float>(point.x - origin.x),
                      static_cast<float>(point.y - origin.y)};
    return MakeRange(range, [&](const Win64AccessibleText& text) noexcept {
        const uint32 at = text.View().OffsetAt(client);
        return AccessibilityTextRange{at, at};
    });
}

HRESULT STDMETHODCALLTYPE
Win64AccessibleTextProvider::get_DocumentRange(ITextRangeProvider** range) {
    return MakeRange(range, [](const Win64AccessibleText& text) noexcept {
        return AccessibilityTextRange{0, text.View().Length()};
    });
}

HRESULT STDMETHODCALLTYPE
Win64AccessibleTextProvider::get_SupportedTextSelection(SupportedTextSelection* selection) {
    if (!selection) {
        return E_POINTER;
    }

    *selection = SupportedTextSelection_Single;
    return S_OK;
}

HRESULT STDMETHODCALLTYPE Win64AccessibleTextProvider::RangeFromAnnotation(
    IRawElementProviderSimple*, ITextRangeProvider** range) {
    if (!range) {
        return E_POINTER;
    }

    // 주석이 없다.
    *range = nullptr;
    return E_INVALIDARG;
}

HRESULT STDMETHODCALLTYPE Win64AccessibleTextProvider::GetCaretRange(BOOL* active,
                                                                     ITextRangeProvider** range) {
    if (!active || !range) {
        return E_POINTER;
    }

    *active = FALSE;
    *range = nullptr;
    const HRESULT read = link_.ReadNode(
        node_, [&](const AccessibilitySnapshot&, const AccessibilityNode& node, HWND) noexcept {
            *active = node.focused ? TRUE : FALSE;
            return S_OK;
        });
    return FAILED(read) ? read : MakeRange(range, [](const Win64AccessibleText& text) noexcept {
        return AccessibilityTextRange{text.Caret(), text.Caret()};
    });
}

} // namespace rocks::platform
