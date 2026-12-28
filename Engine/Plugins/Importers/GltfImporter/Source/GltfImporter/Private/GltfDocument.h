#pragma once

#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>

struct cgltf_data;

namespace rocks::mesh_import {

// glTF 문서의 파서 소유 상태다. 입력 byte는 문서보다 오래 살아야 한다(GLB BIN은 입력을 빌린다).
// 파일 접근과 외부 버퍼 연결은 하지 않는다. 같은 인스턴스는 동시에 호출할 수 없다.
class ROCKS_GLTFIMPORTER_API GltfDocument final {
public:
    explicit GltfDocument(Allocator& allocator) noexcept;
    ~GltfDocument();

    GltfDocument(const GltfDocument&) = delete;
    GltfDocument& operator=(const GltfDocument&) = delete;

    // 기존 문서를 버린 뒤 메모리 원본을 읽는다. 실패하면 문서는 비어 있다.
    Result<void> Parse(Span<const uint8> bytes) noexcept;
    cgltf_data* Data() noexcept {
        return data_;
    }

private:
    Allocator* allocator_;
    cgltf_data* data_ = nullptr;
};

} // namespace rocks::mesh_import
