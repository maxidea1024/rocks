#pragma once

// Rocks interface of V-HACD (added by Rocks.patch, not part of the upstream archive). It has plain types only, so the consumer does not
// see the C++ standard library or exceptions.

#include <stdint.h>

namespace rocks_vhacd {

struct Input {
    // Three values per point.
    const double* points = nullptr;
    uint32_t pointCount = 0;
    // Three point indices per triangle. Every index must be below pointCount.
    const uint32_t* triangles = nullptr;
    uint32_t triangleCount = 0;
    uint32_t maxHulls = 0;
    uint32_t maxPointsPerHull = 0;
    // Approximate number of voxels.
    uint32_t voxels = 0;
};

// Called on the thread that runs Decompose.
class Listener {
public:
    // percent goes from 0 to 100 and never goes back. Returning false cancels the run.
    virtual bool OnProgress(double percent) noexcept = 0;

    // One hull of the result, three values per point. The pointer is valid during the call.
    virtual void OnHull(const double* points, uint32_t pointCount) noexcept = 0;

protected:
    ~Listener() = default;
};

enum class Outcome { Complete, Canceled, OutOfMemory, Failed };

// Runs on the calling thread until the end. OnHull is called only when the run completes.
Outcome Decompose(const Input& input, Listener& listener) noexcept;

} // namespace rocks_vhacd
