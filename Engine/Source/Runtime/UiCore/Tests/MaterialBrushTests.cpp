#include <Core/Memory/SystemAllocator.h>
#include <MaterialSchema/MaterialParameterInfo.h>
#include <Base/InitializerList.h>
#include <TestSupport/Test.h>
#include <UiCore/DrawBatch.h>
#include <UiCore/PaintList.h>
#include <UiCore/Rendering/NullUiRenderer.h>

using namespace rocks;
using namespace rocks::ui;

// 머티리얼 brush 자료 시험이다(Docs/Design/UiToolkit 41.4절 b2 — UE FSlateBrush resource object가
// 머티리얼일 때). 그리기 목록·배치의 머티리얼 칸(정점 로컬 uv·픽셀 크기, 명령 경계)과
// NullUiRenderer 머티리얼 id 수명을 단언한다. 그리기는 b3, 화소는 b7 self-test가 본다.

namespace material_brush_tests_file {

namespace {

constexpr float Tolerance = 1.0e-4f;
const UiMaterialId MaterialA{1, 1};
const UiMaterialId MaterialB{2, 1};
const UiTextureId Image{7, 1};

Geometry Placed(float width, float height, float x = 0.0f, float scale = 1.0f) noexcept {
    return Geometry::Root({width, height}, {scale, 0, 0, scale, x, 0});
}

Brush MaterialBrush(BrushMode mode, UiMaterialId material) noexcept {
    Brush brush;
    brush.mode = mode;
    brush.resource = Image;
    brush.material = material;
    brush.imageSize = {16, 16};
    brush.margin = {0.25f, 0.25f, 0.25f, 0.25f};
    return brush;
}

bool Near(float a, float b) noexcept {
    return math::Abs(a - b) <= Tolerance;
}

// 정점마다 로컬 uv가 (위치 - 원점) / 전체 크기이고 픽셀 크기가 전체 크기 x 배율인지 본다.
bool LocalUvsFollowPositions(Span<const DrawVertex> vertices, Vec2 origin, Vec2 size,
                             float scale) noexcept {
    bool ok = !vertices.IsEmpty();
    for (const DrawVertex& vertex : vertices) {
        const Vec2 local{(vertex.position.x - origin.x) / (size.x * scale),
                         (vertex.position.y - origin.y) / (size.y * scale)};
        ok = ok && Near(vertex.material.x, local.x) && Near(vertex.material.y, local.y) &&
             Near(vertex.material.z, size.x * scale) && Near(vertex.material.w, size.y * scale);
    }

    return ok;
}

} // namespace

TEST(UiCore_MaterialBrushReplacesResource) {
    SystemAllocator allocator;
    PaintList list(allocator);
    // 머티리얼이 있으면 resource 대신 쓰고 tint는 정점 색으로 간다.
    Brush brush = MaterialBrush(BrushMode::Image, MaterialA);
    brush.tint = {0.5f, 1, 1, 1};
    REQUIRE(list.TryAddBrush(Placed(64, 32), brush, {1, 1, 1, 0.5f}, 0));
    // 머티리얼이 없으면 지금처럼 resource 이미지다.
    REQUIRE(list.TryAddBrush(Placed(64, 32, 100), MaterialBrush(BrushMode::Image, NoUiMaterial),
                             {1, 1, 1, 1}, 0));
    const Span<const PaintBox> boxes = list.Boxes();
    REQUIRE(boxes.Size() == 2);
    CHECK(boxes[0].material == MaterialA && boxes[0].resource.IsNull());
    CHECK(boxes[0].color == LinearColor(0.5f, 1, 1, 0.5f));
    CHECK(boxes[0].materialSize == Vec2(64, 32) && boxes[0].materialOrigin == Vec2(0, 0));
    CHECK(boxes[1].material.IsNull() && boxes[1].resource == Image);
}

TEST(UiCore_MaterialBrushVertexLocalUvAndPixelSize) {
    SystemAllocator allocator;
    PaintList list(allocator);
    // 배율 2로 그린 Image 머티리얼 brush: 로컬 uv는 모서리 0..1, 픽셀 크기는 로컬 크기 x 2다(UE
    // MaterialTexCoords·PixelSize).
    REQUIRE(list.TryAddBrush(Placed(64, 32, 10, 2.0f), MaterialBrush(BrushMode::Image, MaterialA),
                             {1, 1, 1, 1}, 0));
    DrawBatch batch(allocator);
    REQUIRE(batch.Build(list));
    const Span<const DrawVertex> vertices = batch.Vertices();
    REQUIRE(vertices.Size() == 4);
    CHECK(vertices[0].material == Vec4(0, 0, 128, 64));
    CHECK(vertices[2].material == Vec4(1, 1, 128, 64));
    CHECK(LocalUvsFollowPositions(vertices, {10, 0}, {64, 32}, 2.0f));
}

TEST(UiCore_MaterialBrushNineSliceSharesWholeLocalUv) {
    SystemAllocator allocator;
    // Box(9분할)·Border(가운데 없음) 조각은 모두 brush 전체 안의 로컬 uv를 싣는다 — 머티리얼이 조각
    // 경계 없이 한 면으로 보인다(UE도 MaterialTexCoords는 요소 전체 기준이다).
    for (const BrushMode mode : {BrushMode::Box, BrushMode::Border}) {
        PaintList list(allocator);
        REQUIRE(
            list.TryAddBrush(Placed(64, 32, 5), MaterialBrush(mode, MaterialA), {1, 1, 1, 1}, 0));
        const usize expected = mode == BrushMode::Box ? 9 : 8;
        REQUIRE(list.Boxes().Size() == expected);
        for (const PaintBox& box : list.Boxes()) {
            CHECK(box.material == MaterialA && box.resource.IsNull());
            CHECK(box.materialSize == Vec2(64, 32));
        }

        DrawBatch batch(allocator);
        REQUIRE(batch.Build(list));
        CHECK(batch.Vertices().Size() == expected * 4);
        CHECK(LocalUvsFollowPositions(batch.Vertices(), {5, 0}, {64, 32}, 1.0f));
        // 한 머티리얼이라 명령 하나다.
        CHECK(batch.Commands().Size() == 1);
    }
}

TEST(UiCore_MaterialBrushRoundedBoxAndCrop) {
    SystemAllocator allocator;
    PaintList list(allocator);
    // 둥근 상자 머티리얼 brush는 둥근 상자 표지와 머티리얼을 같이 싣는다(b3의 RoundedBox 순열).
    Brush rounded = Brush::RoundedBox({1, 1, 1, 1}, 4.0f, {0, 0, 0, 1}, 1.0f);
    rounded.material = MaterialA;
    REQUIRE(list.TryAddBrush(Placed(80, 24), rounded, {1, 1, 1, 1}, 0));
    // 잘라낸 조각(영역 그리기)은 조각의 원점에서 시작하는 로컬 uv다.
    REQUIRE(list.TryAddBrushRegion(Placed(64, 32, 100), MaterialBrush(BrushMode::Image, MaterialB),
                                   {1, 1, 1, 1}, 0, {{16, 0}, {48, 32}}));
    const Span<const PaintBox> boxes = list.Boxes();
    REQUIRE(boxes.Size() == 2);
    CHECK(boxes[0].roundedBox && boxes[0].material == MaterialA);
    CHECK(boxes[1].material == MaterialB && boxes[1].materialOrigin == Vec2(16, 0));
    DrawBatch batch(allocator);
    REQUIRE(batch.Build(list));
    const Span<const DrawVertex> vertices = batch.Vertices();
    REQUIRE(vertices.Size() == 8);
    CHECK(LocalUvsFollowPositions(vertices.Slice(0, 4), {0, 0}, {80, 24}, 1.0f));
    CHECK(LocalUvsFollowPositions(vertices.Slice(4, 4), {100, 0}, {64, 32}, 1.0f));
    CHECK(Near(vertices[4].material.x, 0.25f) && Near(vertices[6].material.x, 0.75f));
}

TEST(UiCore_MaterialBrushRoundedBoxKeepsBrushUv) {
    SystemAllocator allocator;
    PaintList list(allocator);
    // 머티리얼 둥근 상자의 TexCoord 0은 Image처럼 brush uv(tiling)·mirror다(UE 사각형 경로).
    Brush rounded = Brush::RoundedBox({1, 1, 1, 1}, 4.0f, {0, 0, 0, 1}, 1.0f);
    rounded.material = MaterialA;
    rounded.uv = {{0, 0}, {2, 2}};
    rounded.mirrorX = true;
    REQUIRE(list.TryAddBrush(Placed(80, 24), rounded, {1, 1, 1, 1}, 0));
    // 머티리얼이 없는 둥근 상자는 셰이더가 uv로 모양을 정하므로 0..1 그대로다.
    Brush plain = Brush::RoundedBox({1, 1, 1, 1}, 4.0f, {0, 0, 0, 1}, 1.0f);
    plain.uv = {{0, 0}, {2, 2}};
    REQUIRE(list.TryAddBrush(Placed(80, 24, 100), plain, {1, 1, 1, 1}, 0));
    const Span<const PaintBox> boxes = list.Boxes();
    REQUIRE(boxes.Size() == 2);
    CHECK(boxes[0].uvStart == Vec2(2, 0) && boxes[0].uvEnd == Vec2(0, 2));
    CHECK(boxes[1].uvStart == Vec2(0, 0) && boxes[1].uvEnd == Vec2(1, 1));
    // 모양 uv(정점 로컬 uv)는 brush uv와 무관하게 0..1이다.
    DrawBatch batch(allocator);
    REQUIRE(batch.Build(list));
    CHECK(LocalUvsFollowPositions(batch.Vertices().Slice(0, 4), {0, 0}, {80, 24}, 1.0f));
}

TEST(UiCore_MaterialBrushPixelSizeRotatedAndNonUniform) {
    SystemAllocator allocator;
    // 픽셀 크기는 로컬 크기 x 누적 변환 두 열 길이다(41.10절 — UE는 layout 배율만). 90도 회전은
    // 열 길이가 1이라 로컬 크기 그대로, 비균등 배율 (2, 3)은 축마다 따로 곱한다.
    PaintList rotated(allocator);
    REQUIRE(rotated.TryAddBrush(Geometry::Root({64, 32}, {0, 1, -1, 0, 50, 0}),
                                MaterialBrush(BrushMode::Image, MaterialA), {1, 1, 1, 1}, 0));
    DrawBatch turned(allocator);
    REQUIRE(turned.Build(rotated));
    REQUIRE(turned.Vertices().Size() == 4);
    CHECK(turned.Vertices()[0].material == Vec4(0, 0, 64, 32));
    CHECK(turned.Vertices()[2].material == Vec4(1, 1, 64, 32));

    PaintList stretched(allocator);
    REQUIRE(stretched.TryAddBrush(Geometry::Root({64, 32}, {2, 0, 0, 3, 0, 0}),
                                  MaterialBrush(BrushMode::Image, MaterialA), {1, 1, 1, 1}, 0));
    DrawBatch scaled(allocator);
    REQUIRE(scaled.Build(stretched));
    REQUIRE(scaled.Vertices().Size() == 4);
    CHECK(scaled.Vertices()[0].material == Vec4(0, 0, 128, 96));
    CHECK(scaled.Vertices()[2].material == Vec4(1, 1, 128, 96));
}

TEST(UiCore_MaterialBrushNineSliceCropAndMirror) {
    SystemAllocator allocator;
    // 9분할을 잘라 그려도(영역 그리기) 남은 조각은 brush 전체 기준 로컬 uv다. mirror는 TexCoord
    // 0에만 들어가고 로컬 uv에는 들어가지 않는다(UE MaterialTexCoords).
    PaintList list(allocator);
    Brush box = MaterialBrush(BrushMode::Box, MaterialA);
    box.mirrorX = true;
    REQUIRE(list.TryAddBrushRegion(Placed(64, 32, 100), box, {1, 1, 1, 1}, 0, {{8, 0}, {40, 32}}));
    REQUIRE(!list.Boxes().IsEmpty());
    for (const PaintBox& piece : list.Boxes()) {
        CHECK(piece.material == MaterialA && piece.materialSize == Vec2(64, 32));
    }

    DrawBatch batch(allocator);
    REQUIRE(batch.Build(list));
    CHECK(LocalUvsFollowPositions(batch.Vertices(), {100, 0}, {64, 32}, 1.0f));
    float smallest = 1.0f;
    float largest = 0.0f;
    for (const DrawVertex& vertex : batch.Vertices()) {
        smallest = math::Min(smallest, vertex.material.x);
        largest = math::Max(largest, vertex.material.x);
    }

    CHECK(Near(smallest, 0.125f) && Near(largest, 0.625f));
}

TEST(UiCore_MaterialBrushWinsOverVectorImage) {
    SystemAllocator allocator;
    PaintList list(allocator);
    // 벡터 brush에 머티리얼을 넣으면 머티리얼로 그린다(래스터화 resolver 없이도 상자가 남는다).
    Brush brush = Brush::Vector(VectorImageKey::FromPath("Common/Missing"), {16, 16});
    brush.material = MaterialA;
    REQUIRE(list.TryAddBrush(Placed(16, 16), brush, {1, 1, 1, 1}, 0));
    REQUIRE(list.Boxes().Size() == 1);
    CHECK(list.Boxes()[0].material == MaterialA && list.Boxes()[0].resource.IsNull());
    // 머티리얼이 vectorImage를 대신 쓰므로 9분할 모드도 유효하다(머티리얼 없는 벡터 9분할은
    // 아니다).
    brush.mode = BrushMode::Box;
    CHECK(brush.IsValid());
    brush.material = NoUiMaterial;
    CHECK(!brush.IsValid());
}

TEST(UiCore_MaterialBatchSplitsAtMaterialBoundary) {
    SystemAllocator allocator;
    PaintList list(allocator);
    // 같은 머티리얼끼리만 한 명령이다(A, A → 한 명령, B, 머티리얼 없음은 각각 새 명령).
    REQUIRE(list.TryAddBrush(Placed(10, 10, 0), MaterialBrush(BrushMode::Image, MaterialA),
                             {1, 1, 1, 1}, 0));
    REQUIRE(list.TryAddBrush(Placed(10, 10, 20), MaterialBrush(BrushMode::Image, MaterialA),
                             {1, 1, 1, 1}, 0));
    REQUIRE(list.TryAddBrush(Placed(10, 10, 40), MaterialBrush(BrushMode::Image, MaterialB),
                             {1, 1, 1, 1}, 0));
    REQUIRE(list.TryAddBrush(Placed(10, 10, 60), MaterialBrush(BrushMode::Image, NoUiMaterial),
                             {1, 1, 1, 1}, 0));
    DrawBatch batch(allocator);
    REQUIRE(batch.Build(list));
    const Span<const DrawCommand> commands = batch.Commands();
    REQUIRE(commands.Size() == 3);
    CHECK(commands[0].material == MaterialA && commands[0].indexCount == 12);
    CHECK(commands[1].material == MaterialB && commands[1].indexCount == 6);
    CHECK(commands[2].material.IsNull() && commands[2].resource == Image);
}

// 부호화하지 않는 머티리얼 상자(보관 표면 효과 — 53.8절 4항)는 같은 머티리얼이라도 보통 상자와
// 묶이지 않는다. 값이 같은 이웃끼리는 묶인다.
TEST(UiCore_MaterialBatchSplitsAtNoEncodeBoundary) {
    SystemAllocator allocator;
    PaintList list(allocator);
    for (const bool noEncode : {false, false, true, true, false}) {
        PaintBox box{Placed(8, 8), {1, 1, 1, 1}, 0};
        box.material = MaterialA;
        box.noEncode = noEncode;
        REQUIRE(list.TryAddBox(box));
    }

    DrawBatch batch(allocator);
    REQUIRE(batch.Build(list));
    REQUIRE(batch.Commands().Size() == 3);
    CHECK(!batch.Commands()[0].noEncode && batch.Commands()[1].noEncode &&
          !batch.Commands()[2].noEncode);
}

TEST(UiCore_NullRendererMaterialLifetime) {
    SystemAllocator allocator;
    NullUiRenderer renderer(allocator);
    const material::MaterialParameterInfo parameters[] = {
        material::MaterialParameterInfo(allocator), material::MaterialParameterInfo(allocator)};
    const UiTextureId textures[] = {Image, NoUiTexture, Image};
    UiMaterialDesc desc;
    desc.parameters = parameters;
    desc.referencedTextureCount = 2;
    // 텍스처가 참조 수보다 적으면 InvalidArgument다.
    desc.textures = Span<const UiTextureId>(textures, 1);
    auto rejected = renderer.CreateMaterial(desc);
    REQUIRE(!rejected);
    CHECK(rejected.Error() == ErrorCode::InvalidArgument);
    desc.textures = Span<const UiTextureId>(textures, 2);
    auto created = renderer.CreateMaterial(desc);
    REQUIRE(created);
    const UiMaterialId id = created.Value();
    CHECK(renderer.LiveMaterials() == 1);

    // 갱신: 파라미터 수는 같아야 하고, 텍스처는 참조 수 이상이면 런타임 칸 수가 바뀌어도 된다.
    CHECK(renderer.UpdateMaterial(id, parameters, textures));
    CHECK(renderer.UpdateMaterial(id, parameters, Span<const UiTextureId>(textures, 2)));
    auto wrongCount = renderer.UpdateMaterial(
        id, Span<const material::MaterialParameterInfo>(parameters, 1), textures);
    REQUIRE(!wrongCount);
    CHECK(wrongCount.Error() == ErrorCode::InvalidArgument);
    auto tooFew = renderer.UpdateMaterial(id, parameters, Span<const UiTextureId>(textures, 1));
    REQUIRE(!tooFew);
    CHECK(tooFew.Error() == ErrorCode::InvalidArgument);
    CHECK(renderer.Statistics().materialUpdates == 2);

    // 대체 머티리얼: 모르는 id는 NotFound, 해제하면 대체도 지워진다.
    auto unknown = renderer.SetDefaultMaterial(MaterialB);
    REQUIRE(!unknown);
    CHECK(unknown.Error() == ErrorCode::NotFound);
    REQUIRE(renderer.SetDefaultMaterial(id));
    CHECK(renderer.DefaultMaterial() == id);
    renderer.ReleaseMaterial(id);
    CHECK(renderer.LiveMaterials() == 0);
    CHECK(renderer.DefaultMaterial() == NoUiMaterial);
    // 해제한 id: 갱신은 NotFound, 다시 해제는 무시한다.
    auto released = renderer.UpdateMaterial(id, parameters, textures);
    REQUIRE(!released);
    CHECK(released.Error() == ErrorCode::NotFound);
    renderer.ReleaseMaterial(id);
    CHECK(renderer.SetDefaultMaterial(NoUiMaterial));
}

} // namespace material_brush_tests_file
