#include "ChromiumDocument.h"

#include <Core/Math/MathUtility.h>
#include <Platform/Memory.h>

#include "ChromiumText.h"

namespace rocks::web {

ChromiumDocument::ChromiumDocument(Allocator& allocator,
                                   const ChromiumFunctions& functions) noexcept
    : allocator_(allocator), functions_(functions), bytes_(allocator) {
    handler_.Bind(*this);
    handler_.api.open = [](cef_resource_handler_t*, cef_request_t* request, int* handleRequest,
                           cef_callback_t* callback) -> int {
        const ChromiumRef<cef_request_t> ownedRequest(request);
        const ChromiumRef<cef_callback_t> ownedCallback(callback);
        *handleRequest = 1;
        return 1;
    };
    handler_.api.get_response_headers = &GetResponseHeaders;
    handler_.api.read = &Read;
}

cef_resource_handler_t* ChromiumDocument::Create(Allocator& allocator,
                                                 const ChromiumFunctions& functions,
                                                 StringView html) noexcept {
    auto made = MakeCounted<ChromiumDocument>(allocator, allocator, functions);
    if (!made) {
        return nullptr;
    }

    const Span<const uint8> bytes(reinterpret_cast<const uint8*>(html.Data()), html.ByteCount());
    if (auto copied = made.Value()->bytes_.TryAppend(bytes); !copied) {
        (void)made.Value()->ReleaseReference();
        return nullptr;
    }

    return &made.Value()->handler_.api;
}

void ChromiumDocument::Destroy() noexcept {
    Allocator& allocator = allocator_;
    this->~ChromiumDocument();
    (void)allocator.Deallocate(this);
}

void CEF_CALLBACK ChromiumDocument::GetResponseHeaders(cef_resource_handler_t* self,
                                                       cef_response_t* response, int64_t* length,
                                                       cef_string_t*) {
    const ChromiumDocument& document = Owner<ChromiumDocument>(self);
    const ChromiumRef<cef_response_t> owned(response);
    ChromiumText type(document.functions_);
    ChromiumText charset(document.functions_);
    if (type.Assign("text/html") && charset.Assign("utf-8")) {
        response->set_mime_type(response, type.Get());
        response->set_charset(response, charset.Get());
    }

    response->set_status(response, 200);
    *length = static_cast<int64_t>(document.bytes_.Size());
}

int CEF_CALLBACK ChromiumDocument::Read(cef_resource_handler_t* self, void* out, int capacity,
                                        int* bytesRead, cef_resource_read_callback_t* callback) {
    ChromiumDocument& document = Owner<ChromiumDocument>(self);
    const ChromiumRef<cef_resource_read_callback_t> owned(callback);
    const usize left = document.bytes_.Size() - document.position_;
    const usize count = math::Min(left, static_cast<usize>(math::Max(capacity, 0)));
    *bytesRead = static_cast<int>(count);
    if (count == 0) {
        return 0;
    }

    platform::MemoryCopy(out, document.bytes_.Data() + document.position_, count);
    document.position_ += count;
    return 1;
}

} // namespace rocks::web
