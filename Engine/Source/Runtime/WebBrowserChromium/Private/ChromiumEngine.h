#pragma once

#include "ChromiumCounted.h"
#include "ChromiumLibrary.h"

#include <Core/Containers/Array.h>
#include <WebBrowser/BrowserEngine.h>

namespace rocks::web {

class ChromiumPage;

struct ChromiumEngineDesc {
    // CEF 파일을 둔 폴더의 절대 경로다. 비어 있으면 실행 파일 폴더의 ChromiumDirectoryName이다.
    StringView directory;
    // Chromium 명령줄에 더할 스위치다("--" 없이 "이름"이나 "이름=값"). 시험이 쓴다. 엔진보다 오래
    // 살아야 한다.
    Span<const StringView> switches;
};

// CEF(Chromium Embedded Framework)로 만든 웹 페이지 엔진이다(UE FWebBrowserSingleton).
//
// - 처음 페이지를 만들 때 libcef를 열고 초기화한다. 쓰지 않으면 비용이 없다. 실패는 기억해 다시
//   시도하지 않는다. CEF는 한 프로세스에서 한 번만 띄울 수 있다.
// - 메시지 처리는 Pump가 한다(외부 메시지 펌프). 페이지·GPU·네트워크는 도우미 프로세스다.
// - 쿠키·캐시는 메모리에만 둔다. CEF가 요구하는 작업 폴더는 프로세스마다 임시 폴더에 만들고 끝낼 때
//   지운다. 그래서 같은 게임을 둘 띄워도 서로 막지 않는다.
class ChromiumEngine final : public BrowserEngine {
public:
    ChromiumEngine(Allocator& allocator, const ChromiumEngineDesc& desc) noexcept;
    ~ChromiumEngine() noexcept override;

    Result<UniquePtr<Browser>> CreateBrowser(Allocator& allocator, const BrowserDesc& desc,
                                             BrowserObserver& observer) noexcept override;
    void Pump() noexcept override;

    // 남은 페이지가 닫히기를 기다린 뒤 CEF를 끝낸다. 부른 뒤에는 페이지를 만들 수 없다. 살아 있는
    // Browser가 없어야 한다.
    void Shutdown() noexcept;

    const ChromiumFunctions& Functions() const noexcept {
        return library_.Functions();
    }

    Allocator& GetAllocator() const noexcept {
        return allocator_;
    }

    platform::Atomic<uint32>& OpenBrowsers() noexcept {
        return openBrowsers_;
    }

    void Remove(const ChromiumPage& page) noexcept;
    // 닫는 중인 페이지가 끝나도록 메시지를 조금 돌린다. 페이지가 하나도 없으면 아무도 Pump를 부르지
    // 않아 소리가 계속 나는 일을 막는다.
    void FinishClosing() noexcept;

private:
    enum class State : uint8 {
        Idle,
        Running,
        Failed,
        Stopped
    };

    // CEF가 참조를 세지만 엔진과 함께 사는 앱 처리기다.
    class App final : public ChromiumCounted {
    public:
        explicit App(ChromiumEngine& engine) noexcept;

        ChromiumEngine& engine;
        ChromiumHandler<cef_app_t> handler;

    private:
        void Destroy() noexcept override {
        }
    };

    Result<void> Start() noexcept;
    Result<void> Initialize() noexcept;
    Result<void> MakeProfileDirectory() noexcept;
    void AddSwitches(cef_command_line_t& commandLine) const noexcept;
    void RunMessages() noexcept;

    Allocator& allocator_;
    ChromiumEngineDesc desc_;
    ChromiumLibrary library_;
    App app_;
    String profile_;
    Array<ChromiumPage*> pages_;
    platform::Atomic<uint32> openBrowsers_{0};
    State state_ = State::Idle;
    ErrorCode failure_ = ErrorCode::None;
    bool pumping_ = false;
};

} // namespace rocks::web
