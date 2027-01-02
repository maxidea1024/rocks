#include "TextRenderBench.h"

#include <Base/InitializerList.h>
#include <Font/Font.generated.h>
#include <Localization/CultureTag.h>
#include <Material/EngineMaterialIds.h>

namespace rocks::text_render_test {

namespace {

constexpr double FrameSeconds = 1.0 / 60.0;
constexpr float PlainHeight = 16.0f;

} // namespace

TestFonts::TestFonts(float heightScale) noexcept {
    if (!ready) {
        return;
    }

    ready = false;
    const uint64 ids[] = {SecondPage, Tall, OnDemand, Broken};
    for (usize index = 0; index < 4; ++index) {
        extras_[index].id = ids[index];
        const TypeId type = ids[index] == SecondPage ? TypeIdOf<Texture2D>() : TypeIdOf<Font>();
        if (!AddPackage(ids[index], type, extras_[index].package, extras_[index].asset)) {
            return;
        }
    }

    ready = true;
    Fill(font, PlainHeight * heightScale, extras_[0].asset);
    Fill(extras_[1].asset, PlainHeight * 2.0f, extras_[0].asset);
    Fill(extras_[3].asset, PlainHeight, extras_[0].asset);
    if (ready) {
        asset_test::Pointer<Font>(Registry(), extras_[3].asset)->prebaked.characters[0].pageIndex =
            9;
    }
}

void TestFonts::Fill(ObjectHandle target, float height, ObjectHandle otherPage) noexcept {
    struct Row {
        uint32 codePoint;
        FontCharacter character;
    };
    const Row rows[] = {
        {'A', {.startU = 8, .startV = 4, .sizeU = 8, .sizeV = 10, .advance = 9.0f}},
        {'B', {.startU = 0, .startV = 0, .sizeU = 6, .sizeV = 10, .pageIndex = 1, .advance = 7.0f}},
        {'C', {.startU = 24, .startV = 4, .sizeU = 8, .sizeV = 10, .advance = 9.0f}},
        {' ', {.advance = 4.0f}},
        {0x7F, {.startU = 40, .startV = 4, .sizeU = 5, .sizeV = 5, .advance = 6.0f}},
    };
    ObjectRegistry& registry = Registry();
    ready =
        ready && asset_test::WithBorrow<Font>(registry, target, [&](Font& value) noexcept {
            value.cacheType = FontCacheType::Prebaked;
            PrebakedFontData& data = value.prebaked;
            // em 1024 단위로 적고, 화소 하나가 emScale 단위다.
            data.emScale = 64.0f;
            data.ascent = height * 48.0f;
            data.descent = height * 16.0f;
            for (const Row& row : rows) {
                const uint16 index = static_cast<uint16>(data.characters.Size());
                if (!data.characters.TryPushBack(row.character) ||
                    !data.codePointMap.Insert(row.codePoint, index)) {
                    return false;
                }
            }

            for (const ObjectHandle texture : {page, otherPage}) {
                if (!data.pageInfos.TryPushBack(FontPageInfo{.width = 64, .height = 32}) ||
                    !registry.AddReference(registry.OwnerAccess(), target, data.pages, texture)) {
                    return false;
                }
            }

            return true;
        });
}

ObjectHandle TestFonts::FontObject(uint64 id) const noexcept {
    if (id == Plain) {
        return font;
    }

    for (const Extra& extra : extras_) {
        if (extra.id == id) {
            return extra.asset;
        }
    }

    return ObjectHandle{};
}

Array<font_test::CookedAsset> TestFonts::Cook() noexcept {
    Array<font_test::CookedAsset> cooked(env.allocator);
    const auto add = [&](uint64 id, ObjectHandle package) noexcept {
        ready = ready && cooked.TryPushBack(font_test::CookFont(*this, id, package)).IsOk();
    };
    if (ready) {
        add(PagePackage, packages[1].Handle());
        add(FontPackage, packages[2].Handle());
        for (const Extra& extra : extras_) {
            add(extra.id, extra.package.Handle());
        }
    }

    if (!ready) {
        cooked.Clear();
    }

    return cooked;
}

bool SwitchingTextProvider::UsePseudo() noexcept {
    auto culture = CultureTag::Parse("pseudo");
    if (!culture) {
        return false;
    }

    auto made = TextContextSnapshot::Create(culture.Value(), Span<const CatalogSnapshot>());
    if (!made) {
        return false;
    }

    context = Move(made.Value());
    return true;
}

ProblemLogs::ProblemLogs() noexcept : logs_(allocator_, Config()), installed_(logs_) {
    ready = logs_.Start().IsOk() && logs_.AddSink(*this).IsOk();
}

ProblemLogs::~ProblemLogs() = default;

uint32 ProblemLogs::Take() noexcept {
    (void)logs_.Pump();
    const uint32 taken = count_;
    count_ = 0;
    return taken;
}

Result<void> ProblemLogs::Write(const LogEvent& event) noexcept {
    const bool isProblem = event.level == LogLevel::Warning || event.level == LogLevel::Error;
    count_ += isProblem && event.category == StringView("WorldText") ? 1 : 0;
    return Result<void>::Success();
}

TextBench::~TextBench() {
    // 컴포넌트가 쥔 글꼴을 AssetManager보다 먼저 놓는다.
    if (rig.world) {
        CHECK(rig.world->Shutdown());
        rig.world.Reset();
    }

    // 읽던 글꼴의 콜백은 AssetManager의 다음 Pump가 놓는다. 콜백은 rig의 할당자를 쓴다.
    if (assets.rig.manager) {
        CHECK(assets.rig.Settle());
    }
}

bool TextBench::Begin(const TextBenchOptions& options) noexcept {
    drawn_ = options.drawn;
    rig.resources.Ensure(MaterialAsset).state = MaterialRenderState::Ready;
    rig.resources.Ensure(EngineTextMaterialId).state = MaterialRenderState::Ready;
    if (cooked.IsEmpty() || !assets.Start(cooked.View(), {.refreshable = options.refreshable}) ||
        !RegisterWorldTextTypes(rig.modules)) {
        return false;
    }

    usize count = 0;
    subsystems_[count++] = ComponentAssetLoader::Type();
    for (const WorldSubsystemType& type : rig.subsystems) {
        subsystems_[count++] = type;
    }

    if (options.withSubsystem) {
        subsystems_[count++] = TextRenderSubsystem::Type();
    }

    WorldDesc desc;
    desc.name = "TextRender";
    desc.context = {0x54585452ull, 1};
    desc.timeStep = {FrameSeconds, 0.25, 8};
    desc.kind = options.kind;
    desc.subsystems = Span<const WorldSubsystemType>(subsystems_, count);
    auto made = UniquePtr<World>::TryMake(rig.allocator, rig.worldGate, rig.types, desc);
    if (!made) {
        return false;
    }

    rig.world = Move(made.Value());
    World& world = *rig.world;
    if (!world.Initialize() ||
        !world.GetSubsystem<ComponentAssetLoader>()->BindManager(assets.Manager())) {
        return false;
    }

    if (drawn_) {
        rig.scene = world.GetSubsystem<RenderSceneSubsystem>();
        if (!rig.StartConnection() || !rig.scene->AttachConnection(rig.connection.Get())) {
            return false;
        }
    }

    const bool plays = options.kind == WorldKind::Game || options.kind == WorldKind::Tryout;
    if (plays && !world.BeginPlay()) {
        return false;
    }

    auto spawned = world.SpawnActor<SceneActor>();
    if (!spawned) {
        return false;
    }

    actor = spawned.Value();
    auto added = world.AddComponentDeferred<TextRenderComponent>(actor);
    if (!added) {
        return false;
    }

    component = added.Value();
    // 이 환경에는 엔진 글꼴이 없다. 등록하기 전에 비워 기본 글꼴을 찾지 않게 한다. 시험이 고르기
    // 전에는 글꼴이 없는 글자다.
    return SetFont(0) && SetText("AB") && world.FinishAddingComponent(component) &&
           (!drawn_ || Prime(rig));
}

bool TextBench::SetFont(uint64 id) noexcept {
    SoftObjectRef<Font> reference(rig.allocator);
    if (id != 0) {
        reference.asset = asset_test::FixedId(id);
    }

    bool isSet = false;
    return Do([&](TextRenderComponent& text) noexcept {
               isSet = text.SetFont(reference).IsOk();
           }) &&
           isSet;
}

bool TextBench::SetText(StringView text) noexcept {
    return Do([&](TextRenderComponent& target) noexcept { target.SetText(Text::FromValue(text)); });
}

bool TextBench::Settle() noexcept {
    return assets.rig.Settle() && Frame();
}

bool TextBench::Frame() noexcept {
    changes = nullptr;
    if (!drawn_) {
        return rig.world->Tick(FrameSeconds).IsOk();
    }

    if (!BuildFrame() || frame.packets.Size() != 1) {
        return false;
    }

    changes = &frame.packets[0].changes;
    return Accept(rig);
}

bool TextBench::BuildFrame() noexcept {
    if (rig.world->Kind() != WorldKind::Editor) {
        return rig.Frame(frame);
    }

    // 편집 World는 Tick하지 않는다.
    (void)rig.arena.Reset();
    if (!rig.world->UpdateEditorFrame(FrameSeconds)) {
        return false;
    }

    rig.connection->Update();
    return rig.connection->BuildFrame(rig.arena, nullptr, nullptr, frame).IsOk();
}

Vec3d TextBench::Size() noexcept {
    Vec3d size;
    CHECK(Do([&](TextRenderComponent& text) noexcept { size = text.TextLocalSize(); }));
    return size;
}

ComponentBounds TextBench::Bounds() noexcept {
    ComponentBounds bounds;
    CHECK(Do([&](TextRenderComponent& text) noexcept { bounds = text.Bounds(); }));
    return bounds;
}

SharedPtr<SceneMesh> TextBench::Drawn() noexcept {
    SharedPtr<SceneMesh> mesh;
    CHECK(Do([&](TextRenderComponent& text) noexcept { mesh = text.RuntimeMesh(); }));
    return mesh;
}

} // namespace rocks::text_render_test
