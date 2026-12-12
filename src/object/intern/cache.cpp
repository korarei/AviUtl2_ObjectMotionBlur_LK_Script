module;

#include <windows.h>

#include <cstddef>  // IWYU pragma: keep
#include <cstdint>  // IWYU pragma: keep

#include <filter2.h>

module blur.object;

import std;

import blur.aviutl;
import blur.error;

import :cache;
import :storage;
import :sync;

namespace blur::object::cache {
namespace {
class ErrorCategory final : public std::error_category {
  public:
    [[nodiscard]] const char* name() const noexcept override { return "blur.object.cache"; }

    [[nodiscard]] std::string message(const int condition) const override {
        switch (static_cast<Error>(condition)) {
            case Error::kTooFewFrames:
                return "too few frames";
            case Error::kInvalidCount:
                return "invalid count";
            case Error::kInvalidIndex:
                return "invalid index";
            case Error::kObjectIdConflict:
                return "object ID conflict";
        }

        return "unknown error";
    }
};

constinit const ErrorCategory kErrorCategory{};

constexpr size_t kPivotBytes = 2uz * sizeof(float);
constexpr size_t kTransformBytes = 5uz * sizeof(float);
constexpr size_t kSnapshotBytes = sizeof(double) + kPivotBytes + (2uz * kTransformBytes) + sizeof(sync::Camera::View);
constexpr size_t kSnapshotCount = 2uz;
constexpr size_t kObjectBytes = kSnapshotBytes * kSnapshotCount;

static_assert(std::numeric_limits<float>::is_iec559 && sizeof(float) == 4uz);
static_assert(std::numeric_limits<double>::is_iec559 && sizeof(double) == 8uz);
static_assert(std::endian::native == std::endian::little);

template <typename T>
concept Serializable = (std::integral<T> && !std::same_as<std::remove_cv_t<T>, bool>) || std::floating_point<T>;

template <typename T>
concept Cursor = std::same_as<T, storage::Writer> || std::same_as<T, storage::Reader>;

template <Cursor C, typename T>
using TransferRef = std::conditional_t<std::same_as<C, storage::Writer>, const T&, T&>;

template <Serializable... Ts>
[[nodiscard]] bool TransferLE(storage::Writer& dst, const Ts&... vals) noexcept {
    return (dst.Transfer(std::as_bytes(std::span<const Ts, 1uz>{&vals, 1uz})) && ...);
}

template <Serializable... Ts>
[[nodiscard]] bool TransferLE(storage::Reader& src, Ts&... vals) noexcept {
    return (src.Transfer(std::as_writable_bytes(std::span<Ts, 1uz>{&vals, 1uz})) && ...);
}

template <Cursor C>
[[nodiscard]] bool TransferTransform(C& cursor, TransferRef<C, sync::Transform> xform) noexcept {
    return TransferLE(cursor, xform.pos.x(), xform.pos.y(), xform.scale.x(), xform.scale.y(), xform.rot);
}

template <Cursor C>
[[nodiscard]] bool TransferSnapshot(C& cursor, TransferRef<C, sync::Snapshot> snapshot) noexcept {
    auto view = std::to_underlying(snapshot.camera.view);
    if (!TransferLE(cursor, snapshot.time, snapshot.offset.pivot.x(), snapshot.offset.pivot.y()) ||
        !TransferTransform(cursor, snapshot.offset.xform) || !TransferLE(cursor, view) ||
        !TransferTransform(cursor, snapshot.camera.xform)) {
        return false;
    }

    if constexpr (std::same_as<C, storage::Reader>) {
        using View = sync::Camera::View;
        snapshot.camera.view = view <= std::to_underlying(View::kUser) ? static_cast<View>(view) : View::kNone;
    }

    return true;
}

[[nodiscard]] std::error_code Rebuild(storage::Store& store, const size_t count,
                                      const FILTER_PROC_VIDEO* const ctx) noexcept {
    static const auto bytes = storage::Store::Encode<kObjectBytes>([](storage::Writer& writer) noexcept {
        const sync::Snapshot empty{.time = -1.0};
        for (size_t i = 0uz; i < kSnapshotCount; ++i) {
            if (!TransferSnapshot(writer, empty)) {
                return false;
            }
        }

        return true;
    });

    const auto fill = [](storage::Writer& dst) noexcept {
        return bytes.has_value() && dst.Transfer(std::span{*bytes});
    };

    return store.Rebuild<kObjectBytes>(ctx, fill, count);
}
}  // namespace

std::error_code make_error_code(const Error error) noexcept { return {static_cast<int>(error), kErrorCategory}; }

std::expected<Stencil, std::error_code> Instance::Update(const FILTER_PROC_VIDEO* const ctx) noexcept {
    const auto layout = Validate(ctx);

    if (!layout.has_value()) {
        return std::unexpected(layout.error());
    }

    if (states_.size() != layout->count) {
        if (const auto ec = Init(*layout, ctx); ec != std::error_code{}) {
            return std::unexpected(ec);
        }
    }

    auto& [snapshots, last] = states_[layout->idx];
    const auto frame = static_cast<int64_t>(ctx->object->origin_frame) - ctx->object->frame_s;
    const bool is_same_frame = last.has_value() && last->frame == frame;

    if (is_same_frame && last->id != ctx->object->id) {
        return std::unexpected(make_error_code(Error::kObjectIdConflict));
    }

    try {
        snapshots.resize(layout->len, sync::Snapshot{.time = -1.0});
    } catch (const std::bad_alloc&) {
        return std::unexpected(std::make_error_code(std::errc::not_enough_memory));
    } catch (const std::length_error&) {
        return std::unexpected(std::make_error_code(std::errc::value_too_large));
    } catch (...) {
        return std::unexpected(make_error_code(error::generic::Error::kUnexpectedException));
    }

    const auto idx = static_cast<size_t>(std::clamp<int64_t>(frame, 0, static_cast<int64_t>(layout->len) - 1));

    if (!ctx->scene->is_reference_frame()) {
        const auto snapshot = sync::Capture(ctx);

        if (is_same_frame) {
            if (snapshots[idx] != snapshot) {
                blur::aviutl::logger::Warn(L"frame data mismatch; cached frames may be outdated");
            }
        } else if (last.has_value() && frame >= 1 && frame != last->frame + 1) {
            try {
                blur::aviutl::logger::Warn(
                    std::format(L"non-consecutive frames; expected {}, got {}", last->frame + 1, frame));
            } catch (...) {
                blur::aviutl::logger::Warn(L"non-consecutive frames");
            }
        }

        snapshots[idx] = snapshot;
        last = Identity{
            .frame = frame,
            .id = ctx->object->id,
        };

        if (idx >= 1uz && idx <= kSnapshotCount) {
            Persist((layout->idx * kSnapshotCount) + (idx - 1uz), snapshots[idx], ctx);
        }
    }

    const size_t curr = std::min(idx, 2uz);
    const size_t st = idx - curr;

    return Stencil{
        .frames = std::span<const sync::Snapshot>{snapshots}.subspan(st, std::min(3uz, snapshots.size() - st)),
        .curr = curr,
    };
}

size_t Instance::EstimateMemory(const size_t idx) const noexcept {
    return sizeof(Instance) + (states_.size() * sizeof(State)) +
           (states_[idx].snapshots.size() * sizeof(sync::Snapshot));
}

std::expected<Instance::Layout, std::error_code> Instance::Validate(const FILTER_PROC_VIDEO* const ctx) noexcept {
    const auto& obj = *ctx->object;

    if (obj.frame_total < 2) {
        return std::unexpected(make_error_code(Error::kTooFewFrames));
    }

    if (obj.num <= 0) {
        return std::unexpected(make_error_code(Error::kInvalidCount));
    }

    if (obj.index < 0 || obj.index >= obj.num) {
        return std::unexpected(make_error_code(Error::kInvalidIndex));
    }

    return Layout{
        .count = static_cast<size_t>(obj.num),
        .idx = static_cast<size_t>(obj.index),
        .len = static_cast<size_t>(obj.frame_total),
    };
}

std::error_code Instance::Init(const Layout& layout, const FILTER_PROC_VIDEO* const ctx) noexcept {
    std::error_code ec{};

    if (states_.empty()) {
        ec = Restore(layout);
        if (ec == std::error_code{}) {
            return {};
        }

        if (ec == make_error_code(storage::Error::kRevisionMismatch) ||
            ec == make_error_code(storage::Error::kCountMismatch)) {
            blur::aviutl::logger::Debug(ec);
        } else if (ec == make_error_code(storage::Error::kInvalidData) ||
                   ec == make_error_code(storage::Error::kReadFailed)) {
            blur::aviutl::logger::Warn(ec);
        } else if (ec != make_error_code(storage::Error::kNoData) &&
                   ec != make_error_code(storage::Error::kRevisionUnavailable)) {
            return ec;
        }
    } else {
        try {
            blur::aviutl::logger::Debug(
                std::format(L"object count {} -> {}; resetting cache", states_.size(), layout.count));
        } catch (...) {
            blur::aviutl::logger::Debug(L"object count changed; resetting cache");
        }
    }

    try {
        states_.assign(layout.count, State{});
    } catch (const std::bad_alloc&) {
        return std::make_error_code(std::errc::not_enough_memory);
    } catch (const std::length_error&) {
        return std::make_error_code(std::errc::value_too_large);
    } catch (...) {
        return make_error_code(error::generic::Error::kUnexpectedException);
    }

    if (ec == make_error_code(storage::Error::kRevisionUnavailable)) {
        blur::aviutl::logger::Error(ec);
    } else if (const auto error = Rebuild(storage_, states_.size(), ctx); error != std::error_code{}) {
        blur::aviutl::logger::Warn(error);
    }

    return {};
}

void Instance::Persist(const size_t idx, const sync::Snapshot& snapshot, const FILTER_PROC_VIDEO* const ctx) noexcept {
    const auto encode = [&snapshot](storage::Writer& dst) noexcept { return TransferSnapshot(dst, snapshot); };

    auto ec = storage_.Write<kSnapshotBytes>(idx, ctx, encode);
    if (ec == make_error_code(storage::Error::kInvalidBuffer)) {
        blur::aviutl::logger::Warn(ec);

        ec = Rebuild(storage_, states_.size(), ctx);
        if (ec == std::error_code{}) {
            ec = storage_.Write<kSnapshotBytes>(idx, ctx, encode);
        }
    }

    if (ec != std::error_code{} && ec != make_error_code(storage::Error::kUnavailable)) {
        blur::aviutl::logger::Error(ec);
    }
}

std::error_code Instance::Restore(const Layout& layout) noexcept {
    std::vector<State> restored;

    const size_t len = std::min(layout.len, kSnapshotCount + 1uz);
    const auto decode = [&restored, len, count = layout.count](storage::Reader& src) {
        if (restored.empty()) {
            restored.reserve(count);
        }

        auto& snapshots = restored.emplace_back().snapshots;
        snapshots.resize(kSnapshotCount + 1uz, sync::Snapshot{.time = -1.0});

        for (auto& snapshot : std::span{snapshots}.subspan<1uz>()) {
            if (!TransferSnapshot(src, snapshot)) {
                return false;
            }

            if (!(snapshot.time >= 0.0)) {
                snapshot = sync::Snapshot{.time = -1.0};
            }
        }

        snapshots.resize(len);

        return true;
    };

    if (const auto ec = storage_.Restore<kObjectBytes>(layout.count, decode); ec != std::error_code{}) {
        return ec;
    }

    states_ = std::move(restored);

    blur::aviutl::logger::Debug(L"restored cache");

    return {};
}
}  // namespace blur::object::cache
