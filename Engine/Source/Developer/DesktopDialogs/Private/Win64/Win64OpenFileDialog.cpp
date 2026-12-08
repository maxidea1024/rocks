#include "../DesktopDialogsLog.h"

#include <Core/Diagnostics/Log.h>
#include <Core/FileError.h>
#include <Core/Text/StringBuilder.h>
#include <DesktopDialogs/OpenFileDialog.h>
#include <Platform/Win64/WideString.h>

#include <Platform/Win64/WindowsHeadersBegin.h>

#include <Windows.h>
#include <ShObjIdl.h>

#include <Platform/Win64/WindowsHeadersEnd.h>

// Windows 파일 열기 대화상자다(Docs/Design/RocksStrata/23-AssetImport.ko.md 23장 STD55 — UE
// FDesktopPlatformWindows::FileDialogShared와 같은 IFileOpenDialog). 부르는 동안 단일 스레드 COM을
// 짝 맞춰 연다.
namespace rocks::desktop_dialogs {

namespace {

// 사용자가 대화상자를 닫은 결과다.
constexpr HRESULT CancelledResult = HRESULT_FROM_WIN32(ERROR_CANCELLED);
// 레이블·패턴 문자열의 처음 자리다(넘으면 늘린다).
constexpr usize FilterTextInline = 256;
// OS가 준 파일 경로 길이 상한(UTF-16 단위 — Windows 긴 경로 최대)이다.
constexpr usize MaxPathUnits = 32767;

ErrorCode HresultError(HRESULT result) noexcept {
    return result == E_OUTOFMEMORY ? ErrorCode::OutOfMemory : ErrorCode::IoError;
}

// COM 인터페이스 하나를 쥐고 끝에 Release한다.
template <class T>
class ComRef {
public:
    ComRef() noexcept = default;
    ComRef(const ComRef&) = delete;
    ComRef& operator=(const ComRef&) = delete;

    ~ComRef() noexcept {
        if (pointer_ != nullptr) {
            pointer_->Release();
        }
    }

    T** Out() noexcept {
        return &pointer_;
    }

    T* Get() const noexcept {
        return pointer_;
    }

    T* operator->() const noexcept {
        return pointer_;
    }

private:
    T* pointer_ = nullptr;
};

// 이 호출의 COM 초기화다(성공했으면 끝에 짝 맞춰 CoUninitialize — S_FALSE도 짝이다).
class ComApartment {
public:
    ComApartment() noexcept
        : result_(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE)) {
    }

    ComApartment(const ComApartment&) = delete;
    ComApartment& operator=(const ComApartment&) = delete;

    ~ComApartment() noexcept {
        if (SUCCEEDED(result_)) {
            CoUninitialize();
        }
    }

    HRESULT Result() const noexcept {
        return result_;
    }

private:
    HRESULT result_;
};

Result<void> ToWide(StringView text, platform::windows::WideString& out) noexcept {
    if (const platform::FileStatus status = out.AssignUtf8(text.Data(), text.ByteCount());
        !status) {
        return Result<void>::Failure(FileErrorCode(status));
    }

    return Result<void>::Success();
}

Result<bool> Fail(const char* call, HRESULT result) noexcept {
    Log::Warning(LogDesktopDialogs, "The open file dialog failed in {Call} (HRESULT 0x{Result:x})",
                 StringView(call), static_cast<uint32>(result));
    return Result<bool>::Failure(HresultError(result));
}

} // namespace

Result<bool> ShowOpenFileDialog(Allocator& allocator, const OpenFileDialogArgs& args,
                                Array<String>& paths) noexcept {
    paths.Clear();

    // 필터를 먼저 UTF-16으로 만든다(잘못된 인자는 대화상자를 열기 전에 거부한다).
    const usize filterCount = args.filters.Size();
    Array<platform::windows::WideString> labels(allocator);
    Array<platform::windows::WideString> patterns(allocator);
    Array<COMDLG_FILTERSPEC> specs(allocator);
    if (auto reserved = labels.TryReserve(filterCount); !reserved) {
        return Result<bool>::Failure(reserved.Error());
    }

    if (auto reserved = patterns.TryReserve(filterCount); !reserved) {
        return Result<bool>::Failure(reserved.Error());
    }

    if (auto reserved = specs.TryReserve(filterCount); !reserved) {
        return Result<bool>::Failure(reserved.Error());
    }

    for (const FileDialogFilter& filter : args.filters) {
        StringBuilder<FilterTextInline> label(allocator);
        StringBuilder<FilterTextInline> pattern(allocator);
        if (auto made = AppendFileDialogLabel(filter, label); !made) {
            return Result<bool>::Failure(made.Error());
        }

        if (auto made = AppendFileDialogPattern(filter.extensions, pattern); !made) {
            return Result<bool>::Failure(made.Error());
        }

        platform::windows::WideString wideLabel;
        platform::windows::WideString widePattern;
        if (auto converted = ToWide(label.View(), wideLabel); !converted) {
            return Result<bool>::Failure(converted.Error());
        }

        if (auto converted = ToWide(pattern.View(), widePattern); !converted) {
            return Result<bool>::Failure(converted.Error());
        }

        (void)labels.TryPushBack(rocks::Move(wideLabel));
        (void)patterns.TryPushBack(rocks::Move(widePattern));
    }

    // 옮긴 뒤에도 WideString의 버퍼는 그대로다(자리를 먼저 잡아 옮김이 없다).
    for (usize index = 0; index < filterCount; ++index) {
        (void)specs.TryPushBack(COMDLG_FILTERSPEC{labels[index].Value(), patterns[index].Value()});
    }

    platform::windows::WideString title;
    if (!args.title.IsEmpty()) {
        if (auto converted = ToWide(args.title, title); !converted) {
            return Result<bool>::Failure(converted.Error());
        }
    }

    platform::windows::WideString folder;
    if (!args.initialDirectory.IsEmpty()) {
        if (auto converted = ToWide(args.initialDirectory, folder); !converted) {
            return Result<bool>::Failure(converted.Error());
        }
    }

    const ComApartment apartment;
    if (apartment.Result() == RPC_E_CHANGED_MODE) {
        Log::Warning(LogDesktopDialogs,
                     "The open file dialog needs a single-threaded COM apartment but this thread "
                     "already joined the multithreaded one");
        return Result<bool>::Failure(ErrorCode::Unsupported);
    }

    if (FAILED(apartment.Result())) {
        return Fail("CoInitializeEx", apartment.Result());
    }

    ComRef<IFileOpenDialog> dialog;
    HRESULT result = CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER,
                                      IID_PPV_ARGS(dialog.Out()));
    if (FAILED(result)) {
        return Fail("CoCreateInstance", result);
    }

    // 파일 시스템 항목만, 있는 파일만, 작업 디렉터리를 바꾸지 않음(STD55).
    FILEOPENDIALOGOPTIONS options = 0;
    result = dialog->GetOptions(&options);
    if (FAILED(result)) {
        return Fail("GetOptions", result);
    }

    options |= FOS_FORCEFILESYSTEM | FOS_FILEMUSTEXIST | FOS_PATHMUSTEXIST | FOS_NOCHANGEDIR;
    if (args.multiple) {
        options |= FOS_ALLOWMULTISELECT;
    }

    result = dialog->SetOptions(options);
    if (FAILED(result)) {
        return Fail("SetOptions", result);
    }

    if (title.Value() != nullptr) {
        result = dialog->SetTitle(title.Value());
        if (FAILED(result)) {
            return Fail("SetTitle", result);
        }
    }

    if (!specs.IsEmpty()) {
        result = dialog->SetFileTypes(static_cast<UINT>(specs.Size()), specs.Data());
        if (SUCCEEDED(result)) {
            result = dialog->SetFileTypeIndex(1);
        }

        if (FAILED(result)) {
            return Fail("SetFileTypes", result);
        }
    }

    // 시작 폴더를 쓸 수 없으면 OS 기본 폴더로 연다(알린다).
    if (folder.Value() != nullptr) {
        ComRef<IShellItem> item;
        result = SHCreateItemFromParsingName(folder.Value(), nullptr, IID_PPV_ARGS(item.Out()));
        if (SUCCEEDED(result)) {
            result = dialog->SetFolder(item.Get());
        }

        if (FAILED(result)) {
            Log::Warning(LogDesktopDialogs,
                         "The start folder '{Folder}' of the open file dialog could not be used "
                         "(HRESULT 0x{Result:x}); the dialog opens at its default folder",
                         args.initialDirectory, static_cast<uint32>(result));
        }
    }

    result = dialog->Show(static_cast<HWND>(args.parent.window));
    if (result == CancelledResult) {
        return Result<bool>::Success(false);
    }

    if (FAILED(result)) {
        return Fail("Show", result);
    }

    ComRef<IShellItemArray> chosen;
    result = dialog->GetResults(chosen.Out());
    if (FAILED(result)) {
        return Fail("GetResults", result);
    }

    DWORD count = 0;
    result = chosen->GetCount(&count);
    if (FAILED(result)) {
        return Fail("GetCount", result);
    }

    if (auto reserved = paths.TryReserve(count); !reserved) {
        return Result<bool>::Failure(reserved.Error());
    }

    for (DWORD index = 0; index < count; ++index) {
        ComRef<IShellItem> item;
        result = chosen->GetItemAt(index, item.Out());
        PWSTR name = nullptr;
        if (SUCCEEDED(result)) {
            result = item->GetDisplayName(SIGDN_FILESYSPATH, &name);
        }

        if (FAILED(result)) {
            paths.Clear();
            return Fail("GetDisplayName", result);
        }

        platform::windows::Utf8String utf8;
        const platform::FileStatus status =
            utf8.AssignWide(name, platform::windows::WideLength(name, MaxPathUnits));
        CoTaskMemFree(name);
        String path(allocator);
        Result<void> stored = status ? path.TryAssign(StringView(utf8.Value(), utf8.Bytes()))
                                     : Result<void>::Failure(FileErrorCode(status));
        if (!stored) {
            paths.Clear();
            return Result<bool>::Failure(stored.Error());
        }

        (void)paths.TryPushBack(rocks::Move(path));
    }

    return Result<bool>::Success(true);
}

} // namespace rocks::desktop_dialogs
