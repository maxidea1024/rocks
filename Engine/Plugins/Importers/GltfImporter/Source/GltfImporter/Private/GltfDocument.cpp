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

// UTF-16 짝의 한쪽을 세 byte로 적은 것인지다(first = 0xA0이면 앞쪽, 0xB0이면 뒤쪽).
bool IsSurrogate(const char* text, uint8 first) noexcept {
    return static_cast<uint8>(text[0]) == 0xED && (static_cast<uint8>(text[1]) & 0xF0) == first &&
           (static_cast<uint8>(text[2]) & 0xC0) == 0x80;
}

// JSON 문자열의 escape를 제자리에서 푼다. cgltf는 `\uD83D\uDE00`의 두 쪽을 따로 적어 UTF-8이 아닌
// 결과를 내므로 여기서 한 글자로 합친다.
void DecodeJsonString(char* text) noexcept {
    if (text == nullptr) {
        return;
    }

    cgltf_decode_string(text);
    char* write = text;
    for (const char* read = text; *read != 0;) {
        if (!IsSurrogate(read, 0xA0) || !IsSurrogate(read + 3, 0xB0)) {
            *write++ = *read++;
            continue;
        }

        const uint32 high =
            ((static_cast<uint32>(read[1]) & 0x0F) << 6) | (static_cast<uint32>(read[2]) & 0x3F);
        const uint32 low =
            ((static_cast<uint32>(read[4]) & 0x0F) << 6) | (static_cast<uint32>(read[5]) & 0x3F);
        const uint32 scalar = 0x10000 + (high << 10) + low;
        *write++ = static_cast<char>(0xF0 | (scalar >> 18));
        *write++ = static_cast<char>(0x80 | ((scalar >> 12) & 0x3F));
        *write++ = static_cast<char>(0x80 | ((scalar >> 6) & 0x3F));
        *write++ = static_cast<char>(0x80 | (scalar & 0x3F));
        read += 6;
    }

    *write = 0;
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
        DecodeJsonString(parsed->buffers[index].uri);
    }

    for (cgltf_size index = 0; index < parsed->images_count; ++index) {
        DecodeJsonString(parsed->images[index].uri);
    }

    data_ = parsed;
    return Result<void>::Success();
}

} // namespace rocks::mesh_import
