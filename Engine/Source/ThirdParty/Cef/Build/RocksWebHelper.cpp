// Chromium child process program (page renderer, GPU, network). The counterpart of UE's
// EpicWebHelper / UnrealCEFSubProcess.
//
// It is built offline together with the CEF runtime files (Build.ps1, Build.sh) and shipped next to
// libcef in the Cef folder, so every Rocks executable that contains the WebBrowserChromium module
// works without building another program. It uses only the CEF C API and has no engine dependency.
// Besides starting the child process it adds window.rocks.postMessage(text) to the main frame of
// every page, which sends the text to the browser process (ChromiumClient.cpp reads the same
// message name).

#include <stdlib.h>
#include <string.h>

#include <atomic>
#include <new>

#include "include/capi/cef_app_capi.h"
#include "include/capi/cef_render_process_handler_capi.h"
#include "include/capi/cef_v8_capi.h"
#include "include/cef_api_hash.h"

#if !defined(_WIN32)
#include <dlfcn.h>
#include <limits.h>
#include <stdio.h>
#include <unistd.h>
#if defined(__APPLE__)
#include <mach-o/dyld.h>
#endif
#endif

namespace {

// Messages longer than this many UTF-16 units are rejected with a script exception.
constexpr size_t MaxMessageUnits = 1u << 20;

// Functions of libcef. Windows links the import library, the other platforms open the library next
// to this program.
struct Library {
    decltype(&cef_api_hash) apiHash;
    decltype(&cef_execute_process) executeProcess;
    decltype(&cef_string_utf8_to_utf16) utf8ToUtf16;
    decltype(&cef_string_utf16_clear) clear;
    decltype(&cef_string_userfree_utf16_free) userFree;
    decltype(&cef_v8_value_create_object) createObject;
    decltype(&cef_v8_value_create_function) createFunction;
    decltype(&cef_v8_context_get_current_context) currentContext;
    decltype(&cef_process_message_create) createMessage;
};

Library cef;

// A reference handed over by CEF (callback argument or return value). Released at the end of the
// scope.
template <class T>
class Ref {
public:
    explicit Ref(T* object) noexcept : object_(object) {
    }

    ~Ref() noexcept {
        if (object_ != nullptr) {
            object_->base.release(&object_->base);
        }
    }

    Ref(const Ref&) = delete;
    Ref& operator=(const Ref&) = delete;

    T* operator->() const noexcept {
        return object_;
    }

    T* Get() const noexcept {
        return object_;
    }

    // Passes the reference to CEF.
    T* Detach() noexcept {
        T* object = object_;
        object_ = nullptr;
        return object;
    }

    explicit operator bool() const noexcept {
        return object_ != nullptr;
    }

private:
    T* object_;
};

class Text {
public:
    explicit Text(const char* text) noexcept {
        cef.utf8ToUtf16(text, strlen(text), &text_);
    }

    ~Text() noexcept {
        cef.clear(&text_);
    }

    Text(const Text&) = delete;
    Text& operator=(const Text&) = delete;

    const cef_string_t* Get() const noexcept {
        return &text_;
    }

private:
    cef_string_t text_{};
};

// A CEF interface with a reference count. The interface is the first member, so self points to this
// object.
template <class Interface>
struct Counted {
    Interface api{};
    std::atomic<int> references{1};

    Counted() noexcept {
        api.base.size = sizeof(Interface);
        api.base.add_ref = [](cef_base_ref_counted_t* self) { ++From(self)->references; };
        api.base.release = [](cef_base_ref_counted_t* self) -> int {
            if (--From(self)->references != 0) {
                return 0;
            }

            delete From(self);
            return 1;
        };
        api.base.has_one_ref = [](cef_base_ref_counted_t* self) -> int {
            return From(self)->references == 1;
        };
        api.base.has_at_least_one_ref = [](cef_base_ref_counted_t* self) -> int {
            return From(self)->references > 0;
        };
    }

    static Counted* From(void* self) noexcept {
        return static_cast<Counted*>(self);
    }
};

// window.rocks.postMessage(text).
int CEF_CALLBACK PostMessageToBrowser(cef_v8_handler_t*, const cef_string_t*,
                                      cef_v8_value_t* object, size_t count,
                                      cef_v8_value_t* const* arguments, cef_v8_value_t**,
                                      cef_string_t* exception) {
    const Ref<cef_v8_value_t> ownedObject(object);
    cef_string_userfree_t text = nullptr;
    bool isString = false;
    for (size_t index = 0; index < count; ++index) {
        const Ref<cef_v8_value_t> argument(arguments[index]);
        if (index == 0 && argument->is_string(argument.Get())) {
            isString = true;
            text = argument->get_string_value(argument.Get());
        }
    }

    if (count != 1 || !isString) {
        if (text != nullptr) {
            cef.userFree(text);
        }

        constexpr char Usage[] = "rocks.postMessage needs one string";
        cef.utf8ToUtf16(Usage, sizeof(Usage) - 1, exception);
        return 1;
    }

    // CEF returns null for an empty string, which is sent as an empty message.
    if (text != nullptr && text->length > MaxMessageUnits) {
        cef.userFree(text);
        constexpr char TooLong[] = "rocks.postMessage: the message is too long";
        cef.utf8ToUtf16(TooLong, sizeof(TooLong) - 1, exception);
        return 1;
    }

    const Ref<cef_v8_context_t> context(cef.currentContext());
    const Ref<cef_frame_t> frame(context ? context->get_frame(context.Get()) : nullptr);
    if (frame) {
        const Text name("rocks.postMessage");
        Ref<cef_process_message_t> message(cef.createMessage(name.Get()));
        {
            const Ref<cef_list_value_t> list(message->get_argument_list(message.Get()));
            list->set_string(list.Get(), 0, text);
        }

        frame->send_process_message(frame.Get(), PID_BROWSER, message.Detach());
    }

    if (text != nullptr) {
        cef.userFree(text);
    }

    return 1;
}

void CEF_CALLBACK OnContextCreated(cef_render_process_handler_t*, cef_browser_t* browser,
                                   cef_frame_t* frame, cef_v8_context_t* context) {
    const Ref<cef_browser_t> ownedBrowser(browser);
    const Ref<cef_frame_t> ownedFrame(frame);
    const Ref<cef_v8_context_t> ownedContext(context);
    // Embedded frames can hold other sites, so only the main frame talks to the game.
    if (!frame->is_main(frame)) {
        return;
    }

    auto* handler = new (std::nothrow) Counted<cef_v8_handler_t>();
    if (handler == nullptr) {
        return;
    }

    handler->api.execute = &PostMessageToBrowser;
    const Text functionName("postMessage");
    const Text objectName("rocks");
    Ref<cef_v8_value_t> function(cef.createFunction(functionName.Get(), &handler->api));
    Ref<cef_v8_value_t> object(cef.createObject(nullptr, nullptr));
    const Ref<cef_v8_value_t> global(context->get_global(context));
    if (!function || !object || !global) {
        return;
    }

    object->set_value_bykey(object.Get(), functionName.Get(), function.Detach(),
                            V8_PROPERTY_ATTRIBUTE_READONLY);
    global->set_value_bykey(global.Get(), objectName.Get(), object.Detach(),
                            V8_PROPERTY_ATTRIBUTE_NONE);
}

cef_render_process_handler_t* CEF_CALLBACK RenderProcessHandler(cef_app_t*) {
    auto* handler = new (std::nothrow) Counted<cef_render_process_handler_t>();
    if (handler == nullptr) {
        return nullptr;
    }

    handler->api.on_context_created = &OnContextCreated;
    return &handler->api;
}

int Run(const cef_main_args_t& arguments) {
    // The first CEF call selects the API version this program was compiled with.
    const char* hash = cef.apiHash(CEF_API_VERSION, 0);
    if (hash == nullptr || strcmp(hash, CEF_API_HASH_PLATFORM) != 0) {
        return 2;
    }

    auto* app = new (std::nothrow) Counted<cef_app_t>();
    if (app == nullptr) {
        return 3;
    }

    app->api.get_render_process_handler = &RenderProcessHandler;
    // Returns -1 when this is not a Chromium child process (someone started the program by hand).
    const int result = cef.executeProcess(&arguments, &app->api, nullptr);
    return result >= 0 ? result : 4;
}

} // namespace

#if defined(_WIN32)

int __stdcall wWinMain(HINSTANCE instance, HINSTANCE, wchar_t*, int) {
    cef = {&cef_api_hash,
           &cef_execute_process,
           &cef_string_utf8_to_utf16,
           &cef_string_utf16_clear,
           &cef_string_userfree_utf16_free,
           &cef_v8_value_create_object,
           &cef_v8_value_create_function,
           &cef_v8_context_get_current_context,
           &cef_process_message_create};
    cef_main_args_t arguments{};
    arguments.instance = instance;
    return Run(arguments);
}

#else

namespace {

template <class Function>
bool Find(void* library, const char* name, Function& slot) {
    slot = reinterpret_cast<Function>(dlsym(library, name));
    return slot != nullptr;
}

// Directory of this program with a trailing '/'.
bool ProgramDirectory(char* out, size_t capacity) {
    char path[PATH_MAX];
#if defined(__APPLE__)
    uint32_t bytes = sizeof(path);
    if (_NSGetExecutablePath(path, &bytes) != 0) {
        return false;
    }
#else
    const ssize_t bytes = readlink("/proc/self/exe", path, sizeof(path) - 1);
    if (bytes <= 0) {
        return false;
    }

    path[bytes] = '\0';
#endif
    char* const slash = strrchr(path, '/');
    if (slash == nullptr || static_cast<size_t>(slash - path) + 2 > capacity) {
        return false;
    }

    slash[1] = '\0';
    strcpy(out, path);
    return true;
}

} // namespace

int main(int argc, char** argv) {
#if defined(__APPLE__)
    constexpr char LibraryName[] = "Chromium.framework/Chromium";
#else
    constexpr char LibraryName[] = "libcef.so";
#endif
    char path[PATH_MAX];
    if (!ProgramDirectory(path, sizeof(path) - sizeof(LibraryName))) {
        return 1;
    }

    strcat(path, LibraryName);
    void* const library = dlopen(path, RTLD_NOW | RTLD_LOCAL);
    if (library == nullptr) {
        fprintf(stderr, "RocksWebHelper: %s\n", dlerror());
        return 1;
    }

    if (!Find(library, "cef_api_hash", cef.apiHash) ||
        !Find(library, "cef_execute_process", cef.executeProcess) ||
        !Find(library, "cef_string_utf8_to_utf16", cef.utf8ToUtf16) ||
        !Find(library, "cef_string_utf16_clear", cef.clear) ||
        !Find(library, "cef_string_userfree_utf16_free", cef.userFree) ||
        !Find(library, "cef_v8_value_create_object", cef.createObject) ||
        !Find(library, "cef_v8_value_create_function", cef.createFunction) ||
        !Find(library, "cef_v8_context_get_current_context", cef.currentContext) ||
        !Find(library, "cef_process_message_create", cef.createMessage)) {
        return 1;
    }

    cef_main_args_t arguments{};
    arguments.argc = argc;
    arguments.argv = argv;
    return Run(arguments);
}

#endif
