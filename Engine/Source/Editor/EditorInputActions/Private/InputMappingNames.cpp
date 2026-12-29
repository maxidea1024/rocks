#include "InputMappingNames.h"

#include <Core/Move.h>
#include <Localization/Loc.h>

namespace rocks::editor {

namespace input_mapping_names_file {

namespace {

constexpr TextLiteral MappingNameInUseText =
    Loc("InputMappingName.InUse", "Name is already in use by ''{Asset}''");
constexpr TextLiteral MappingNameSharedText =
    Loc("InputMappingName.Shared", "Several mappings cannot share one name");
constexpr TextLiteral MappingNameTooLongText =
    Loc("InputMappingName.TooLong", "Names must be at most {MaxLength} bytes long");

bool HasPlace(Span<const InputMappingPlace> places, const InputMappingPlace& place) noexcept {
    for (const InputMappingPlace& each : places) {
        if (each == place) {
            return true;
        }
    }

    return false;
}

} // namespace

} // namespace input_mapping_names_file

using namespace input_mapping_names_file;

InputMappingNames::InputMappingNames(Allocator& allocator) noexcept
    : allocator_(allocator), uses_(allocator) {
}

Result<void> InputMappingNames::Add(const Optional<input::PlayerMappingSettings>& settings,
                                    const InputMappingPlace& place) noexcept {
    if (!settings.HasValue() || settings.Value().name.IsEmpty()) {
        return Result<void>::Success();
    }

    Use use(allocator_);
    use.place = place;
    auto ready = use.name.TryAssign(settings.Value().name.View());
    return ready ? uses_.TryPushBack(Move(use)) : Move(ready);
}

Result<void> InputMappingNames::AddBindings(ObjectHandle context, uint32 list,
                                            Span<const input::InputBinding> bindings) noexcept {
    for (uint32 index = 0; index < bindings.Size(); ++index) {
        if (auto added = Add(bindings[index].mappingSettings, {context, list, index}); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

Result<void> InputMappingNames::TryAddAction(ObjectHandle action,
                                             const input::InputActionSettings& settings) noexcept {
    return Add(settings.mappingSettings, {.object = action});
}

Result<void> InputMappingNames::TryAddContext(ObjectHandle context,
                                              const input::InputContextData& data) noexcept {
    auto added = AddBindings(context, InputMappingPlace::BaseList, data.bindings.View());
    for (uint32 index = 0; added && index < data.profileOverrides.Size(); ++index) {
        added = AddBindings(context, InputMappingPlace::BaseList + 1 + index,
                            data.profileOverrides[index].bindings.View());
    }

    return added;
}

InputMappingNameVerdict InputMappingNames::Check(StringView name,
                                                 Span<const InputMappingPlace> edited,
                                                 bool checkUses) const noexcept {
    // 다른 자리가 쓰는 첫 번째와, 이미 그 이름인 편집 자리의 수다.
    const Use* other = nullptr;
    usize unchanged = 0;
    for (const Use& use : uses_) {
        if (use.name.View() != name) {
            continue;
        }

        if (HasPlace(edited, use.place)) {
            ++unchanged;
        } else if (other == nullptr) {
            other = &use;
        }
    }

    if (name.IsEmpty() || (!edited.IsEmpty() && unchanged == edited.Size())) {
        return {};
    }

    if (name.ByteCount() > MaxMappingNameBytes) {
        return {.problem = InputMappingNameProblem::TooLong, .user = {}};
    }

    if (!checkUses) {
        return {};
    }

    if (other != nullptr) {
        return {.problem = InputMappingNameProblem::InUse, .user = other->place.object};
    }

    return edited.Size() > 1
               ? InputMappingNameVerdict{.problem = InputMappingNameProblem::Shared, .user = {}}
               : InputMappingNameVerdict{};
}

Text InputMappingNameProblemText(InputMappingNameProblem problem, const Text& assetName) noexcept {
    switch (problem) {
    case InputMappingNameProblem::None:
        break;
    case InputMappingNameProblem::TooLong:
        return Text::Format(MappingNameTooLongText,
                            {{"MaxLength", static_cast<uint64>(MaxMappingNameBytes)}});
    case InputMappingNameProblem::InUse:
        return Text::Format(MappingNameInUseText, {{"Asset", assetName}});
    case InputMappingNameProblem::Shared:
        return Text(MappingNameSharedText);
    }

    return {};
}

} // namespace rocks::editor
