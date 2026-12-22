#include "GltfDocument.h"

#include <cgltf.h>

namespace rocks::mesh_import {

namespace {

void* AllocateGltf(void* user, cgltf_size size) noexcept {
    auto& allocator = *static_cast<Allocator*>(user);
    constexpr usize ParserAlignment = 16;
    // C 할당 규약은 0 byte 요청도 해제 가능한 포인터를 허용한다.
    auto memory = allocator.Allocate(size == 0 ? 1 : size, ParserAlignment);
    return memory ? memory.Value() : nullptr;
}

void FreeGltf(void* user, void* memory) noexcept {
    auto& allocator = *static_cast<Allocator*>(user);
    (void)allocator.Deallocate(memory);
}

} // namespace

GltfDocument::GltfDocument(Allocator& allocator) noexcept : allocator_(&allocator) {
}

GltfDocument::~GltfDocument() {
    cgltf_free(data_);
}

Result<void> GltfDocument::Parse(Span<const uint8> bytes) noexcept {
    cgltf_free(data_);
    data_ = nullptr;

    cgltf_options options{};
    options.memory.alloc_func = &AllocateGltf;
    options.memory.free_func = &FreeGltf;
    options.memory.user_data = allocator_;
    cgltf_data* parsed = nullptr;
    const cgltf_result result = cgltf_parse(&options, bytes.Data(), bytes.Size(), &parsed);
    if (result != cgltf_result_success) {
        return Result<void>::Failure(result == cgltf_result_out_of_memory ? ErrorCode::OutOfMemory
                                                                          : ErrorCode::CorruptData);
    }

    // cgltf는 JSON 문자열의 escape(`\/`·`\uXXXX`)를 풀지 않는다. 파일을 찾는 경로만 여기서 푼다.
    for (cgltf_size index = 0; index < parsed->buffers_count; ++index) {
        if (parsed->buffers[index].uri != nullptr) {
            cgltf_decode_string(parsed->buffers[index].uri);
        }
    }

    for (cgltf_size index = 0; index < parsed->images_count; ++index) {
        if (parsed->images[index].uri != nullptr) {
            cgltf_decode_string(parsed->images[index].uri);
        }
    }

    data_ = parsed;
    return Result<void>::Success();
}

} // namespace rocks::mesh_import
