#include "ChromiumEngine.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Text/StringBuilder.h>
#include <Platform/Clock.h>
#include <Platform/File.h>
#include <Platform/Path.h>
#include <Platform/Process.h>
#include <Platform/Thread.h>
#include <Platform/UiLanguages.h>

#include "ChromiumLog.h"
#include "ChromiumPage.h"
#include "ChromiumPlatform.h"
#include "ChromiumText.h"

namespace rocks::web {

namespace {

constexpr usize MaxPathBytes = 4096;

// 닫는 페이지를 기다리는 상한이다(밀리초). 한 페이지를 닫을 때와 엔진을 끝낼 때다.
constexpr uint64 PageCloseMilliseconds = 100;
constexpr uint64 ShutdownMilliseconds = 5000;

} // namespace

ChromiumEngine::App::App(ChromiumEngine& owner) noexcept : engine(owner) {
    handler.Bind(*this);
    handler.api.on_before_command_line_processing =
        [](cef_app_t* self, const cef_string_t* processType, cef_command_line_t* commandLine) {
            const ChromiumRef<cef_command_line_t> owned(commandLine);
            // 도우미 프로세스는 자기 앱 처리기를 쓰므로 여기는 브라우저 프로세스뿐이다.
            if (processType == nullptr || processType->length == 0) {
                Owner<App>(self).engine.AddSwitches(*commandLine);
            }
        };
}

ChromiumEngine::ChromiumEngine(Allocator& allocator, const ChromiumEngineDesc& desc) noexcept
    : allocator_(allocator), desc_(desc), library_(allocator), app_(*this), profile_(allocator),
      pages_(allocator) {
}

ChromiumEngine::~ChromiumEngine() noexcept {
    Shutdown();
}

void ChromiumEngine::AddSwitches(cef_command_line_t& commandLine) const noexcept {
    const auto add = [&](Span<const StringView> switches) noexcept {
        for (const StringView item : switches) {
            const usize equals = item.Find("=");
            const bool valued = equals != StringView::NotFound;
            ChromiumText name(Functions());
            ChromiumText value(Functions());
            if (!name.Assign(valued ? StringView(item.Data(), equals) : item)) {
                continue;
            }

            if (!valued) {
                commandLine.append_switch(&commandLine, name.Get());
            } else if (value.Assign(
                           StringView(item.Data() + equals + 1, item.ByteCount() - equals - 1))) {
                commandLine.append_switch_with_value(&commandLine, name.Get(), value.Get());
            }
        }
    };
    // 게임 안의 페이지에 필요 없는 Chromium 자신의 갱신·배경 통신을 끈다.
    static constexpr StringView Common[] = {"disable-component-update",
                                            "disable-background-networking"};
    add(Common);
    add(PlatformSwitches());
    add(desc_.switches);
}

Result<void> ChromiumEngine::MakeProfileDirectory() noexcept {
    char temporary[MaxPathBytes];
    usize bytes = 0;
    if (const auto found = platform::GetStandardDirectory(platform::StandardDirectory::Temporary,
                                                          temporary, sizeof(temporary), bytes);
        !found) {
        return Result<void>::Failure(ErrorCode::IoError);
    }

    char text[MaxPathBytes];
    FixedStringBuilder builder{Span<char>(text)};
    const char separator = platform::NativePathSeparator();
    if (auto written = builder.TryAppendFormat(
            "{}{}RocksWebBrowser{}{}", StringView(temporary, bytes), StringView(&separator, 1),
            StringView(&separator, 1), platform::CurrentProcessId());
        !written) {
        return Result<void>::Failure(written.Error());
    }

    if (auto copied = profile_.TryAssign(builder.View()); !copied) {
        return copied;
    }

    // 죽은 프로세스가 같은 번호로 남긴 폴더는 지우고 새로 만든다.
    platform::FileSystem& files = platform::PhysicalFileSystem();
    (void)platform::DeleteDirectoryTree(files, profile_.View().Data(), profile_.View().ByteCount());
    if (!platform::MakeDirectoryTree(files, profile_.View().Data(), profile_.View().ByteCount())) {
        Log::Error(LogWebBrowserChromium, "The web page work folder {Path} could not be created",
                   profile_.View());
        return Result<void>::Failure(ErrorCode::IoError);
    }

    return Result<void>::Success();
}

Result<void> ChromiumEngine::Initialize() noexcept {
    char executable[MaxPathBytes];
    StringView directory = desc_.directory;
    char text[MaxPathBytes];
    if (directory.IsEmpty()) {
        usize bytes = 0;
        if (!platform::GetStandardDirectory(platform::StandardDirectory::Executable, executable,
                                            sizeof(executable), bytes)) {
            return Result<void>::Failure(ErrorCode::IoError);
        }

        FixedStringBuilder builder{Span<char>(text)};
        const char separator = platform::NativePathSeparator();
        if (auto written =
                builder.TryAppendFormat("{}{}{}", StringView(executable, bytes),
                                        StringView(&separator, 1), ChromiumDirectoryName);
            !written) {
            return Result<void>::Failure(written.Error());
        }

        directory = builder.View();
    }

    if (auto opened = library_.Open(directory); !opened) {
        return opened;
    }

    if (auto made = MakeProfileDirectory(); !made) {
        return made;
    }

    const ChromiumFunctions& functions = Functions();
    const ChromiumLayout& layout = PlatformChromiumLayout();
    cef_settings_t settings{};
    settings.size = sizeof(settings);
    settings.no_sandbox = 1;
    settings.external_message_pump = 1;
    settings.windowless_rendering_enabled = 1;
    settings.command_line_args_disabled = 1;
    // CEF의 debug.log를 작업 폴더에 만들지 않는다. 페이지 콘솔은 엔진 로그로 온다.
    settings.log_severity = LOGSEVERITY_DISABLE;
    // 신호 처리기는 엔진의 크래시 보고가 가진다.
    settings.disable_signal_handlers = 1;

    // 경로와 언어다. 문자열은 초기화 뒤 우리가 놓는다.
    char languages[platform::MaxPreferredUiLanguages * (platform::MaxUiLanguageTagBytes + 1)];
    FixedStringBuilder accept{Span<char>(languages)};
    platform::PreferredUiLanguages preferred;
    if (platform::GetPreferredUiLanguages(preferred)) {
        for (usize index = 0; index < preferred.count; ++index) {
            (void)accept.TryAppendFormat("{}{}", StringView(index == 0 ? "" : ","),
                                         StringView(preferred.tags[index], preferred.bytes[index]));
        }
    }

    struct PathField {
        cef_string_t* field;
        StringView relative;
        bool required;
    };

    const PathField paths[] = {
        {&settings.browser_subprocess_path, layout.helper, true},
        {&settings.framework_dir_path, layout.framework, false},
        // macOS의 부모·자식 프로세스는 주 묶음 식별자로 만든 이름으로 서로 찾는다. 게임 실행 파일은
        // 묶음이 아닐 수 있으므로 두 쪽이 같은 프레임워크 묶음을 쓰게 한다.
        {&settings.main_bundle_path, layout.framework, false},
        {&settings.resources_dir_path, layout.resources, true},
        {&settings.locales_dir_path, layout.locales, false},
    };
    bool copied = ChromiumText::AssignTo(functions, profile_.View(), settings.root_cache_path);
    if (!accept.View().IsEmpty()) {
        copied = ChromiumText::AssignTo(functions, accept.View(), settings.accept_language_list) &&
                 copied;
    }

    for (const PathField& path : paths) {
        if (path.relative.IsEmpty() && !path.required) {
            continue;
        }

        auto absolute = library_.PathOf(path.relative);
        copied = absolute &&
                 ChromiumText::AssignTo(functions, absolute.Value().View(), *path.field) && copied;
    }

    bool initialized = false;
    if (copied) {
        OnChromiumThread([&]() noexcept {
            PlatformPrepareProcess();
            const cef_main_args_t arguments = PlatformMainArgs();
            initialized =
                functions.initialize(&arguments, &settings, app_.handler.Share(), nullptr) != 0;
        });
    }

    functions.utf16Clear(&settings.root_cache_path);
    functions.utf16Clear(&settings.accept_language_list);
    for (const PathField& path : paths) {
        functions.utf16Clear(path.field);
    }

    if (!copied) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    if (!initialized) {
        Log::Error(LogWebBrowserChromium, "Web pages are unavailable: Chromium did not start");
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    return Result<void>::Success();
}

Result<void> ChromiumEngine::Start() noexcept {
    switch (state_) {
    case State::Running:
        return Result<void>::Success();
    case State::Failed:
        return Result<void>::Failure(failure_);
    case State::Stopped:
        return Result<void>::Failure(ErrorCode::NotReady);
    case State::Idle:
        break;
    }

    if (auto started = Initialize(); !started) {
        state_ = State::Failed;
        failure_ = started.Error();
        return started;
    }

    state_ = State::Running;
    return Result<void>::Success();
}

Result<UniquePtr<Browser>> ChromiumEngine::CreateBrowser(Allocator& allocator,
                                                         const BrowserDesc& desc,
                                                         BrowserObserver& observer) noexcept {
    using Made = Result<UniquePtr<Browser>>;
    if (!IsValidViewport(desc.viewport)) {
        return Made::Failure(ErrorCode::InvalidArgument);
    }

    if (auto started = Start(); !started) {
        return Made::Failure(started.Error());
    }

    auto page = UniquePtr<ChromiumPage>::TryMake(allocator, *this, observer);
    if (!page) {
        return Made::Failure(page.Error());
    }

    // 처리기는 페이지를 부순 뒤에도 CEF가 놓을 때까지 살므로 엔진 할당자로 만든다.
    if (auto opened = page.Value()->Open(allocator_, desc); !opened) {
        return Made::Failure(opened.Error());
    }

    if (auto added = pages_.TryPushBack(page.Value().Get()); !added) {
        return Made::Failure(added.Error());
    }

    return Made::Success(UniquePtr<Browser>(Move(page.Value())));
}

void ChromiumEngine::Remove(const ChromiumPage& page) noexcept {
    for (usize index = 0; index < pages_.Size(); ++index) {
        if (pages_[index] == &page) {
            (void)pages_.TryRemoveAt(index);
            return;
        }
    }
}

void ChromiumEngine::RunMessages() noexcept {
    OnChromiumThread([this]() noexcept { Functions().doMessageLoopWork(); });
}

void ChromiumEngine::Pump() noexcept {
    if (state_ != State::Running || pumping_) {
        return;
    }

    pumping_ = true;
    RunMessages();
    // 알림 안에서 페이지가 생기거나 없어질 수 있다. 자리를 건너뛴 페이지는 다음에 전한다.
    for (usize index = 0; index < pages_.Size(); ++index) {
        pages_[index]->Deliver();
    }

    pumping_ = false;
}

void ChromiumEngine::FinishClosing() noexcept {
    if (state_ != State::Running) {
        return;
    }

    const uint64 end = platform::MonotonicMilliseconds() + PageCloseMilliseconds;
    while (openBrowsers_.Load<platform::MemoryOrder::Acquire>() > pages_.Size() &&
           platform::MonotonicMilliseconds() < end) {
        RunMessages();
    }
}

void ChromiumEngine::Shutdown() noexcept {
    if (state_ != State::Running) {
        state_ = State::Stopped;
        return;
    }

    const uint64 end = platform::MonotonicMilliseconds() + ShutdownMilliseconds;
    while (openBrowsers_.Load<platform::MemoryOrder::Acquire>() != 0 &&
           platform::MonotonicMilliseconds() < end) {
        RunMessages();
        platform::SleepFor(1);
    }

    state_ = State::Stopped;
    if (openBrowsers_.Load<platform::MemoryOrder::Acquire>() != 0) {
        // 페이지가 남은 채 cef_shutdown을 부르면 CEF가 죽는다. 프로세스가 끝나며 함께 정리된다.
        Log::Warning(LogWebBrowserChromium,
                     "Web pages did not close in time; Chromium was not shut down");
        return;
    }

    OnChromiumThread([this]() noexcept { Functions().shutdown(); });
    (void)platform::DeleteDirectoryTree(platform::PhysicalFileSystem(), profile_.View().Data(),
                                        profile_.View().ByteCount());
}

} // namespace rocks::web
