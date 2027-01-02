#pragma once

#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Material/MaterialInstance.h>
#include <Meta/Annotations.h>
#include <Object/SoftObjectRef.h>
#include <PlantGraph/Surface/PlantBarkResolution.h>
#include <PlantGraph/Surface/PlantBarkStrip.h>

namespace rocks::plant {

// Bark Sheet 노드의 설정이다(Docs/Design/Foliage 20.5절 — UE UPVTrunkTextureSetupSettings).
ROCKS_STRUCT()
struct ROCKS_PLANTGRAPH_API PlantBarkSheetSettings {
    ROCKS_GENERATED_BODY()

    explicit PlantBarkSheetSettings(Allocator& allocator) noexcept
        : folder(allocator), assetName(allocator), material(allocator), strips(allocator) {
    }

    // other의 값을 모두 복사한다. 오류: 할당 실패.
    Result<void> TryCopyFrom(const PlantBarkSheetSettings& other) noexcept;

    // 리플렉션 검증 hook이다. 폴더와 이름은 구울 때 본다. 오류: 잘못된 참조나 띠 InvalidArgument.
    static Result<void> Validate(const PlantBarkSheetSettings& settings) noexcept;

    ROCKS_PROPERTY(Edit, Category = "Asset",
                   Help = "The folder of the baked textures, for example /Game/Trees. Empty means "
                          "the folder of the graph.")
    String folder;
    ROCKS_PROPERTY(Edit, Category = "Asset", DisplayName = "Name",
                   Help = "The name of the baked textures, followed by the name of the channel. "
                          "Empty means the name of the graph followed by _Bark.")
    String assetName;
    ROCKS_PROPERTY(Edit, Category = "Asset", Help = "Width and height of the baked textures.")
    PlantBarkResolution resolution = PlantBarkResolution::Size1024;
    ROCKS_PROPERTY(Edit, Category = "Material",
                   Help =
                       "Gets the baked textures. Texture parameters are matched by name, such as "
                       "BaseColor or Normal.")
    SoftObjectRef<MaterialInstance> material;
    ROCKS_PROPERTY(Edit, Category = "Bark",
                   Help = "One strip for each material of the Mesh Builder that uses the sheet.")
    Array<PlantBarkStrip> strips;
};

} // namespace rocks::plant
