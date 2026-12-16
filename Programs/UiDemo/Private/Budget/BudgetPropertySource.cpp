#include "BudgetPropertySource.h"

#include <Core/Text/StringBuilder.h>
#include <UiFramework/Colors/ColorBlock.h>
#include <UiFramework/Controls/CheckBox.h>
#include <UiFramework/Controls/TextComboBox.h>
#include <UiFramework/Controls/SpinBox.h>

namespace rocks::ui::budget {

namespace {

// 범주 키는 1–10, 속성 키는 범주 키 × 1000 + 번호(1–30)다.
constexpr uint64 BudgetPropertyKeyStride = 1000;
// 값 칸 종류 순환이다(숫자·체크·색·콤보).
constexpr uint32 BudgetValueKinds = 4;
constexpr uint32 BudgetSpinKind = 0;
constexpr uint32 BudgetCheckKind = 1;
constexpr uint32 BudgetColorKind = 2;
constexpr float BudgetSpinFontSize = 10.0f;
constexpr double BudgetSpinMaximum = 1000.0;
constexpr StringView BudgetComboOptions[] = {"Low", "Medium", "High", "Epic"};

uint32 BudgetPropertyIndex(uint64 key) noexcept {
    return static_cast<uint32>(key % BudgetPropertyKeyStride) - 1;
}

uint32 BudgetCategoryIndex(uint64 key) noexcept {
    return static_cast<uint32>(key / BudgetPropertyKeyStride) - 1;
}

} // namespace

BudgetPropertySource::BudgetPropertySource(Allocator& allocator,
                                           SharedPtr<TextShaper> shaper) noexcept
    : allocator_(allocator), shaper_(Move(shaper)), names_(allocator), nameTexts_(allocator),
      spins_(allocator) {
}

Result<void> BudgetPropertySource::Initialize() noexcept {
    names_.Clear();
    const usize total = BudgetPropertyCategories * (1 + BudgetPropertiesPerCategory);
    if (auto reserved = names_.TryReserve(total); !reserved) {
        return reserved;
    }

    for (uint32 category = 0; category < BudgetPropertyCategories; ++category) {
        StringBuilder<> text(allocator_);
        Result<void> written = text.TryAppendFormat("Category {}", category + 1);
        String name(allocator_);
        if (written) {
            written = name.TryAssign(text.View());
        }

        if (written) {
            written = names_.TryPushBack(Move(name));
        }

        if (!written) {
            return written;
        }
    }

    for (uint32 category = 0; category < BudgetPropertyCategories; ++category) {
        for (uint32 index = 0; index < BudgetPropertiesPerCategory; ++index) {
            StringBuilder<> text(allocator_);
            Result<void> written = text.TryAppendFormat("Property {}.{}", category + 1, index + 1);
            String name(allocator_);
            if (written) {
                written = name.TryAssign(text.View());
            }

            if (written) {
                written = names_.TryPushBack(Move(name));
            }

            if (!written) {
                return written;
            }
        }
    }

    // 격자에 넘길 이름 Text는 여기서 한 번 만든다(Describe마다 만들지 않는다 — 측정 장면).
    nameTexts_.Clear();
    if (auto reserved = nameTexts_.TryReserve(names_.Size()); !reserved) {
        return reserved;
    }

    for (const String& name : names_) {
        if (auto pushed = nameTexts_.TryPushBack(Text::FromValue(name.View())); !pushed) {
            return pushed;
        }
    }

    return Result<void>::Success();
}

Result<void> BudgetPropertySource::Update(uint64 frame, uint32 count) noexcept {
    uint32 changed = 0;
    for (const SpinEntry& entry : spins_) {
        if (changed == count) {
            break;
        }

        SharedPtr<SpinBox> spin = entry.spin.Lock();
        if (!spin) {
            continue;
        }

        const double value = static_cast<double>((frame + entry.key) % 1000);
        if (auto set = spin->SetValue(value); !set) {
            return set;
        }

        ++changed;
    }

    return Result<void>::Success();
}

uint32 BudgetPropertySource::RootCount() const noexcept {
    return BudgetPropertyCategories;
}

uint64 BudgetPropertySource::RootKey(uint32 index) const noexcept {
    return static_cast<uint64>(index) + 1;
}

uint32 BudgetPropertySource::ChildCount(uint64 parent) const noexcept {
    return parent <= BudgetPropertyCategories ? BudgetPropertiesPerCategory : 0;
}

uint64 BudgetPropertySource::ChildKey(uint64 parent, uint32 index) const noexcept {
    return parent * BudgetPropertyKeyStride + index + 1;
}

bool BudgetPropertySource::Describe(uint64 key, PropertyGridItem& out) const noexcept {
    out = {};
    out.key = key;
    if (key >= 1 && key <= BudgetPropertyCategories) {
        out.kind = PropertyGridItemKind::Category;
        out.displayName = nameTexts_[static_cast<usize>(key - 1)].Clone();
        out.persistId = names_[static_cast<usize>(key - 1)].View();
        return true;
    }

    const uint32 category = BudgetCategoryIndex(key);
    const uint32 index = BudgetPropertyIndex(key);
    if (category >= BudgetPropertyCategories || index >= BudgetPropertiesPerCategory) {
        return false;
    }

    const usize name = BudgetPropertyCategories +
                       static_cast<usize>(category) * BudgetPropertiesPerCategory + index;
    out.kind = PropertyGridItemKind::Property;
    out.displayName = nameTexts_[name].Clone();
    out.internalName = names_[name].View();
    out.persistId = names_[name].View();
    return true;
}

Result<SharedPtr<Element>> BudgetPropertySource::MakeValueElement(const PropertyGridItem& item,
                                                                  Allocator& allocator) noexcept {
    const uint32 kind = BudgetPropertyIndex(item.key) % BudgetValueKinds;
    if (kind == BudgetSpinKind) {
        auto spin = SharedPtr<SpinBox>::TryMake(allocator, allocator, shaper_, Platform{});
        if (!spin) {
            return Result<SharedPtr<Element>>::Failure(spin.Error());
        }

        Result<void> made = spin.Value()->Initialize(BudgetSpinFontSize);
        if (made) {
            made = spin.Value()->SetValueRange(0.0, BudgetSpinMaximum);
        }

        if (made) {
            made = spin.Value()->SetValue(static_cast<double>(item.key % BudgetPropertyKeyStride));
        }

        if (made) {
            made = spins_.TryPushBack({item.key, spin.Value()});
        }

        return made ? Result<SharedPtr<Element>>::Success(spin.Value())
                    : Result<SharedPtr<Element>>::Failure(made.Error());
    }

    if (kind == BudgetCheckKind) {
        auto check = SharedPtr<CheckBox>::TryMake(allocator, allocator);
        if (!check) {
            return Result<SharedPtr<Element>>::Failure(check.Error());
        }

        const CheckState state = item.key % 2 == 0 ? CheckState::Checked : CheckState::Unchecked;
        if (auto set = check.Value()->SetState(state); !set) {
            return Result<SharedPtr<Element>>::Failure(set.Error());
        }

        return Result<SharedPtr<Element>>::Success(check.Value());
    }

    if (kind == BudgetColorKind) {
        auto swatch = SharedPtr<ColorBlock>::TryMake(allocator, allocator);
        if (!swatch) {
            return Result<SharedPtr<Element>>::Failure(swatch.Error());
        }

        if (auto set = swatch.Value()->SetColor({0.2f, 0.4f, 0.8f, 1.0f}); !set) {
            return Result<SharedPtr<Element>>::Failure(set.Error());
        }

        return Result<SharedPtr<Element>>::Success(swatch.Value());
    }

    auto combo = SharedPtr<TextComboBox>::TryMake(allocator, allocator, shaper_);
    if (!combo) {
        return Result<SharedPtr<Element>>::Failure(combo.Error());
    }

    if (auto made = combo.Value()->Initialize({.options = BudgetComboOptions, .selected = 1});
        !made) {
        return Result<SharedPtr<Element>>::Failure(made.Error());
    }

    return Result<SharedPtr<Element>>::Success(combo.Value());
}

} // namespace rocks::ui::budget
