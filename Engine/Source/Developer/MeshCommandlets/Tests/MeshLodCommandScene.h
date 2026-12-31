#pragma once

#include "../../AssetCommandlets/Tests/AssetCommandletTestSupport.h"

#include <AssetCommandlets/AssetCommandletSupport.h>
#include <Base/InitializerList.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>
#include <GltfImporter/GltfImporterSet.h>
#include <MeshCommandlets/MeshLodImportCommandlet.h>

namespace rocks::commandlet_test {

// 저장한 메시에서 읽은 값이다.
struct SavedMesh {
    explicit SavedMesh(Allocator& allocator) noexcept
        : slots(allocator), shadows(allocator), file(allocator), entries(allocator) {
    }

    usize lodCount = 0;
    // 보려는 LOD의 값이다.
    usize triangles = 0;
    float screenSize = 0;
    bool recomputesNormals = false;
    bool recomputesTangents = false;
    bool importedWithBase = false;
    // 슬롯 이름을 쉼표로 이은 글이다.
    String slots;
    // 섹션마다 그림자를 던지면 1, 아니면 0이다.
    String shadows;
    // 기록된 원본 파일이다.
    String file;
    // 섹션마다 sectionInfo에서의 자리다.
    Array<usize> entries;
};

// asset-import-lod를 디스크 프로젝트에서 부른다. 메시는 glTF 삼각형으로 만든다. 섹션 하나가
// 삼각형 하나이고 머티리얼 이름이 섹션 이름이다.
//
//   MeshLodCommandScene scene("lod-command-add");
//   REQUIRE((scene.WriteGltf("Rock.gltf", {"Stone"}) && scene.ImportMesh("/Game/Rock",
//   "Rock.gltf"))); CHECK(scene.ImportLod("/Game/Rock", "1", "RockLod1.gltf") == 0);
class MeshLodCommandScene {
public:
    explicit MeshLodCommandScene(const char* tag) noexcept;

    // 섹션마다 삼각형 하나인 파일이다. 접선은 늘 없고, hasNormals가 거짓이면 법선도 없다.
    bool WriteGltf(StringView file, std::initializer_list<StringView> sections,
                   bool hasNormals = true) noexcept;

    bool ImportMesh(StringView path, StringView file) noexcept;
    // 값이 기본인 에셋을 만든다(asset-new).
    bool MakeAsset(StringView type, StringView path) noexcept;
    bool Reimport(StringView path) noexcept;
    bool Set(StringView path, std::initializer_list<StringView> assignments) noexcept;

    // file은 프로젝트 폴더 기준이다. 실행 오류면 -1이다.
    int32 ImportLod(StringView path, StringView lod, StringView file) noexcept;
    // given에 --project만 더해 부른다.
    int32 Run(std::initializer_list<StringView> given) noexcept;

    // 디스크의 메시를 새로 열어 LOD lod의 값을 읽는다.
    bool Read(StringView path, uint32 lod, SavedMesh& out) noexcept;
    // Content의 파일 byte다.
    bool ReadBytes(StringView file, Array<uint8>& out) noexcept;

    bool HasOutput(StringView text) const noexcept;
    bool HasError(StringView text) const noexcept;

    SystemAllocator allocator;
    CommandScene project;
    Captured captured;
    GltfImporterSet importers;
    commandlet_host::AssetCommandContext assets;
    commandlet_host::MeshLodCommandContext context;
    String projectArgument;
    bool ready = false;

private:
    using Command = Result<int32> (*)(void*, Span<const StringView>, CommandletOutput&) noexcept;
    int32 Call(Command command, void* commandContext, Span<const StringView> args) noexcept;
};

} // namespace rocks::commandlet_test
