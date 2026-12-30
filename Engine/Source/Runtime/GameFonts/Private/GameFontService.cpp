#include <AssetRuntime/AssetManager.h>
#include <AssetRuntime/Package.generated.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <Font/EngineFontAssets.h>
#include <Font/Font.generated.h>
#include <Font/Font.h>
#include <Font/TextLibraryData.generated.h>
#include <Font/TextLibraryData.h>
#include <GameFonts/GameFontService.h>
#include <Localization/TextContext.h>
#include <Object/ObjectRegistry.h>
#include <TextLayoutBackend/TextLayoutBackend.h>
#include <UiCore/Rendering/UiRenderer.h>
#include <UiWindowHost/Text/FontText.h>
#include <UiWindowHost/Text/FontTextShaper.h>
#include <UiWindowHost/Text/UiFontSettings.h>
#include <UiWorld/UiAssetFonts.h>

// 게임 UI의 글꼴 서비스다(Docs/Design/Font 15.6절).
namespace rocks::ui {

namespace {

constexpr LogCategory LogGameFonts{"GameFonts"};
// 동기 읽기 기록에 남는 자리 이름이다.
constexpr const char* GameFontLoadSite = "GameFontService";

AssetId GameFontAssetOr(AssetId chosen, AssetId fallback) noexcept {
    return chosen == AssetId{} ? fallback : chosen;
}

Result<AssetLease> LoadGameFontAsset(AssetManager& assets, AssetId asset, TypeId type) noexcept {
    AssetRequest request;
    request.id = asset;
    request.expectedType = type;
    return assets.LoadBlocking(request, GameFontLoadSite);
}

// ICU 자료로 텍스트 라이브러리를 시작한다. 라이브러리가 복사하므로 에셋은 돌아올 때 놓는다.
Result<void> StartTextLibraries(AssetManager& assets, AssetId asset) noexcept {
    auto lease = LoadGameFontAsset(assets, asset, TypeIdOf<TextLibraryData>());
    if (!lease) {
        return Result<void>::Failure(lease.Error());
    }

    auto started = Result<void>::Success();
    auto opened = assets.With(lease.Value(), [&](ObjectHandle object) noexcept {
        ObjectRegistry& registry = assets.Registry();
        auto data = registry.Resolve<TextLibraryData>(registry.OwnerAccess(), object);
        auto package = registry.Resolve<Package>(registry.OwnerAccess(), lease.Value().Package());
        if (!data || !package) {
            started = Result<void>::Failure(data ? package.Error() : data.Error());
            return;
        }

        auto library = data.Value().Get();
        auto owner = package.Value().Get();
        if (!library || !owner) {
            started = Result<void>::Failure(library ? owner.Error() : library.Error());
            return;
        }

        auto bytes = owner.Value()->BulkBytes(library.Value()->data);
        started = bytes ? text::InitializeTextLibraries(bytes.Value())
                        : Result<void>::Failure(bytes.Error());
    });
    return opened ? Move(started) : Move(opened);
}

// 셰이핑을 바꾸는 글자 설정(ui.font.distance_field_*·ui.text.* — 콘솔에서 바꾼 값)과 글꼴 언어를
// 맞춘다(UiWindowSet과 같은 규칙). 언어를 바꾸지 못하면 이전 언어가 남고 그 오류를 돌려준다.
Result<void> SyncShapingSettings(FontText& text) noexcept {
    text.SetRasterPolicy(ReadUiFontRasterPolicy());
    text.SetHangulWrapping(ReadUiHangulWrapping());
    const TextContextProvider* provider = DefaultTextContextProvider();
    return provider != nullptr ? text.SetCulture(provider->Acquire().Culture())
                               : Result<void>::Success();
}

} // namespace

// 부수는 순서는 셰이퍼 → 글꼴 → 글꼴 에셋이다(선언의 거꾸로).
struct GameFontService::State {
    State(Allocator& allocator, UiRenderer& renderer, AssetManager& manager) noexcept
        : assets(allocator, manager), text(allocator, renderer) {
    }

    UiAssetFonts assets;
    FontText text;
    SharedPtr<TextShaper> shaper;
    // BeginFrame이 마지막으로 알린 셰이핑 세대다.
    uint64 shapingSeen = 0;
};

GameFontService::GameFontService(Allocator& allocator) noexcept : allocator_(allocator) {
}

GameFontService::~GameFontService() noexcept = default;

Result<void> GameFontService::Load(UiRenderer& renderer, AssetManager& assets,
                                   const GameFontAssets& use) noexcept {
    if (state_) {
        return Result<void>::Failure(ErrorCode::Busy);
    }

    const auto fail = [](const char* step, ErrorCode error) noexcept {
        Log::Error(LogGameFonts, "The game fonts are not ready: {Step} failed ({Error})",
                   StringView(step), ErrorCodeName(error));
        return Result<void>::Failure(error);
    };
    // 에셋을 읽지 못한 까닭은 메모리 부족이 아니면 대개 쿠킹이다.
    const auto failAsset = [&](StringView path, AssetId asset, ErrorCode error) noexcept {
        if (error == ErrorCode::OutOfMemory) {
            return fail("reading the engine assets", error);
        }

        Log::Error(LogGameFonts,
                   "The game fonts are not ready: the engine asset {Path} ({Asset}) could not be "
                   "used ({Error}). Cook the content of this project again",
                   path, asset, ErrorCodeName(error));
        return Result<void>::Failure(error);
    };
    const AssetId library = GameFontAssetOr(use.textLibraryData, TextLibraryDataId);
    if (auto started = StartTextLibraries(assets, library); !started) {
        return failAsset(TextLibraryDataPath, library, started.Error());
    }

    auto made = UniquePtr<State>::TryMake(allocator_, allocator_, renderer, assets);
    if (!made) {
        return fail("allocating the service", made.Error());
    }

    State& state = *made.Value();
    // 읽어 둔 에셋은 Acquire에서 바로 준비된다. 이 서비스가 사는 동안 쥐어 위젯이 같은 글꼴을
    // 골라도 첫 글자부터 보인다.
    const AssetId engineFont = GameFontAssetOr(use.engineFont, EngineFontId);
    const UiAssetKey engineKey{engineFont.value};
    {
        auto lease = LoadGameFontAsset(assets, engineFont, TypeIdOf<Font>());
        if (!lease) {
            return failAsset(EngineFontPath, engineFont, lease.Error());
        }

        if (auto acquired = state.assets.Acquire(engineKey); !acquired) {
            return failAsset(EngineFontPath, engineFont, acquired.Error());
        }
    }

    const UiFontState engine = state.assets.Find(engineKey);
    if (engine.spec == nullptr) {
        // 구성이 잘못되었거나(까닭은 UiAssetFonts가 알렸다) 호스트 기본 글꼴을 쓰라는 글꼴이다. 이
        // 글꼴이 그 기본이다.
        return failAsset(EngineFontPath, engineFont, ErrorCode::InvalidArgument);
    }

    auto backend = text::CreateTextBackend({.allocator = &allocator_});
    if (!backend) {
        return fail("creating the text backend", backend.Error());
    }

    // 첫 BeginFrame보다 먼저 만든 글자도 다시 셰이핑하지 않게 여기서 맞춘다.
    if (auto set = SyncShapingSettings(state.text); !set) {
        return fail("setting the font culture", set.Error());
    }

    if (auto ready = state.text.Initialize(Move(backend.Value()), *engine.spec); !ready) {
        return fail("composing the engine font", ready.Error());
    }

    // 손상된 쿠킹을 첫 글자가 아니라 여기서 알린다.
    if (auto opened = state.text.OpenTypeface(Typeface::Regular); !opened) {
        return failAsset(EngineFontPath, engineFont, opened.Error());
    }

    auto source = state.text.AddFontSource(state.assets);
    if (!source) {
        return fail("attaching the font assets", source.Error());
    }

    // 프로젝트의 기본 글꼴도 첫 글자부터 보이게 읽어 둔다. 읽지 못하면 UiAssetFonts가 알리고,
    // 글자는 엔진 글꼴이 된다.
    const AssetId defaultFont = GameFontAssetOr(use.defaultFont, engineFont);
    UiAssetKey defaultKey{};
    if (defaultFont != engineFont) {
        defaultKey = UiAssetKey{defaultFont.value};
        const auto lease = LoadGameFontAsset(assets, defaultFont, TypeIdOf<Font>());
        if (auto acquired = state.assets.Acquire(defaultKey); !acquired) {
            return fail("reading the default font", acquired.Error());
        }
    }

    auto shaper = SharedPtr<FontTextShaper>::TryMake(allocator_, allocator_, state.text,
                                                     source.Value(), defaultKey);
    if (!shaper) {
        return fail("allocating the shaper", shaper.Error());
    }

    state.shaper = Move(shaper.Value());
    state.shapingSeen = state.shaper->ShapingGeneration();
    state_ = Move(made.Value());
    return Result<void>::Success();
}

SharedPtr<TextShaper> GameFontService::Shaper() const noexcept {
    return state_ ? state_->shaper : SharedPtr<TextShaper>{};
}

bool GameFontService::IsLoading() const noexcept {
    return state_ && (state_->assets.IsLoading() || state_->text.IsLoadingFaces());
}

GameFontService::Changes GameFontService::BeginFrame() noexcept {
    Changes changes;
    if (!state_) {
        return changes;
    }

    FontText& text = state_->text;
    // 바뀌었으면 셰이핑 세대가 올라 아래에서 알린다.
    if (auto set = SyncShapingSettings(text); !set) {
        changes.error = set.Error();
    }

    // 다 읽은 글꼴 에셋은 아래 BeginFrame이 반영한다.
    (void)state_->assets.Update();

    // 글리프가 atlas를 넘쳐 요청된 비움이다. 비우면 셰이핑 세대가 올라 아래에서 알린다.
    text.SetUnloadFacesOnFlush(ReadUiFontUnloadFacesOnFlush());
    text.SetAsyncFaceLoading(ReadUiFontAsyncLazyLoad());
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

Result<void> GameFontService::Upload() noexcept {
    return state_ ? state_->text.Upload() : Result<void>::Success();
}

} // namespace rocks::ui
