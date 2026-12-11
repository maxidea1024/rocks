#include <WorldIntegration/Components/TriangleMeshDeferral.h>

namespace rocks {

const char* TriangleMeshDeferralName(TriangleMeshDeferral deferral) noexcept {
    switch (deferral) {
    case TriangleMeshDeferral::None:
        return "None";
    case TriangleMeshDeferral::RuntimeCooking:
        return "RuntimeCooking";
    case TriangleMeshDeferral::StreamedLod:
        return "StreamedLod";
    case TriangleMeshDeferral::NoRenderStreams:
        return "NoRenderStreams";
    case TriangleMeshDeferral::NoRenderLods:
        return "NoRenderLods";
    case TriangleMeshDeferral::CorruptRenderData:
        return "CorruptRenderData";
    case TriangleMeshDeferral::NoTriangles:
        return "NoTriangles";
    }

    return "Unknown";
}

} // namespace rocks
