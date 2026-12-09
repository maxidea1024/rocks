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

    data_ = parsed;
    return Result<void>::Success();
}

} // namespace rocks::mesh_import
