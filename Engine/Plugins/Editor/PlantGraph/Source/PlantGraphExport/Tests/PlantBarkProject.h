// 나무껍질 시트를 굽는 시험의 도우미다(Docs/Design/Foliage 20.9절 "에셋").
#pragma once

#include "PlantExportProject.h"

#include <Base/Compiler.h>
#include <Base/InitializerList.h>
#include <Core/Math/Color.h>
#include <PlantGraph/Nodes/PlantBarkSheetSettings.generated.h>
#include <PlantGraph/Nodes/PlantBarkSheetSettings.h>

namespace rocks::test::plant_export {

inline constexpr StringView ColorPath = "/Game/Materials/BarkColor";
inline constexpr StringView NormalPath = "/Game/Materials/BarkNormal";
inline constexpr StringView SheetMaterialPath = "/Game/Materials/Sheet";
inline constexpr StringView BakedColorPath = "/Game/Trees/Oak_Bark_BaseColor";
inline constexpr StringView BakedNormalPath = "/Game/Trees/Oak_Bark_Normal";

// BarkColor의 색이다.
inline constexpr Color BarkColor{200, 100, 50, 255};

// 나무껍질 그림 둘과, 텍스처 파라미터 Albedo와 Normal Map이 있는 머티리얼 인스턴스 하나가 있는
// 프로젝트다. Albedo만 BaseColor의 이름이다.
//
//   PlantBarkProject project("name");
//   REQUIRE(project.ready);
//   PlantTree tree = project.Tree();
//   const Guid sheet = project.AddSheet(tree);
//   (void)tree.AddExport([](plant::PlantExportSettings&) noexcept {});
//   project.Put(OakPath, tree);
//   project.Export(OakPath);
//   CHECK(project.Item(0).IsBarkSheet());
class PlantBarkProject : public PlantExportProject {
public:
    explicit PlantBarkProject(const char* tag,
                              EngineVersion version = asset_test::TestEngineVersion) noexcept;

    // 한 색으로 채운 4×4 그림을 만들고 저장한다.
    void AddImage(StringView path, Color color, bool isSrgb) noexcept;
    // 한 값으로 채운 2×2 16비트 그림이다. 값은 선형이다.
    void AddDeepImage(StringView path, uint16 value) noexcept;
    // 텍스처 파라미터가 parameters인 머티리얼과 그 인스턴스 path를 만든다.
    void AddMaterial(StringView path, Span<const StringView> parameters) noexcept;

    // 색과 노멀을 든 띠 하나로 512 픽셀 시트를 만드는 노드를 나무의 Mesh Builder에 잇는다.
    // 머티리얼은 SheetMaterialPath다.
    Guid AddSheet(PlantTree& tree) noexcept;
    // 그 설정에서 시작해 fill이 고친 것을 적는다.
    template <class Fill>
    void EditSheet(PlantTree& tree, Guid sheet, Fill&& fill) noexcept {
        plant_graph_tools::SetPlantSettings<plant::PlantBarkSheetSettings>(
            tree.document, sheet, [&](plant::PlantBarkSheetSettings& settings) noexcept {
                FillSheet(settings);
                fill(settings);
            });
    }

    // strip에 그림을 더한다.
    void AddTexture(plant::PlantBarkStrip& strip, plant::PlantBarkChannel channel,
                    StringView path) noexcept;

    // path의 그림의 (x, y)에 있는 것이다.
    Color Texel(StringView path, uint32 x, uint32 y) noexcept;
    // material이 텍스처 파라미터 하나로 texture를 보이는지다.
    bool Shows(StringView material, StringView texture) noexcept;

private:
    void FillSheet(plant::PlantBarkSheetSettings& settings) noexcept;
    void AddSource(StringView path, Span<const uint8> texels, uint32 size,
                   TextureSourceFormat format, bool isSrgb) noexcept;
};

} // namespace rocks::test::plant_export
