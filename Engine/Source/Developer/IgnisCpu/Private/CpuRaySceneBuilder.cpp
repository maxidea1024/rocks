#include "CpuRaySceneBuilder.h"

#include <Core/Math/MathUtility.h>
#include <IgnisCore/Backend/BakeMemoryBudget.h>
#include <IgnisCore/Estimate/BakeGeometry.h>
#include <IgnisCore/Estimate/DeterministicBody.h>
#include <Platform/Memory.h>
#include <Task/ParallelFor.h>

#include "EmbreeError.h"

namespace rocks::ignis {

namespace CpuRaySceneBuilder_cpp {

// Embree 안에서 스레드를 만들지 않는다. 메시 여럿을 나누는 일은 Task가 한다.
constexpr const char* DeviceConfig = "threads=1";
constexpr usize TriangleCorners = 3;
// Embree가 정점을 16 byte씩 읽으므로 그만큼 띄운다.
constexpr usize VertexStride = 4 * sizeof(float);

// Embree는 변환의 float 역행렬로 광선을 옮긴다. 축 길이가 이 안이면 행렬식이 넘치거나 비정규 수가
// 되지 않는다. 축이 거의 나란하면 역행렬의 자릿수가 그만큼 없어지므로 납작한 정도도 본다.
constexpr double MinimumAxisLength = 1.0e-10;
constexpr double MaximumAxisLength = 1.0e10;
constexpr double MinimumRelativeVolume = 1.0e-3;

bool IsInvertible(const BakeTransform& transform) noexcept {
    const Vec3d x(transform.axisX);
    const Vec3d y(transform.axisY);
    const Vec3d z(transform.axisZ);
    const double lengths[] = {x.Length(), y.Length(), z.Length()};
    for (const double length : lengths) {
        if (!(length >= MinimumAxisLength && length <= MaximumAxisLength)) {
            return false;
        }
    }

    const double volume = math::Abs(Dot(x, Cross(y, z)));
    return volume > MinimumRelativeVolume * lengths[0] * lengths[1] * lengths[2];
}

// Embree의 메모리 감시 함수다. 할당하기 전이면 상한을 보고, 이미 한 할당은 세기만 한다.
bool WatchMemory(void* user, ssize_t bytes, bool post) noexcept {
    BakeMemoryBudget& budget = *static_cast<BakeMemoryBudget*>(user);
    if (bytes < 0) {
        budget.Release(static_cast<uint64>(-bytes));
        return true;
    }

    if (post) {
        budget.Count(static_cast<uint64>(bytes));
        return true;
    }

    return budget.TryReserve(static_cast<uint64>(bytes));
}

} // namespace CpuRaySceneBuilder_cpp

bool CpuRaySceneBuilder::ContinueBuild(void* user, double) noexcept {
    const auto& builder = *static_cast<const CpuRaySceneBuilder*>(user);
    if (builder.options_.workCounter != nullptr) {
        (void)builder.options_.workCounter->FetchAdd<platform::MemoryOrder::Relaxed>(1);
    }

    return !builder.cancel_.IsCancellationRequested();
}

ErrorCode CpuRaySceneBuilder::Build() noexcept {
    if (const ErrorCode error = OpenDevice(); error != ErrorCode::None) {
        return error;
    }

    if (const ErrorCode error = PlanParts(); error != ErrorCode::None) {
        return error;
    }

    if (const ErrorCode error = BuildParts(); error != ErrorCode::None) {
        return error;
    }

    return BuildRoot();
}

ErrorCode CpuRaySceneBuilder::OpenDevice() noexcept {
    using namespace CpuRaySceneBuilder_cpp;
    device_ = EmbreeDevice(rtcNewDevice(DeviceConfig));
    if (device_.Get() == nullptr) {
        return TakeEmbreeFailure(nullptr);
    }

    rtcSetDeviceMemoryMonitorFunction(device_.Get(), &WatchMemory, options_.budget);
    return TakeEmbreeError(device_.Get());
}

ErrorCode CpuRaySceneBuilder::PlanParts() noexcept {
    using namespace CpuRaySceneBuilder_cpp;
    // 메시마다 나눠 쓰는 BVH의 번호다.
    Array<uint32> sharedParts(allocator_);
    if (!sharedParts.TryResize(scene_.meshes.Size()) ||
        !instanceParts_.TryResize(scene_.instances.Size())) {
        return ErrorCode::OutOfMemory;
    }

    for (uint32& part : sharedParts) {
        part = NoCpuMeshPart;
    }

    for (usize index = 0; index < scene_.instances.Size(); ++index) {
        const BakeInstance& instance = scene_.instances[index];
        instanceParts_[index] = NoCpuMeshPart;
        const bool isVisible = HasBakeInstanceFlag(instance, BakeInstanceFlags::CastShadow) ||
                               HasBakeInstanceFlag(instance, BakeInstanceFlags::SkyCapture);
        if (!isVisible || scene_.meshes[instance.mesh].indices.IsEmpty()) {
            continue;
        }

        const bool isShared = IsInvertible(instance.localToWorld);
        if (isShared && sharedParts[instance.mesh] != NoCpuMeshPart) {
            instanceParts_[index] = sharedParts[instance.mesh];
            continue;
        }

        CpuMeshPart part;
        part.mesh = instance.mesh;
        part.flattenedInstance = isShared ? NoFlattenedInstance : static_cast<uint32>(index);
        if (!parts_.TryPushBack(static_cast<CpuMeshPart&&>(part))) {
            return ErrorCode::OutOfMemory;
        }

        instanceParts_[index] = static_cast<uint32>(parts_.Size() - 1);
        if (isShared) {
            sharedParts[instance.mesh] = instanceParts_[index];
        }
    }

    return ErrorCode::None;
}

ErrorCode CpuRaySceneBuilder::BuildParts() noexcept {
    const auto buildRange = [this](usize begin, usize end) noexcept {
        ErrorCode error = ErrorCode::None;
        // 부동소수점 환경은 스레드마다 따로다.
        RunDeterministicBody([&]() noexcept {
            for (usize index = begin; index < end && error == ErrorCode::None; ++index) {
                error = BuildPart(parts_[index]);
            }
        });
        return error;
    };

    if (options_.scheduler == nullptr) {
        return buildRange(0, parts_.Size());
    }

    ParallelForOptions options;
    options.maxHelpers = options_.maxHelpers;
    auto built = ParallelFor(*options_.scheduler, allocator_, parts_.Size(), buildRange, options);
    return built ? ErrorCode::None : built.Error();
}

ErrorCode CpuRaySceneBuilder::NewScene(EmbreeScene& out) noexcept {
    using namespace CpuRaySceneBuilder_cpp;
    out = EmbreeScene(rtcNewScene(device_.Get()));
    if (out.Get() == nullptr) {
        return TakeEmbreeFailure(device_.Get());
    }

    rtcSetSceneFlags(out.Get(),
                     static_cast<RTCSceneFlags>(RTC_SCENE_FLAG_ROBUST |
                                                RTC_SCENE_FLAG_FILTER_FUNCTION_IN_ARGUMENTS));
    // 높은 품질(삼각형을 나눠 담기)은 robust 장면에 없다. 같은 삼각형이 두 번 오지 않는다.
    rtcSetSceneBuildQuality(out.Get(), RTC_BUILD_QUALITY_MEDIUM);
    rtcSetSceneProgressMonitorFunction(out.Get(), &ContinueBuild, this);
    return TakeEmbreeError(device_.Get());
}

ErrorCode CpuRaySceneBuilder::BuildPart(CpuMeshPart& part) noexcept {
    if (cancel_.IsCancellationRequested()) {
        return ErrorCode::Cancelled;
    }

    if (const ErrorCode error = NewScene(part.scene); error != ErrorCode::None) {
        return error;
    }

    if (const ErrorCode error = AddTriangles(part, part.scene.Get()); error != ErrorCode::None) {
        return error;
    }

    rtcCommitScene(part.scene.Get());
    const ErrorCode error = TakeEmbreeError(device_.Get());
    // builder는 만드는 동안만 산다.
    rtcSetSceneProgressMonitorFunction(part.scene.Get(), nullptr, nullptr);
    return error;
}

ErrorCode CpuRaySceneBuilder::AddTriangles(const CpuMeshPart& part, RTCScene target) noexcept {
    using namespace CpuRaySceneBuilder_cpp;
    const BakeMesh& mesh = scene_.meshes[part.mesh];
    const EmbreeGeometry geometry(rtcNewGeometry(device_.Get(), RTC_GEOMETRY_TYPE_TRIANGLE));
    if (geometry.Get() == nullptr) {
        return TakeEmbreeFailure(device_.Get());
    }

    auto* const vertices = static_cast<uint8*>(
        rtcSetNewGeometryBuffer(geometry.Get(), RTC_BUFFER_TYPE_VERTEX, 0, RTC_FORMAT_FLOAT3,
                                VertexStride, mesh.positions.Size()));
    void* const indices = rtcSetNewGeometryBuffer(
        geometry.Get(), RTC_BUFFER_TYPE_INDEX, 0, RTC_FORMAT_UINT3,
        TriangleCorners * sizeof(uint32), mesh.indices.Size() / TriangleCorners);
    if (vertices == nullptr || indices == nullptr) {
        return TakeEmbreeFailure(device_.Get());
    }

    const bool isFlattened = part.flattenedInstance != NoFlattenedInstance;
    for (usize vertex = 0; vertex < mesh.positions.Size(); ++vertex) {
        const Vec3 position =
            isFlattened ? TransformBakePoint(scene_.instances[part.flattenedInstance].localToWorld,
                                             mesh.positions[vertex])
                        : mesh.positions[vertex];
        const float components[] = {position.x, position.y, position.z, 0.0f};
        static_assert(sizeof(components) == VertexStride);
        platform::MemoryCopy(vertices + vertex * VertexStride, components, VertexStride);
    }

    platform::MemoryCopy(indices, mesh.indices.Data(), mesh.indices.Size() * sizeof(uint32));
    // 메시와 인스턴스 양쪽에 켜야 인자로 준 filter가 불린다.
    rtcSetGeometryEnableFilterFunctionFromArguments(geometry.Get(), true);
    rtcCommitGeometry(geometry.Get());
    rtcAttachGeometry(target, geometry.Get());
    return TakeEmbreeError(device_.Get());
}

ErrorCode CpuRaySceneBuilder::BuildRoot() noexcept {
    if (const ErrorCode error = NewScene(root_); error != ErrorCode::None) {
        return error;
    }

    for (usize index = 0; index < scene_.instances.Size(); ++index) {
        if (instanceParts_[index] == NoCpuMeshPart) {
            continue;
        }

        if (const ErrorCode error = AddInstance(static_cast<uint32>(index));
            error != ErrorCode::None) {
            return error;
        }
    }

    // 인스턴스가 메시 장면을 붙잡으므로 여기서 놓아도 된다.
    parts_.Clear();
    rtcCommitScene(root_.Get());
    const ErrorCode error = TakeEmbreeError(device_.Get());
    rtcSetSceneProgressMonitorFunction(root_.Get(), nullptr, nullptr);
    return error;
}

ErrorCode CpuRaySceneBuilder::AddInstance(uint32 instance) noexcept {
    const EmbreeGeometry geometry(rtcNewGeometry(device_.Get(), RTC_GEOMETRY_TYPE_INSTANCE));
    if (geometry.Get() == nullptr) {
        return TakeEmbreeFailure(device_.Get());
    }

    const CpuMeshPart& part = parts_[instanceParts_[instance]];
    const BakeTransform transform = part.flattenedInstance == NoFlattenedInstance
                                        ? scene_.instances[instance].localToWorld
                                        : BakeTransform{};
    const Vec3 columns[] = {transform.axisX, transform.axisY, transform.axisZ,
                            transform.translation};
    float values[12];
    for (usize column = 0; column < 4; ++column) {
        values[column * 3] = columns[column].x;
        values[column * 3 + 1] = columns[column].y;
        values[column * 3 + 2] = columns[column].z;
    }

    rtcSetGeometryInstancedScene(geometry.Get(), part.scene.Get());
    rtcSetGeometryTransform(geometry.Get(), 0, RTC_FORMAT_FLOAT3X4_COLUMN_MAJOR, values);
    rtcSetGeometryEnableFilterFunctionFromArguments(geometry.Get(), true);
    rtcCommitGeometry(geometry.Get());
    // 후보의 인스턴스 번호가 BakeScene::instances 번호가 되게 한다.
    rtcAttachGeometryByID(root_.Get(), geometry.Get(), instance);
    return TakeEmbreeError(device_.Get());
}

} // namespace rocks::ignis
