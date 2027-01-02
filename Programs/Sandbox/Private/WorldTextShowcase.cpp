#include "WorldTextShowcase.h"

#include "SandboxSpawn.h"

#include <AssetRuntime/AssetManager.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Math/Color.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Move.h>
#include <EngineAssets/ComponentAssetLoader.h>
#include <Font/EngineFontAssets.h>
#include <Font/Font.generated.h>
#include <Gameplay/GameDirector.generated.h>
#include <Gameplay/GameDirector.h>
#include <Localization/Loc.h>
#include <Material/MaterialBase.generated.h>
#include <Material/MaterialBase.h>
#include <World/Actor.generated.h>
#include <World/SceneComponent.generated.h>
#include <WorldText/TextRenderActor.generated.h>
#include <WorldText/TextRenderActor.h>
#include <WorldText/TextRenderComponent.generated.h>
#include <WorldText/TextRenderComponent.h>

namespace sandbox {

using namespace rocks;

namespace WorldTextShowcase_cpp {

namespace {

constexpr LogCategory LogWorldTextShowcase{"Sandbox.WorldText"};

// 노출을 고정하는 밝기(EV100)다. 발광 1인 글자가 어둡거나 하얗게 날지 않는다.
constexpr float FixedExposure = 0.0f;
// 글자의 앞면(+X)이 원점의 카메라를 본다.
constexpr double FacingYaw = 180.0;

// 세기 시작하는 수와 빠르기(초마다)다. 1초쯤 뒤에 자릿수가 는다.
constexpr int64 CounterStart = 90;
constexpr double CountsPerSecond = 10.0;
constexpr Vec3d CounterPlace{400.0, -380.0, -60.0};
constexpr float CounterSize = 50.0f;
constexpr Color CounterColor{120, 220, 255};

enum class SignFont : uint8 {
    // 엔진의 거리장 글꼴(EngineTextFontId)이다.
    Engine,
    ColorPage,
    Korean,
};

enum class SignMaterial : uint8 {
    // 정하지 않는다(엔진의 Masked 글자 머티리얼이 된다).
    Default,
    // 엔진의 반투명 글자 머티리얼의 인스턴스다.
    Translucent,
    ColorPage,
};

struct Sign {
    TextLiteral text;
    Vec3d place;
    float size;
    Color color{255, 255, 255};
    TextRenderHorizontalAlignment alignment = TextRenderHorizontalAlignment::Left;
    SignFont font = SignFont::Engine;
    SignMaterial material = SignMaterial::Default;
    double yaw = FacingYaw;
};

// 창의 가로 시야는 90도다. x가 400이면 y는 ±400, z는 ±225까지 보인다(16:9).
constexpr Sign Signs[] = {
    {.text = Invariant("World Text 123"),
     .place = {400.0, 0.0, 150.0},
     .size = 60.0f,
     .alignment = TextRenderHorizontalAlignment::Center},
    // 화면에서 작은 글자다.
    {.text = Invariant("The quick brown fox jumps over the lazy dog 0123456789"),
     .place = {400.0, 0.0, 125.0},
     .size = 12.0f,
     .alignment = TextRenderHorizontalAlignment::Center},
    {.text = Invariant("Color Page"),
     .place = {400.0, -380.0, 30.0},
     .size = 60.0f,
     .font = SignFont::ColorPage,
     .material = SignMaterial::ColorPage},
    // "월드 글자" 줄바꿈 "한글 두 줄"이다(make_world_text.py의 KOREAN).
    {.text = Invariant("\uC6D4\uB4DC \uAE00\uC790\n\uD55C\uAE00 \uB450 \uC904"),
     .place = {400.0, 380.0, 10.0},
     .size = 50.0f,
     .color = {255, 235, 130},
     .alignment = TextRenderHorizontalAlignment::Right,
     .font = SignFont::Korean},
    // 비스듬히 보는 글자다. 화면 미분으로 셈한 경계의 폭이 가로와 세로에서 다르다.
    {.text = Invariant("Slanted edge"),
     .place = {400.0, 120.0, -70.0},
     .size = 50.0f,
     .material = SignMaterial::Translucent,
     .yaw = FacingYaw - 40.0},
    // 불투명 글자 앞에 반투명 글자 둘이 겹친다. 빨강 위에 초록이 섞여야 한다.
    {.text = Invariant("OPAQUE OPAQUE"),
     .place = {440.0, 0.0, -185.0},
     .size = 90.0f,
     .color = {110, 110, 110},
     .alignment = TextRenderHorizontalAlignment::Center},
    {.text = Invariant("BLENDED"),
     .place = {420.0, -30.0, -180.0},
     .size = 100.0f,
     .color = {255, 60, 60, 150},
     .alignment = TextRenderHorizontalAlignment::Center,
     .material = SignMaterial::Translucent},
    {.text = Invariant("BLENDED"),
     .place = {400.0, 30.0, -190.0},
     .size = 100.0f,
     .color = {60, 255, 90, 150},
     .alignment = TextRenderHorizontalAlignment::Center,
     .material = SignMaterial::Translucent},
};

// 장면이 쓰는 에셋이다. null인 머티리얼은 정하지 않는다.
struct SignAssets {
    AssetId colorFont;
    AssetId koreanFont;
    AssetId colorMaterial;
    AssetId translucentMaterial;

    AssetId FontOf(const Sign& sign) const noexcept {
        switch (sign.font) {
        case SignFont::ColorPage:
            return colorFont;
        case SignFont::Korean:
            return koreanFont;
        case SignFont::Engine:
            break;
        }

        return EngineTextFontId;
    }

    AssetId MaterialOf(const Sign& sign) const noexcept {
        switch (sign.material) {
        case SignMaterial::Translucent:
            return translucentMaterial;
        case SignMaterial::ColorPage:
            return colorMaterial;
        case SignMaterial::Default:
            break;
        }

        return AssetId{};
    }
};

Result<void> Fail(ErrorCode code) noexcept {
    return Result<void>::Failure(code);
}

Result<void> Find(const AssetManager& manager, StringView path, AssetId& out) noexcept {
    auto found = manager.FindByPath(path);
    if (!found) {
        Log::Error(LogWorldTextShowcase,
                   "World text asset {Path} was not found ({Error}); cook "
                   "Programs/Sandbox/TestContent",
                   path, ErrorCodeName(found.Error()));
        return Fail(found.Error());
    }

    out = found.Value();
    return Result<void>::Success();
}

Result<void> FindAssets(const AssetManager& manager, SignAssets& assets) noexcept {
    Result<void> found = Find(manager, "/Game/WorldText/F_ColorPage", assets.colorFont);
    if (found) {
        found = Find(manager, "/Game/WorldText/F_Korean", assets.koreanFont);
    }

    if (found) {
        found = Find(manager, "/Game/WorldText/M_TextColorPage", assets.colorMaterial);
    }

    return found ? Find(manager, "/Game/WorldText/MI_TextTranslucent", assets.translucentMaterial)
                 : Move(found);
}

Transform PlaceOf(const Vec3d& place, double yaw) noexcept {
    Transform at = Transform::Identity();
    at.translation = place;
    at.rotation = Rotator<double>(0.0, yaw, 0.0).ToQuaternion();
    return at;
}

Result<void> Fill(TextRenderComponent& text, const Sign& sign, const SignAssets& assets) noexcept {
    SystemAllocator allocator;
    SoftObjectRef<Font> font(allocator);
    font.asset = assets.FontOf(sign);
    if (auto set = text.SetFont(font); !set) {
        return set;
    }

    if (const AssetId id = assets.MaterialOf(sign); !id.IsNull()) {
        SoftObjectRef<MaterialBase> material(allocator);
        material.asset = id;
        if (auto set = text.SetTextMaterial(material); !set) {
            return set;
        }
    }

    text.SetText(Text(sign.text));
    text.SetTextColor(sign.color);
    text.SetHorizontalAlignment(sign.alignment);
    return text.SetWorldSize(sign.size);
}

Result<void> SpawnSign(World& world, const Sign& sign, const SignAssets& assets) noexcept {
    auto actor =
        world.SpawnActorDeferred<TextRenderActor>(SpawnParams::At(PlaceOf(sign.place, sign.yaw)));
    if (!actor) {
        return Fail(actor.Error());
    }

    auto label = world.With<TextRenderActor>(
        actor.Value(), [](TextRenderActor& value) noexcept { return value.TextRenderHandle(); });
    if (!label) {
        return Fail(label.Error());
    }

    if (auto filled = world.With<TextRenderComponent>(
            label.Value(),
            [&](TextRenderComponent& text) noexcept { return Fill(text, sign, assets); });
        !filled) {
        return filled;
    }

    return world.FinishSpawning(actor.Value());
}

} // namespace

} // namespace WorldTextShowcase_cpp

WorldTextCounter::WorldTextCounter(Allocator& allocator) noexcept
    : Actor(allocator), count_(WorldTextShowcase_cpp::CounterStart) {
    PrimaryTick().tick = true;
}

Result<void> WorldTextCounter::OnAwake() noexcept {
    using namespace WorldTextShowcase_cpp;
    auto label = GetWorld().AddComponent<TextRenderComponent>(Handle());
    if (!label) {
        return Fail(label.Error());
    }

    label_ = label.Value();
    if (auto root = SetRootComponent(label_); !root) {
        return root;
    }

    auto styled =
        GetWorld().With<TextRenderComponent>(label_, [](TextRenderComponent& text) noexcept {
            text.SetTextColor(CounterColor);
            return text.SetWorldSize(CounterSize);
        });
    return styled ? ShowCount() : Move(styled);
}

void WorldTextCounter::OnTick(const TickContext& context) noexcept {
    using namespace WorldTextShowcase_cpp;
    seconds_ += context.deltaSeconds;
    const int64 count = CounterStart + static_cast<int64>(seconds_ * CountsPerSecond);
    if (count == count_) {
        return;
    }

    count_ = count;
    if (auto shown = ShowCount(); !shown) {
        Log::Error(LogWorldTextShowcase, "The world text counter could not show its count: {Error}",
                   ErrorCodeName(shown.Error()));
        (void)SetTickEnabled(false);
    }
}

Result<void> WorldTextCounter::ShowCount() noexcept {
    return GetWorld().With<TextRenderComponent>(label_, [this](TextRenderComponent& text) noexcept {
        text.SetText(Text::Format(Invariant("Count {Count}"), {{"Count", count_}}));
        return Result<void>::Success();
    });
}

Result<void> PopulateWorldText(World& world) noexcept {
    using namespace WorldTextShowcase_cpp;
    const auto* loader = world.GetSubsystem<ComponentAssetLoader>();
    const AssetManager* manager = loader != nullptr ? loader->Manager() : nullptr;
    if (manager == nullptr) {
        Log::Error(LogWorldTextShowcase, "The world text scene needs the engine asset manager "
                                         "(cooked content); the world has none");
        return Fail(ErrorCode::NotFound);
    }

    SignAssets assets;
    if (auto found = FindAssets(*manager, assets); !found) {
        return found;
    }

    if (auto start = world.SpawnActor<PlayerStart>(SpawnParams::At(Transform::Identity()));
        !start) {
        return Fail(start.Error());
    }

    if (auto view = SpawnFixedView(world, FixedExposure); !view) {
        return view;
    }

    for (const Sign& sign : Signs) {
        if (auto spawned = SpawnSign(world, sign, assets); !spawned) {
            return spawned;
        }
    }

    auto counter =
        world.SpawnActor<WorldTextCounter>(SpawnParams::At(PlaceOf(CounterPlace, FacingYaw)));
    return counter ? Result<void>::Success() : Fail(counter.Error());
}

} // namespace sandbox
