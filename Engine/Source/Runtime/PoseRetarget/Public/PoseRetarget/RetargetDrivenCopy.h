#pragma once

#include <Base/InitializerList.h>
#include <Base/TypeTraits.h>
#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Move.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>
#include <Core/Text/StringView.h>
#include <Meta/GeneratedType.h>
#include <PoseRetarget/RetargetDrivenPlace.h>
#include <PoseRetarget/RetargetDrivenSettings.h>
#include <PoseRetarget/RetargetNoSettings.h>
#include <PoseRetarget/RetargetStepWork.h>

namespace rocks {

// 리플렉션 구조체인 설정의 사본이다. Step은 정의의 settings이고, Row는 settings.chains의 줄이다.
// 없는 쪽은 RetargetNoSettings다. 쓰는 .cpp가 두 구조체의 생성 헤더를 include한다.
//
//   using LiftDriven = RetargetDrivenCopy<LiftHeadSettings>;
//   Result<UniquePtr<RetargetDrivenSettings>>
//   LiftHeadStep::CreateDrivenSettings(Allocator& allocator) const noexcept {
//       return LiftDriven::Make(settings_, PrepareLift, allocator); // Bind가 쓰는 함수와 같다
//   }
//   bool LiftHeadStep::Run(RetargetFrame& frame, RetargetStepWork& work) const noexcept {
//       const LiftHeadSettings& settings = LiftDriven::StepOf(work, settings_);
//       ...
template <class Step, class Row = RetargetNoSettings>
class RetargetDrivenCopy final : public RetargetDrivenSettings {
public:
    // 값을 범위에 맞춘다. 쓸 수 없으면 거짓이다(RetargetDrivenSettings::Prepare). 배열의 항목은
    // 다시 맞춰도 바뀌지 않아야 한다.
    using PrepareStep = bool (*)(Step& settings) noexcept;
    using PrepareRow = bool (*)(Row& settings) noexcept;

    // step은 Bind가 범위를 맞춘 설정이다. 줄이 없는 step이 쓴다. 오류: OutOfMemory.
    static Result<UniquePtr<RetargetDrivenSettings>> Make(const Step& step, PrepareStep prepareStep,
                                                          Allocator& allocator) noexcept
        requires IsSameV<Row, RetargetNoSettings>
    {
        return Make(step, prepareStep, Array<Row>(allocator), nullptr, allocator);
    }

    // entries는 연결한 줄이다. 항목은 Row이거나, settings가 Row인 구조체다. RowOf의 번호는
    // entries의 번호다. Step이 RetargetNoSettings면 prepareStep은 nullptr이다. 오류: OutOfMemory.
    template <class Entry>
    static Result<UniquePtr<RetargetDrivenSettings>>
    Make(const Step& step, PrepareStep prepareStep, const Array<Entry>& entries,
         PrepareRow prepareRow, Allocator& allocator) noexcept {
        using Made = Result<UniquePtr<RetargetDrivenSettings>>;
        auto made = UniquePtr<RetargetDrivenCopy>::TryMake(allocator, allocator);
        if (!made) {
            return Made::Failure(made.Error());
        }

        RetargetDrivenCopy& copy = *made.Value();
        copy.prepareStep_ = prepareStep;
        copy.prepareRow_ = prepareRow;
        if constexpr (!IsSameV<Step, RetargetNoSettings>) {
            if (auto copied = GeneratedType<Step>::CopyValue(copy.step_, step, allocator);
                !copied) {
                return Made::Failure(copied.Error());
            }
        }

        for (const Entry& entry : entries) {
            for (Array<Row>* const rows : {&copy.rows_, &copy.firstRows_}) {
                if (auto added = rows->TryPushBack(SettingsOf(entry)); !added) {
                    return Made::Failure(added.Error());
                }
            }
        }

        if (auto kept = copy.KeepStep(); !kept) {
            return Made::Failure(kept.Error());
        }

        return Made::Success(Move(made.Value()));
    }

    explicit RetargetDrivenCopy(Allocator& allocator) noexcept
        : RetargetDrivenSettings(allocator), step_(MakeStep(allocator)), rows_(allocator),
          stepPlaces_(allocator), firstStep_(allocator), firstRows_(allocator) {
    }

    // work에 사본이 있으면 그 설정이고, 없으면 shared다. work는 같은 step의 것이어야 한다.
    static const Step& StepOf(const RetargetStepWork& work, const Step& shared) noexcept {
        const RetargetDrivenCopy* const copy = Of(work);
        return copy != nullptr ? copy->step_ : shared;
    }

    static const Row& RowOf(const RetargetStepWork& work, usize index, const Row& shared) noexcept {
        const RetargetDrivenCopy* const copy = Of(work);
        return copy != nullptr ? copy->rows_[index] : shared;
    }

protected:
    RetargetDrivenPlace Find(Name chain, StringView field) noexcept override {
        if (chain == Name{}) {
            if constexpr (!IsSameV<Step, RetargetNoSettings>) {
                StringView owner;
                StringView path;
                if (field.Split(".", owner, path) && owner == "settings") {
                    return FindRetargetDrivenPlace(step_, path);
                }
            }

            return {};
        }

        if constexpr (!IsSameV<Row, RetargetNoSettings>) {
            for (Row& row : rows_) {
                if (row.chain == chain) {
                    return FindRetargetDrivenPlace(row, field);
                }
            }
        }

        return {};
    }

    void Restore() noexcept override {
        for (usize index = 0; index < stepPlaces_.Size(); ++index) {
            (void)stepPlaces_[index].Write(firstStep_[index]);
        }

        for (usize index = 0; index < rows_.Size(); ++index) {
            rows_[index] = firstRows_[index];
        }
    }

    bool Prepare() noexcept override {
        if (prepareStep_ != nullptr && !prepareStep_(step_)) {
            return false;
        }

        for (Row& row : rows_) {
            if (!prepareRow_(row)) {
                return false;
            }
        }

        return true;
    }

private:
    static Step MakeStep(Allocator& allocator) noexcept {
        if constexpr (requires { Step(allocator); }) {
            return Step(allocator);
        } else {
            (void)allocator;
            return Step{};
        }
    }

    // step_의 처음 값을 적어 둔다. 설정에는 배열이 있어 통째로 되돌리면 할당한다. 배열의 항목은
    // 이을 수 없고, Prepare가 이미 맞춘 항목은 바뀌지 않는다.
    Result<void> KeepStep() noexcept {
        if constexpr (!IsSameV<Step, RetargetNoSettings>) {
            if (auto collected = CollectRetargetDrivenPlaces(step_, stepPlaces_); !collected) {
                return collected;
            }
        }

        for (const RetargetDrivenPlace& place : stepPlaces_) {
            if (auto added = firstStep_.TryPushBack(place.Read()); !added) {
                return added;
            }
        }

        return Result<void>::Success();
    }

    template <class Entry>
    static const Row& SettingsOf(const Entry& entry) noexcept {
        if constexpr (IsSameV<Entry, Row>) {
            return entry;
        } else {
            return entry.settings;
        }
    }

    static const RetargetDrivenCopy* Of(const RetargetStepWork& work) noexcept {
        return static_cast<const RetargetDrivenCopy*>(work.DrivenSettings());
    }

    Step step_;
    Array<Row> rows_;
    // step_의 모든 수와 참·거짓이 놓인 곳과, 그 처음 값이다.
    Array<RetargetDrivenPlace> stepPlaces_;
    Array<double> firstStep_;
    Array<Row> firstRows_;
    PrepareStep prepareStep_ = nullptr;
    PrepareRow prepareRow_ = nullptr;
};

} // namespace rocks
