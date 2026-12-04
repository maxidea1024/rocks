#include "OsFileDragTest.h"

#include <PlatformWindow/Window.h>

#if defined(_WIN32)
#include <Platform/Win64/WindowsHeadersBegin.h>
#include <Windows.h>
#include <ole2.h>
#include <shellapi.h>
#include <shlobj.h>
#include <Platform/Win64/WindowsHeadersEnd.h>

namespace rocks::ui::gallery {

namespace {

// 실제 CF_HDROP 메모리 형식을 제공하는 단일 파일 데이터 객체다.
class TestFileData final : public IDataObject {
public:
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID id, void** object) override {
        if (!object)
            return E_POINTER;
        if (!IsEqualIID(id, IID_IUnknown) && !IsEqualIID(id, IID_IDataObject)) {
            *object = nullptr;
            return E_NOINTERFACE;
        }

        *object = static_cast<IDataObject*>(this);
        AddRef();
        return S_OK;
    }

    ULONG STDMETHODCALLTYPE AddRef() override {
        return ++refs_;
    }

    ULONG STDMETHODCALLTYPE Release() override {
        return --refs_;
    }

    HRESULT STDMETHODCALLTYPE QueryGetData(FORMATETC* format) override {
        return format && format->cfFormat == CF_HDROP && (format->tymed & TYMED_HGLOBAL)
                   ? S_OK
                   : DV_E_FORMATETC;
    }

    HRESULT STDMETHODCALLTYPE GetData(FORMATETC* format, STGMEDIUM* medium) override {
        if (!medium || FAILED(QueryGetData(format)))
            return DV_E_FORMATETC;
        static constexpr wchar_t file[] = L"C:\\Samples\\\uD55C\uAE00.png\0";
        HGLOBAL memory =
            GlobalAlloc(GMEM_MOVEABLE | GMEM_ZEROINIT, sizeof(DROPFILES) + sizeof(file));
        if (!memory)
            return E_OUTOFMEMORY;
        auto* drop = static_cast<DROPFILES*>(GlobalLock(memory));
        if (!drop) {
            GlobalFree(memory);
            return E_OUTOFMEMORY;
        }

        drop->pFiles = sizeof(DROPFILES);
        drop->fWide = TRUE;
        auto* names =
            reinterpret_cast<wchar_t*>(reinterpret_cast<unsigned char*>(drop) + sizeof(DROPFILES));
        for (usize i = 0; i < sizeof(file) / sizeof(file[0]); ++i)
            names[i] = file[i];
        GlobalUnlock(memory);
        medium->tymed = TYMED_HGLOBAL;
        medium->hGlobal = memory;
        medium->pUnkForRelease = nullptr;
        return S_OK;
    }

    HRESULT STDMETHODCALLTYPE GetDataHere(FORMATETC*, STGMEDIUM*) override {
        return E_NOTIMPL;
    }

    HRESULT STDMETHODCALLTYPE GetCanonicalFormatEtc(FORMATETC*, FORMATETC*) override {
        return E_NOTIMPL;
    }

    HRESULT STDMETHODCALLTYPE SetData(FORMATETC*, STGMEDIUM*, BOOL) override {
        return E_NOTIMPL;
    }

    HRESULT STDMETHODCALLTYPE EnumFormatEtc(DWORD, IEnumFORMATETC**) override {
        return E_NOTIMPL;
    }

    HRESULT STDMETHODCALLTYPE DAdvise(FORMATETC*, DWORD, IAdviseSink*, DWORD*) override {
        return OLE_E_ADVISENOTSUPPORTED;
    }

    HRESULT STDMETHODCALLTYPE DUnadvise(DWORD) override {
        return OLE_E_ADVISENOTSUPPORTED;
    }

    HRESULT STDMETHODCALLTYPE EnumDAdvise(IEnumSTATDATA**) override {
        return OLE_E_ADVISENOTSUPPORTED;
    }

private:
    ULONG refs_ = 1;
};

} // namespace

bool VerifyOsFileDrag(Allocator& allocator) noexcept {
    platform::WindowDesc desc;
    desc.visible = false;
    desc.width = 320;
    desc.height = 200;
    auto created = platform::Window::Create(allocator, desc);
    if (!created)
        return false;
    auto& window = *created.Value();
    usize drops = 0;
    bool utf8 = false;
    auto registered = window.SetOsFileDragHandler(platform::Window::OsFileDragHandler::CreateLambda(
        [&](platform::OsFileDragPhase phase, IntVec2 point, Span<const String> paths) noexcept {
            if (phase == platform::OsFileDragPhase::Drop) {
                ++drops;
                utf8 = paths.Size() == 1 &&
                       paths[0].View() == "C:\\Samples\\\xED\x95\x9C\xEA\xB8\x80.png";
            }

            return phase != platform::OsFileDragPhase::Leave && point.x >= 100;
        }));
    if (!registered)
        return false;
    HWND hwnd = static_cast<HWND>(window.NativeHandle().window);
    auto* target = static_cast<IDropTarget*>(GetPropW(hwnd, L"OleDropTargetInterface"));
    if (!target)
        return false;
    target->AddRef();
    TestFileData data;
    POINT outside{10, 20}, inside{120, 20};
    const bool converted = ClientToScreen(hwnd, &outside) && ClientToScreen(hwnd, &inside);
    DWORD effect = DROPEFFECT_COPY;
    bool success = converted &&
                   SUCCEEDED(target->DragEnter(&data, 0, {outside.x, outside.y}, &effect)) &&
                   effect == DROPEFFECT_NONE;
    effect = DROPEFFECT_COPY;
    success = success && SUCCEEDED(target->DragOver(0, {inside.x, inside.y}, &effect)) &&
              effect == DROPEFFECT_COPY;
    effect = DROPEFFECT_NONE;
    success = success && SUCCEEDED(target->Drop(&data, 0, {inside.x, inside.y}, &effect)) &&
              effect == DROPEFFECT_COPY && drops == 1 && utf8;
    target->Release();
    (void)window.SetOsFileDragHandler({});
    return success;
}
} // namespace rocks::ui::gallery
#else
namespace rocks::ui::gallery {

bool VerifyOsFileDrag(Allocator&) noexcept {
    return true;
}
} // namespace rocks::ui::gallery
#endif
