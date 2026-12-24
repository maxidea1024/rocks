#pragma once

#include <MeshTools/Import/InterchangeMesh.h>

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Module/HostServiceKey.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>

namespace rocks {

struct AssetImportInspection;

// source의 메시에 스킨이 있는지 답하고, 파일 밖의 소스를 out에 더하는 함수다. 오류: 읽을 수 없는
// 파일, 할당 실패.
using MeshSkinInspector = Result<bool> (*)(const AssetImportSource& source,
                                           AssetImportInspection& out) noexcept;

// 메시 파일 형식 하나를 읽는 함수다.
struct MeshFileReader {
    // 사람이 읽는 형식 이름이다(로그·파일 필터).
    StringView name;
    // 점 없는 소문자 확장자들이다.
    Span<const StringView> extensions;
    // context 없이 부르면 머티리얼·텍스처를 만들지 않고 메시만 읽는다.
    mesh_import::MeshReader read = nullptr;
    // 파일의 메시에 스킨이 있는지 답하는 함수다(null이면 없는 것으로 본다). 스킨이 있든 없든 형상만
    // 필요한 쪽이 InterchangeMesh::skinned를 정하는 데 쓴다. 파일 밖의 소스 목록도 채운다.
    MeshSkinInspector inspect = nullptr;
};

// 적재된 플러그인이 읽을 수 있는 메시 파일 형식 목록이다(Docs/Design/MeshEditor 10.14절 1).
// 에셋을 만들지 않고 파일의 메시만 필요한 기능(메시 편집기의 LOD 임포트)이 쓴다. MeshTools 모듈
// Startup이 호스트 서비스로 올리고, 임포터 플러그인이 Startup에서 Add, Shutdown에서 Remove한다.
// 로더 스레드에서만 쓴다.
//
// 사용 예(플러그인 모듈):
//   constexpr StringView Extensions[] = {"gltf", "glb"};
//   readers->Add({.name = "glTF", .extensions = Extensions, .read = &ReadGltf});
// 사용 예(읽는 쪽):
//   const MeshFileReader* reader = readers->Find("D:/Art/Rock_LOD1.glb");
//   mesh_import::InterchangeMesh mesh(allocator);
//   if (reader != nullptr) { auto read = reader->read(sources, mesh); }
class ROCKS_MESHTOOLS_API MeshFileReaderRegistry final {
public:
    // allocator는 목록 저장소용이며 이 객체보다 오래 산다.
    explicit MeshFileReaderRegistry(Allocator& allocator) noexcept;

    MeshFileReaderRegistry(const MeshFileReaderRegistry&) = delete;
    MeshFileReaderRegistry& operator=(const MeshFileReaderRegistry&) = delete;

    // reader의 글자와 확장자 배열은 Remove할 때까지 산다. 오류: 빈 이름·빈 확장자 목록·빈
    // 확장자·null 함수 InvalidArgument, 같은 이름이나 이미 있는 확장자 AlreadyExists, 할당
    // 실패(목록은 그대로다).
    Result<void> Add(const MeshFileReader& reader) noexcept;
    // name을 뺀다. 없으면 거짓이다.
    bool Remove(StringView name) noexcept;

    // path의 확장자를 읽는 형식이다(대소문자 무시, 없으면 null). 다음 Add·Remove까지 유효하다.
    const MeshFileReader* Find(StringView path) const noexcept;

    // 더한 순서다.
    Span<const MeshFileReader> Readers() const noexcept {
        return readers_.View();
    }

private:
    Array<MeshFileReader> readers_;
};

} // namespace rocks

ROCKS_DECLARE_HOST_SERVICE(rocks::MeshFileReaderRegistry, ROCKS_MESHTOOLS_API)
