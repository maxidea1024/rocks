#pragma once

#include "ChromiumCounted.h"

#include <Core/Containers/Array.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>

namespace rocks::web {

// 메모리에 있는 HTML 문서 하나를 네트워크 대신 답하는 CEF 자원 처리기다(Browser::LoadText). 답마다
// 새로 만든다. CEF가 자기 IO 스레드에서 부른다.
class ChromiumDocument final : public ChromiumCounted {
public:
    // html을 복사해 만든다. 실패하면 nullptr이다. 돌려준 포인터는 참조 하나를 가진다.
    static cef_resource_handler_t* Create(Allocator& allocator, const ChromiumFunctions& functions,
                                          StringView html) noexcept;

    ChromiumDocument(Allocator& allocator, const ChromiumFunctions& functions) noexcept;

private:
    void Destroy() noexcept override;

    static void CEF_CALLBACK GetResponseHeaders(cef_resource_handler_t* self,
                                                cef_response_t* response, int64_t* length,
                                                cef_string_t* redirectUrl);
    static int CEF_CALLBACK Read(cef_resource_handler_t* self, void* out, int capacity,
                                 int* bytesRead, cef_resource_read_callback_t* callback);

    Allocator& allocator_;
    const ChromiumFunctions& functions_;
    ChromiumHandler<cef_resource_handler_t> handler_;
    Array<uint8> bytes_;
    usize position_ = 0;
};

} // namespace rocks::web
