#include <Base/Types.h>
#include <Core/Math/Vector3.h>
#include <TestSupport/Test.h>

#include <embree4/rtcore.h>

// 서드파티 Embree 시험이다(Docs/Design/Ignis 14.10.2절). 들여온 부분(삼각형·인스턴스·광선 하나)이
// 링크되고, 실패가 예외가 아니라 C API 오류로 나오며, 근사 명령을 뺀 교차 값이 손으로 계산한 값과
// 같은지 본다. 굽기 백엔드 자체는 IgnisCpu 모듈이 시험한다.
using namespace rocks;
namespace third_party_embree_tests_file {

// 엔진이 여는 것과 같은 설정이다. 광선 질의와 BVH 만들기를 나누는 일은 엔진 Task가 한다.
constexpr const char* DeviceConfig = "threads=1";
constexpr uint32 TriangleCorners = 3;
constexpr float RayLimit = 1.0e6f;

class Device final {
public:
    explicit Device(const char* config = DeviceConfig) noexcept : handle_(rtcNewDevice(config)) {
    }

    ~Device() {
        if (handle_ != nullptr) {
            rtcReleaseDevice(handle_);
        }
    }

    Device(const Device&) = delete;
    Device& operator=(const Device&) = delete;

    RTCDevice Get() const noexcept {
        return handle_;
    }

    // 마지막 오류를 읽고 지운다.
    RTCError TakeError() const noexcept {
        return rtcGetDeviceError(handle_);
    }

private:
    RTCDevice handle_ = nullptr;
};

class Scene final {
public:
    explicit Scene(const Device& device) noexcept
        : device_(device), handle_(rtcNewScene(device.Get())) {
        rtcSetSceneFlags(handle_,
                         static_cast<RTCSceneFlags>(RTC_SCENE_FLAG_ROBUST |
                                                    RTC_SCENE_FLAG_FILTER_FUNCTION_IN_ARGUMENTS));
        rtcSetSceneBuildQuality(handle_, RTC_BUILD_QUALITY_MEDIUM);
    }

    ~Scene() {
        rtcReleaseScene(handle_);
    }

    Scene(const Scene&) = delete;
    Scene& operator=(const Scene&) = delete;

    // z = height 평면의 직각 삼각형 count개다: 꼭짓점 (0, 0), (4, 0), (0, 4), 삼각형마다 z가 1씩
    // 높다.
    bool AddTriangles(uint32 count, bool filtered) noexcept {
        const RTCGeometry geometry = rtcNewGeometry(device_.Get(), RTC_GEOMETRY_TYPE_TRIANGLE);
        auto* vertices = static_cast<float*>(
            rtcSetNewGeometryBuffer(geometry, RTC_BUFFER_TYPE_VERTEX, 0, RTC_FORMAT_FLOAT3,
                                    3 * sizeof(float), usize{count} * TriangleCorners));
        auto* indices = static_cast<uint32*>(
            rtcSetNewGeometryBuffer(geometry, RTC_BUFFER_TYPE_INDEX, 0, RTC_FORMAT_UINT3,
                                    TriangleCorners * sizeof(uint32), count));
        if (vertices == nullptr || indices == nullptr) {
            rtcReleaseGeometry(geometry);
            return false;
        }

        for (uint32 triangle = 0; triangle < count; ++triangle) {
            const float height = static_cast<float>(triangle);
            const float corners[TriangleCorners][3] = {
                {0.0f, 0.0f, height}, {4.0f, 0.0f, height}, {0.0f, 4.0f, height}};
            for (uint32 corner = 0; corner < TriangleCorners; ++corner) {
                const uint32 vertex = triangle * TriangleCorners + corner;
                indices[vertex] = vertex;
                for (uint32 axis = 0; axis < 3; ++axis) {
                    vertices[vertex * 3 + axis] = corners[corner][axis];
                }
            }
        }

        rtcSetGeometryEnableFilterFunctionFromArguments(geometry, filtered);
        rtcCommitGeometry(geometry);
        rtcAttachGeometry(handle_, geometry);
        rtcReleaseGeometry(geometry);
        return true;
    }

    // child를 균등 크기 scale과 이동 offset으로 놓는다.
    void AddInstance(const Scene& child, float scale, const Vec3& offset, bool filtered) noexcept {
        const RTCGeometry geometry = rtcNewGeometry(device_.Get(), RTC_GEOMETRY_TYPE_INSTANCE);
        rtcSetGeometryInstancedScene(geometry, child.handle_);
        const float columns[12] = {scale, 0.0f, 0.0f,  0.0f,     scale,    0.0f,
                                   0.0f,  0.0f, scale, offset.x, offset.y, offset.z};
        rtcSetGeometryTransform(geometry, 0, RTC_FORMAT_FLOAT3X4_COLUMN_MAJOR, columns);
        rtcSetGeometryEnableFilterFunctionFromArguments(geometry, filtered);
        rtcCommitGeometry(geometry);
        rtcAttachGeometry(handle_, geometry);
        rtcReleaseGeometry(geometry);
    }

    void Commit() noexcept {
        rtcCommitScene(handle_);
    }

    // 진행 함수가 거짓을 줄 때까지 만든다.
    void CommitUntil(RTCProgressMonitorFunction progress, void* user) noexcept {
        rtcSetSceneProgressMonitorFunction(handle_, progress, user);
        rtcCommitScene(handle_);
        rtcSetSceneProgressMonitorFunction(handle_, nullptr, nullptr);
    }

    // origin에서 −z로 쏜다.
    RTCRayHit CastDown(const Vec3& origin, RTCFilterFunctionN filter = nullptr) const noexcept {
        RTCRayHit query{};
        query.ray.org_x = origin.x;
        query.ray.org_y = origin.y;
        query.ray.org_z = origin.z;
        query.ray.dir_z = -1.0f;
        query.ray.tfar = RayLimit;
        query.ray.mask = ~0u;
        query.hit.geomID = RTC_INVALID_GEOMETRY_ID;
        query.hit.instID[0] = RTC_INVALID_GEOMETRY_ID;
        RTCIntersectArguments arguments;
        rtcInitIntersectArguments(&arguments);
        arguments.filter = filter;
        rtcIntersect1(handle_, &query, &arguments);
        return query;
    }

private:
    const Device& device_;
    RTCScene handle_ = nullptr;
};

// 삼각형 번호가 짝수인 후보만 받는다.
void AcceptEvenTriangles(const RTCFilterFunctionNArguments* arguments) noexcept {
    if (RTCHitN_primID(arguments->hit, arguments->N, 0) % 2 != 0) {
        arguments->valid[0] = 0;
    }
}

// 메모리 감시: 상한을 넘는 할당을 거절한다.
struct MemoryBudget {
    isize used = 0;
    isize limit = 0;
    uint32 refusals = 0;
};

bool WithinBudget(void* user, ssize_t bytes, bool post) noexcept {
    MemoryBudget& budget = *static_cast<MemoryBudget*>(user);
    budget.used += bytes;
    // post면 이미 끝난 할당이라 거절할 수 없다.
    if (bytes > 0 && !post && budget.used > budget.limit) {
        budget.used -= bytes;
        ++budget.refusals;
        return false;
    }

    return true;
}

// BVH를 만드는 중에 진행 함수가 거짓을 주면 취소 오류로 끝난다. 굽기 취소가 여기에 기댄다.
TEST(ThirdPartyEmbree_BuildStopsOnRequest) {
    constexpr uint32 ManyTriangles = 65536;
    const Device device;
    REQUIRE(device.Get() != nullptr);
    Scene scene(device);
    REQUIRE(scene.AddTriangles(ManyTriangles, false));
    uint32 calls = 0;
    scene.CommitUntil(
        [](void* user, double) noexcept {
            ++*static_cast<uint32*>(user);
            return false;
        },
        &calls);
    CHECK(calls != 0);
    CHECK(device.TakeError() == RTC_ERROR_CANCELLED);
}

TEST(ThirdPartyEmbree_ClosestTriangle) {
    const Device device;
    REQUIRE(device.Get() != nullptr);
    CHECK(rtcGetDeviceProperty(device.Get(), RTC_DEVICE_PROPERTY_VERSION) == RTC_VERSION);
    CHECK(rtcGetDeviceProperty(device.Get(), RTC_DEVICE_PROPERTY_TRIANGLE_GEOMETRY_SUPPORTED) == 1);
    CHECK(rtcGetDeviceProperty(device.Get(), RTC_DEVICE_PROPERTY_FILTER_FUNCTION_SUPPORTED) == 1);
    CHECK(rtcGetDeviceProperty(device.Get(), RTC_DEVICE_PROPERTY_RAY_MASK_SUPPORTED) == 1);

    Scene scene(device);
    REQUIRE(scene.AddTriangles(3, false));
    scene.Commit();
    REQUIRE(device.TakeError() == RTC_ERROR_NONE);

    // 가장 높은 삼각형(번호 2, z = 2)이 먼저다. 무게중심 좌표는 u = x / 4, v = y / 4다. 값이 모두
    // 2의 거듭제곱의 합이라 나눗셈으로 계산하면 정확하다(근사 역수였다면 마지막 bit가 다를 수
    // 있다).
    const RTCRayHit hit = scene.CastDown({1.0f, 0.5f, 10.0f});
    REQUIRE(hit.hit.geomID == 0);
    CHECK(hit.hit.primID == 2);
    CHECK(hit.ray.tfar == 8.0f);
    CHECK(hit.hit.u == 0.25f);
    CHECK(hit.hit.v == 0.125f);
    CHECK(hit.hit.instID[0] == RTC_INVALID_GEOMETRY_ID);

    const RTCRayHit miss = scene.CastDown({3.0f, 3.0f, 10.0f});
    CHECK(miss.hit.geomID == RTC_INVALID_GEOMETRY_ID);
    CHECK(miss.ray.tfar == RayLimit);
}

TEST(ThirdPartyEmbree_Instances) {
    const Device device;
    REQUIRE(device.Get() != nullptr);
    Scene mesh(device);
    REQUIRE(mesh.AddTriangles(1, false));
    mesh.Commit();
    Scene level(device);
    level.AddInstance(mesh, 1.0f, {0.0f, 0.0f, 0.0f}, false);
    level.AddInstance(mesh, 2.0f, {100.0f, 0.0f, 16.0f}, false);
    level.Commit();
    REQUIRE(device.TakeError() == RTC_ERROR_NONE);

    const RTCRayHit first = level.CastDown({1.0f, 1.0f, 32.0f});
    CHECK(first.hit.instID[0] == 0);
    CHECK(first.ray.tfar == 32.0f);
    // 두 배로 커진 인스턴스: 지역 (1, 2)다.
    const RTCRayHit second = level.CastDown({102.0f, 4.0f, 32.0f});
    CHECK(second.hit.instID[0] == 1);
    CHECK(second.hit.primID == 0);
    CHECK(second.ray.tfar == 16.0f);
    CHECK(second.hit.u == 0.25f);
    CHECK(second.hit.v == 0.5f);
    CHECK(level.CastDown({50.0f, 1.0f, 32.0f}).hit.geomID == RTC_INVALID_GEOMETRY_ID);
}

// 인자로 준 filter는 메시와 인스턴스 양쪽에 켜야 불린다. 켜지 않으면 조용히 지나가므로 alpha test가
// 사라진다.
TEST(ThirdPartyEmbree_ArgumentFilter) {
    const Device device;
    REQUIRE(device.Get() != nullptr);
    Scene mesh(device);
    REQUIRE(mesh.AddTriangles(4, true));
    mesh.Commit();
    CHECK(mesh.CastDown({1.0f, 1.0f, 10.0f}).hit.primID == 3);
    CHECK(mesh.CastDown({1.0f, 1.0f, 10.0f}, &AcceptEvenTriangles).hit.primID == 2);

    Scene level(device);
    level.AddInstance(mesh, 1.0f, {0.0f, 0.0f, 0.0f}, true);
    level.Commit();
    CHECK(level.CastDown({1.0f, 1.0f, 10.0f}, &AcceptEvenTriangles).hit.primID == 2);

    Scene unfiltered(device);
    REQUIRE(unfiltered.AddTriangles(4, false));
    unfiltered.Commit();
    CHECK(unfiltered.CastDown({1.0f, 1.0f, 10.0f}, &AcceptEvenTriangles).hit.primID == 3);
    CHECK(device.TakeError() == RTC_ERROR_NONE);
}

// 내부의 throw는 C API에서 오류 코드가 된다(ThirdParty.json exceptions — 결정 IGD69). 예외 없이
// 컴파일하면 이 시험이 프로세스를 끝낸다.
TEST(ThirdPartyEmbree_FailuresAreErrors) {
    // 장치가 닫힐 때까지 감시 함수가 읽으므로 장치보다 먼저 둔다.
    MemoryBudget budget;
    const Device device;
    REQUIRE(device.Get() != nullptr);
    CHECK(rtcNewGeometry(device.Get(), RTC_GEOMETRY_TYPE_USER) == nullptr);
    CHECK(device.TakeError() != RTC_ERROR_NONE);
    CHECK(device.TakeError() == RTC_ERROR_NONE);

    constexpr uint32 ManyTriangles = 65536;
    // 정점·인덱스 버퍼(약 3 MiB)부터 거절한다.
    budget.limit = 64 * 1024;
    rtcSetDeviceMemoryMonitorFunction(device.Get(), &WithinBudget, &budget);
    {
        Scene scene(device);
        CHECK(!scene.AddTriangles(ManyTriangles, false));
        CHECK(device.TakeError() == RTC_ERROR_OUT_OF_MEMORY);
        CHECK(budget.refusals != 0);
    }

    // 버퍼는 들어가고 BVH를 만들다가 거절한다.
    CHECK(budget.used <= budget.limit);
    budget.limit = 4 * 1024 * 1024;
    budget.refusals = 0;
    {
        Scene scene(device);
        CHECK(scene.AddTriangles(ManyTriangles, false));
        CHECK(device.TakeError() == RTC_ERROR_NONE);
        scene.Commit();
        CHECK(device.TakeError() == RTC_ERROR_OUT_OF_MEMORY);
        CHECK(budget.refusals != 0);
    }

    // 거절한 뒤에도 장치를 계속 쓸 수 있고, 장면을 놓으면 센 메모리가 돌아온다.
    CHECK(budget.used <= budget.limit);
    budget.limit = 64 * 1024 * 1024;
    {
        Scene scene(device);
        REQUIRE(scene.AddTriangles(ManyTriangles, false));
        scene.Commit();
        CHECK(device.TakeError() == RTC_ERROR_NONE);
        CHECK(scene.CastDown({1.0f, 1.0f, 100000.0f}).hit.primID == ManyTriangles - 1);
    }

    rtcSetDeviceMemoryMonitorFunction(device.Get(), nullptr, nullptr);
}

} // namespace third_party_embree_tests_file
