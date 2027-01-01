#include "PipelineCacheKey.h"

#include <Core/Hash/TypeHash.h>
#include <string.h>

namespace rocks::render {

namespace pipeline_cache_key_detail {

// 키 byte를 쌓는다(구조체 padding을 담지 않도록 칸마다 쓴다).
class KeyWriter {
public:
    explicit KeyWriter(Array<uint8>& out) noexcept : out_(out) {
    }

    template <class T>
    void Put(const T& value) noexcept {
        Bytes(&value, sizeof(T));
    }

    void Text(StringView text) noexcept {
        Put(static_cast<uint32>(text.ByteCount()));
        Bytes(text.Data(), text.ByteCount());
    }

    void Bytes(const void* data, usize bytes) noexcept {
        if (bytes == 0) {
            return;
        }

        auto appended = out_.TryAppendUninitialized(bytes);
        if (!appended) {
            failed_ = true;
            return;
        }

        memcpy(appended.Value().Data(), data, bytes);
    }

    bool Failed() const noexcept {
        return failed_;
    }

private:
    Array<uint8>& out_;
    bool failed_ = false;
};

void PutStencil(KeyWriter& key, const graphics::StencilFace& face) noexcept {
    key.Put(face.compare);
    key.Put(face.fail);
    key.Put(face.depthFail);
    key.Put(face.pass);
}

void PutNames(KeyWriter& key, const graphics::PipelineBindingNames& names) noexcept {
    for (uint32 slot = 0; slot < graphics::MaxPipelineNamedSlots; ++slot) {
        key.Text(names.bufferViews[slot]);
        key.Text(names.writableBuffers[slot]);
        key.Text(names.writableTextures[slot]);
    }
}

// 키 종류 표지다(그래픽·compute 키가 섞이지 않게 맨 앞에 둔다).
constexpr uint8 GraphicsKeyKind = 0;
constexpr uint8 ComputeKeyKind = 1;

uint64 HashKey(Span<const uint8> key) noexcept {
    uint64 hash = MixHash(key.Size());
    usize index = 0;
    for (; index + sizeof(uint64) <= key.Size(); index += sizeof(uint64)) {
        uint64 word = 0;
        memcpy(&word, key.Data() + index, sizeof(word));
        hash = HashCombine(hash, word);
    }

    uint64 tail = 0;
    if (index < key.Size()) {
        memcpy(&tail, key.Data() + index, key.Size() - index);
        hash = HashCombine(hash, tail);
    }

    return hash;
}

} // namespace pipeline_cache_key_detail

using namespace pipeline_cache_key_detail;

bool BuildPipelineKey(const graphics::PipelineDesc& state, PipelineCacheKey& out) noexcept {
    out.bytes.Clear();
    KeyWriter key(out.bytes);
    key.Put(GraphicsKeyKind);
    key.Bytes(out.code.bytes, sizeof(out.code.bytes));
    key.Bytes(out.pixelCode.bytes, sizeof(out.pixelCode.bytes));
    key.Put(static_cast<uint32>(state.layout.attributes.Size()));
    for (const graphics::VertexAttribute& attribute : state.layout.attributes) {
        key.Put(attribute.location);
        key.Put(attribute.format);
        key.Put(attribute.stream);
        key.Put(attribute.offset);
    }

    key.Put(static_cast<uint32>(state.layout.streams.Size()));
    for (const graphics::VertexStream& stream : state.layout.streams) {
        key.Put(stream.stride);
        key.Put(stream.stepRate);
    }

    key.Put(state.topology);
    key.Put(state.colorTargetCount);
    for (uint32 index = 0; index < state.colorTargetCount && index < graphics::MaxColorTargets;
         ++index) {
        const graphics::ColorTargetBlend& blend = state.blend[index];
        key.Put(state.colorFormats[index]);
        key.Put(blend.enable);
        key.Put(blend.sourceColor);
        key.Put(blend.destinationColor);
        key.Put(blend.colorOperation);
        key.Put(blend.sourceAlpha);
        key.Put(blend.destinationAlpha);
        key.Put(blend.alphaOperation);
        key.Put(blend.writeMask);
    }

    key.Put(state.alphaToCoverage);
    key.Put(state.depthFormat);
    const graphics::DepthStencilState& depth = state.depthStencil;
    key.Put(depth.depthTest);
    key.Put(depth.depthWrite);
    key.Put(depth.depthCompare);
    key.Put(depth.stencilTest);
    key.Put(depth.stencilReadMask);
    key.Put(depth.stencilWriteMask);
    PutStencil(key, depth.front);
    PutStencil(key, depth.back);
    key.Put(state.raster.cullMode);
    key.Put(state.raster.fillMode);
    key.Put(state.raster.depthBias);
    key.Put(state.raster.depthBiasSlope);
    key.Put(state.raster.depthBiasClamp);
    key.Put(state.raster.depthClamp);
    key.Put(state.drawConstantBytes);
    key.Put(state.sampleCount);
    PutNames(key, state.bindings);
    out.hash = HashKey(out.bytes.View());
    return !key.Failed();
}

bool BuildPipelineKey(const graphics::ComputePipelineDesc& state, PipelineCacheKey& out) noexcept {
    out.bytes.Clear();
    KeyWriter key(out.bytes);
    key.Put(ComputeKeyKind);
    key.Bytes(out.code.bytes, sizeof(out.code.bytes));
    key.Put(state.drawConstantBytes);
    PutNames(key, state.bindings);
    out.hash = HashKey(out.bytes.View());
    return !key.Failed();
}

} // namespace rocks::render
