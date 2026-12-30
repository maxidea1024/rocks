#include <Core/FileError.h>
#include <Platform/Win64/ComApartment.h>
#include <Platform/Win64/ComRef.h>
#include <Platform/Win64/WideString.h>
#include <SourceCodeAccess/SourceCodeLauncher.h>

#include <Platform/Win64/WindowsHeadersBegin.h>
#include <Windows.h>
#include <OleAuto.h>
#include <objbase.h>
#include <Platform/Win64/WindowsHeadersEnd.h>

// 실행 중인 Visual Studio를 COM 자동화(DTE)로 부른다(Docs/Design/ScriptRuntime/36-EI6f4.ko.md
// 32.125절 d2-D1·d2-D4 — UE VisualStudioSourceCodeAccessor.cpp
// RetrieveOpenedVisualStudioSolutionsViaDTE· OpenVisualStudioFilesInternalViaDTE). 형식 라이브러리
// 없이 IDispatch 이름 호출만 쓴다.
namespace rocks::source_code {

namespace {

using platform::windows::ComRef;

// ROT 표시 이름의 DTE 머리다(판마다 `!VisualStudio.DTE.18.0:<pid>`).
constexpr wchar_t DteMonikerPrefix[] = L"!VisualStudio.DTE.";
constexpr usize DteMonikerPrefixUnits = sizeof(DteMonikerPrefix) / sizeof(wchar_t) - 1;
// 함께 보는 인스턴스 수의 상한이다(넘는 것은 보지 않는다).
constexpr usize MaxDteInstances = 16;
// EnvDTE vsViewKindTextView다(코드 편집기로 연다).
constexpr wchar_t DteTextViewKind[] = L"{7651A703-06E5-11D1-8EBD-00A0C90F26EA}";
// DTE 멤버 이름이다.
constexpr wchar_t DteSolutionName[] = L"Solution";
constexpr wchar_t DteFullName[] = L"FullName";
constexpr wchar_t DteMainWindowName[] = L"MainWindow";
constexpr wchar_t DteActivateName[] = L"Activate";
constexpr wchar_t DteItemOperationsName[] = L"ItemOperations";
constexpr wchar_t DteOpenFileName[] = L"OpenFile";
constexpr wchar_t DteDocumentName[] = L"Document";
constexpr wchar_t DteSelectionName[] = L"Selection";
constexpr wchar_t DteMoveToLineAndOffsetName[] = L"MoveToLineAndOffset";
constexpr wchar_t DteGotoLineName[] = L"GotoLine";

// VARIANT 하나를 소유한다(끝에 VariantClear).
class DteVariant {
public:
    DteVariant() noexcept {
        VariantInit(&value_);
    }

    DteVariant(const DteVariant&) = delete;
    DteVariant& operator=(const DteVariant&) = delete;

    ~DteVariant() noexcept {
        (void)VariantClear(&value_);
    }

    VARIANT* Get() noexcept {
        return &value_;
    }

    // IDispatch 값이면 그 참조를 out으로 옮긴다(비거나 다른 형식이면 out은 빈다).
    void TakeDispatch(ComRef<IDispatch>& out) noexcept {
        out.Reset();
        if (value_.vt == VT_DISPATCH && value_.pdispVal != nullptr) {
            out.Attach(value_.pdispVal);
            value_.vt = VT_EMPTY;
            value_.pdispVal = nullptr;
        }
    }

private:
    VARIANT value_;
};

// BSTR 하나를 소유한다.
class DteBstr {
public:
    explicit DteBstr(const wchar_t* text) noexcept : value_(SysAllocString(text)) {
    }

    DteBstr(const DteBstr&) = delete;
    DteBstr& operator=(const DteBstr&) = delete;

    ~DteBstr() noexcept {
        SysFreeString(value_);
    }

    BSTR Get() const noexcept {
        return value_;
    }

private:
    BSTR value_;
};

bool IsDteBusy(HRESULT result) noexcept {
    return result == RPC_E_CALL_REJECTED || result == RPC_E_SERVERCALL_RETRYLATER;
}

// 실패 HRESULT를 결과로 옮긴다(바쁨은 Busy 값, 그 밖은 DependencyFailed).
Result<VisualStudioOpen> DteFailure(HRESULT result) noexcept {
    if (IsDteBusy(result)) {
        return Result<VisualStudioOpen>::Success(VisualStudioOpen::Busy);
    }

    return Result<VisualStudioOpen>::Failure(ErrorCode::DependencyFailed);
}

// 이름으로 멤버를 부른다. arguments는 IDispatch 규칙대로 마지막 인자가 먼저다.
HRESULT InvokeDte(IDispatch* target, const wchar_t* name, WORD flags, VARIANT* arguments,
                  UINT count, VARIANT* result) noexcept {
    DISPID id = 0;
    LPOLESTR names[] = {const_cast<LPOLESTR>(name)};
    const HRESULT found = target->GetIDsOfNames(IID_NULL, names, 1, LOCALE_USER_DEFAULT, &id);
    if (FAILED(found)) {
        return found;
    }

    DISPPARAMS parameters{arguments, nullptr, count, 0};
    return target->Invoke(id, IID_NULL, LOCALE_USER_DEFAULT, flags, &parameters, result, nullptr,
                          nullptr);
}

// 객체 속성 하나를 읽는다. 성공해도 값이 없으면 out은 빈다(아직 준비되지 않음).
HRESULT GetDteObject(IDispatch* target, const wchar_t* name, ComRef<IDispatch>& out) noexcept {
    DteVariant value;
    const HRESULT read = InvokeDte(target, name, DISPATCH_PROPERTYGET, nullptr, 0, value.Get());
    if (SUCCEEDED(read)) {
        value.TakeDispatch(out);
    }

    return read;
}

// 인스턴스의 열린 솔루션 파일 경로를 UTF-8로 읽는다. 없거나 읽지 못하면 거짓이다.
bool ReadDteSolutionPath(IDispatch* dte, platform::windows::Utf8String& path) noexcept {
    ComRef<IDispatch> solution;
    if (FAILED(GetDteObject(dte, DteSolutionName, solution)) || !solution) {
        return false;
    }

    DteVariant name;
    if (FAILED(
            InvokeDte(solution.Get(), DteFullName, DISPATCH_PROPERTYGET, nullptr, 0, name.Get())) ||
        name.Get()->vt != VT_BSTR || name.Get()->bstrVal == nullptr) {
        return false;
    }

    const usize units = SysStringLen(name.Get()->bstrVal);
    return units > 0 && path.AssignWide(name.Get()->bstrVal, units);
}

// 솔루션 파일 경로에서 폴더 부분이다(마지막 구분자 앞).
StringView DteSolutionFolder(StringView solution) noexcept {
    usize end = solution.ByteCount();
    while (end > 0 && solution.Data()[end - 1] != '\\' && solution.Data()[end - 1] != '/') {
        --end;
    }

    return StringView(solution.Data(), end);
}

// ROT의 DTE 인스턴스를 모은다. 읽지 못한 항목은 건너뛴다. ROT 자체를 열지 못하면 실패 HRESULT다.
HRESULT CollectDteInstances(ComRef<IDispatch> (&instances)[MaxDteInstances],
                            usize& count) noexcept {
    count = 0;
    ComRef<IRunningObjectTable> table;
    if (const HRESULT opened = GetRunningObjectTable(0, table.Out()); FAILED(opened)) {
        return opened;
    }

    ComRef<IEnumMoniker> monikers;
    if (const HRESULT listed = table->EnumRunning(monikers.Out()); FAILED(listed)) {
        return listed;
    }

    ComRef<IBindCtx> binding;
    if (const HRESULT made = CreateBindCtx(0, binding.Out()); FAILED(made)) {
        return made;
    }

    while (count < MaxDteInstances) {
        ComRef<IMoniker> moniker;
        ULONG fetched = 0;
        if (monikers->Next(1, moniker.Out(), &fetched) != S_OK || fetched == 0) {
            break;
        }

        LPOLESTR display = nullptr;
        if (FAILED(moniker->GetDisplayName(binding.Get(), nullptr, &display)) ||
            display == nullptr) {
            continue;
        }

        const bool isDte = wcsncmp(display, DteMonikerPrefix, DteMonikerPrefixUnits) == 0;
        CoTaskMemFree(display);
        if (!isDte) {
            continue;
        }

        ComRef<IUnknown> object;
        if (FAILED(table->GetObject(moniker.Get(), object.Out())) || !object) {
            continue;
        }

        if (SUCCEEDED(object.TryQueryAs(instances[count])) && instances[count]) {
            ++count;
        }
    }

    return S_OK;
}

// 인자 VARIANT를 채운다.
void SetDteLong(VARIANT& value, uint32 number) noexcept {
    value.vt = VT_I4;
    value.lVal = static_cast<LONG>(number);
}

void SetDteBool(VARIANT& value, bool flag) noexcept {
    value.vt = VT_BOOL;
    value.boolVal = flag ? VARIANT_TRUE : VARIANT_FALSE;
}

void SetDteString(VARIANT& value, BSTR text) noexcept {
    value.vt = VT_BSTR;
    value.bstrVal = text;
}

// 고른 인스턴스에서 열고 옮긴다(UE OpenVisualStudioFilesInternalViaDTE 순서).
Result<VisualStudioOpen> OpenInDte(IDispatch* dte, const wchar_t* path, uint32 line,
                                   uint32 column) noexcept {
    ComRef<IDispatch> window;
    if (const HRESULT read = GetDteObject(dte, DteMainWindowName, window); FAILED(read)) {
        return DteFailure(read);
    }

    if (!window) {
        return Result<VisualStudioOpen>::Success(VisualStudioOpen::Busy);
    }

    if (const HRESULT activated =
            InvokeDte(window.Get(), DteActivateName, DISPATCH_METHOD, nullptr, 0, nullptr);
        FAILED(activated)) {
        return DteFailure(activated);
    }

    ComRef<IDispatch> operations;
    if (const HRESULT read = GetDteObject(dte, DteItemOperationsName, operations); FAILED(read)) {
        return DteFailure(read);
    }

    if (!operations) {
        return Result<VisualStudioOpen>::Success(VisualStudioOpen::Busy);
    }

    const DteBstr file(path);
    const DteBstr kind(DteTextViewKind);
    if (file.Get() == nullptr || kind.Get() == nullptr) {
        return Result<VisualStudioOpen>::Failure(ErrorCode::OutOfMemory);
    }

    VARIANT openArguments[2];
    SetDteString(openArguments[0], kind.Get());
    SetDteString(openArguments[1], file.Get());
    DteVariant opened;
    if (const HRESULT result = InvokeDte(operations.Get(), DteOpenFileName, DISPATCH_METHOD,
                                         openArguments, 2, opened.Get());
        FAILED(result)) {
        return DteFailure(result);
    }

    // 연 창의 문서에서 옮긴다(ActiveDocument는 재시도 사이에 다른 탭일 수 있다 — d2 리뷰 S2).
    // 열린 뒤에는 문서·선택이 잠시 없을 수 있다(UE는 0.1 s씩 다섯 번 — 여기서는 Busy로 돌려 셸
    // Tick이 다시 부른다).
    ComRef<IDispatch> openedWindow;
    opened.TakeDispatch(openedWindow);
    if (!openedWindow) {
        return Result<VisualStudioOpen>::Success(VisualStudioOpen::Busy);
    }

    ComRef<IDispatch> document;
    if (const HRESULT read = GetDteObject(openedWindow.Get(), DteDocumentName, document);
        FAILED(read)) {
        return DteFailure(read);
    }

    ComRef<IDispatch> selection;
    if (!document) {
        return Result<VisualStudioOpen>::Success(VisualStudioOpen::Busy);
    }

    if (const HRESULT read = GetDteObject(document.Get(), DteSelectionName, selection);
        FAILED(read)) {
        return DteFailure(read);
    }

    if (!selection) {
        return Result<VisualStudioOpen>::Success(VisualStudioOpen::Busy);
    }

    VARIANT moveArguments[3];
    SetDteBool(moveArguments[0], false);
    SetDteLong(moveArguments[1], column);
    SetDteLong(moveArguments[2], line);
    const HRESULT moved = InvokeDte(selection.Get(), DteMoveToLineAndOffsetName, DISPATCH_METHOD,
                                    moveArguments, 3, nullptr);
    if (IsDteBusy(moved)) {
        return Result<VisualStudioOpen>::Success(VisualStudioOpen::Busy);
    }

    if (SUCCEEDED(moved)) {
        return Result<VisualStudioOpen>::Success(VisualStudioOpen::Opened);
    }

    // 열이 줄 밖이면 줄만 옮긴다(UE와 같다). 이것도 실패하면 파일만 열렸다.
    VARIANT gotoArguments[2];
    SetDteBool(gotoArguments[0], true);
    SetDteLong(gotoArguments[1], line);
    const HRESULT went =
        InvokeDte(selection.Get(), DteGotoLineName, DISPATCH_METHOD, gotoArguments, 2, nullptr);
    if (IsDteBusy(went)) {
        return Result<VisualStudioOpen>::Success(VisualStudioOpen::Busy);
    }

    return Result<VisualStudioOpen>::Success(SUCCEEDED(went) ? VisualStudioOpen::Opened
                                                             : VisualStudioOpen::OpenedWithoutLine);
}

} // namespace

Result<VisualStudioOpen>
PlatformSourceCodeLauncher::OpenInRunningVisualStudio(StringView path, uint32 line,
                                                      uint32 column) noexcept {
    if (auto checked = CheckSourceFile(path); !checked) {
        return Result<VisualStudioOpen>::Failure(checked.Error());
    }

    // Visual Studio는 Windows 구분자를 쓴다.
    platform::windows::WideString wide;
    if (const platform::FileStatus converted = wide.AssignUtf8(path.Data(), path.ByteCount());
        !converted) {
        return Result<VisualStudioOpen>::Failure(FileErrorCode(converted));
    }

    for (usize index = 0; index < wide.Units(); ++index) {
        if (wide.Value()[index] == L'/') {
            wide.Value()[index] = L'\\';
        }
    }

    const platform::windows::ComApartment apartment;
    if (!apartment.CanCall()) {
        return Result<VisualStudioOpen>::Failure(ErrorCode::DependencyFailed);
    }

    ComRef<IDispatch> instances[MaxDteInstances];
    usize count = 0;
    if (FAILED(CollectDteInstances(instances, count))) {
        return Result<VisualStudioOpen>::Failure(ErrorCode::DependencyFailed);
    }

    if (count == 0) {
        return Result<VisualStudioOpen>::Success(VisualStudioOpen::NoInstance);
    }

    usize chosen = 0;
    for (usize index = 0; index < count; ++index) {
        platform::windows::Utf8String solution;
        if (ReadDteSolutionPath(instances[index].Get(), solution) &&
            detail::IsPathInFolder(
                DteSolutionFolder(StringView(solution.Value(), solution.Bytes())), path)) {
            chosen = index;
            break;
        }
    }

    return OpenInDte(instances[chosen].Get(), wide.Value(), line, column);
}

} // namespace rocks::source_code
