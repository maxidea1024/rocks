#include "ResourceHeapSelfTest.h"

#include <Core/Containers/Array.h>
#include <stdio.h>

namespace sandbox {

namespace {

using namespace rocks;
using namespace rocks::graphics;

// 만드는 자원 수다. 셋에 하나는 버퍼, 나머지는 크기가 다른 텍스처다.
constexpr uint32 ResourceCount = 48;
constexpr uint32 PixelBytes = 4;

uint32 failures = 0;
const char* backendName = "";

void Check(bool condition, const char* what) noexcept {
    if (!condition) {
        ++failures;
        printf("  [FAIL] %s resource heaps: %s\n", backendName, what);
    }
}

void PrintLastError(Device& device) noexcept {
    printf("    %.*s\n", static_cast<int>(device.LastError().ByteCount()),
           device.LastError().Data());
}

// 자원 하나와 그것을 채운 값이다.
struct Filled {
    BufferHandle buffer;
    TextureHandle texture;
    uint32 bytes = 0;
    uint8 value = 0;
    bool isBuffer = false;
};

bool Fill(Array<uint8>& bytes, uint32 count, uint8 value) noexcept {
    if (!bytes.TryResize(count)) {
        return false;
    }

    for (uint8& byte : bytes) {
        byte = value;
    }

    return true;
}

// index의 자원을 value로 채워 만든다.
bool Create(Device& device, Array<uint8>& scratch, uint32 index, uint8 value,
            Filled& out) noexcept {
    out = {};
    out.value = value;
    out.isBuffer = index % 3 == 0;
    if (out.isBuffer) {
        // 64 KiB 경계의 앞뒤를 섞는다.
        out.bytes = (60u + index) * 1024u;
        if (!Fill(scratch, out.bytes, value)) {
            return false;
        }

        BufferDesc desc;
        desc.size = out.bytes;
        desc.usage = BufferUsage::ShaderRead | BufferUsage::Raw;
        auto made = device.CreateBuffer(desc, scratch.View());
        if (!made) {
            PrintLastError(device);
            return false;
        }

        out.buffer = made.Value();
        return true;
    }

    // 한 변 16은 4 KiB, 64는 16 KiB, 256은 256 KiB다.
    const uint32 extent = 16u << (index % 3 == 1 ? 0u : (index % 2) * 2u + 2u);
    out.bytes = extent * extent * PixelBytes;
    if (!Fill(scratch, out.bytes, value)) {
        return false;
    }

    TextureDesc desc;
    desc.width = extent;
    desc.height = extent;
    desc.format = PixelFormat::RGBA8Unorm;
    auto made = device.CreateTexture(desc, scratch.View());
    if (!made) {
        PrintLastError(device);
        return false;
    }

    out.texture = made.Value();
    return true;
}

bool Matches(Device& device, Array<uint8>& scratch, const Filled& resource) noexcept {
    if (!scratch.TryResize(resource.bytes)) {
        return false;
    }

    auto read = resource.isBuffer ? device.ReadBuffer(resource.buffer, 0, scratch.View())
                                  : device.ReadTexture(resource.texture, 0, 0, scratch.View());
    if (!read) {
        PrintLastError(device);
        return false;
    }

    for (const uint8 byte : scratch) {
        if (byte != resource.value) {
            return false;
        }
    }

    return true;
}

void Retire(Device& device, const Filled& resource) noexcept {
    if (resource.isBuffer) {
        device.Retire(resource.buffer);
    } else {
        device.Retire(resource.texture);
    }
}

bool Settle(Device& device) noexcept {
    const bool idle = device.WaitIdle().IsOk();
    device.ReclaimCompleted();
    return idle;
}

// 하나 걸러 놓고 그 자리에 다시 만들어도 모든 자원이 자기 값을 갖는다.
void CheckContents(Device& device, Array<uint8>& scratch) noexcept {
    Filled resources[ResourceCount];
    bool created = true;
    for (uint32 index = 0; index < ResourceCount; ++index) {
        created = created &&
                  Create(device, scratch, index, static_cast<uint8>(index + 1), resources[index]);
    }

    Check(created, "textures and buffers are created");
    for (uint32 index = 0; index < ResourceCount; index += 2) {
        Retire(device, resources[index]);
    }

    Check(Settle(device), "the retired half is done on the GPU");
    for (uint32 index = 0; index < ResourceCount; index += 2) {
        // 크기가 다른 것이 앞 자리에 들어가게 번호를 하나 민다.
        created = created && Create(device, scratch, index + 1, static_cast<uint8>(index + 101),
                                    resources[index]);
    }

    Check(created, "textures and buffers are created again in the freed places");
    uint32 wrong = 0;
    for (const Filled& resource : resources) {
        wrong += created && !Matches(device, scratch, resource) ? 1 : 0;
    }

    Check(wrong == 0, "every resource keeps its own contents");
    for (const Filled& resource : resources) {
        Retire(device, resource);
    }

    Check(Settle(device), "the resources are returned");
}

// 버퍼를 먼저 놓아도 view가 남은 동안은 구간이 돌아가지 않는다.
void CheckViewKeepsPlace(Device& device, Array<uint8>& scratch) noexcept {
    Filled buffer;
    Check(Create(device, scratch, 0, 7, buffer), "the viewed buffer is created");
    BufferViewDesc desc;
    desc.kind = BufferViewKind::Raw;
    auto view = device.CreateBufferView(buffer.buffer, desc);
    Check(view.IsOk(), "the buffer view is created");
    if (!view) {
        PrintLastError(device);
        device.Retire(buffer.buffer);
        return;
    }

    Check(Settle(device), "the viewed buffer is filled");
    const uint64 held = device.QueryMemoryUsage().unusedHeapBytes;
    device.Retire(buffer.buffer);
    Check(Settle(device) && device.QueryMemoryUsage().unusedHeapBytes == held,
          "a view keeps the place of a buffer that was released first");
    device.Retire(view.Value());
    Check(Settle(device) && device.QueryMemoryUsage().unusedHeapBytes > held,
          "the place comes back with the last view");
}

// 0이 아닌 값으로 채운 버퍼들을 놓은 뒤에도 CreateZeroedBuffer는 0이다.
void CheckZeroed(Device& device, Array<uint8>& scratch) noexcept {
    Filled used;
    Check(Create(device, scratch, 0, 0xcd, used), "the buffer before the zeroed one is created");
    Check(Settle(device), "the buffer before the zeroed one is filled");
    Retire(device, used);
    Check(Settle(device), "the buffer before the zeroed one is returned");
    BufferDesc desc;
    desc.size = used.bytes;
    desc.usage = BufferUsage::ShaderRead | BufferUsage::Raw;
    auto made = device.CreateZeroedBuffer(desc);
    Check(made.IsOk(), "the zeroed buffer is created");
    if (!made) {
        PrintLastError(device);
        return;
    }

    Filled zeroed;
    zeroed.buffer = made.Value();
    zeroed.bytes = used.bytes;
    zeroed.isBuffer = true;
    Check(Matches(device, scratch, zeroed), "a zeroed buffer reads as zero");
    Retire(device, zeroed);
    Check(Settle(device), "the zeroed buffer is returned");
}

} // namespace

uint32 RunResourceHeapChecks(const char* name, Device& device, Allocator& allocator) noexcept {
    failures = 0;
    backendName = name;
    const uint64 errors = device.ValidationErrorCount();
    Array<uint8> scratch(allocator);
    Check(Settle(device), "the device starts idle");
    CheckContents(device, scratch);
    if (device.Info().backend == Backend::D3D12) {
        CheckViewKeepsPlace(device, scratch);
    }

    CheckZeroed(device, scratch);
    Check(device.ValidationErrorCount() == errors, "no validation errors");
    printf("%s resource heaps: %u failures, %llu unused heap bytes\n", name, failures,
           static_cast<unsigned long long>(device.QueryMemoryUsage().unusedHeapBytes));
    return failures;
}

} // namespace sandbox
