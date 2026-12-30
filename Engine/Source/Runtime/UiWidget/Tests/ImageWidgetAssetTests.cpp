#include <Core/Containers/Array.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Move.h>
#include <Core/Text/NamePool.h>
#include <ObjectSerialization/ObjectGraph.h>
#include <TestSupport/Test.h>
#include <UiCore/Rendering/NullUiRenderer.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Assets/UiAssetResolver.h>
#include <UiFramework/Controls/Image.h>
#include <UiWidget/Controls/ImageWidget.generated.h>
#include <UiWidget/Core/UserWidget.generated.h>
#include <UiWidget/Core/WidgetTree.generated.h>

// ImageWidget 에셋 brush 시험이다(Docs/Design/UiToolkit 41.16절 9항 AB4): resource 저장·읽기
// 왕복, 요소 없는 GetDynamicMaterial, 위젯이 보관한 동적 머티리얼이 SetTint와 요소 다시 만들기에
// 남고, resource를 바꿔 새 에셋이 옮겨지면 위젯·요소 모두 놓는다.
using namespace rocks;
using namespace rocks::ui;

namespace image_widget_asset_tests_file {

constexpr Guid MaterialAsset{0xB1, 1};
constexpr Guid TextureAsset{0xB2, 2};
constexpr uint32 TextureSide = 8;
constexpr float CanvasSize = 64.0f;
constexpr float MaterialImageSize = 16.0f;
constexpr float AppliedTint = 0.5f;

// 키마다 사용 수와 상태를 든 가짜 해석기다(상태는 시험이 정한다 — Set이 Revision을 올린다).
class FakeResolver final : public UiAssetResolver {
public:
    FakeResolver(Allocator& allocator, UiRenderer& renderer) noexcept
        : UiAssetResolver(allocator), allocator_(allocator), renderer_(renderer),
          entries_(allocator) {
    }

    ~FakeResolver() noexcept override {
        ShutdownLifetime();
    }

    void Set(UiAssetKey key, const UiAssetState& state) noexcept {
        if (Entry* entry = Lookup(key)) {
            entry->state = state;
            ++revision_;
        }
    }

    uint32 Uses(UiAssetKey key) noexcept {
        Entry* entry = Lookup(key);
        return entry ? entry->uses : 0;
    }

    UiAssetState Find(UiAssetKey key) const noexcept override {
        for (const Entry& entry : entries_) {
            if (entry.key == key && entry.uses > 0) {
                return entry.state;
            }
        }

        UiAssetState state;
        state.status = UiAssetStatus::Failed;
        state.error = ErrorCode::NotFound;
        return state;
    }

    Result<SharedPtr<MaterialBrush>> CreateDynamicMaterial(UiAssetKey key) noexcept override {
        const UiAssetState state = Find(key);
        if (state.status != UiAssetStatus::Ready || state.kind != UiAssetKind::Material) {
            return Result<SharedPtr<MaterialBrush>>::Failure(ErrorCode::InvalidArgument);
        }

        return MaterialBrush::TryCreate(renderer_, UiMaterialDesc{}, allocator_);
    }

    uint64 Revision() const noexcept override {
        return revision_;
    }

protected:
    Result<void> OnAcquire(UiAssetKey key) noexcept override {
        Entry* entry = Lookup(key);
        if (!entry) {
            Entry made;
            made.key = key;
            if (auto added = entries_.TryPushBack(made); !added) {
                return added;
            }

            entry = &entries_.Last();
        }

        ++entry->uses;
        return Result<void>::Success();
    }

    void OnRelease(UiAssetKey key) noexcept override {
        if (Entry* entry = Lookup(key)) {
            --entry->uses;
        }
    }

private:
    struct Entry {
        UiAssetKey key;
        uint32 uses = 0;
        UiAssetState state;
    };

    Entry* Lookup(UiAssetKey key) noexcept {
        for (Entry& entry : entries_) {
            if (entry.key == key) {
                return &entry;
            }
        }

        return nullptr;
    }

    Allocator& allocator_;
    UiRenderer& renderer_;
    Array<Entry> entries_;
    uint64 revision_ = 1;
};

// 위젯 Registry·Null 렌더러·가짜 해석기·Application과 ImageWidget 하나를 담은 화면이다.
struct Bench {
    Bench() noexcept
        : names(allocator), types(allocator), registration(types, allocator), renderer(allocator),
          resolver(allocator, renderer), app(allocator) {
    }

    // 요소를 놓고 Application을 닫는다(떼기 통지를 전한 뒤 해석기를 뗀다).
    ~Bench() noexcept {
        app.SetRoot({});
        if (screen != nullptr) {
            const auto access = objects->OwnerAccess();
            ObjectAccessScope scope(access);
            screen->ReleaseElements();
        }

        app.Shutdown();
        CHECK(app.SetAssetResolver(nullptr));
    }

    bool Build() noexcept {
        if (!names.Initialize() || !RegisterWidgetTypes(registration)) {
            return false;
        }

        RegistryOptions options;
        options.names = &names;
        auto made = UniquePtr<ObjectRegistry>::TryMake(allocator, allocator, types,
                                                       ContextId{0x554957, 4120}, options);
        const uint8 pixels[TextureSide * TextureSide * 4]{};
        auto created =
            renderer.CreateTexture({.width = TextureSide, .height = TextureSide}, pixels);
        if (!made || !created || !app.SetAssetResolver(&resolver)) {
            return false;
        }

        texture = created.Value();
        objects = Move(made.Value());
        const auto access = objects->OwnerAccess();
        ObjectAccessScope scope(access);
        auto root = objects->NewObject<UserWidget>(access, GeneratedType<UserWidget>::Id());
        if (!root) {
            return false;
        }

        auto owner = objects->ResolveForWrite<UserWidget>(access, root.Value().Handle());
        if (!owner) {
            return false;
        }

        screen = owner.Value().Get().Value();
        if (!screen->Initialize(*objects)) {
            return false;
        }

        auto tree = objects->ResolveForWrite<WidgetTree>(access, screen->Tree());
        if (!tree) {
            return false;
        }

        auto id = tree.Value().Get().Value()->ConstructWidget(
            *objects, GeneratedType<ImageWidget>::Id(), "Picture");
        if (!id || !tree.Value().Get().Value()->SetRoot(*objects, id.Value().Handle())) {
            return false;
        }

        auto image = objects->ResolveForWrite<ImageWidget>(access, id.Value().Handle());
        if (!image) {
            return false;
        }

        picture = image.Value().Get().Value();
        return picture->SetImageSize({MaterialImageSize, MaterialImageSize}).IsOk();
    }

    // 화면 요소를 (다시) 만들어 Application에 붙인다.
    bool Show() noexcept {
        app.SetRoot({});
        screen->ReleaseElements();
        auto native = screen->TakeElement(*objects);
        if (!native) {
            return false;
        }

        app.SetRoot(native.Value());
        return true;
    }

    Image* Native() const noexcept {
        auto element = picture->CachedElement();
        return element ? StaticElementCast<Image>(element.Get()) : nullptr;
    }

    // 한 프레임을 그려 상자 목록을 준다(실패하면 null).
    const PaintList* Paint() noexcept {
        auto painted = app.UpdatePaintCache(Geometry::Root({CanvasSize, CanvasSize}, {}), 1);
        return painted ? &painted.Value()->List() : nullptr;
    }

    UiAssetState ReadyMaterial() const noexcept {
        UiAssetState state;
        state.status = UiAssetStatus::Ready;
        state.kind = UiAssetKind::Material;
        state.material = UiMaterialId{1, 1};
        return state;
    }

    UiAssetState ReadyTexture() const noexcept {
        UiAssetState state;
        state.status = UiAssetStatus::Ready;
        state.kind = UiAssetKind::Texture;
        state.texture = texture;
        state.size = {static_cast<float>(TextureSide), static_cast<float>(TextureSide)};
        return state;
    }

    SystemAllocator allocator;
    NamePool names;
    TypeRegistry types;
    ModuleRegistration registration;
    UniquePtr<ObjectRegistry> objects;
    NullUiRenderer renderer;
    FakeResolver resolver;
    Application app;
    UiTextureId texture = NoUiTexture;
    UserWidget* screen = nullptr;
    ImageWidget* picture = nullptr;
};

// resource는 저장·읽기로 왕복한다(soft 참조 — 대상은 읽지 않는다). null id는 지운다.
TEST(UiWidget_ImageWidgetResourceRoundTrip) {
    Bench bench;
    REQUIRE(bench.Build());
    NamePool targetNames(bench.allocator);
    REQUIRE(targetNames.Initialize());
    RegistryOptions options;
    options.names = &targetNames;
    ObjectRegistry target(bench.allocator, bench.types, {0x554957, 4121}, options);
    Array<uint8> bytes(bench.allocator);
    {
        const auto access = bench.objects->OwnerAccess();
        ObjectAccessScope scope(access);
        auto made = bench.objects->NewObject<ImageWidget>(access, GeneratedType<ImageWidget>::Id());
        REQUIRE(made);
        auto image = bench.objects->ResolveForWrite<ImageWidget>(access, made.Value().Handle());
        REQUIRE(image);
        ImageWidget& widget = *image.Value().Get().Value();
        CHECK(widget.GetResource().IsNull());
        REQUIRE(widget.SetResource(AssetId{TextureAsset}));
        CHECK(widget.GetResource() == AssetId{TextureAsset});
        auto saved =
            SaveObjectGraph(bench.allocator, *bench.objects, access, made.Value().Handle());
        REQUIRE(saved);
        bytes = Move(saved.Value());
        REQUIRE(widget.SetResource(AssetId{}));
        CHECK(widget.GetResource().IsNull());
    }

    const auto access = target.OwnerAccess();
    ObjectAccessScope scope(access);
    auto loaded = LoadObjectGraph(bench.allocator, target, bench.types, access, bytes.View());
    REQUIRE(loaded);
    auto image = target.Resolve<ImageWidget>(access, loaded.Value().Handle());
    REQUIRE(image);
    CHECK(image.Value().Get().Value()->GetResource() == AssetId{TextureAsset});
}

// 위젯이 보관한 동적 머티리얼(9항): 화면에 없으면 NotReady, 만든 것은 SetTint·요소 다시 만들기에
// 남는다(다시 만든 요소는 에셋 몫으로 받는다). resource를 바꿔 새 에셋이 옮겨지면 요소가 놓고,
// AnimatedMaterial은 null, 다음 적용에서 위젯도 놓는다.
TEST(UiWidget_ImageWidgetDynamicMaterial) {
    Bench bench;
    REQUIRE(bench.Build());
    const auto access = bench.objects->OwnerAccess();
    ObjectAccessScope scope(access);
    REQUIRE(bench.picture->SetResource(AssetId{MaterialAsset}));
    auto offscreen = bench.picture->GetDynamicMaterial();
    REQUIRE(!offscreen);
    CHECK(offscreen.Error() == ErrorCode::NotReady);

    REQUIRE(bench.Show());
    REQUIRE(bench.Paint() != nullptr);
    const UiAssetKey materialKey{MaterialAsset};
    CHECK(bench.resolver.Uses(materialKey) == 1);
    bench.resolver.Set(materialKey, bench.ReadyMaterial());
    REQUIRE(bench.Paint() != nullptr);

    auto dynamic = bench.picture->GetDynamicMaterial();
    REQUIRE(dynamic);
    MaterialBrush* made = dynamic.Value().Get();
    dynamic.Value().Reset();
    // 위젯이 인스턴스와 같은 키 lease를 함께 쥔다(요소 + 위젯).
    CHECK(bench.resolver.Uses(materialKey) == 2);
    CHECK(bench.picture->GetMaterialBrush().Get() == made);
    REQUIRE(bench.Native() != nullptr);
    CHECK(bench.Native()->GetMaterialBrush().Get() == made);
    CHECK(bench.picture->AnimatedMaterial().Get() == made);
    auto again = bench.picture->GetDynamicMaterial();
    REQUIRE(again);
    CHECK(again.Value().Get() == made);
    again.Value().Reset();

    // SetTint(ApplyProperties)는 놓지 않는다.
    REQUIRE(bench.picture->SetTint({AppliedTint, AppliedTint, AppliedTint, 1}));
    CHECK(bench.Native()->GetMaterialBrush().Get() == made);
    const PaintList* list = bench.Paint();
    REQUIRE(list != nullptr);
    REQUIRE(list->Boxes().Size() == 1);
    CHECK(list->Boxes()[0].material == made->Id());

    // 요소를 다시 만들면 다시 넣는다.
    REQUIRE(bench.Show());
    REQUIRE(bench.Native() != nullptr);
    CHECK(bench.Native()->GetMaterialBrush().Get() == made);
    REQUIRE(bench.Paint() != nullptr);

    // 텍스처 에셋으로 바꾸는 동안은 앞 그림(동적 머티리얼)이고, 옮기면 요소가 놓는다(다시 넣은
    // 것도 에셋 몫이다).
    REQUIRE(bench.picture->SetResource(AssetId{TextureAsset}));
    REQUIRE(bench.Paint() != nullptr);
    const UiAssetKey textureKey{TextureAsset};
    CHECK(bench.resolver.Uses(textureKey) == 1);
    CHECK(bench.Native()->GetMaterialBrush().Get() == made);
    CHECK(bench.picture->AnimatedMaterial().Get() == made);
    bench.resolver.Set(textureKey, bench.ReadyTexture());
    list = bench.Paint();
    REQUIRE(list != nullptr);
    CHECK(!bench.Native()->GetMaterialBrush());
    // 요소는 lease를 놓았고 위젯이 보관한 인스턴스의 lease만 남는다.
    CHECK(bench.resolver.Uses(materialKey) == 1);
    REQUIRE(list->Boxes().Size() == 1);
    CHECK(list->Boxes()[0].resource == bench.texture);
    CHECK(list->Boxes()[0].material == NoUiMaterial);
    CHECK(!bench.picture->AnimatedMaterial());

    // 다음 적용에서 위젯도 놓고 다시 넣지 않는다.
    REQUIRE(bench.picture->SetTint({1, 1, 1, 1}));
    CHECK(!bench.picture->GetMaterialBrush());
    CHECK(!bench.Native()->GetMaterialBrush());
    CHECK(bench.resolver.Uses(materialKey) == 0);
    list = bench.Paint();
    REQUIRE(list != nullptr);
    REQUIRE(list->Boxes().Size() == 1);
    CHECK(list->Boxes()[0].material == NoUiMaterial);
    auto texturePicture = bench.picture->GetDynamicMaterial();
    REQUIRE(!texturePicture);
    CHECK(texturePicture.Error() == ErrorCode::InvalidArgument);
}

// 앞 에셋으로 되돌아옴(리뷰 반영 — 41.16절 9항): 요소가 키를 옮겨 인스턴스를 놓은 뒤 위젯이
// 적용하기 전에 resource를 앞 에셋으로 되돌리면 보관한 인스턴스를 다시 넣는다. 위젯이 같은 키
// lease를 쥐고 있어 그 사이 에셋이 풀리지 않는다. 사용자 brush를 넣으면 위젯 lease도 놓는다.
TEST(UiWidget_ImageWidgetDynamicMaterialReturnsToAsset) {
    Bench bench;
    REQUIRE(bench.Build());
    const auto access = bench.objects->OwnerAccess();
    ObjectAccessScope scope(access);
    REQUIRE(bench.picture->SetResource(AssetId{MaterialAsset}));
    REQUIRE(bench.Show());
    REQUIRE(bench.Paint() != nullptr);
    const UiAssetKey materialKey{MaterialAsset};
    const UiAssetKey textureKey{TextureAsset};
    bench.resolver.Set(materialKey, bench.ReadyMaterial());
    REQUIRE(bench.Paint() != nullptr);
    auto dynamic = bench.picture->GetDynamicMaterial();
    REQUIRE(dynamic);
    MaterialBrush* made = dynamic.Value().Get();
    dynamic.Value().Reset();

    // 텍스처로 옮겨 요소가 인스턴스와 lease를 놓는다(위젯은 아직 적용 전).
    REQUIRE(bench.picture->SetResource(AssetId{TextureAsset}));
    REQUIRE(bench.Paint() != nullptr);
    bench.resolver.Set(textureKey, bench.ReadyTexture());
    REQUIRE(bench.Paint() != nullptr);
    CHECK(!bench.Native()->GetMaterialBrush());
    CHECK(bench.resolver.Uses(materialKey) == 1);
    CHECK(bench.resolver.Find(materialKey).status == UiAssetStatus::Ready);

    // 앞 에셋으로 되돌리면 보관한 인스턴스가 다시 그려진다(에셋은 내내 살아 있었다).
    REQUIRE(bench.picture->SetResource(AssetId{MaterialAsset}));
    CHECK(bench.Native()->GetMaterialBrush().Get() == made);
    const PaintList* list = bench.Paint();
    REQUIRE(list != nullptr);
    REQUIRE(list->Boxes().Size() == 1);
    CHECK(list->Boxes()[0].material == made->Id());
    CHECK(bench.resolver.Uses(materialKey) == 2);
    CHECK(bench.Native()->HoldsAssetMaterial());

    // 사용자 brush로 바꾸면 위젯·요소 모두 인스턴스를 놓고 위젯 lease도 놓는다.
    bench.picture->SetMaterialBrush({});
    CHECK(!bench.picture->GetMaterialBrush());
    CHECK(!bench.Native()->GetMaterialBrush());
    CHECK(bench.resolver.Uses(materialKey) == 1);
}

} // namespace image_widget_asset_tests_file
