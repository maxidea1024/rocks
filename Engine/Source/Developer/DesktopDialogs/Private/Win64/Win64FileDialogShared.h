#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>
#include <DesktopDialogs/FileDialogFilter.h>
#include <Platform/Win64/WideString.h>

#include <Platform/Win64/WindowsHeadersBegin.h>

#include <Windows.h>
#include <ShObjIdl.h>

#include <Platform/Win64/WindowsHeadersEnd.h>

// Windows 공용 파일 대화상자 도우미다(Docs/Design/RocksStrata 23장 STD55·27장 STD97 — 열기·저장·
// 폴더 대화상자가 같은 IFileDialog 준비·COM 짝·경로 변환을 쓴다. UE
// FDesktopPlatformWindows::FileDialogShared).
namespace rocks::desktop_dialogs {

// 사용자가 대화상자를 닫은 결과다.
inline constexpr HRESULT FileDialogCancelled = HRESULT_FROM_WIN32(ERROR_CANCELLED);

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
    ComApartment() noexcept;
    ComApartment(const ComApartment&) = delete;
    ComApartment& operator=(const ComApartment&) = delete;
    ~ComApartment() noexcept;

    // 대화상자를 열 수 있는지다. 이미 다중 스레드 COM이면 Warning과 Unsupported, 그 밖의 실패는
    // Warning과 IoError·OutOfMemory다. dialog는 로그에 쓸 대화상자 이름("open file" 등)이다.
    Result<void> Check(StringView dialog) const noexcept;

private:
    HRESULT result_;
};

// 형식 필터의 UTF-16 문자열과 COM 표다(specs가 labels·patterns 버퍼를 가리킨다 — 함께 산다).
struct WideFileTypes {
    explicit WideFileTypes(Allocator& allocator) noexcept
        : labels(allocator), patterns(allocator), specs(allocator) {
    }

    Array<platform::windows::WideString> labels;
    Array<platform::windows::WideString> patterns;
    Array<COMDLG_FILTERSPEC> specs;
};

// UTF-8을 UTF-16으로 바꾼다(실패는 파일 오류 코드).
Result<void> ToWide(StringView text, platform::windows::WideString& out) noexcept;

// 필터를 UTF-16 표로 만든다(FileDialogFilter 규칙 — 잘못되면 InvalidArgument).
Result<void> BuildWideFileTypes(Allocator& allocator, Span<const FileDialogFilter> filters,
                                WideFileTypes& out) noexcept;

// OS 호출 실패를 Warning으로 남기고 오류로 바꾼다(E_OUTOFMEMORY는 OutOfMemory, 그 밖은 IoError).
ErrorCode FileDialogFailure(StringView dialog, const char* call, HRESULT result) noexcept;

// 대화상자 공통 준비다: 지금 옵션에 extraOptions와 파일 시스템 항목만·작업 디렉터리를 바꾸지 않음을
// 더하고, 제목(비면 OS 기본)·형식 표(첫 형식을 고름)·시작 폴더(쓸 수 없으면 Warning 뒤 OS 기본)를
// 준다. 오류는 FileDialogFailure의 것이다.
Result<void> PrepareFileDialog(IFileDialog& dialog, FILEOPENDIALOGOPTIONS extraOptions,
                               StringView title, const WideFileTypes& types,
                               StringView initialDirectory, StringView dialogName) noexcept;

// 셸 항목의 파일 시스템 경로를 UTF-8로 out에 넣는다. 오류는 FileDialogFailure·할당 오류다.
Result<void> ReadShellItemPath(IShellItem& item, String& out, StringView dialog) noexcept;

} // namespace rocks::desktop_dialogs
