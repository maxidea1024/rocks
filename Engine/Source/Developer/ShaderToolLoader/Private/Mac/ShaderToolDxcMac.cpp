#include <ShaderToolLoader/ShaderToolLoader.h>
#include <string.h>

// macOS DXC 호출이다(libdxcompiler.dylib, 저장소 macos-arm64 산출물). dxcapi.h는 Windows 밖에서
// WinAdapter.h(COM 형식 흉내 — IUnknown·HRESULT·__uuidof, 표준 라이브러리 헤더를 연다)를 쓴다.
// 그 매크로가 묶음의 뒤 소스로 새지 않게 이 파일은 단독 번역 단위다(규칙 UnityExclude).
// Windows 밖 DXC의 wchar_t는 32 bit(UTF-32)다.
#include <dxc/dxcapi.h>

namespace rocks::shader {

namespace dxc_mac_detail {

// DXC가 요청한 include 이름을 UTF-8로 바꿀 버퍼 크기다.
constexpr usize MaxIncludeNameBytes = MaxShaderToolPathBytes;

// COM 참조 하나다(Release로 놓는다).
template <class T>
class ComRef {
public:
    ComRef() noexcept = default;
    ComRef(const ComRef&) = delete;
    ComRef& operator=(const ComRef&) = delete;

    ~ComRef() {
        Reset();
    }

    T** Out() noexcept {
        Reset();
        return &object_;
    }

    T* Get() const noexcept {
        return object_;
    }

    T* operator->() const noexcept {
        return object_;
    }

    explicit operator bool() const noexcept {
        return object_ != nullptr;
    }

    T* Detach() noexcept {
        T* object = object_;
        object_ = nullptr;
        return object;
    }

    void Reset() noexcept {
        if (object_ != nullptr) {
            object_->Release();
            object_ = nullptr;
        }
    }

private:
    T* object_ = nullptr;
};

ShaderToolLoadStatus DxcCallFailed(HRESULT result) noexcept {
    ShaderToolLoadStatus status;
    status.code = ShaderToolLoadCode::CallFailed;
    status.tool = DxcToolName;
    status.file.nativeError = static_cast<uint32>(result);
    return status;
}

// UTF-8 text를 UTF-32(wchar_t) out[0, capacity)에 NUL로 끝내 쓴다. 쓴 단위 수(NUL 제외)다. 잘못된
// UTF-8이거나 넘치면 -1이다.
isize Utf8ToWide(StringView text, wchar_t* out, usize capacity) noexcept {
    const auto* bytes = reinterpret_cast<const uint8*>(text.Data());
    const usize count = text.ByteCount();
    usize written = 0;
    for (usize index = 0; index < count;) {
        const uint8 lead = bytes[index];
        uint32 code = 0;
        usize length = 0;
        if (lead < 0x80) {
            code = lead;
            length = 1;
        } else if ((lead & 0xE0) == 0xC0) {
            code = lead & 0x1Fu;
            length = 2;
        } else if ((lead & 0xF0) == 0xE0) {
            code = lead & 0x0Fu;
            length = 3;
        } else if ((lead & 0xF8) == 0xF0) {
            code = lead & 0x07u;
            length = 4;
        } else {
            return -1;
        }

        if (index + length > count) {
            return -1;
        }

        for (usize next = 1; next < length; ++next) {
            const uint8 trail = bytes[index + next];
            if ((trail & 0xC0) != 0x80) {
                return -1;
            }

            code = (code << 6) | (trail & 0x3Fu);
        }

        if (written + 1 >= capacity) {
            return -1;
        }

        out[written++] = static_cast<wchar_t>(code);
        index += length;
    }

    if (written >= capacity) {
        return -1;
    }

    out[written] = L'\0';
    return static_cast<isize>(written);
}

// UTF-32 text를 UTF-8 out[0, capacity)에 쓴다(NUL 없음). 쓴 byte 수, 넘치거나 잘못되면 -1이다.
isize WideToUtf8(const wchar_t* text, usize units, char* out, usize capacity) noexcept {
    usize written = 0;
    for (usize index = 0; index < units; ++index) {
        const uint32 code = static_cast<uint32>(text[index]);
        uint8 encoded[4];
        usize length = 0;
        if (code < 0x80) {
            encoded[0] = static_cast<uint8>(code);
            length = 1;
        } else if (code < 0x800) {
            encoded[0] = static_cast<uint8>(0xC0 | (code >> 6));
            encoded[1] = static_cast<uint8>(0x80 | (code & 0x3F));
            length = 2;
        } else if (code < 0x10000) {
            encoded[0] = static_cast<uint8>(0xE0 | (code >> 12));
            encoded[1] = static_cast<uint8>(0x80 | ((code >> 6) & 0x3F));
            encoded[2] = static_cast<uint8>(0x80 | (code & 0x3F));
            length = 3;
        } else if (code < 0x110000) {
            encoded[0] = static_cast<uint8>(0xF0 | (code >> 18));
            encoded[1] = static_cast<uint8>(0x80 | ((code >> 12) & 0x3F));
            encoded[2] = static_cast<uint8>(0x80 | ((code >> 6) & 0x3F));
            encoded[3] = static_cast<uint8>(0x80 | (code & 0x3F));
            length = 4;
        } else {
            return -1;
        }

        if (written + length > capacity) {
            return -1;
        }

        memcpy(out + written, encoded, length);
        written += length;
    }

    return static_cast<isize>(written);
}

usize WideLength(const wchar_t* text, usize limit) noexcept {
    usize length = 0;
    while (length < limit && text[length] != L'\0') {
        ++length;
    }

    return length;
}

// IDxcIncludeHandler를 DxcIncludeSource에 잇는다. 호출 스택에만 살고 DXC는 Compile 동안만 쥐므로
// 참조 수로 지우지 않는다.
class IncludeHandler final : public IDxcIncludeHandler {
public:
    IncludeHandler(IDxcUtils* utils, const DxcIncludeSource& source) noexcept
        : utils_(utils), source_(source) {
    }

    HRESULT STDMETHODCALLTYPE LoadSource(LPCWSTR fileName, IDxcBlob** include) override {
        if (include == nullptr) {
            return E_POINTER;
        }

        *include = nullptr;
        if (fileName == nullptr || source_.load == nullptr) {
            return E_INVALIDARG;
        }

        char name[MaxIncludeNameBytes];
        const isize converted =
            WideToUtf8(fileName, WideLength(fileName, MaxIncludeNameBytes), name, sizeof(name));
        if (converted < 0) {
            return E_INVALIDARG;
        }

        Span<const uint8> bytes;
        if (!source_.load(source_.context, StringView(name, static_cast<usize>(converted)),
                          bytes)) {
            return HRESULT_FROM_WIN32(ERROR_FILE_NOT_FOUND);
        }

        ComRef<IDxcBlobEncoding> blob;
        const HRESULT created = utils_->CreateBlob(bytes.Data(), static_cast<UINT32>(bytes.Size()),
                                                   DXC_CP_UTF8, blob.Out());
        if (FAILED(created)) {
            return created;
        }

        *include = blob.Detach();
        return S_OK;
    }

    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID id, void** object) override {
        if (object == nullptr) {
            return E_POINTER;
        }

        if (IsEqualIID(id, __uuidof(IDxcIncludeHandler)) || IsEqualIID(id, __uuidof(IUnknown))) {
            *object = static_cast<IDxcIncludeHandler*>(this);
            AddRef();
            return S_OK;
        }

        *object = nullptr;
        return E_NOINTERFACE;
    }

    ULONG STDMETHODCALLTYPE AddRef() override {
        return ++references_;
    }

    ULONG STDMETHODCALLTYPE Release() override {
        return --references_;
    }

private:
    IDxcUtils* utils_;
    const DxcIncludeSource& source_;
    ULONG references_ = 1;
};

// UTF-8 인자를 UTF-32로 바꿔 storage에 잇달아 두고 시작 주소를 pointers에 둔다.
bool ConvertArguments(Span<const StringView> arguments, StringView sourceName,
                      Array<wchar_t>& storage, Array<const wchar_t*>& pointers) noexcept {
    usize units = sourceName.ByteCount() + 1;
    for (const StringView argument : arguments) {
        units += argument.ByteCount() + 1;
    }

    // UTF-32 단위 수는 UTF-8 byte 수를 넘지 않는다. 먼저 다 잡아 두어 주소가 바뀌지 않게 한다.
    if (!storage.TryResize(units)) {
        return false;
    }

    usize used = 0;
    const auto convert = [&storage, &pointers, &used](StringView text) noexcept {
        const isize converted = Utf8ToWide(text, storage.Data() + used, storage.Size() - used);
        if (converted < 0 || !pointers.TryPushBack(storage.Data() + used)) {
            return false;
        }

        used += static_cast<usize>(converted) + 1;
        return true;
    };
    for (const StringView argument : arguments) {
        if (!convert(argument)) {
            return false;
        }
    }

    // IDxcCompiler3는 위치 인자를 주 파일 이름으로 쓴다.
    return sourceName.IsEmpty() || convert(sourceName);
}

} // namespace dxc_mac_detail

ShaderToolLoadStatus QueryDxcVersion(const DxcFunctions& functions, uint32& major,
                                     uint32& minor) noexcept {
    using namespace dxc_mac_detail;
    major = 0;
    minor = 0;
    ShaderToolLoadStatus status;
    status.tool = DxcToolName;
    void* address = functions.address[DxcFunctions::CreateInstance];
    if (address == nullptr) {
        status.code = ShaderToolLoadCode::WrongState;
        return status;
    }

    const auto create = reinterpret_cast<DxcCreateInstanceProc>(address);
    ComRef<IDxcVersionInfo> info;
    const HRESULT created = create(CLSID_DxcCompiler, IID_PPV_ARGS(info.Out()));
    if (FAILED(created) || !info) {
        status.code = ShaderToolLoadCode::CallFailed;
        status.file.nativeError = static_cast<uint32>(created);
        return status;
    }

    UINT32 versionMajor = 0;
    UINT32 versionMinor = 0;
    const HRESULT read = info->GetVersion(&versionMajor, &versionMinor);
    if (FAILED(read)) {
        status.code = ShaderToolLoadCode::CallFailed;
        status.file.nativeError = static_cast<uint32>(read);
        return status;
    }

    major = versionMajor;
    minor = versionMinor;
    return status;
}

ShaderToolLoadStatus CompileWithDxc(const DxcFunctions& functions, const DxcCompileRequest& request,
                                    DxcCompileResult& result) noexcept {
    using namespace dxc_mac_detail;
    result.object.Clear();
    result.diagnostics.Clear();
    result.pdb.Clear();
    result.pdbName.Clear();
    result.compiled = false;
    ShaderToolLoadStatus status;
    status.tool = DxcToolName;
    void* address = functions.address[DxcFunctions::CreateInstance];
    if (address == nullptr) {
        status.code = ShaderToolLoadCode::WrongState;
        return status;
    }

    const auto create = reinterpret_cast<DxcCreateInstanceProc>(address);
    ComRef<IDxcCompiler3> compiler;
    ComRef<IDxcUtils> utils;
    if (const HRESULT created = create(CLSID_DxcCompiler, IID_PPV_ARGS(compiler.Out()));
        FAILED(created)) {
        return DxcCallFailed(created);
    }

    if (const HRESULT created = create(CLSID_DxcUtils, IID_PPV_ARGS(utils.Out()));
        FAILED(created)) {
        return DxcCallFailed(created);
    }

    Array<wchar_t> storage(result.object.GetAllocator());
    Array<const wchar_t*> arguments(result.object.GetAllocator());
    if (!ConvertArguments(request.arguments, request.sourceName, storage, arguments)) {
        status.code = ShaderToolLoadCode::InvalidArgument;
        return status;
    }

    const DxcIncludeSource none;
    IncludeHandler handler(utils.Get(), request.includes != nullptr ? *request.includes : none);
    DxcBuffer source = {};
    source.Ptr = request.source.Data();
    source.Size = request.source.ByteCount();
    source.Encoding = DXC_CP_UTF8;
    ComRef<IDxcResult> compiled;
    if (const HRESULT ran = compiler->Compile(&source, const_cast<LPCWSTR*>(arguments.Data()),
                                              static_cast<UINT32>(arguments.Size()), &handler,
                                              IID_PPV_ARGS(compiled.Out()));
        FAILED(ran)) {
        return DxcCallFailed(ran);
    }

    ComRef<IDxcBlobUtf8> errors;
    if (SUCCEEDED(compiled->GetOutput(DXC_OUT_ERRORS, IID_PPV_ARGS(errors.Out()), nullptr)) &&
        errors && errors->GetStringLength() > 0 &&
        !result.diagnostics.TryAppend(
            StringView(errors->GetStringPointer(), errors->GetStringLength()))) {
        return DxcCallFailed(E_OUTOFMEMORY);
    }

    HRESULT compileStatus = E_FAIL;
    if (const HRESULT read = compiled->GetStatus(&compileStatus); FAILED(read)) {
        return DxcCallFailed(read);
    }

    if (FAILED(compileStatus)) {
        return status;
    }

    ComRef<IDxcBlob> object;
    if (const HRESULT read =
            compiled->GetOutput(DXC_OUT_OBJECT, IID_PPV_ARGS(object.Out()), nullptr);
        FAILED(read) || !object) {
        return DxcCallFailed(FAILED(read) ? read : E_FAIL);
    }

    const auto* bytes = static_cast<const uint8*>(object->GetBufferPointer());
    if (!result.object.TryAppend(Span<const uint8>(bytes, object->GetBufferSize()))) {
        return DxcCallFailed(E_OUTOFMEMORY);
    }

    // -Zi의 PDB와 그 이름(ShaderSystem 16.3절 SSD73)이다. -Zi가 없으면 출력이 없다.
    if (compiled->HasOutput(DXC_OUT_PDB)) {
        ComRef<IDxcBlob> pdb;
        ComRef<IDxcBlobWide> name;
        if (const HRESULT read =
                compiled->GetOutput(DXC_OUT_PDB, IID_PPV_ARGS(pdb.Out()), name.Out());
            FAILED(read) || !pdb) {
            return DxcCallFailed(FAILED(read) ? read : E_FAIL);
        }

        const auto* pdbBytes = static_cast<const uint8*>(pdb->GetBufferPointer());
        if (!result.pdb.TryAppend(Span<const uint8>(pdbBytes, pdb->GetBufferSize()))) {
            return DxcCallFailed(E_OUTOFMEMORY);
        }

        if (name && name->GetStringLength() > 0) {
            char text[MaxShaderToolPathBytes];
            const isize converted =
                WideToUtf8(name->GetStringPointer(), name->GetStringLength(), text, sizeof(text));
            if (converted < 0 ||
                !result.pdbName.TryAssign(StringView(text, static_cast<usize>(converted)))) {
                return DxcCallFailed(E_OUTOFMEMORY);
            }
        }
    }

    result.compiled = true;
    return status;
}

} // namespace rocks::shader
