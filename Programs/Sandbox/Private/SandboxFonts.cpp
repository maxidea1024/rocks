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
#include <UiWorld/UiAssetFonts.h>
#endif

namespace sandbox {

#if SANDBOX_TOOL_FONTS

namespace {

inline constexpr LogCategory LogSandboxFonts{"Sandbox.Fonts"};

} // namespace

// 부수는 순서는 셰이퍼 → 글꼴 → 글꼴 에셋 → ICU 자료다(선언의 거꾸로).
struct SandboxFonts::State {
    State(Allocator& allocator, ui::UiRenderer& renderer) noexcept
        : files(allocator), text(allocator, renderer) {
    }

    ui::ToolFontSet files;
    // 글꼴 에셋을 읽을 곳이 없으면 null이다.
    UniquePtr<ui::UiAssetFonts> fontAssets;
    ui::FontText text;
    SharedPtr<ui::TextShaper> shaper;
    // BeginFrame이 마지막으로 알린 셰이핑 세대다.
    uint64 shapingSeen = 0;
};

Result<bool> SandboxFonts::Load(ui::UiRenderer& renderer, AssetManager* assets) noexcept {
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

    if (auto opened = state.text.OpenAllFaces(); !opened) {
        return fail("opening the font files", opened.Error());
    }

    ui::UiFontSourceId source = ui::UiFontSourceId::None;
    if (assets != nullptr) {
        auto fontAssets = UniquePtr<ui::UiAssetFonts>::TryMake(allocator_, allocator_, *assets);
        if (!fontAssets) {
            return fail("allocating the font assets", fontAssets.Error());
        }

        state.fontAssets = Move(fontAssets.Value());
        auto added = state.text.AddFontSource(*state.fontAssets);
        if (!added) {
            return fail("attaching the font assets", added.Error());
        }

        source = added.Value();
    }

    auto shaper =
        SharedPtr<ui::FontTextShaper>::TryMake(allocator_, allocator_, state.text, source);
    if (!shaper) {
        return fail("allocating the shaper", shaper.Error());
    }

    state.shaper = Move(shaper.Value());
    state.shapingSeen = state.shaper->ShapingGeneration();
    state_ = Move(made.Value());
    return Result<bool>::Success(true);
}

SharedPtr<ui::TextShaper> SandboxFonts::Shaper() const noexcept {
    return state_ ? state_->shaper : SharedPtr<ui::TextShaper>{};
}

bool SandboxFonts::IsLoading() const noexcept {
    return state_ && ((state_->fontAssets && state_->fontAssets->IsLoading()) ||
                      state_->text.IsLoadingFaces());
}

SandboxFonts::Changes SandboxFonts::BeginFrame() noexcept {
    Changes changes;
    if (!state_) {
        return changes;
    }

    ui::FontText& text = state_->text;
    // 글자 설정(ui.font.*·ui.text.* — 콘솔에서 바꾼 값)과 글꼴 언어를 맞추고, 바뀌었으면 다시
    // 셰이핑하게 한다(UiWindowSet과 같은 규칙).
    text.SetRasterPolicy(ui::ReadUiFontRasterPolicy());
    text.SetHangulWrapping(ui::ReadUiHangulWrapping());
    if (TextContextProvider* provider = DefaultTextContextProvider(); provider != nullptr) {
        if (auto set = text.SetCulture(provider->Acquire().Culture()); !set) {
            changes.error = set.Error();
        }
    }

    // 다 읽은 글꼴 에셋은 아래 BeginFrame이 반영한다.
    if (state_->fontAssets) {
        (void)state_->fontAssets->Update();
    }

    // 글리프가 atlas를 넘쳐 요청된 비움이다. 비우면 셰이핑 세대가 올라 아래에서 알린다.
    text.SetUnloadFacesOnFlush(ui::ReadUiFontUnloadFacesOnFlush());
    text.SetAsyncFaceLoading(ui::ReadUiFontAsyncLazyLoad());
    (void)text.BeginFrame();
    // 실패한 프레임이 반영한 거리장은 다음에 성공한 프레임이 알린다(FontText).
    if (auto pumped = text.PumpDistanceFields(); pumped) {
        changes.glyphs = pumped.Value();
    } else if (changes.error == ErrorCode::None) {
        changes.error = pumped.Error();
    }

    const uint64 generation = state_->shaper->ShapingGeneration();
    changes.shaping = generation != state_->shapingSeen;
    state_->shapingSeen = generation;
    return changes;
}

Result<void> SandboxFonts::Upload() noexcept {
    return state_ ? state_->text.Upload() : Result<void>::Success();
}

#else

// 글꼴 없는 빌드다(Load는 늘 거짓이고 나머지는 하는 일이 없다).
struct SandboxFonts::State {};

Result<bool> SandboxFonts::Load(ui::UiRenderer&, AssetManager*) noexcept {
    return Result<bool>::Success(false);
}

SharedPtr<ui::TextShaper> SandboxFonts::Shaper() const noexcept {
    return {};
}

bool SandboxFonts::IsLoading() const noexcept {
    return false;
}

SandboxFonts::Changes SandboxFonts::BeginFrame() noexcept {
    return {};
}

Result<void> SandboxFonts::Upload() noexcept {
    return Result<void>::Success();
}

#endif

SandboxFonts::SandboxFonts(Allocator& allocator) noexcept : allocator_(allocator) {
}

SandboxFonts::~SandboxFonts() noexcept = default;

} // namespace sandbox
