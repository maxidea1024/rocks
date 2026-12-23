#include "SandboxFonts.h"

#include <UiFramework/Text/TextShaper.h>

#if SANDBOX_TOOL_FONTS
#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <Localization/TextContext.h>
#include <TextLayoutBackend/TextLayoutBackend.h>
#include <ToolFontSet/ToolFontSet.h>
#include <UiFramework/Application/Application.h>
#include <UiCore/Rendering/UiRenderer.h>
#include <UiWindowHost/Text/FontText.h>
#include <UiWindowHost/Text/FontTextShaper.h>
#include <UiWindowHost/Text/UiFontSettings.h>
#endif

namespace sandbox {

#if SANDBOX_TOOL_FONTS

namespace {

inline constexpr LogCategory LogSandboxFonts{"Sandbox.Fonts"};

} // namespace

// 부수는 순서는 셰이퍼 → 글꼴 → ICU 자료다(선언의 거꾸로).
struct SandboxFonts::State {
    State(Allocator& allocator, ui::UiRenderer& renderer) noexcept
        : files(allocator), text(allocator, renderer) {
    }

    ui::ToolFontSet files;
    ui::FontText text;
    SharedPtr<ui::TextShaper> shaper;
};

Result<bool> SandboxFonts::Load(ui::UiRenderer& renderer) noexcept {
    if (state_) {
        return Result<bool>::Failure(ErrorCode::Busy);
    }

    auto made = UniquePtr<State>::TryMake(allocator_, allocator_, renderer);
    if (!made) {
        return Result<bool>::Failure(made.Error());
    }

    State& state = *made.Value();
    const auto fail = [](const char* step, ErrorCode error) noexcept {
        Log::Error(LogSandboxFonts, "The game UI fonts are not ready: {Step} failed ({Error})",
                   StringView(step), ErrorCodeName(error));
        return Result<bool>::Failure(error);
    };
    if (auto loaded = state.files.Load(); !loaded) {
        return fail("reading the font files", loaded.Error());
    }

    if (auto ready = text::InitializeTextLibraries(state.files.IcuData()); !ready) {
        return fail("starting the text libraries", ready.Error());
    }

    auto backend = text::CreateTextBackend({.allocator = &allocator_});
    if (!backend) {
        return fail("creating the text backend", backend.Error());
    }

    if (auto ready = state.text.Initialize(Move(backend.Value()), state.files.Spec()); !ready) {
        return fail("composing the font", ready.Error());
    }

    auto shaper = SharedPtr<ui::FontTextShaper>::TryMake(allocator_, allocator_, state.text);
    if (!shaper) {
        return fail("allocating the shaper", shaper.Error());
    }

    state.shaper = Move(shaper.Value());
    state_ = Move(made.Value());
    return Result<bool>::Success(true);
}

SharedPtr<ui::TextShaper> SandboxFonts::Shaper() const noexcept {
    return state_ ? state_->shaper : SharedPtr<ui::TextShaper>{};
}

Result<void> SandboxFonts::BeginFrame(ui::Application& app) noexcept {
    if (!state_) {
        return Result<void>::Success();
    }

    ui::FontText& text = state_->text;
    // 글자 설정(ui.font.*·ui.text.* — 콘솔에서 바꾼 값)과 글꼴 언어를 맞추고, 바뀌었으면 다시
    // 셰이핑하게 한다(UiWindowSet과 같은 규칙).
    const uint64 generation = text.ShapingGeneration();
    text.SetRasterPolicy(ui::ReadUiFontRasterPolicy());
    text.SetHangulWrapping(ui::ReadUiHangulWrapping());
    if (TextContextProvider* provider = DefaultTextContextProvider(); provider != nullptr) {
        if (auto set = text.SetCulture(provider->Acquire().Culture()); !set) {
            return set;
        }
    }

    if (text.ShapingGeneration() != generation) {
        app.InvalidateTextShaping();
    }

    // 게임 UI는 프레임마다 다시 그리므로 반영한 글리프가 있는지는 볼 필요가 없다.
    auto pumped = text.PumpDistanceFields();
    return pumped ? Result<void>::Success() : Result<void>::Failure(pumped.Error());
}

Result<void> SandboxFonts::Upload() noexcept {
    return state_ ? state_->text.Upload() : Result<void>::Success();
}

#else

// 글꼴 없는 빌드다(Load는 늘 거짓이고 나머지는 하는 일이 없다).
struct SandboxFonts::State {};

Result<bool> SandboxFonts::Load(ui::UiRenderer&) noexcept {
    return Result<bool>::Success(false);
}

SharedPtr<ui::TextShaper> SandboxFonts::Shaper() const noexcept {
    return {};
}

Result<void> SandboxFonts::BeginFrame(ui::Application&) noexcept {
    return Result<void>::Success();
}

Result<void> SandboxFonts::Upload() noexcept {
    return Result<void>::Success();
}

#endif

SandboxFonts::SandboxFonts(Allocator& allocator) noexcept : allocator_(allocator) {
}

SandboxFonts::~SandboxFonts() noexcept = default;

} // namespace sandbox
