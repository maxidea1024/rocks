#include <Base/InitializerList.h>
#include <Graphics/AccelerationStructure.h>
#include <Graphics/DeviceTypes.h>
#include <Graphics/ResourceAccess.h>
#include <TestSupport/Test.h>

// 광선 추적 가속 구조의 장치 무관 규칙(Docs/Design/RayScene 2장)이다.
using namespace rocks;
namespace acceleration_structure_tests_file {

using namespace rocks::graphics;

namespace {

BufferHandle Buffer(uint32 index) noexcept {
    return BufferHandle{SlotHandle{index, 1}};
}

BufferViewHandle View(uint32 index) noexcept {
    return BufferViewHandle{SlotHandle{index, 1}};
}

// 정점 24개, 삼각형 12개짜리 상자다.
RayTriangleGeometry Box() noexcept {
    RayTriangleGeometry geometry;
    geometry.vertices = Buffer(1);
    geometry.vertexCount = 24;
    geometry.indices = Buffer(2);
    geometry.indexFormat = IndexFormat::UInt16;
    geometry.triangleCount = 12;
    return geometry;
}

BufferDesc StorageDesc(uint64 size,
                       BufferUsage usage = BufferUsage::AccelerationStructure) noexcept {
    BufferDesc desc;
    desc.size = size;
    desc.usage = usage;
    return desc;
}

template <class T>
bool Rejected(const Result<T>& result) noexcept {
    return result.Error() == ErrorCode::InvalidArgument;
}

} // namespace

TEST(AccelerationStructure_BufferUsageStandsAlone) {
    CHECK(ValidateBufferDesc(StorageDesc(256)));
    CHECK(ValidateBufferDesc(StorageDesc(4096)));
    CHECK(Rejected(ValidateBufferDesc(StorageDesc(0))));
    CHECK(Rejected(ValidateBufferDesc(StorageDesc(128))));
    CHECK(Rejected(ValidateBufferDesc(StorageDesc(300))));
    for (BufferUsage other :
         {BufferUsage::Vertex, BufferUsage::Index, BufferUsage::Constant, BufferUsage::Indirect,
          BufferUsage::ShaderRead, BufferUsage::ShaderWrite}) {
        CHECK(Rejected(
            ValidateBufferDesc(StorageDesc(256, BufferUsage::AccelerationStructure | other))));
    }

    CHECK(!AllowsBufferTransfer(BufferUsage::AccelerationStructure));
    CHECK(AllowsBufferTransfer(BufferUsage::ShaderRead | BufferUsage::Raw));
}

TEST(AccelerationStructure_ViewCoversAlignedRange) {
    BufferViewDesc view;
    view.kind = BufferViewKind::AccelerationStructure;
    view.offset = 512;
    view.elementCount = 1024;
    view.level = AccelerationStructureLevel::Top;
    auto part = ResolveBufferView(StorageDesc(2048), view);
    REQUIRE(part);
    CHECK(part.Value().offset == 512);
    CHECK(part.Value().Bytes() == 1024);
    // 전체 범위다.
    view.offset = 0;
    view.elementCount = 0;
    auto whole = ResolveBufferView(StorageDesc(2048), view);
    REQUIRE(whole);
    CHECK(whole.Value().Bytes() == 2048);
    // storage buffer 한도와 형식 능력은 이 view와 상관없다.
    DeviceLimits limits;
    limits.storageBufferBytes = 16;
    limits.storageBufferOffsetAlignment = 4096;
    CHECK(CheckBufferViewLimits(limits, PixelFormatCaps::None, view, whole.Value()));
}

TEST(AccelerationStructure_ViewRejectsMismatch) {
    BufferViewDesc view;
    view.kind = BufferViewKind::AccelerationStructure;
    // 다른 용도의 버퍼, 가속 구조 버퍼의 다른 view.
    CHECK(Rejected(
        ResolveBufferView(StorageDesc(256, BufferUsage::ShaderRead | BufferUsage::Raw), view)));
    BufferViewDesc raw;
    raw.kind = BufferViewKind::Raw;
    CHECK(Rejected(ResolveBufferView(StorageDesc(256), raw)));
    BufferViewDesc typed;
    typed.format = PixelFormat::R32Uint;
    CHECK(Rejected(ResolveBufferView(StorageDesc(256), typed)));

    BufferViewDesc wrong = view;
    wrong.access = ViewAccess::ReadWrite;
    CHECK(Rejected(ResolveBufferView(StorageDesc(256), wrong)));
    wrong = view;
    wrong.format = PixelFormat::R32Uint;
    CHECK(Rejected(ResolveBufferView(StorageDesc(256), wrong)));
    wrong = view;
    wrong.level = static_cast<AccelerationStructureLevel>(2);
    CHECK(Rejected(ResolveBufferView(StorageDesc(256), wrong)));
    wrong = view;
    wrong.offset = 128;
    wrong.elementCount = 256;
    CHECK(Rejected(ResolveBufferView(StorageDesc(1024), wrong)));
    wrong.offset = 256;
    wrong.elementCount = 100;
    CHECK(Rejected(ResolveBufferView(StorageDesc(1024), wrong)));
    wrong.elementCount = 1024;
    CHECK(Rejected(ResolveBufferView(StorageDesc(1024), wrong)));
}

TEST(AccelerationStructure_AccessStandsAlone) {
    using enum ResourceAccess;
    CHECK(CanCombineAccess(AccelerationStructureRead));
    CHECK(CanCombineAccess(AccelerationStructureWrite));
    CHECK(!CanCombineAccess(AccelerationStructureRead | AccelerationStructureWrite));
    for (ResourceAccess other : {SrvCompute, SrvGraphics, UavCompute, CopySource, CopyDestination,
                                 VertexOrIndex, RenderTarget, DepthRead}) {
        CHECK(!CanCombineAccess(AccelerationStructureRead | other));
        CHECK(!CanCombineAccess(AccelerationStructureWrite | other));
    }

    CHECK(IsWritableAccess(AccelerationStructureWrite));
    CHECK(!IsWritableAccess(AccelerationStructureRead));
    CHECK(IsReadOnlyAccess(AccelerationStructureRead));
    CHECK(HasAnyAccess(ComputeQueueAccessMask, AccelerationStructureRead));
    CHECK(HasAnyAccess(ComputeQueueAccessMask, AccelerationStructureWrite));

    CHECK(IsBufferAccessAllowed(BufferUsage::AccelerationStructure, AccelerationStructureRead));
    CHECK(IsBufferAccessAllowed(BufferUsage::AccelerationStructure, Discard));
    CHECK(!IsBufferAccessAllowed(BufferUsage::AccelerationStructure, SrvCompute));
    CHECK(!IsBufferAccessAllowed(BufferUsage::ShaderRead, AccelerationStructureRead));
    CHECK(IsBufferAccessAllowed(BufferUsage::ShaderRead, SrvCompute));
}

TEST(AccelerationStructure_BuildFlags) {
    using Flags = AccelerationStructureBuildFlags;
    CHECK(ValidateAccelerationStructureFlags(Flags::None));
    CHECK(ValidateAccelerationStructureFlags(Flags::PreferFastTrace | Flags::AllowUpdate));
    CHECK(ValidateAccelerationStructureFlags(Flags::PreferFastBuild | Flags::AllowUpdate));
    CHECK(Rejected(
        ValidateAccelerationStructureFlags(Flags::PreferFastTrace | Flags::PreferFastBuild)));
    CHECK(Rejected(ValidateAccelerationStructureFlags(static_cast<Flags>(1u << 3))));
}

TEST(AccelerationStructure_TriangleGeometryRules) {
    CHECK(ValidateRayTriangleGeometry(Box()));
    const auto broken = [](auto change) noexcept {
        RayTriangleGeometry geometry = Box();
        change(geometry);
        return Rejected(ValidateRayTriangleGeometry(geometry));
    };
    CHECK(broken([](RayTriangleGeometry& geometry) { geometry.vertices = {}; }));
    CHECK(broken([](RayTriangleGeometry& geometry) { geometry.vertexOffset = 2; }));
    CHECK(broken([](RayTriangleGeometry& geometry) { geometry.vertexStride = 14; }));
    CHECK(broken([](RayTriangleGeometry& geometry) { geometry.vertexStride = 8; }));
    CHECK(broken([](RayTriangleGeometry& geometry) { geometry.vertexCount = 0; }));
    CHECK(broken([](RayTriangleGeometry& geometry) { geometry.triangleCount = 0; }));
    CHECK(broken(
        [](RayTriangleGeometry& geometry) { geometry.triangleCount = MaxRayTriangleCount + 1; }));
    CHECK(broken([](RayTriangleGeometry& geometry) { geometry.indexOffset = 1; }));
    CHECK(broken([](RayTriangleGeometry& geometry) {
        geometry.indexFormat = IndexFormat::UInt32;
        geometry.indexOffset = 2;
    }));

    // index가 없으면 정점 셋씩이 삼각형이다.
    RayTriangleGeometry list = Box();
    list.indices = {};
    list.triangleCount = 8;
    CHECK(ValidateRayTriangleGeometry(list));
    list.triangleCount = 9;
    CHECK(Rejected(ValidateRayTriangleGeometry(list)));
}

TEST(AccelerationStructure_TriangleBufferRanges) {
    RayTriangleGeometry geometry = Box();
    geometry.vertexStride = 32;
    geometry.vertexOffset = 16;
    geometry.indexOffset = 8;
    // 마지막 정점은 위치 12 byte만 있으면 된다.
    const uint64 vertexBytes = 16 + 23 * 32 + 12;
    const uint64 indexBytes = 8 + 36 * 2;
    const BufferDesc vertices = StorageDesc(vertexBytes, BufferUsage::ShaderRead);
    const BufferDesc indices = StorageDesc(indexBytes, BufferUsage::ShaderRead);
    CHECK(ValidateRayTriangleBuffers(geometry, vertices, indices));
    CHECK(Rejected(ValidateRayTriangleBuffers(
        geometry, StorageDesc(vertexBytes - 1, BufferUsage::ShaderRead), indices)));
    CHECK(Rejected(ValidateRayTriangleBuffers(
        geometry, vertices, StorageDesc(indexBytes - 1, BufferUsage::ShaderRead))));
    CHECK(Rejected(ValidateRayTriangleBuffers(
        geometry, StorageDesc(vertexBytes, BufferUsage::Vertex), indices)));
    CHECK(Rejected(ValidateRayTriangleBuffers(geometry, vertices,
                                              StorageDesc(indexBytes, BufferUsage::Index))));
    // 버퍼 밖에서 시작하는 offset은 뺄셈이 넘치지 않고 거절된다.
    geometry.vertexOffset = 4096;
    CHECK(Rejected(ValidateRayTriangleBuffers(geometry, vertices, indices)));
    // index가 없으면 index 버퍼를 보지 않는다.
    geometry = Box();
    geometry.indices = {};
    geometry.triangleCount = 8;
    CHECK(ValidateRayTriangleBuffers(geometry, StorageDesc(24 * 12, BufferUsage::ShaderRead), {}));
}

TEST(AccelerationStructure_BottomLevelBuildRules) {
    const RayTriangleGeometry geometry[] = {Box(), Box()};
    BottomLevelBuild build;
    build.destination = View(1);
    build.geometry = geometry;
    build.scratch = Buffer(3);
    build.scratchOffset = 512;
    CHECK(ValidateBottomLevelBuild(build));
    const auto broken = [&](auto change) noexcept {
        BottomLevelBuild changed = build;
        change(changed);
        return Rejected(ValidateBottomLevelBuild(changed));
    };
    CHECK(broken([](BottomLevelBuild& changed) { changed.destination = {}; }));
    CHECK(broken([](BottomLevelBuild& changed) { changed.scratch = {}; }));
    CHECK(broken([](BottomLevelBuild& changed) { changed.geometry = {}; }));
    CHECK(broken([](BottomLevelBuild& changed) { changed.scratchOffset = 64; }));
    CHECK(broken([](BottomLevelBuild& changed) { changed.update = true; }));
    build.flags = AccelerationStructureBuildFlags::PreferFastBuild |
                  AccelerationStructureBuildFlags::AllowUpdate;
    build.update = true;
    CHECK(ValidateBottomLevelBuild(build));

    // 구획 하나하나가 상한 안이어도 합이 넘으면 거절한다.
    RayTriangleGeometry huge[] = {Box(), Box()};
    huge[0].triangleCount = MaxRayTriangleCount;
    build.geometry = Span<const RayTriangleGeometry>(huge, 1);
    CHECK(ValidateBottomLevelBuild(build));
    build.geometry = huge;
    CHECK(Rejected(ValidateBottomLevelBuild(build)));
}

TEST(AccelerationStructure_TopLevelBuildRules) {
    TopLevelBuild build;
    build.destination = View(1);
    build.instances = Buffer(2);
    build.instanceOffset = 64;
    build.instanceCount = 4;
    build.scratch = Buffer(3);
    CHECK(ValidateTopLevelBuild(build));
    const auto broken = [&](auto change) noexcept {
        TopLevelBuild changed = build;
        change(changed);
        return Rejected(ValidateTopLevelBuild(changed));
    };
    CHECK(broken([](TopLevelBuild& changed) { changed.destination = {}; }));
    CHECK(broken([](TopLevelBuild& changed) { changed.instances = {}; }));
    CHECK(broken([](TopLevelBuild& changed) { changed.scratch = {}; }));
    CHECK(broken([](TopLevelBuild& changed) { changed.instanceOffset = 8; }));
    CHECK(broken([](TopLevelBuild& changed) { changed.scratchOffset = 16; }));
    CHECK(broken([](TopLevelBuild& changed) { changed.instanceCount = MaxRayInstanceValue + 1; }));
    CHECK(broken([](TopLevelBuild& changed) {
        changed.flags = AccelerationStructureBuildFlags::AllowUpdate;
    }));

    CHECK(ValidateRayInstanceBuffer(build, StorageDesc(64 + 4 * 64, BufferUsage::ShaderRead)));
    CHECK(Rejected(
        ValidateRayInstanceBuffer(build, StorageDesc(64 + 4 * 64 - 1, BufferUsage::ShaderRead))));
    CHECK(Rejected(ValidateRayInstanceBuffer(build, StorageDesc(1024, BufferUsage::ShaderWrite))));
    build.instanceCount = 0;
    CHECK(ValidateTopLevelBuild(build));
    CHECK(ValidateRayInstanceBuffer(build, StorageDesc(64, BufferUsage::ShaderRead)));
}

TEST(AccelerationStructure_ScratchRules) {
    const BufferDesc scratch = StorageDesc(1024, BufferUsage::ShaderWrite | BufferUsage::Raw);
    CHECK(ValidateBuildScratch(scratch, 256, 768));
    CHECK(Rejected(ValidateBuildScratch(scratch, 256, 769)));
    CHECK(Rejected(ValidateBuildScratch(scratch, 2048, 0)));
    CHECK(Rejected(ValidateBuildScratch(
        StorageDesc(1024, BufferUsage::ShaderRead | BufferUsage::Raw), 0, 256)));
    // typed 전용 버퍼는 Vulkan에서 storage buffer 용도가 없다.
    CHECK(Rejected(ValidateBuildScratch(StorageDesc(1024, BufferUsage::ShaderWrite), 0, 256)));
}

TEST(AccelerationStructure_BuildRangesMustNotOverlap) {
    BuildMemoryRange apart[] = {{Buffer(2), 256, 256}, {Buffer(1), 0, 512}, {Buffer(2), 0, 256}};
    CHECK(CheckBuildRangesDisjoint(apart));
    BuildMemoryRange overlapping[] = {
        {Buffer(2), 256, 256}, {Buffer(1), 0, 512}, {Buffer(2), 0, 512}};
    CHECK(Rejected(CheckBuildRangesDisjoint(overlapping)));
    // 색인이 같아도 세대가 다르면 다른 버퍼다.
    BuildMemoryRange reused[] = {{BufferHandle{SlotHandle{4, 1}}, 0, 256},
                                 {BufferHandle{SlotHandle{4, 2}}, 0, 256}};
    CHECK(CheckBuildRangesDisjoint(reused));
    CHECK(CheckBuildRangesDisjoint({}));
}

TEST(AccelerationStructure_SignatureTracksShape) {
    const auto flags = AccelerationStructureBuildFlags::AllowUpdate;
    const RayTriangleGeometry box[] = {Box()};
    const uint64 signature = BottomLevelSignature(box, flags);
    CHECK(signature != 0);
    // 버퍼와 offset은 바뀌어도 된다(움직이는 정점을 다른 버퍼에서 읽는다).
    RayTriangleGeometry moved[] = {Box()};
    moved[0].vertices = Buffer(9);
    moved[0].vertexOffset = 256;
    moved[0].vertexStride = 24;
    CHECK(BottomLevelSignature(moved, flags) == signature);
    const auto differs = [&](auto change) noexcept {
        RayTriangleGeometry changed[] = {Box()};
        change(changed[0]);
        return BottomLevelSignature(changed, flags) != signature;
    };
    CHECK(differs([](RayTriangleGeometry& geometry) { geometry.vertexCount = 25; }));
    CHECK(differs([](RayTriangleGeometry& geometry) { geometry.triangleCount = 11; }));
    CHECK(differs([](RayTriangleGeometry& geometry) { geometry.opaque = false; }));
    CHECK(
        differs([](RayTriangleGeometry& geometry) { geometry.indexFormat = IndexFormat::UInt32; }));
    CHECK(differs([](RayTriangleGeometry& geometry) { geometry.indices = {}; }));
    CHECK(BottomLevelSignature(box, AccelerationStructureBuildFlags::None) != signature);
    const RayTriangleGeometry two[] = {Box(), Box()};
    CHECK(BottomLevelSignature(two, flags) != signature);
}

TEST(RayInstance_PacksIdMaskAndFlags) {
    RayInstance instance;
    CHECK(instance.transform[0][0] == 1.0f);
    CHECK(instance.transform[2][3] == 0.0f);
    instance.SetId(0x01234567, 0xA5);
    CHECK(instance.idAndMask == 0xA5234567u);
    instance.SetHitGroup(0x00ABCDEF,
                         RayInstanceFlags::DisableTriangleCull | RayInstanceFlags::ForceOpaque);
    CHECK(instance.hitGroupOffsetAndFlags == 0x05ABCDEFu);
}

} // namespace acceleration_structure_tests_file
