#include "Win64FileDropTarget.h"

#include <Base/NumericLimits.h>
#include <Core/Diagnostics/Log.h>
#include <Platform/Fatal.h>

namespace rocks::platform {

namespace {

constexpr LogCategory LogWin64FileDrop{"PlatformWindow.Win64FileDrop"};
// DragQueryFileW에 이 번호를 주면 파일 수를 돌려준다(Win32 계약).
constexpr UINT DragQueryFileCount = NumericLimits<UINT>::Max();

FORMATETC FileListFormat() noexcept {
    return FORMATETC{CF_HDROP, nullptr, DVASPECT_CONTENT, -1, TYMED_HGLOBAL};
}

bool HasFileList(IDataObject* data) noexcept {
    FORMATETC format = FileListFormat();
    return data && SUCCEEDED(data->QueryGetData(&format));
}

bool AllowsCopy(DWORD effect) noexcept {
    return (effect & DROPEFFECT_COPY) != 0;
}

} // namespace

Result<void> ReadDroppedFilePaths(HDROP drop, Allocator& allocator, Array<String>& paths) noexcept {
    const UINT count = DragQueryFileW(drop, DragQueryFileCount, nullptr, 0);
    for (UINT i = 0; i < count; ++i) {
        const UINT length = DragQueryFileW(drop, i, nullptr, 0);
        if (length == 0) {
            Log::Warning(LogWin64FileDrop, "Dropped file entry {Index} has no path and was skipped",
                         i);
            continue;
        }

        Array<wchar_t> wide(allocator);
        if (!wide.TryResize(static_cast<usize>(length) + 1)) {
            Log::Warning(LogWin64FileDrop, "Dropped file paths could not be stored");
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }

        if (DragQueryFileW(drop, i, wide.Data(), length + 1) != length) {
            Log::Warning(LogWin64FileDrop, "Dropped file entry {Index} could not be read", i);
            return Result<void>::Failure(ErrorCode::DependencyFailed);
        }

        const int needed =
            WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, wide.Data(),
                                static_cast<int>(length), nullptr, 0, nullptr, nullptr);
        Array<char> utf8(allocator);
        if (needed <= 0 || !utf8.TryResize(static_cast<usize>(needed)) ||
            WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, wide.Data(),
                                static_cast<int>(length), utf8.Data(), needed, nullptr,
                                nullptr) != needed) {
            Log::Warning(LogWin64FileDrop,
                         "Dropped file entry {Index} could not be converted to UTF-8", i);
            return Result<void>::Failure(ErrorCode::CorruptData);
        }

        String path(allocator);
        if (!path.TryAssign(StringView(utf8.Data(), utf8.Size())) ||
            !paths.TryPushBack(Move(path))) {
            Log::Warning(LogWin64FileDrop, "Dropped file paths could not be stored");
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }
    }

    if (paths.IsEmpty()) {
        Log::Warning(LogWin64FileDrop, "The drop carried no file paths");
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    return Result<void>::Success();
}

namespace {

// 원본 데이터의 CF_HDROP 경로를 읽는다(실패마다 Warning — DragEnter·Drop이 함께 쓴다).
Result<void> ReadFileList(IDataObject* data, Allocator& allocator, Array<String>& paths) noexcept {
    FORMATETC format = FileListFormat();
    STGMEDIUM medium{};
    const HRESULT got = data ? data->GetData(&format, &medium) : E_POINTER;
    if (FAILED(got) || medium.tymed != TYMED_HGLOBAL) {
        Log::Warning(LogWin64FileDrop, "The dragged file list could not be read: {Code}",
                     static_cast<int32>(got));
        if (SUCCEEDED(got)) {
            ReleaseStgMedium(&medium);
        }

        return Result<void>::Failure(ErrorCode::DependencyFailed);
    }

    auto read = ReadDroppedFilePaths(reinterpret_cast<HDROP>(medium.hGlobal), allocator, paths);
    ReleaseStgMedium(&medium);
    return read;
}

} // namespace

Win64FileDropTarget::Win64FileDropTarget(Allocator& allocator, Win64FileDropHost& host) noexcept
    : allocator_(allocator), host_(&host), enterPaths_(allocator) {
}

void Win64FileDropTarget::Detach() noexcept {
    host_ = nullptr;
}

HRESULT STDMETHODCALLTYPE Win64FileDropTarget::QueryInterface(REFIID id, void** object) {
    if (!object) {
        return E_POINTER;
    }

    if (!IsEqualIID(id, IID_IUnknown) && !IsEqualIID(id, IID_IDropTarget)) {
        *object = nullptr;
        return E_NOINTERFACE;
    }

    *object = static_cast<IDropTarget*>(this);
    AddRef();
    return S_OK;
}

ULONG STDMETHODCALLTYPE Win64FileDropTarget::AddRef() {
    return ++references_;
}

ULONG STDMETHODCALLTYPE Win64FileDropTarget::Release() {
    const ULONG remaining = --references_;
    if (remaining == 0) {
        Allocator& allocator = allocator_;
        this->~Win64FileDropTarget();
        if (!allocator.Deallocate(this)) {
            platform::Fatal("The file drop target could not be freed");
        }
    }

    return remaining;
}

bool Win64FileDropTarget::ToClient(POINTL screen, IntVec2& client) const noexcept {
    POINT point{screen.x, screen.y};
    if (!host_ || !ScreenToClient(host_->DropWindow(), &point)) {
        return false;
    }

    client = {point.x, point.y};
    return true;
}

HRESULT STDMETHODCALLTYPE Win64FileDropTarget::DragEnter(IDataObject* data, DWORD, POINTL point,
                                                         DWORD* effect) {
    if (!effect) {
        return E_POINTER;
    }

    IntVec2 client{};
    if (!ToClient(point, client)) {
        *effect = DROPEFFECT_NONE;
        return S_OK;
    }

    // 앞 세션을 먼저 끝낸 뒤 경로를 바꾼다(세션이 옛 경로를 빌려 쥐고 있다).
    OsFileDragSession& session = host_->DropSession();
    session.Leave();
    enterPaths_.Clear();
    // 이름만 읽어 넘긴다(받는 요소가 끄는 동안 형식으로 고른다 — UE DecipherOLEData, 36.10절
    // 개정 4). 읽지 못하면 경로 없이 간다(받는 요소가 놓을 때 정한다).
    const bool files = HasFileList(data);
    if (files && !ReadFileList(data, allocator_, enterPaths_)) {
        Log::Warning(LogWin64FileDrop,
                     "The dragged file names could not be read; the drag goes on without them");
        enterPaths_.Clear();
    }

    const bool accepted = session.Enter(files, AllowsCopy(*effect), client, enterPaths_.View());
    *effect = accepted ? DROPEFFECT_COPY : DROPEFFECT_NONE;
    return S_OK;
}

HRESULT STDMETHODCALLTYPE Win64FileDropTarget::DragOver(DWORD, POINTL point, DWORD* effect) {
    if (!effect) {
        return E_POINTER;
    }

    IntVec2 client{};
    const bool accepted =
        ToClient(point, client) && host_->DropSession().Over(AllowsCopy(*effect), client);
    *effect = accepted ? DROPEFFECT_COPY : DROPEFFECT_NONE;
    return S_OK;
}

HRESULT STDMETHODCALLTYPE Win64FileDropTarget::DragLeave() {
    if (host_) {
        host_->DropSession().Leave();
    }

    enterPaths_.Clear();
    return S_OK;
}

HRESULT STDMETHODCALLTYPE Win64FileDropTarget::Drop(IDataObject* data, DWORD, POINTL point,
                                                    DWORD* effect) {
    if (!effect) {
        return E_POINTER;
    }

    // Drop의 effect 입력은 DoDragDrop의 결과값이라 원본 허용 효과가 아니다 — 세션이 마지막
    // Enter·Over의 허용 효과로 다시 판정한다.
    IntVec2 client{};
    if (!ToClient(point, client)) {
        if (host_) {
            host_->DropSession().Leave();
        }

        enterPaths_.Clear();
        *effect = DROPEFFECT_NONE;
        return S_OK;
    }

    OsFileDragSession& session = host_->DropSession();
    bool accepted = false;
    if (session.BeginDrop(client)) {
        // 놓을 때 다시 읽는다(Drop의 데이터가 기준이다 — Enter에서 읽지 못했을 수 있다).
        Array<String> paths(allocator_);
        if (ReadFileList(data, allocator_, paths)) {
            accepted = session.Drop(client, paths.View());
        }

        // 경로를 읽지 못했으면 세션을 Leave로 끝낸다(Drop을 보냈으면 이미 끝났다).
        session.Leave();
    }

    enterPaths_.Clear();
    *effect = accepted ? DROPEFFECT_COPY : DROPEFFECT_NONE;
    return S_OK;
}

} // namespace rocks::platform
