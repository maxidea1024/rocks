#include "ChromiumLibrary.h"

#include <Core/Diagnostics/Log.h>
#include <Platform/Path.h>

#include "ChromiumLog.h"
#include "ChromiumPlatform.h"

namespace rocks::web {

namespace {

// 우리가 쓰는 CEF API 판이다. 같은 값으로 커밋한 헤더를 읽는다(ThirdParty Cef의 consumerDefines).
constexpr int ApiVersion = CEF_API_VERSION;

template <class Function>
void Assign(Function& slot, const platform::DynamicSymbol& symbol) noexcept {
    slot = reinterpret_cast<Function>(symbol.address);
}

} // namespace

ChromiumLibrary::ChromiumLibrary(Allocator& allocator) noexcept
    : allocator_(allocator), directory_(allocator) {
}

ChromiumLibrary::~ChromiumLibrary() noexcept {
    if (!lease_.IsHeld()) {
        return;
    }

    // 프로세스가 끝날 때까지 lease를 남겨 libcef를 내리지 않는다.
    alignas(platform::DynamicLibraryLease) static unsigned char
        kept[sizeof(platform::DynamicLibraryLease)];
    ::new (kept) platform::DynamicLibraryLease(Move(lease_));
}

Result<String> ChromiumLibrary::PathOf(StringView relative) const noexcept {
    String path(allocator_);
    if (auto copied = path.TryAssign(directory_.View()); !copied) {
        return Result<String>::Failure(copied.Error());
    }

    if (!relative.IsEmpty()) {
        const char separator = platform::NativePathSeparator();
        if (auto added = path.TryAppend(StringView(&separator, 1)); !added) {
            return Result<String>::Failure(added.Error());
        }

        if (auto added = path.TryAppend(relative); !added) {
            return Result<String>::Failure(added.Error());
        }
    }

    return Result<String>::Success(Move(path));
}

Result<void> ChromiumLibrary::Open(StringView directory) noexcept {
    if (auto copied = directory_.TryAssign(directory); !copied) {
        return copied;
    }

    auto path = PathOf(PlatformChromiumLayout().library);
    if (!path) {
        return Result<void>::Failure(path.Error());
    }

    platform::DynamicLibrary library;
    platform::DynamicLibraryError error;
    const StringView text = path.Value().View();
    if (const platform::FileStatus opened = library.Open(text.Data(), text.ByteCount(), &error);
        !opened) {
        Log::Error(LogWebBrowserChromium,
                   "Web pages are unavailable: {Path} could not be loaded (file code {Code}, OS "
                   "error {Native}) {Text}",
                   text, static_cast<uint32>(opened.code), opened.nativeError,
                   StringView(error.text));
        return Result<void>::Failure(opened.code == platform::FileCode::NotFound
                                         ? ErrorCode::NotFound
                                         : ErrorCode::Unsupported);
    }

    platform::DynamicSymbol symbols[] = {
        {"cef_api_hash"},
        {"cef_initialize"},
        {"cef_shutdown"},
        {"cef_do_message_loop_work"},
        {"cef_browser_host_create_browser_sync"},
        {"cef_parse_url"},
        {"cef_string_utf8_to_utf16"},
        {"cef_string_utf16_to_utf8"},
        {"cef_string_utf16_clear"},
        {"cef_string_utf8_clear"},
        {"cef_string_utf16_set"},
        {"cef_string_userfree_utf16_free"},
    };
    constexpr usize SymbolCount = sizeof(symbols) / sizeof(symbols[0]);
    usize missing = 0;
    if (const platform::FileStatus found = library.Find(symbols, SymbolCount, lease_, &missing);
        !found) {
        Log::Error(LogWebBrowserChromium, "Web pages are unavailable: {Path} has no {Symbol}", text,
                   StringView(missing < SymbolCount ? symbols[missing].name : "symbol"));
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    usize slot = 0;
    Assign(functions_.apiHash, symbols[slot++]);
    Assign(functions_.initialize, symbols[slot++]);
    Assign(functions_.shutdown, symbols[slot++]);
    Assign(functions_.doMessageLoopWork, symbols[slot++]);
    Assign(functions_.createBrowserSync, symbols[slot++]);
    Assign(functions_.parseUrl, symbols[slot++]);
    Assign(functions_.utf8ToUtf16, symbols[slot++]);
    Assign(functions_.utf16ToUtf8, symbols[slot++]);
    Assign(functions_.utf16Clear, symbols[slot++]);
    Assign(functions_.utf8Clear, symbols[slot++]);
    Assign(functions_.utf16Set, symbols[slot++]);
    Assign(functions_.userFree, symbols[slot++]);

    // 첫 CEF 호출이 API 판을 정한다. 판을 모르는 libcef는 null을 준다.
    const char* hash = functions_.apiHash(ApiVersion, 0);
    if (hash == nullptr || StringView(hash) != StringView(CEF_API_HASH_PLATFORM)) {
        Log::Error(LogWebBrowserChromium,
                   "Web pages are unavailable: {Path} does not match CEF API version {Version}",
                   text, ApiVersion);
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    return Result<void>::Success();
}

} // namespace rocks::web
