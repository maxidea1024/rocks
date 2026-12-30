#include <PlatformWindowTestFixtures/OsFileDropProbe.h>

#include <Platform/Win64/WindowsHeadersBegin.h>

#include <Windows.h>
#include <ole2.h>
#include <shellapi.h>
#include <shlobj.h>

#include <Platform/Win64/WindowsHeadersEnd.h>

namespace rocks::platform::testing {

namespace {

// RegisterDragDrop이 창에 대상을 두는 속성 이름이다(OLE가 Windows 95부터 쓰는 이름 — 등록된
// IDropTarget을 꺼내는 공개 API가 없어 시험에서만 쓴다. 없으면 NotFound로 크게 실패한다).
constexpr wchar_t OleDropTargetProperty[] = L"OleDropTargetInterface";

// CF_HDROP 파일 하나를 주는 가짜 원본 데이터다(스택 객체 — 참조 계수는 세기만 한다).
class ProbeFileData final : public IDataObject {
public:
    explicit ProbeFileData(const char16_t* path) noexcept : path_(path) {
    }

    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID id, void** object) override {
        if (!object) {
            return E_POINTER;
        }

        if (!IsEqualIID(id, IID_IUnknown) && !IsEqualIID(id, IID_IDataObject)) {
            *object = nullptr;
            return E_NOINTERFACE;
        }

        *object = static_cast<IDataObject*>(this);
        AddRef();
        return S_OK;
    }

    ULONG STDMETHODCALLTYPE AddRef() override {
        return ++references_;
    }

    ULONG STDMETHODCALLTYPE Release() override {
        return --references_;
    }

    HRESULT STDMETHODCALLTYPE QueryGetData(FORMATETC* format) override {
        return format && format->cfFormat == CF_HDROP && (format->tymed & TYMED_HGLOBAL) != 0
                   ? S_OK
                   : DV_E_FORMATETC;
    }

    HRESULT STDMETHODCALLTYPE GetData(FORMATETC* format, STGMEDIUM* medium) override {
        if (!medium || FAILED(QueryGetData(format))) {
            return DV_E_FORMATETC;
        }

        // DROPFILES 머리 뒤에 UTF-16 경로와 목록 끝 NUL 두 개를 둔다.
        usize length = 0;
        while (path_[length] != u'\0') {
            ++length;
        }

        const usize characters = length + 2;
        HGLOBAL memory = GlobalAlloc(GMEM_MOVEABLE | GMEM_ZEROINIT,
                                     sizeof(DROPFILES) + characters * sizeof(wchar_t));
        if (!memory) {
            return E_OUTOFMEMORY;
        }

        auto* drop = static_cast<DROPFILES*>(GlobalLock(memory));
        if (!drop) {
            GlobalFree(memory);
            return E_OUTOFMEMORY;
        }

        drop->pFiles = sizeof(DROPFILES);
        drop->fWide = TRUE;
        auto* names =
            reinterpret_cast<wchar_t*>(reinterpret_cast<unsigned char*>(drop) + sizeof(DROPFILES));
        for (usize i = 0; i < length; ++i) {
            names[i] = static_cast<wchar_t>(path_[i]);
        }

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
    const char16_t* path_;
    ULONG references_ = 1;
};

bool ToScreen(HWND window, IntVec2 client, POINTL& screen) noexcept {
    POINT point{client.x, client.y};
    if (!ClientToScreen(window, &point)) {
        return false;
    }

    screen = {point.x, point.y};
    return true;
}

} // namespace

Result<OsFileDropProbeResult> ProbeOsFileDropTarget(Window& window, IntVec2 outside, IntVec2 inside,
                                                    const char16_t* probePath) noexcept {
    if (!probePath) {
        return Result<OsFileDropProbeResult>::Failure(ErrorCode::InvalidArgument);
    }

    HWND handle = static_cast<HWND>(window.NativeHandle().window);
    auto* target = static_cast<IDropTarget*>(GetPropW(handle, OleDropTargetProperty));
    if (!target) {
        return Result<OsFileDropProbeResult>::Failure(ErrorCode::NotFound);
    }

    POINTL outsidePoint{};
    POINTL insidePoint{};
    if (!ToScreen(handle, outside, outsidePoint) || !ToScreen(handle, inside, insidePoint)) {
        return Result<OsFileDropProbeResult>::Failure(ErrorCode::DependencyFailed);
    }

    target->AddRef();
    ProbeFileData data(probePath);
    OsFileDropProbeResult result;
    DWORD effect = DROPEFFECT_COPY;
    bool called = SUCCEEDED(target->DragEnter(&data, 0, outsidePoint, &effect));
    result.rejectedOutside = effect == DROPEFFECT_NONE;
    effect = DROPEFFECT_COPY;
    called = called && SUCCEEDED(target->DragOver(0, insidePoint, &effect));
    result.acceptedInside = effect == DROPEFFECT_COPY;
    // Drop의 입력 효과는 DoDragDrop 결과값이다 — 비워 주어 대상이 마지막 허용 효과를 쓰는지 본다.
    effect = DROPEFFECT_NONE;
    called = called && SUCCEEDED(target->Drop(&data, 0, insidePoint, &effect));
    result.droppedCopy = effect == DROPEFFECT_COPY;
    target->Release();
    if (!called) {
        return Result<OsFileDropProbeResult>::Failure(ErrorCode::DependencyFailed);
    }

    return Result<OsFileDropProbeResult>::Success(result);
}

} // namespace rocks::platform::testing
