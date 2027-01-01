#include "PostTestImages.h"

#include <Core/Math/MathUtility.h>
#include <Platform/PlatformMath.h>
#include <stdio.h>
#include <string.h>

namespace sandbox::post_test {

namespace {

using namespace rocks;
using platform::PlatformMath;

usize TexelBytes(bool color) noexcept {
    return color ? 4 * sizeof(uint16) : sizeof(float);
}

usize TexelCount(IntVec2 size) noexcept {
    return static_cast<usize>(size.x) * static_cast<usize>(size.y);
}

void UnpackRgb10(const uint8* bytes, Image& image) noexcept {
    const IntVec2 size = image.Size();
    for (int32 y = 0; y < size.y; ++y) {
        for (int32 x = 0; x < size.x; ++x) {
            uint32 texel = 0;
            memcpy(&texel, bytes, sizeof(texel));
            bytes += sizeof(texel);
            for (uint32 channel = 0; channel < 3; ++channel) {
                const uint32 value = (texel >> (channel * 10)) & 1023u;
                image.Set(x, y, channel, static_cast<float>(value) / 1023.0f);
            }

            image.Set(x, y, 3, static_cast<float>(texel >> 30) / 3.0f);
        }
    }
}

void UnpackLdr(const uint8* bytes, Image& image) noexcept {
    const IntVec2 size = image.Size();
    for (int32 y = 0; y < size.y; ++y) {
        for (int32 x = 0; x < size.x; ++x) {
            for (uint32 channel = 0; channel < 4; ++channel) {
                image.Set(x, y, channel, static_cast<float>(*bytes++) / 255.0f);
            }
        }
    }
}

void UnpackFloat(const uint8* bytes, Image& image) noexcept {
    const IntVec2 size = image.Size();
    for (int32 y = 0; y < size.y; ++y) {
        for (int32 x = 0; x < size.x; ++x) {
            float texel[4];
            memcpy(texel, bytes, sizeof(texel));
            bytes += sizeof(texel);
            for (uint32 channel = 0; channel < 4; ++channel) {
                image.Set(x, y, channel, texel[channel]);
            }
        }
    }
}

void UnpackShortPair(const uint8* bytes, Image& image) noexcept {
    const IntVec2 size = image.Size();
    for (int32 y = 0; y < size.y; ++y) {
        for (int32 x = 0; x < size.x; ++x) {
            int16 texel[2];
            memcpy(texel, bytes, sizeof(texel));
            bytes += sizeof(texel);
            image.Set(x, y, 0, static_cast<float>(texel[0]));
            image.Set(x, y, 1, static_cast<float>(texel[1]));
        }
    }
}

void UnpackUint(const uint8* bytes, Image& image) noexcept {
    const IntVec2 size = image.Size();
    for (int32 y = 0; y < size.y; ++y) {
        for (int32 x = 0; x < size.x; ++x) {
            uint32 texel = 0;
            memcpy(&texel, bytes, sizeof(texel));
            bytes += sizeof(texel);
            image.Set(x, y, 0, static_cast<float>(texel & 0xFFFFu));
            image.Set(x, y, 1, static_cast<float>(texel >> 16));
        }
    }
}

// readback한 byte를 이미지에 푼다.
void Unpack(const uint8* bytes, Image& image) noexcept {
    const IntVec2 size = image.Size();
    for (int32 y = 0; y < size.y; ++y) {
        for (int32 x = 0; x < size.x; ++x) {
            if (!image.IsColor()) {
                float value = 0.0f;
                memcpy(&value, bytes, sizeof(value));
                bytes += sizeof(value);
                image.Set(x, y, 0, value);
                continue;
            }

            for (uint32 channel = 0; channel < 4; ++channel) {
                uint16 half = 0;
                memcpy(&half, bytes, sizeof(half));
                bytes += sizeof(half);
                image.Set(x, y, channel, PlatformMath::HalfToFloat(half));
            }
        }
    }
}

} // namespace

bool Image::Resize(IntVec2 size, bool color) noexcept {
    size_ = size;
    color_ = color;
    return values_.TryResize(TexelCount(size) * 4).IsOk();
}

double SampleWrapped(const Image& image, double u, double v) noexcept {
    const IntVec2 size = image.Size();
    const double x = u * size.x - 0.5;
    const double y = v * size.y - 0.5;
    const int32 left = math::FloorToInt32(static_cast<float>(x));
    const int32 top = math::FloorToInt32(static_cast<float>(y));
    const auto at = [&image, size](int32 column, int32 row) noexcept {
        return double{
            image.At((column % size.x + size.x) % size.x, (row % size.y + size.y) % size.y, 0)};
    };
    const double blend = x - left;
    const double upper = math::Lerp(at(left, top), at(left + 1, top), blend);
    const double lower = math::Lerp(at(left, top + 1), at(left + 1, top + 1), blend);
    return math::Lerp(upper, lower, y - top);
}

bool Upload(render::RenderGraph& graph, Allocator& allocator, const Image& image, const char* name,
            render::GraphTexture& out) noexcept {
    const IntVec2 size = image.Size();
    Array<uint8> bytes(allocator);
    if (!bytes.TryResize(TexelCount(size) * TexelBytes(image.IsColor()))) {
        return false;
    }

    uint8* target = bytes.Data();
    for (int32 y = 0; y < size.y; ++y) {
        for (int32 x = 0; x < size.x; ++x) {
            const float* texel = image.Texel(x, y);
            if (!image.IsColor()) {
                memcpy(target, texel, sizeof(float));
                target += sizeof(float);
                continue;
            }

            for (uint32 channel = 0; channel < 4; ++channel) {
                const uint16 half = PlatformMath::FloatToHalf(texel[channel]);
                memcpy(target, &half, sizeof(half));
                target += sizeof(half);
            }
        }
    }

    graphics::TextureDesc desc;
    desc.width = static_cast<uint32>(size.x);
    desc.height = static_cast<uint32>(size.y);
    desc.format =
        image.IsColor() ? graphics::PixelFormat::RGBA16Float : graphics::PixelFormat::R32Float;
    desc.usage = graphics::TextureUsage::Sampled;
    auto texture = graph.CreateTexture(desc, name);
    if (!texture ||
        !graph.UploadTexture(texture.Value(), 0, Span<const uint8>(bytes.Data(), bytes.Size()))
             .IsOk()) {
        return false;
    }

    out = texture.Value();
    return true;
}

bool Captures::Push(render::GraphTexture texture, Image& image, IntVec2 size, Encoding encoding,
                    uint32 mip) noexcept {
    if (texture.IsNull()) {
        return true;
    }

    if (count_ == Capacity) {
        return false;
    }

    Item& item = items_[count_++];
    item.texture = texture;
    item.image = &image;
    item.size = size;
    item.encoding = encoding;
    item.mip = mip;
    return true;
}

usize Captures::EncodedTexelBytes(Encoding encoding) noexcept {
    switch (encoding) {
    case Encoding::Single:
        return TexelBytes(false);
    case Encoding::Ldr:
    case Encoding::Rgb10:
    case Encoding::ShortPair:
    case Encoding::Uint:
        return 4;
    case Encoding::Float:
        return 4 * sizeof(float);
    default:
        return TexelBytes(true);
    }
}

bool Captures::Add(render::GraphTexture texture, Image& image, IntVec2 size, bool color,
                   uint32 mip) noexcept {
    return Push(texture, image, size, color ? Encoding::Half : Encoding::Single, mip);
}

bool Captures::AddKept(render::GraphTexture texture, Image& image, IntVec2 size,
                       render::RenderHandle& kept) noexcept {
    if (texture.IsNull() || !Push(texture, image, size, Encoding::Half, 0)) {
        return false;
    }

    items_[count_ - 1].kept = &kept;
    return true;
}

bool Captures::AddLdr(render::GraphTexture texture, Image& image, IntVec2 size) noexcept {
    return Push(texture, image, size, Encoding::Ldr, 0);
}

bool Captures::AddRgb10(render::GraphTexture texture, Image& image, IntVec2 size) noexcept {
    return Push(texture, image, size, Encoding::Rgb10, 0);
}

bool Captures::AddFloat(render::GraphTexture texture, Image& image, IntVec2 size) noexcept {
    return Push(texture, image, size, Encoding::Float, 0);
}

bool Captures::AddShortPair(render::GraphTexture texture, Image& image, IntVec2 size) noexcept {
    return Push(texture, image, size, Encoding::ShortPair, 0);
}

bool Captures::AddUint(render::GraphTexture texture, Image& image, IntVec2 size) noexcept {
    return Push(texture, image, size, Encoding::Uint, 0);
}

GraphSession::GraphSession(graphics::Device& device, Allocator& allocator,
                           CheckFunction check) noexcept
    : device_(device), allocator_(allocator), check_(check), handles_(allocator),
      pool_(allocator, device), arena_(allocator), cache_(allocator, device) {
}

GraphSession::~GraphSession() {
    check_(handles_.Count() == 0, "the handle table is empty after the post process graph");
}

bool GraphSession::Run(AddPassesFunction addPasses, void* user, Captures& captures) noexcept {
    bool ok = arena_.Reset().IsOk();
    {
        render::RenderGraphDesc graphDesc;
        graphDesc.device = &device_;
        graphDesc.handles = &handles_;
        graphDesc.pool = &pool_;
        graphDesc.arena = &arena_;
        graphDesc.frame = ++frame_;
        render::RenderGraph graph(graphDesc);
        ok = ok && addPasses(user, graph, cache_, captures);
        check_(ok, "the post process passes are added");
        if (!ok) {
            printf("    graph error: %.*s\n", static_cast<int>(graph.LastError().ByteCount()),
                   graph.LastError().Data());
        }

        // 같은 텍스처의 밉 여럿은 한 번만 내보내고 handle을 같이 쓴다.
        for (uint32 index = 0; ok && index < captures.count_; ++index) {
            Captures::Item& item = captures.items_[index];
            uint32 first = 0;
            while (!(captures.items_[first].texture == item.texture)) {
                ++first;
            }

            if (first == index) {
                auto handle = graph.ExportTexture(item.texture);
                ok = handle.IsOk();
                item.handle = handle ? handle.Value() : render::RenderHandle{};
            }
        }

        auto executed = ok ? graph.Execute() : Result<void>::Failure(ErrorCode::InvalidArgument);
        check_(executed.IsOk(), "the post process graph executes");
        if (!executed && ok) {
            printf("    graph error: %.*s\n", static_cast<int>(graph.LastError().ByteCount()),
                   graph.LastError().Data());
        }

        ok = executed.IsOk();
    }

    check_(device_.WaitIdle().IsOk(), "the device finishes the post process graph");
    Array<uint8> bytes(allocator_);
    for (uint32 index = 0; ok && index < captures.count_; ++index) {
        const Captures::Item& item = captures.items_[index];
        uint32 first = 0;
        while (!(captures.items_[first].texture == item.texture)) {
            ++first;
        }

        auto texture = handles_.Texture(captures.items_[first].handle);
        ok = texture &&
             item.image->Resize(item.size, item.encoding != Captures::Encoding::Single) &&
             bytes.TryResize(TexelCount(item.size) * Captures::EncodedTexelBytes(item.encoding))
                 .IsOk() &&
             device_
                 .ReadTexture(texture.Value(), item.mip, 0, Span<uint8>(bytes.Data(), bytes.Size()))
                 .IsOk();
        if (ok && item.encoding == Captures::Encoding::Ldr) {
            UnpackLdr(bytes.Data(), *item.image);
        } else if (ok && item.encoding == Captures::Encoding::Rgb10) {
            UnpackRgb10(bytes.Data(), *item.image);
        } else if (ok && item.encoding == Captures::Encoding::Float) {
            UnpackFloat(bytes.Data(), *item.image);
        } else if (ok && item.encoding == Captures::Encoding::ShortPair) {
            UnpackShortPair(bytes.Data(), *item.image);
        } else if (ok && item.encoding == Captures::Encoding::Uint) {
            UnpackUint(bytes.Data(), *item.image);
        } else if (ok) {
            Unpack(bytes.Data(), *item.image);
        }
    }

    check_(ok, "the post process textures read back");
    for (uint32 index = 0; index < captures.count_; ++index) {
        const Captures::Item& item = captures.items_[index];
        if (item.kept != nullptr && !item.handle.IsNull()) {
            *item.kept = item.handle;
        } else {
            Retire(item.handle);
        }
    }

    return ok;
}

bool GraphSession::RunFailing(AddPassesFunction addPasses, void* user) noexcept {
    bool failed = false;
    if (arena_.Reset()) {
        render::RenderGraphDesc graphDesc;
        graphDesc.device = &device_;
        graphDesc.handles = &handles_;
        graphDesc.pool = &pool_;
        graphDesc.arena = &arena_;
        graphDesc.frame = ++frame_;
        render::RenderGraph graph(graphDesc);
        Captures ignored;
        const bool added = addPasses(user, graph, cache_, ignored);
        if (!added) {
            printf("    graph error: %.*s\n", static_cast<int>(graph.LastError().ByteCount()),
                   graph.LastError().Data());
        }

        const bool missing = !graph.ImportTexture(render::RenderHandle{}, "PostTestMissing");
        failed = added && missing && !graph.Execute();
    }

    check_(failed, "the post process graph fails on purpose");
    return failed;
}

void GraphSession::Retire(render::RenderHandle handle) noexcept {
    if (handle.IsNull()) {
        return;
    }

    if (auto begun = handles_.BeginRetire(handle)) {
        render::ReleaseRetiredResource(device_, handle, begun.Value());
        check_(device_.WaitIdle().IsOk(), "the device finishes the post process cleanup");
        check_(handles_.Remove(handle).IsOk(), "the exported post process texture is removed");
    }
}

bool RunGraph(graphics::Device& device, Allocator& allocator, AddPassesFunction addPasses,
              void* user, Captures& captures, CheckFunction check) noexcept {
    GraphSession session(device, allocator, check);
    return session.Run(addPasses, user, captures);
}

} // namespace sandbox::post_test
