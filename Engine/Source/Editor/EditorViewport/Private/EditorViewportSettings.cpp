#include <EditorViewport/EditorViewportSettings.h>

namespace rocks::editor {

namespace {

// UE BaseEditorPerProjectUserSettings.ini의 [/Script/UnrealEd.LevelEditorViewportSettings]다.
constexpr float DefaultLocationGridSizes[] = {1.0f,   5.0f,    10.0f,   50.0f,   100.0f,
                                              500.0f, 1000.0f, 5000.0f, 10000.0f};
constexpr float DefaultPowerOfTwoGridSizes[] = {1.0f,    2.0f,    4.0f,    8.0f,   16.0f,
                                                32.0f,   64.0f,   128.0f,  256.0f, 512.0f,
                                                1024.0f, 2048.0f, 4096.0f, 8192.0f};
constexpr float DefaultRotationAngles[] = {5.0f, 10.0f, 15.0f, 30.0f, 45.0f, 60.0f, 90.0f, 120.0f};
constexpr float DefaultDivisionAngles[] = {2.8125f, 5.625f, 11.25f, 22.5f};
constexpr float DefaultScaleSizes[] = {10.0f, 1.0f, 0.5f, 0.25f, 0.125f, 0.1f, 0.0625f, 0.03125f};

// 메모리가 모자라면 비운다(일부만 든 목록은 번호가 다른 값을 가리킨다).
template <usize Count>
void FillGrid(Array<float>& out, const float (&values)[Count]) noexcept {
    for (const float value : values) {
        if (!out.TryPushBack(value)) {
            out.Clear();
            return;
        }
    }
}

} // namespace

EditorViewportSettings::EditorViewportSettings(Allocator& allocator) noexcept
    : locationGridSizes(allocator), powerOfTwoLocationGridSizes(allocator),
      rotationGridAngles(allocator), rotationDivisionAngles(allocator), scaleGridSizes(allocator) {
    FillGrid(locationGridSizes, DefaultLocationGridSizes);
    FillGrid(powerOfTwoLocationGridSizes, DefaultPowerOfTwoGridSizes);
    FillGrid(rotationGridAngles, DefaultRotationAngles);
    FillGrid(rotationDivisionAngles, DefaultDivisionAngles);
    FillGrid(scaleGridSizes, DefaultScaleSizes);
}

} // namespace rocks::editor
