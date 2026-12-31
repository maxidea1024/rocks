#include "ChromiumClient.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <Platform/Memory.h>

#include "ChromiumDocument.h"
#include "ChromiumLog.h"
#include "ChromiumText.h"

namespace rocks::web {

namespace {

// 도우미 프로그램이 window.rocks.postMessage를 보내는 메시지 이름이다
// (Engine/Source/ThirdParty/Cef/Build/RocksWebHelper.cpp와 같다).
constexpr StringView ScriptMessageName = "rocks.postMessage";

// 전하기 전에 쌓아 두는 팝업 요청·메시지의 상한이다. 페이지가 보내는 양으로 메모리가 끝없이 늘지
// 않게 한다.
constexpr usize MaxPendingTexts = 1024;

usize ByteCount(uint32 width, uint32 height) noexcept {
    return static_cast<usize>(width) * height * BrowserFrameBytesPerPixel;
}

// rect를 width × height 안으로 자른다. 남는 것이 없으면 거짓이다.
bool ClipRect(cef_rect_t& rect, uint32 width, uint32 height) noexcept {
    const int right = math::Min(rect.x + rect.width, static_cast<int>(width));
    const int bottom = math::Min(rect.y + rect.height, static_cast<int>(height));
    rect.x = math::Max(rect.x, 0);
    rect.y = math::Max(rect.y, 0);
    rect.width = right - rect.x;
    rect.height = bottom - rect.y;
    return rect.width > 0 && rect.height > 0;
}

input::MouseCursor CursorOf(cef_cursor_type_t type) noexcept {
    using input::MouseCursor;
    switch (type) {
    case CT_HAND:
        return MouseCursor::Hand;
    case CT_IBEAM:
    case CT_VERTICALTEXT:
        return MouseCursor::Text;
    case CT_WAIT:
    case CT_PROGRESS:
        return MouseCursor::Wait;
    case CT_CROSS:
    case CT_CELL:
        return MouseCursor::Crosshair;
    case CT_EASTRESIZE:
    case CT_WESTRESIZE:
    case CT_EASTWESTRESIZE:
    case CT_COLUMNRESIZE:
        return MouseCursor::ResizeHorizontal;
    case CT_NORTHRESIZE:
    case CT_SOUTHRESIZE:
    case CT_NORTHSOUTHRESIZE:
    case CT_ROWRESIZE:
        return MouseCursor::ResizeVertical;
    case CT_NORTHEASTRESIZE:
    case CT_SOUTHWESTRESIZE:
    case CT_NORTHEASTSOUTHWESTRESIZE:
        return MouseCursor::ResizeNorthEastSouthWest;
    case CT_NORTHWESTRESIZE:
    case CT_SOUTHEASTRESIZE:
    case CT_NORTHWESTSOUTHEASTRESIZE:
        return MouseCursor::ResizeNorthWestSouthEast;
    case CT_MOVE:
    case CT_GRAB:
    case CT_GRABBING:
        return MouseCursor::Move;
    case CT_NOTALLOWED:
    case CT_NODROP:
        return MouseCursor::Unavailable;
    default:
        return MouseCursor::Arrow;
    }
}

} // namespace

ChromiumClient::ChromiumClient(Allocator& allocator, const ChromiumFunctions& functions,
                               const BrowserViewport& viewport,
                               platform::Atomic<uint32>& openBrowsers) noexcept
    : allocator_(allocator), functions_(functions), openBrowsers_(openBrowsers),
      viewport_(viewport), mail_(allocator), back_(allocator), front_(allocator), popup_(allocator),
      documentUrl_(allocator), documentHtml_(allocator) {
    BindClient();
    BindLoad();
    BindDisplay();
    BindRender();
    BindGuards();
}

Result<ChromiumClient*> ChromiumClient::Create(Allocator& allocator,
                                               const ChromiumFunctions& functions,
                                               const BrowserViewport& viewport,
                                               platform::Atomic<uint32>& openBrowsers) noexcept {
    return MakeCounted<ChromiumClient>(allocator, allocator, functions, viewport, openBrowsers);
}

void ChromiumClient::Destroy() noexcept {
    Allocator& allocator = allocator_;
    this->~ChromiumClient();
    (void)allocator.Deallocate(this);
}

void ChromiumClient::BindClient() noexcept {
    client_.Bind(*this);
    lifeSpan_.Bind(*this);
    client_.api.get_life_span_handler = [](cef_client_t* self) {
        return Owner<ChromiumClient>(self).lifeSpan_.Share();
    };
    client_.api.get_load_handler = [](cef_client_t* self) {
        return Owner<ChromiumClient>(self).load_.Share();
    };
    client_.api.get_display_handler = [](cef_client_t* self) {
        return Owner<ChromiumClient>(self).display_.Share();
    };
    client_.api.get_render_handler = [](cef_client_t* self) {
        return Owner<ChromiumClient>(self).render_.Share();
    };
    client_.api.get_request_handler = [](cef_client_t* self) {
        return Owner<ChromiumClient>(self).request_.Share();
    };
    client_.api.get_context_menu_handler = [](cef_client_t* self) {
        return Owner<ChromiumClient>(self).menu_.Share();
    };
    client_.api.get_jsdialog_handler = [](cef_client_t* self) {
        return Owner<ChromiumClient>(self).scriptDialog_.Share();
    };
    client_.api.get_dialog_handler = [](cef_client_t* self) {
        return Owner<ChromiumClient>(self).fileDialog_.Share();
    };
    client_.api.get_download_handler = [](cef_client_t* self) {
        return Owner<ChromiumClient>(self).download_.Share();
    };
    client_.api.on_process_message_received = [](cef_client_t* self, cef_browser_t* browser,
                                                 cef_frame_t* frame, cef_process_id_t,
                                                 cef_process_message_t* message) -> int {
        ChromiumClient& client = Owner<ChromiumClient>(self);
        const ChromiumRef<cef_browser_t> ownedBrowser(browser);
        const ChromiumRef<cef_frame_t> ownedFrame(frame);
        const ChromiumRef<cef_process_message_t> ownedMessage(message);
        const cef_string_userfree_t name = message->get_name(message);
        String text(client.allocator_);
        const bool ours =
            ReadChromiumText(client.functions_, name, text) && text.View() == ScriptMessageName;
        FreeChromiumText(client.functions_, name);
        if (!ours) {
            return 0;
        }

        const ChromiumRef<cef_list_value_t> arguments(message->get_argument_list(message));
        const cef_string_userfree_t value = arguments->get_string(arguments.Get(), 0);
        client.PushText(client.mail_.messages, value);
        FreeChromiumText(client.functions_, value);
        return 1;
    };

    // 새 창은 열지 않고 알리기만 한다.
    lifeSpan_.api.on_before_popup =
        [](cef_life_span_handler_t* self, cef_browser_t* browser, cef_frame_t* frame, int,
           const cef_string_t* url, const cef_string_t*, cef_window_open_disposition_t, int,
           const cef_popup_features_t*, cef_window_info_t*, cef_client_t** newClient,
           cef_browser_settings_t*, cef_dictionary_value_t** extra, int*) -> int {
        ChromiumClient& client = Owner<ChromiumClient>(self);
        const ChromiumRef<cef_browser_t> ownedBrowser(browser);
        const ChromiumRef<cef_frame_t> ownedFrame(frame);
        // 바꿔 넣을 수 있는 칸의 값도 참조 하나와 함께 온다.
        const ChromiumRef<cef_client_t> ownedClient(newClient != nullptr ? *newClient : nullptr);
        const ChromiumRef<cef_dictionary_value_t> ownedExtra(extra != nullptr ? *extra : nullptr);
        client.PushText(client.mail_.popups, url);
        return 1;
    };
    lifeSpan_.api.on_after_created = [](cef_life_span_handler_t* self, cef_browser_t* browser) {
        const ChromiumRef<cef_browser_t> owned(browser);
        (void)Owner<ChromiumClient>(self).openBrowsers_.FetchAdd<platform::MemoryOrder::Relaxed>(1);
    };
    lifeSpan_.api.on_before_close = [](cef_life_span_handler_t* self, cef_browser_t* browser) {
        const ChromiumRef<cef_browser_t> owned(browser);
        (void)Owner<ChromiumClient>(self).openBrowsers_.FetchSub<platform::MemoryOrder::Release>(1);
    };
}

void ChromiumClient::BindLoad() noexcept {
    load_.Bind(*this);
    load_.api.on_loading_state_change = [](cef_load_handler_t* self, cef_browser_t* browser,
                                           int loading, int canGoBack, int canGoForward) {
        ChromiumClient& client = Owner<ChromiumClient>(self);
        const ChromiumRef<cef_browser_t> owned(browser);
        const platform::LockGuard lock(client.mutex_);
        client.canGoBack_ = canGoBack != 0;
        client.canGoForward_ = canGoForward != 0;
        if (loading != 0) {
            client.loadFailed_ = false;
        }

        client.SetState(loading != 0         ? DocumentState::Loading
                        : client.loadFailed_ ? DocumentState::Failed
                                             : DocumentState::Completed);
    };
    load_.api.on_load_error = [](cef_load_handler_t* self, cef_browser_t* browser,
                                 cef_frame_t* frame, cef_errorcode_t error, const cef_string_t*,
                                 const cef_string_t* url) {
        ChromiumClient& client = Owner<ChromiumClient>(self);
        const ChromiumRef<cef_browser_t> ownedBrowser(browser);
        const ChromiumRef<cef_frame_t> ownedFrame(frame);
        // ERR_ABORTED는 다른 문서로 옮겨 가거나 멈춘 것이라 실패가 아니다.
        if (frame->is_main(frame) == 0 || error == ERR_ABORTED) {
            return;
        }

        String text(client.allocator_);
        (void)ReadChromiumText(client.functions_, url, text);
        Log::Warning(LogWebBrowserChromium, "The web page {Url} could not be loaded (error {Code})",
                     text.View(), static_cast<int32>(error));
        const platform::LockGuard lock(client.mutex_);
        client.loadFailed_ = true;
        client.SetState(DocumentState::Failed);
    };
}

void ChromiumClient::BindDisplay() noexcept {
    display_.Bind(*this);
    display_.api.on_address_change = [](cef_display_handler_t* self, cef_browser_t* browser,
                                        cef_frame_t* frame, const cef_string_t* url) {
        ChromiumClient& client = Owner<ChromiumClient>(self);
        const ChromiumRef<cef_browser_t> ownedBrowser(browser);
        const ChromiumRef<cef_frame_t> ownedFrame(frame);
        if (frame->is_main(frame) == 0) {
            return;
        }

        const platform::LockGuard lock(client.mutex_);
        if (client.begun_ && !client.closed_ &&
            ReadChromiumText(client.functions_, url, client.mail_.url)) {
            client.mail_.urlChanged = true;
        }
    };
    display_.api.on_title_change = [](cef_display_handler_t* self, cef_browser_t* browser,
                                      const cef_string_t* title) {
        ChromiumClient& client = Owner<ChromiumClient>(self);
        const ChromiumRef<cef_browser_t> owned(browser);
        const platform::LockGuard lock(client.mutex_);
        if (client.begun_ && !client.closed_ &&
            ReadChromiumText(client.functions_, title, client.mail_.title)) {
            client.mail_.titleChanged = true;
        }
    };
    display_.api.on_cursor_change = [](cef_display_handler_t* self, cef_browser_t* browser,
                                       cef_cursor_handle_t, cef_cursor_type_t type,
                                       const cef_cursor_info_t*) -> int {
        ChromiumClient& client = Owner<ChromiumClient>(self);
        const ChromiumRef<cef_browser_t> owned(browser);
        const platform::LockGuard lock(client.mutex_);
        client.mail_.cursor = CursorOf(type);
        client.mail_.cursorChanged = !client.closed_;
        return 1;
    };
    display_.api.on_console_message = [](cef_display_handler_t* self, cef_browser_t* browser,
                                         cef_log_severity_t, const cef_string_t* message,
                                         const cef_string_t* source, int line) -> int {
        ChromiumClient& client = Owner<ChromiumClient>(self);
        const ChromiumRef<cef_browser_t> owned(browser);
        String text(client.allocator_);
        String file(client.allocator_);
        if (ReadChromiumText(client.functions_, message, text) &&
            ReadChromiumText(client.functions_, source, file)) {
            Log::Debug(LogWebBrowserChromium, "Web page console: {Message} ({Source}:{Line})",
                       text.View(), file.View(), line);
        }

        return 1;
    };
}

void ChromiumClient::BindRender() noexcept {
    render_.Bind(*this);
    render_.api.get_view_rect = [](cef_render_handler_t* self, cef_browser_t* browser,
                                   cef_rect_t* rect) {
        const ChromiumClient& client = Owner<ChromiumClient>(self);
        const ChromiumRef<cef_browser_t> owned(browser);
        const platform::LockGuard lock(client.mutex_);
        *rect = {0, 0, static_cast<int>(client.viewport_.width),
                 static_cast<int>(client.viewport_.height)};
    };
    render_.api.get_screen_info = [](cef_render_handler_t* self, cef_browser_t* browser,
                                     cef_screen_info_t* info) -> int {
        const ChromiumClient& client = Owner<ChromiumClient>(self);
        const ChromiumRef<cef_browser_t> owned(browser);
        const platform::LockGuard lock(client.mutex_);
        info->device_scale_factor = client.viewport_.scale;
        info->depth = 24;
        info->depth_per_component = 8;
        info->is_monochrome = 0;
        info->rect = {0, 0, static_cast<int>(client.viewport_.width),
                      static_cast<int>(client.viewport_.height)};
        info->available_rect = info->rect;
        return 1;
    };
    render_.api.get_screen_point = [](cef_render_handler_t*, cef_browser_t* browser, int viewX,
                                      int viewY, int* screenX, int* screenY) -> int {
        const ChromiumRef<cef_browser_t> owned(browser);
        *screenX = viewX;
        *screenY = viewY;
        return 1;
    };
    render_.api.on_paint = [](cef_render_handler_t* self, cef_browser_t* browser,
                              cef_paint_element_type_t type, size_t dirtyCount,
                              const cef_rect_t* dirty, const void* buffer, int width, int height) {
        ChromiumClient& client = Owner<ChromiumClient>(self);
        const ChromiumRef<cef_browser_t> owned(browser);
        if (buffer != nullptr && width > 0 && height > 0) {
            client.Paint(type, Span<const cef_rect_t>(dirty, dirtyCount),
                         static_cast<const uint8*>(buffer), static_cast<uint32>(width),
                         static_cast<uint32>(height));
        }

        // 목록은 본 화면에 겹쳐 내므로 본 화면을 다시 그리게 한다.
        if (type == PET_POPUP) {
            const ChromiumRef<cef_browser_host_t> host(browser->get_host(browser));
            host->invalidate(host.Get(), PET_VIEW);
        }
    };
    render_.api.on_popup_show = [](cef_render_handler_t* self, cef_browser_t* browser, int show) {
        ChromiumClient& client = Owner<ChromiumClient>(self);
        const ChromiumRef<cef_browser_t> owned(browser);
        {
            const platform::LockGuard lock(client.mutex_);
            client.popupVisible_ = show != 0;
            client.popup_.width = 0;
            client.popup_.height = 0;
        }

        const ChromiumRef<cef_browser_host_t> host(browser->get_host(browser));
        host->invalidate(host.Get(), PET_VIEW);
    };
    render_.api.on_popup_size = [](cef_render_handler_t* self, cef_browser_t* browser,
                                   const cef_rect_t* rect) {
        ChromiumClient& client = Owner<ChromiumClient>(self);
        const ChromiumRef<cef_browser_t> owned(browser);
        const platform::LockGuard lock(client.mutex_);
        client.popupRect_ = *rect;
    };
    render_.api.on_virtual_keyboard_requested =
        [](cef_render_handler_t* self, cef_browser_t* browser, cef_text_input_mode_t mode) {
            ChromiumClient& client = Owner<ChromiumClient>(self);
            const ChromiumRef<cef_browser_t> owned(browser);
            const platform::LockGuard lock(client.mutex_);
            client.mail_.editable = mode != CEF_TEXT_INPUT_MODE_NONE;
            client.mail_.editableChanged = !client.closed_;
        };
    render_.api.on_ime_composition_range_changed = [](cef_render_handler_t* self,
                                                      cef_browser_t* browser, const cef_range_t*,
                                                      size_t count, const cef_rect_t* bounds) {
        ChromiumClient& client = Owner<ChromiumClient>(self);
        const ChromiumRef<cef_browser_t> owned(browser);
        if (count == 0) {
            return;
        }

        cef_rect_t box = bounds[0];
        int right = box.x + box.width;
        int bottom = box.y + box.height;
        for (usize index = 1; index < count; ++index) {
            const cef_rect_t& each = bounds[index];
            box.x = math::Min(box.x, each.x);
            box.y = math::Min(box.y, each.y);
            right = math::Max(right, each.x + each.width);
            bottom = math::Max(bottom, each.y + each.height);
        }

        const platform::LockGuard lock(client.mutex_);
        client.mail_.composition =
            Box2<float>{{static_cast<float>(box.x), static_cast<float>(box.y)},
                        {static_cast<float>(right), static_cast<float>(bottom)}};
        client.mail_.compositionChanged = !client.closed_;
    };
}

// 네이티브 창을 띄우거나 파일을 받는 기능을 막는다.
void ChromiumClient::BindGuards() noexcept {
    request_.Bind(*this);
    resource_.Bind(*this);
    menu_.Bind(*this);
    scriptDialog_.Bind(*this);
    fileDialog_.Bind(*this);
    download_.Bind(*this);

    request_.api.get_resource_request_handler =
        [](cef_request_handler_t* self, cef_browser_t* browser, cef_frame_t* frame,
           cef_request_t* request, int, int, const cef_string_t*,
           int*) -> cef_resource_request_handler_t* {
        ChromiumClient& client = Owner<ChromiumClient>(self);
        const ChromiumRef<cef_browser_t> ownedBrowser(browser);
        const ChromiumRef<cef_frame_t> ownedFrame(frame);
        const ChromiumRef<cef_request_t> ownedRequest(request);
        return request->get_resource_type(request) == RT_MAIN_FRAME ? client.resource_.Share()
                                                                    : nullptr;
    };
    request_.api.on_render_process_terminated =
        [](cef_request_handler_t* self, cef_browser_t* browser, cef_termination_status_t status,
           int code, const cef_string_t*) {
            ChromiumClient& client = Owner<ChromiumClient>(self);
            const ChromiumRef<cef_browser_t> owned(browser);
            Log::Error(LogWebBrowserChromium,
                       "A web page process ended unexpectedly (status {Status}, code {Code})",
                       static_cast<int32>(status), code);
            const platform::LockGuard lock(client.mutex_);
            client.loadFailed_ = true;
            client.SetState(DocumentState::Failed);
        };
    resource_.api.get_resource_handler = [](cef_resource_request_handler_t* self,
                                            cef_browser_t* browser, cef_frame_t* frame,
                                            cef_request_t* request) -> cef_resource_handler_t* {
        ChromiumClient& client = Owner<ChromiumClient>(self);
        const ChromiumRef<cef_browser_t> ownedBrowser(browser);
        const ChromiumRef<cef_frame_t> ownedFrame(frame);
        const ChromiumRef<cef_request_t> ownedRequest(request);
        const cef_string_userfree_t address = request->get_url(request);
        String url(client.allocator_);
        const bool read = !!ReadChromiumText(client.functions_, address, url);
        FreeChromiumText(client.functions_, address);
        // 요청 주소에는 조각(#…)이 남아 있을 수 있다. 조각은 문서를 가르지 않는다.
        const StringView whole = url.View();
        const usize fragment = whole.Find("#");
        const StringView document =
            fragment != StringView::NotFound ? StringView(whole.Data(), fragment) : whole;
        const platform::LockGuard lock(client.mutex_);
        if (!read || client.documentUrl_.IsEmpty() || document != client.documentUrl_.View()) {
            return nullptr;
        }

        return ChromiumDocument::Create(client.allocator_, client.functions_,
                                        client.documentHtml_.View());
    };
    menu_.api.on_before_context_menu = [](cef_context_menu_handler_t*, cef_browser_t* browser,
                                          cef_frame_t* frame, cef_context_menu_params_t* params,
                                          cef_menu_model_t* model) {
        const ChromiumRef<cef_browser_t> ownedBrowser(browser);
        const ChromiumRef<cef_frame_t> ownedFrame(frame);
        const ChromiumRef<cef_context_menu_params_t> ownedParams(params);
        const ChromiumRef<cef_menu_model_t> ownedModel(model);
        (void)model->clear(model);
    };
    scriptDialog_.api.on_jsdialog = [](cef_jsdialog_handler_t*, cef_browser_t* browser,
                                       const cef_string_t*, cef_jsdialog_type_t,
                                       const cef_string_t*, const cef_string_t*,
                                       cef_jsdialog_callback_t* callback, int* suppress) -> int {
        const ChromiumRef<cef_browser_t> ownedBrowser(browser);
        const ChromiumRef<cef_jsdialog_callback_t> ownedCallback(callback);
        *suppress = 1;
        return 0;
    };
    scriptDialog_.api.on_before_unload_dialog = [](cef_jsdialog_handler_t*, cef_browser_t* browser,
                                                   const cef_string_t*, int,
                                                   cef_jsdialog_callback_t* callback) -> int {
        const ChromiumRef<cef_browser_t> ownedBrowser(browser);
        const ChromiumRef<cef_jsdialog_callback_t> ownedCallback(callback);
        callback->cont(callback, 1, nullptr);
        return 1;
    };
    fileDialog_.api.on_file_dialog =
        [](cef_dialog_handler_t*, cef_browser_t* browser, cef_file_dialog_mode_t,
           const cef_string_t*, const cef_string_t*, cef_string_list_t, cef_string_list_t,
           cef_string_list_t, cef_file_dialog_callback_t* callback) -> int {
        const ChromiumRef<cef_browser_t> ownedBrowser(browser);
        const ChromiumRef<cef_file_dialog_callback_t> ownedCallback(callback);
        callback->cancel(callback);
        return 1;
    };
    download_.api.can_download = [](cef_download_handler_t*, cef_browser_t* browser,
                                    const cef_string_t*, const cef_string_t*) -> int {
        const ChromiumRef<cef_browser_t> owned(browser);
        return 0;
    };
}

void ChromiumClient::SetState(DocumentState state) noexcept {
    if (begun_ && !closed_) {
        mail_.state = state;
        mail_.stateChanged = true;
    }
}

void ChromiumClient::PushText(Array<String>& list, const cef_string_t* text) noexcept {
    String copy(allocator_);
    if (!ReadChromiumText(functions_, text, copy)) {
        return;
    }

    const platform::LockGuard lock(mutex_);
    if (closed_) {
        return;
    }

    if (list.Size() >= MaxPendingTexts || !list.TryPushBack(Move(copy))) {
        Log::Warning(LogWebBrowserChromium,
                     "A web page notice was dropped because too many are waiting");
    }
}

void ChromiumClient::Paint(cef_paint_element_type_t type, Span<const cef_rect_t> dirty,
                           const uint8* pixels, uint32 width, uint32 height) noexcept {
    const platform::LockGuard lock(mutex_);
    if (closed_) {
        return;
    }

    Surface& target = type == PET_VIEW ? back_ : popup_;
    if (target.width != width || target.height != height) {
        target.valid = false;
    }

    // CEF는 늘 화면 전체를 주므로, 앞 화면이 남아 있지 않으면 전부 옮긴다.
    if (!target.valid) {
        if (!target.pixels.TryResize(ByteCount(width, height))) {
            Log::Error(LogWebBrowserChromium,
                       "A web page frame of {Width} x {Height} could not be stored", width, height);
            target.width = 0;
            target.height = 0;
            return;
        }

        target.width = width;
        target.height = height;
        platform::MemoryCopy(target.pixels.Data(), pixels, ByteCount(width, height));
    } else {
        for (cef_rect_t rect : dirty) {
            if (!ClipRect(rect, width, height)) {
                continue;
            }

            const usize bytes = ByteCount(static_cast<uint32>(rect.width), 1);
            for (int row = rect.y; row < rect.y + rect.height; ++row) {
                const usize offset = ByteCount(width, static_cast<uint32>(row)) +
                                     ByteCount(static_cast<uint32>(rect.x), 1);
                platform::MemoryCopy(target.pixels.Data() + offset, pixels + offset, bytes);
            }
        }
    }

    // 목록을 겹친 화면은 CEF의 화면과 다르므로 다음에는 전부 옮긴다.
    target.valid = !popupVisible_;
    if (type == PET_VIEW) {
        BlendPopup();
        painted_ = true;
    }
}

void ChromiumClient::BlendPopup() noexcept {
    if (!popupVisible_ || popup_.width == 0) {
        return;
    }

    const int left = static_cast<int>(static_cast<float>(popupRect_.x) * viewport_.scale);
    const int top = static_cast<int>(static_cast<float>(popupRect_.y) * viewport_.scale);
    cef_rect_t rect{left, top, static_cast<int>(popup_.width), static_cast<int>(popup_.height)};
    if (!ClipRect(rect, back_.width, back_.height)) {
        return;
    }

    for (int row = rect.y; row < rect.y + rect.height; ++row) {
        const uint8* from = popup_.pixels.Data() +
                            ByteCount(popup_.width, static_cast<uint32>(row - top)) +
                            ByteCount(static_cast<uint32>(rect.x - left), 1);
        uint8* to = back_.pixels.Data() + ByteCount(back_.width, static_cast<uint32>(row)) +
                    ByteCount(static_cast<uint32>(rect.x), 1);
        platform::MemoryCopy(to, from, ByteCount(static_cast<uint32>(rect.width), 1));
    }
}

void ChromiumClient::SetViewport(const BrowserViewport& viewport) noexcept {
    const platform::LockGuard lock(mutex_);
    viewport_ = viewport;
}

void ChromiumClient::BeginDocument() noexcept {
    const platform::LockGuard lock(mutex_);
    begun_ = true;
}

Result<void> ChromiumClient::SetDocument(StringView url, StringView html) noexcept {
    String nextUrl(allocator_);
    String nextHtml(allocator_);
    if (auto copied = nextUrl.TryAssign(url); !copied) {
        return copied;
    }

    if (auto copied = nextHtml.TryAssign(html); !copied) {
        return copied;
    }

    const platform::LockGuard lock(mutex_);
    documentUrl_ = Move(nextUrl);
    documentHtml_ = Move(nextHtml);
    return Result<void>::Success();
}

bool ChromiumClient::CanGoBack() const noexcept {
    const platform::LockGuard lock(mutex_);
    return canGoBack_;
}

bool ChromiumClient::CanGoForward() const noexcept {
    const platform::LockGuard lock(mutex_);
    return canGoForward_;
}

void ChromiumClient::Close() noexcept {
    const platform::LockGuard lock(mutex_);
    closed_ = true;
}

void ChromiumClient::Deliver(BrowserObserver& observer) noexcept {
    Mail mail(allocator_);
    bool painted = false;
    {
        const platform::LockGuard lock(mutex_);
        mail = Move(mail_);
        mail_ = Mail(allocator_);
        // 알림이 없는 값은 비어 있지만 다음 알림이 통째로 다시 쓴다.
        painted = painted_;
        painted_ = false;
        if (painted) {
            Surface shown = Move(back_);
            back_ = Move(front_);
            front_ = Move(shown);
            back_.valid = false;
        }
    }

    if (mail.urlChanged) {
        observer.OnUrlChanged(mail.url.View());
    }

    if (mail.titleChanged) {
        observer.OnTitleChanged(mail.title.View());
    }

    if (mail.stateChanged) {
        observer.OnDocumentStateChanged(mail.state);
    }

    if (mail.cursorChanged) {
        observer.OnCursorChanged(mail.cursor);
    }

    if (mail.editableChanged) {
        observer.OnTextInputChanged(mail.editable);
    }

    if (mail.compositionChanged) {
        observer.OnCompositionBoundsChanged(mail.composition);
    }

    for (const String& url : mail.popups) {
        observer.OnPopupRequested(url.View());
    }

    for (const String& message : mail.messages) {
        observer.OnScriptMessage(message.View());
    }

    // front_는 게임 스레드만 만진다.
    if (painted) {
        observer.OnFramePainted({front_.width, front_.height, front_.pixels.View()});
    }
}

} // namespace rocks::web
