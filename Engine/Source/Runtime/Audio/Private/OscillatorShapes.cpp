#include <Audio/OscillatorShapes.h>

// 사인 표다(Docs/Design/AudioSystem 3.57.36절).
namespace rocks::audio {

const float* OscSineTable() noexcept {
    struct Table {
        float values[OscSineTableSize] = {};

        Table() noexcept {
            for (uint32 index = 0; index < OscSineTableSize; ++index) {
                values[index] = static_cast<float>(platform::PlatformMath::Sin(
                    OscTwoPi * static_cast<double>(index) / OscSineTableSize));
            }
        }
    };

    static const Table table;
    return table.values;
}

} // namespace rocks::audio
