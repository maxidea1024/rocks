#pragma once

#include <Core/Math/IntVector.h>
#include <Core/Math/Rect.h>
#include <Core/Result.h>
#include <PlatformWindow/Window.h>

// Tryout 새 창 시험이 OS 창 대신 쓰는 가짜 창이다(Docs/Design/RocksStrata 53.5c절, 57.4절).
namespace rocks::tryout_window_test {

inline constexpr IntRect MonitorWorkArea{{0, 0}, {1920, 1040}};

// 가짜 창이 부수어진 뒤에도 시험이 보는 기록이다.
struct WindowRecord {
    platform::WindowDesc desc{};
    IntVec2 position{};
    uint32 width = 0;
    uint32 height = 0;
    uint32 shows = 0;
    uint32 resizes = 0;
    float dpiScale = 1.0f;
    // 보일 때 바뀌는 배율이다(0이면 그대로다).
    float scaleWhenShown = 0.0f;
    bool closeRequested = false;
    bool maximized = false;
    bool destroyed = false;
};

// 모니터 하나에 놓인 창이다. 크기를 바꾸면 다음 ConsumeResize가 알린다.
class DesktopWindow final : public platform::Window {
public:
    explicit DesktopWindow(WindowRecord& record) noexcept : record_(record) {
    }

    ~DesktopWindow() noexcept override {
        record_.destroyed = true;
    }

    void TakeEvents(input::InputQueue&) noexcept override {
    }

    bool IsCloseRequested() const noexcept override {
        return record_.closeRequested;
    }

    void ClearCloseRequest() noexcept override {
        record_.closeRequested = false;
    }

    uint32 Width() const noexcept override {
        return record_.width;
    }

    uint32 Height() const noexcept override {
        return record_.height;
    }

    bool ConsumeResize(uint32& width, uint32& height) noexcept override {
        width = record_.width;
        height = record_.height;
        const bool changed = resized_;
        resized_ = false;
        return changed;
    }

    bool HasFocus() const noexcept override {
        return true;
    }

    bool IsMinimized() const noexcept override {
        return false;
    }

    bool IsMaximized() const noexcept override {
        return record_.maximized;
    }

    platform::WindowFrame Frame() const noexcept override {
        return record_.desc.frame;
    }

    platform::NativeWindowHandle NativeHandle() const noexcept override {
        return {};
    }

    Result<void> SetTitle(StringView) noexcept override {
        return Result<void>::Success();
    }

    float DpiScale() const noexcept override {
        return record_.dpiScale;
    }

    Result<void> SetClientArea(const IntRect& area) noexcept override {
        record_.position = area.min;
        record_.width = static_cast<uint32>(area.max.x - area.min.x);
        record_.height = static_cast<uint32>(area.max.y - area.min.y);
        ++record_.resizes;
        resized_ = true;
        return Result<void>::Success();
    }

    void ShowAndActivate() noexcept override {
        ++record_.shows;
        if (record_.scaleWhenShown > 0.0f) {
            // OS가 제안하는 크기는 창 전체를 배율만큼 늘린 것이다.
            const float factor = record_.scaleWhenShown / record_.dpiScale;
            record_.width = static_cast<uint32>(static_cast<float>(record_.width) * factor);
            record_.height = static_cast<uint32>(static_cast<float>(record_.height) * factor);
            record_.dpiScale = record_.scaleWhenShown;
            resized_ = true;
        }
    }

    Result<IntVec2> ClientToDesktop(IntVec2 point) const noexcept override {
        return Result<IntVec2>::Success(
            IntVec2{point.x + record_.position.x, point.y + record_.position.y});
    }

    Result<IntVec2> DesktopToClient(IntVec2 point) const noexcept override {
        return Result<IntVec2>::Success(
            IntVec2{point.x - record_.position.x, point.y - record_.position.y});
    }

    Result<IntRect> WorkAreaAt(IntVec2) const noexcept override {
        return Result<IntRect>::Success(IntRect{{MonitorWorkArea.min.x - record_.position.x,
                                                 MonitorWorkArea.min.y - record_.position.y},
                                                {MonitorWorkArea.max.x - record_.position.x,
                                                 MonitorWorkArea.max.y - record_.position.y}});
    }

    Result<void> SetOsFileDropHandler(OsFileDropHandler&&) noexcept override {
        return Result<void>::Success();
    }

    Result<void> SetOsFileDragHandler(OsFileDragHandler&&) noexcept override {
        return Result<void>::Success();
    }

private:
    WindowRecord& record_;
    bool resized_ = false;
};

} // namespace rocks::tryout_window_test
