#include <PlumeTestFixtures/PlumeFixtureExportHandler.h>

// Export 포트 handler 시험 객체다(Docs/Design/Plume/09-DataPorts/09.15-Pu8f4ExportPort.ko.md
// 9.15.11절).
namespace rocks {

void PlumeFixtureExportHandler::ReceiveParticleData(
    const Array<PlumeBasicParticleData>& data, const SoftObjectRef<PlumeSystem>& system,
    const Vec3d& simulationPositionOffset) noexcept {
    const usize index = static_cast<usize>(calls);
    if (index < PlumeFixtureExportLogCapacity) {
        counts[index] = data.Size();
        if (!data.IsEmpty()) {
            first[index] = data[0];
        }
    }

    ++calls;
    total += data.Size();
    lastSystem = system.asset;
    lastOffset = simulationPositionOffset;
    if (hook != nullptr) {
        hook(*this, hookContext);
    }
}

} // namespace rocks
