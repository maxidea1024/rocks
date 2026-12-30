// Rocks glue: builds the header-only V-HACD library and keeps its exceptions inside this file.

#include <RocksConvexDecomposition.h>

#define VHACD_DISABLE_THREADING 1
#define ENABLE_VHACD_IMPLEMENTATION 1
#include <VHACD.h>

namespace rocks_vhacd {

namespace {

// Releases the decomposer on every way out, including an exception.
class Decomposer final {
public:
    Decomposer() : interface_(VHACD::CreateVHACD()) {
    }

    ~Decomposer() {
        interface_->Release();
    }

    Decomposer(const Decomposer&) = delete;
    Decomposer& operator=(const Decomposer&) = delete;

    VHACD::IVHACD& operator*() const {
        return *interface_;
    }

    VHACD::IVHACD* operator->() const {
        return interface_;
    }

private:
    VHACD::IVHACD* interface_;
};

double Clamp(const double value, const double low, const double high) {
    return value < low ? low : (value > high ? high : value);
}

class ProgressBridge final : public VHACD::IVHACD::IUserCallback {
public:
    ProgressBridge(VHACD::IVHACD& decomposer, Listener& listener)
        : decomposer_(decomposer), listener_(listener) {
    }

    void Update(const double overallProgress, const double stageProgress, const char* const,
                const char*) override {
        // overallProgress moves only between stages, so the progress of the current stage fills the
        // step.
        const double stage = Clamp(stageProgress, 0.0, 100.0) / double(VHACD::Stages::NUM_STAGES);
        percent_ = Clamp(overallProgress + stage, percent_, 100.0);
        if (!listener_.OnProgress(percent_)) {
            decomposer_.Cancel();
        }
    }

private:
    VHACD::IVHACD& decomposer_;
    Listener& listener_;
    double percent_ = 0.0;
};

Outcome Run(const Input& input, Listener& listener) {
    const Decomposer decomposer;
    ProgressBridge progress(*decomposer, listener);
    VHACD::IVHACD::Parameters parameters;
    parameters.m_callback = &progress;
    parameters.m_maxConvexHulls = input.maxHulls;
    parameters.m_maxNumVerticesPerCH = input.maxPointsPerHull;
    parameters.m_resolution = input.voxels;
    parameters.m_asyncACD = false;
    if (!decomposer->Compute(input.points, input.pointCount, input.triangles, input.triangleCount,
                             parameters)) {
        return Outcome::Canceled;
    }

    // Read every hull before reporting the first one, so a failure reports none.
    std::vector<VHACD::IVHACD::ConvexHull> hulls(decomposer->GetNConvexHulls());
    for (uint32_t index = 0; index < uint32_t(hulls.size()); ++index) {
        if (!decomposer->GetConvexHull(index, hulls[index])) {
            return Outcome::Failed;
        }
    }

    static_assert(sizeof(VHACD::Vertex) == 3 * sizeof(double));
    for (const VHACD::IVHACD::ConvexHull& hull : hulls) {
        if (!hull.m_points.empty()) {
            listener.OnHull(&hull.m_points.front().mX, uint32_t(hull.m_points.size()));
        }
    }

    return Outcome::Complete;
}

} // namespace

Outcome Decompose(const Input& input, Listener& listener) noexcept {
    try {
        return Run(input, listener);
    } catch (const std::bad_alloc&) {
        return Outcome::OutOfMemory;
    } catch (...) {
        return Outcome::Failed;
    }
}

} // namespace rocks_vhacd
