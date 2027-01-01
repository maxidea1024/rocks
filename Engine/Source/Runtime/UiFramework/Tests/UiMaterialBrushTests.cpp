#include <Base/InitializerList.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Move.h>
#include <MaterialSchema/MaterialParameterInfo.h>
#include <MaterialSchema/MaterialReferenceIndex.h>
#include <TestSupport/Test.h>
#include <UiCore/Rendering/NullUiRenderer.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Controls/Image.h>
#include <UiFramework/Materials/MaterialBrush.h>

// MaterialBrush·Image 동적 머티리얼 시험이다(Docs/Design/UiToolkit 41.12절 b4 6·7항): 등록·해제,
// 바뀐 값만 보내기와 실패 뒤 다시 보내기, 런타임 텍스처 칸 번호·되돌리기, 렌더러 생존 표지.
using namespace rocks;
using namespace rocks::ui;

namespace ui_material_brush_tests_file {

// Null 렌더러의 머티리얼 표를 쓰고 호출을 센다. 갱신 실패와 생존 표지 숨기기를 시험이 정한다.
class MaterialProbeRenderer final : public UiRenderer {
public:
    explicit MaterialProbeRenderer(Allocator& allocator) noexcept
        : UiRenderer(allocator), renderer(allocator) {
    }

    NullUiRenderer renderer;
    bool failUpdates = false;
    bool hideLifetime = false;
    uint32 creates = 0;
    uint32 updates = 0;
    uint32 releases = 0;
    // 렌더러보다 오래 사는 해제 기록이다(렌더러가 죽은 뒤 brush 소멸이 해제를 부르지 않는지 본다).
    uint32* releaseLog = nullptr;

    Result<UiMaterialId> CreateMaterial(const UiMaterialDesc& desc) noexcept override {
        auto created = renderer.CreateMaterial(desc);
        creates += created ? 1 : 0;
        return created;
    }

    Result<void> UpdateMaterial(UiMaterialId material,
                                Span<const material::MaterialParameterInfo> parameters,
                                Span<const UiTextureId> textures) noexcept override {
        if (failUpdates) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }

        auto updated = renderer.UpdateMaterial(material, parameters, textures);
        updates += updated ? 1 : 0;
        return updated;
    }

    void ReleaseMaterial(UiMaterialId material) noexcept override {
        ++releases;
        if (releaseLog != nullptr) {
            ++*releaseLog;
        }

        renderer.ReleaseMaterial(material);
    }

    WeakPtr<UiRendererLifetime> LifetimeToken() const noexcept override {
        return hideLifetime ? WeakPtr<UiRendererLifetime>() : renderer.LifetimeToken();
    }

    Result<UiTextureId> CreateTexture(const UiTextureDesc& desc,
                                      Span<const uint8> data) noexcept override {
        return renderer.CreateTexture(desc, data);
    }

    void ReleaseTexture(UiTextureId id) noexcept override {
        renderer.ReleaseTexture(id);
    }

    Result<UiTextureDesc> DescribeTexture(UiTextureId id) const noexcept override {
        return renderer.DescribeTexture(id);
    }

    Result<UiWindowSurfaceId>
    CreateWindowSurface(const UiWindowSurfaceDesc& desc) noexcept override {
        return renderer.CreateWindowSurface(desc);
    }

    Result<void> ResizeWindowSurface(UiWindowSurfaceId id, uint32 w, uint32 h) noexcept override {
        return renderer.ResizeWindowSurface(id, w, h);
    }

    Result<void> DestroyWindowSurface(UiWindowSurfaceId id) noexcept override {
        return renderer.DestroyWindowSurface(id);
    }

    Result<void> UpdateTexture(UiTextureId id, Span<const uint8> pixels) noexcept override {
        return renderer.UpdateTexture(id, pixels);
    }

    Result<void> UpdateTextureRegion(UiTextureId id, const UiTextureRegion& region, usize rowPitch,
                                     Span<const uint8> pixels) noexcept override {
        return renderer.UpdateTextureRegion(id, region, rowPitch, pixels);
    }

    Result<void> ResizeRenderTarget(UiTextureId id, uint32 w, uint32 h) noexcept override {
        return renderer.ResizeRenderTarget(id, w, h);
    }

    Result<void> DrawWindows(UiDrawBuffer& buffer) noexcept override {
        return renderer.DrawWindows(buffer);
    }

    Result<uint64> RequestCapture(UiTextureId id) noexcept override {
        return renderer.RequestCapture(id);
    }

    Result<void> WaitCapture(uint64 id) noexcept override {
        return renderer.WaitCapture(id);
    }

    Result<void> TakeCapture(uint64 id, Array<uint8>& rgba) noexcept override {
        return renderer.TakeCapture(id, rgba);
    }

    Result<void> Flush() noexcept override {
        return renderer.Flush();
    }
};

// 시험 표의 slot이다(parameterId 순).
enum Slot : uint32 {
    GlowSlot,
    MaskSlot,
    DetailSlot,
    SlotCount
};

// Glow(Scalar), Mask·Detail(Texture — 둘 다 기본 텍스처 0을 나눈다)다.
bool MakeParameters(Allocator& allocator, Array<material::MaterialParameterInfo>& table) noexcept {
    for (uint32 slot = 0; slot < SlotCount; ++slot) {
        if (!table.TryEmplaceBack(allocator)) {
            return false;
        }

        material::MaterialParameterInfo& parameter = table.Last();
        parameter.key.parameterId = Guid{0x40 + slot, 1};
        parameter.type = slot == GlowSlot ? material::MaterialParameterType::Scalar
                                          : material::MaterialParameterType::Texture;
        parameter.texture = slot == GlowSlot ? material::NoMaterialReference : 0;
    }

    return true;
}

struct Fixture {
    Fixture() noexcept : renderer(allocator), parameters(allocator) {
        ready = MakeParameters(allocator, parameters);
        desc.parameters = parameters.View();
        desc.referencedTextureCount = 1;
        desc.textures = baseTextures;
    }

    SystemAllocator allocator;
    MaterialProbeRenderer renderer;
    Array<material::MaterialParameterInfo> parameters;
    UiTextureId baseTextures[1] = {UiTextureId{7, 1}};
    UiMaterialDesc desc;
    bool ready = false;
};

// 등록·해제와 바뀐 값만 보내기: 같은 값은 보내지 않고, 소멸이 등록을 해제한다.
TEST(UiFramework_MaterialBrushSendsChanges) {
    Fixture fixture;
    REQUIRE(fixture.ready);
    {
        auto brush = MaterialBrush::TryCreate(fixture.renderer, fixture.desc, fixture.allocator);
        REQUIRE(brush);
        CHECK(fixture.renderer.creates == 1);
        CHECK(brush.Value()->MakeBrush().material == brush.Value()->Id());
        REQUIRE(brush.Value()->SetScalar(GlowSlot, 0.5f));
        CHECK(fixture.renderer.updates == 1);
        REQUIRE(brush.Value()->SetScalar(GlowSlot, 0.5f));
        CHECK(fixture.renderer.updates == 1);
        CHECK(brush.Value()->Instance().Parameters()[GlowSlot].defaults[0] == 0.5);
        auto mismatch = brush.Value()->SetScalar(MaskSlot, 1.0f);
        REQUIRE(!mismatch);
        CHECK(mismatch.Error() == ErrorCode::TypeMismatch);
        CHECK(fixture.renderer.renderer.Statistics().materialUpdates == 1);
    }

    CHECK(fixture.renderer.releases == 1);
    CHECK(fixture.renderer.renderer.LiveMaterials() == 0);
}

// 런타임 텍스처 칸: 파라미터마다 자기 칸(desc.textures.Size() + k), 기본 텍스처를 나누는 두
// 파라미터도 따로, 다시 설정은 id만 바꾸고, NoUiTexture는 부모 값으로 되돌리며 칸을 비워 남긴다.
TEST(UiFramework_MaterialBrushRuntimeTextures) {
    Fixture fixture;
    REQUIRE(fixture.ready);
    auto brush = MaterialBrush::TryCreate(fixture.renderer, fixture.desc, fixture.allocator);
    REQUIRE(brush);
    MaterialBrush& owner = *brush.Value();
    const UiTextureId first{1, 1};
    const UiTextureId second{2, 1};
    const UiTextureId third{3, 1};

    REQUIRE(owner.SetTexture(MaskSlot, first));
    REQUIRE(owner.SetTexture(DetailSlot, second));
    REQUIRE(owner.Textures().Size() == 3);
    CHECK(owner.Textures()[1] == first && owner.Textures()[2] == second);
    CHECK(owner.Instance().Parameters()[MaskSlot].texture == 1);
    CHECK(owner.Instance().Parameters()[DetailSlot].texture == 2);
    CHECK(owner.Instance().TextureCount() == 3);
    CHECK(fixture.renderer.updates == 2);

    REQUIRE(owner.SetTexture(MaskSlot, third));
    CHECK(owner.Textures().Size() == 3 && owner.Textures()[1] == third);
    CHECK(fixture.renderer.updates == 3);
    REQUIRE(owner.SetTexture(MaskSlot, third));
    CHECK(fixture.renderer.updates == 3);

    REQUIRE(owner.SetTexture(MaskSlot, NoUiTexture));
    CHECK(owner.Instance().Parameters()[MaskSlot].texture == 0);
    CHECK(owner.Textures().Size() == 3 && owner.Textures()[1].IsNull());
    CHECK(owner.Instance().Parameters()[DetailSlot].texture == 2);
    CHECK(fixture.renderer.updates == 4);

    auto notTexture = owner.SetTexture(GlowSlot, first);
    REQUIRE(!notTexture);
    CHECK(notTexture.Error() == ErrorCode::TypeMismatch);
    auto range = owner.SetTexture(SlotCount, first);
    REQUIRE(!range);
    CHECK(range.Error() == ErrorCode::InvalidArgument);
}

// sparse volume texture 파라미터에는 UI 텍스처를 넣지 못한다(MaterialSystem 6.14절 8항 — 번호
// 공간이 다르다). 값과 런타임 칸은 그대로다.
TEST(UiFramework_MaterialBrushRejectsSparseVolumeSlot) {
    Fixture fixture;
    REQUIRE(fixture.ready);
    fixture.parameters[MaskSlot].type = material::MaterialParameterType::SparseVolumeTexture;
    fixture.desc.referencedSparseVolumeTextureCount = 1;
    auto brush = MaterialBrush::TryCreate(fixture.renderer, fixture.desc, fixture.allocator);
    REQUIRE(brush);
    MaterialBrush& owner = *brush.Value();
    CHECK(owner.Instance().SparseVolumeTextureCount() == 1);
    for (const UiTextureId texture : {UiTextureId{1, 1}, NoUiTexture}) {
        auto rejected = owner.SetTexture(MaskSlot, texture);
        REQUIRE(!rejected);
        CHECK(rejected.Error() == ErrorCode::TypeMismatch);
    }

    CHECK(owner.Textures().Size() == 1);
    CHECK(owner.Instance().Parameters()[MaskSlot].texture == 0);
    CHECK(fixture.renderer.updates == 0);
}

// desc가 이미 런타임 칸을 가진 채 오면 새 칸은 그 뒤부터다(41.12절 6항, 리뷰 10).
TEST(UiFramework_MaterialBrushRuntimeSlotsAfterDesc) {
    Fixture fixture;
    REQUIRE(fixture.ready);
    const UiTextureId textures[] = {UiTextureId{7, 1}, UiTextureId{8, 1}};
    fixture.desc.textures = textures;
    auto brush = MaterialBrush::TryCreate(fixture.renderer, fixture.desc, fixture.allocator);
    REQUIRE(brush);
    CHECK(brush.Value()->Instance().BaseTextureCount() == 2);
    REQUIRE(brush.Value()->SetTexture(MaskSlot, UiTextureId{9, 1}));
    CHECK(brush.Value()->Instance().Parameters()[MaskSlot].texture == 2);
    CHECK(brush.Value()->Textures().Size() == 3);
}

// 보내기 실패: 오류를 돌려주고, 다음 설정(같은 값이어도)이나 Resend가 다시 보낸다.
TEST(UiFramework_MaterialBrushResendsAfterFailure) {
    Fixture fixture;
    REQUIRE(fixture.ready);
    auto brush = MaterialBrush::TryCreate(fixture.renderer, fixture.desc, fixture.allocator);
    REQUIRE(brush);
    fixture.renderer.failUpdates = true;
    auto failed = brush.Value()->SetScalar(GlowSlot, 2.0f);
    REQUIRE(!failed);
    CHECK(failed.Error() == ErrorCode::OutOfMemory);
    CHECK(fixture.renderer.updates == 0);

    fixture.renderer.failUpdates = false;
    REQUIRE(brush.Value()->SetScalar(GlowSlot, 2.0f));
    CHECK(fixture.renderer.updates == 1);
    REQUIRE(brush.Value()->Resend());
    CHECK(fixture.renderer.updates == 1);

    fixture.renderer.failUpdates = true;
    REQUIRE(!brush.Value()->SetScalar(GlowSlot, 3.0f));
    fixture.renderer.failUpdates = false;
    REQUIRE(brush.Value()->Resend());
    CHECK(fixture.renderer.updates == 2);
}

// 등록 실패 전파와 되돌리기: 생존 표지가 없는 렌더러 Unsupported, 손상된 파라미터 표 CorruptData —
// 둘 다 등록을 해제한다.
TEST(UiFramework_MaterialBrushCreateFailures) {
    Fixture fixture;
    REQUIRE(fixture.ready);
    fixture.renderer.hideLifetime = true;
    auto hidden = MaterialBrush::TryCreate(fixture.renderer, fixture.desc, fixture.allocator);
    REQUIRE(!hidden);
    CHECK(hidden.Error() == ErrorCode::Unsupported);
    CHECK(fixture.renderer.creates == 1 && fixture.renderer.releases == 1);

    fixture.renderer.hideLifetime = false;
    fixture.parameters[MaskSlot].key.parameterId = Guid{0x1, 1};
    auto corrupt = MaterialBrush::TryCreate(fixture.renderer, fixture.desc, fixture.allocator);
    REQUIRE(!corrupt);
    CHECK(corrupt.Error() == ErrorCode::CorruptData);
    CHECK(fixture.renderer.creates == 2 && fixture.renderer.releases == 2);
    CHECK(fixture.renderer.renderer.LiveMaterials() == 0);

    UiMaterialDesc tooFew = fixture.desc;
    tooFew.textures = {};
    auto rejected = MaterialBrush::TryCreate(fixture.renderer, tooFew, fixture.allocator);
    REQUIRE(!rejected);
    CHECK(rejected.Error() == ErrorCode::InvalidArgument);
    CHECK(fixture.renderer.creates == 2);
}

// 렌더러가 먼저 소멸하면 설정은 Destroyed이고(값은 남는다) 소멸은 해제를 부르지 않는다.
TEST(UiFramework_MaterialBrushOutlivesRenderer) {
    SystemAllocator allocator;
    Array<material::MaterialParameterInfo> parameters(allocator);
    REQUIRE(MakeParameters(allocator, parameters));
    const UiTextureId textures[] = {UiTextureId{7, 1}};
    UiMaterialDesc desc;
    desc.parameters = parameters.View();
    desc.referencedTextureCount = 1;
    desc.textures = textures;
    SharedPtr<MaterialBrush> brush;
    auto image = SharedPtr<Image>::TryMake(allocator, allocator);
    REQUIRE(image);
    uint32 releases = 0;
    {
        MaterialProbeRenderer renderer(allocator);
        renderer.releaseLog = &releases;
        auto created = MaterialBrush::TryCreate(renderer, desc, allocator);
        REQUIRE(created);
        brush = Move(created.Value());
        Brush drawn = brush->MakeBrush();
        drawn.imageSize = {16, 16};
        REQUIRE(image.Value()->SetBrush(drawn));
        image.Value()->SetMaterialBrush(brush);
        CHECK(brush->IsRendererAlive());
    }

    CHECK(!brush->IsRendererAlive());
    auto late = brush->SetScalar(GlowSlot, 4.0f);
    REQUIRE(!late);
    CHECK(late.Error() == ErrorCode::Destroyed);
    CHECK(brush->Instance().Parameters()[GlowSlot].defaults[0] == 4.0);

    // 렌더러가 죽은 brush는 material 없이 그린다(새 렌더러에서 같은 번호가 다른 머티리얼일 수
    // 있다 — 41.12절 6항). Image의 brush 자체는 그대로다.
    Application app(allocator);
    app.SetRoot(image.Value());
    auto painted = app.UpdatePaintCache(Geometry::Root({16, 16}, {}), 1);
    REQUIRE(painted);
    REQUIRE(painted.Value()->List().Boxes().Size() == 1);
    CHECK(painted.Value()->List().Boxes()[0].material.IsNull());
    CHECK(image.Value()->GetBrush().material == brush->Id());

    image.Value()->SetMaterialBrush({});
    brush.Reset();
    CHECK(releases == 0);
}

// Image: SetMaterialBrush가 brush의 material을 바꾸고 소유를 쥔다. 다른 material의 SetBrush는
// 그것을 놓고, null은 머티리얼을 뗀다.
TEST(UiFramework_ImageMaterialBrush) {
    Fixture fixture;
    REQUIRE(fixture.ready);
    auto image = SharedPtr<Image>::TryMake(fixture.allocator, fixture.allocator);
    REQUIRE(image);
    auto brush = MaterialBrush::TryCreate(fixture.renderer, fixture.desc, fixture.allocator);
    REQUIRE(brush);
    const UiMaterialId id = brush.Value()->Id();

    image.Value()->SetMaterialBrush(brush.Value());
    CHECK(image.Value()->GetBrush().material == id);
    CHECK(image.Value()->GetMaterialBrush().Get() == brush.Value().Get());

    // 같은 material의 brush는 소유를 유지한다.
    Brush same = brush.Value()->MakeBrush();
    same.imageSize = {16, 16};
    REQUIRE(image.Value()->SetBrush(same));
    CHECK(image.Value()->GetMaterialBrush());

    Brush plain;
    plain.imageSize = {16, 16};
    REQUIRE(image.Value()->SetBrush(plain));
    CHECK(!image.Value()->GetMaterialBrush());
    CHECK(image.Value()->GetBrush().material == NoUiMaterial);

    image.Value()->SetMaterialBrush(brush.Value());
    image.Value()->SetMaterialBrush({});
    CHECK(!image.Value()->GetMaterialBrush());
    CHECK(image.Value()->GetBrush().material == NoUiMaterial);
    CHECK(fixture.renderer.releases == 0);
    brush.Value().Reset();
    CHECK(fixture.renderer.releases == 1);

    // null은 SetBrush로 넣은 정적 머티리얼을 지우지 않는다.
    Brush fixed;
    fixed.material = UiMaterialId{5, 1};
    REQUIRE(image.Value()->SetBrush(fixed));
    image.Value()->SetMaterialBrush({});
    CHECK(image.Value()->GetBrush().material == fixed.material);
}

} // namespace ui_material_brush_tests_file
