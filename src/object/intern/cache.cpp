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
import :frame;
import :storage;
import :sync;

namespace blur::object::cache {
namespace {
constexpr size_t kHeaderBytes = sizeof(uint32_t);
constexpr size_t kPivotBytes = 2uz * sizeof(float);
constexpr size_t kTransformBytes = 5uz * sizeof(float);
constexpr size_t kSnapshotBytes = sizeof(double) + kPivotBytes + (2uz * kTransformBytes) + sizeof(frame::Camera::View);
constexpr size_t kSnapshotCount = 2uz;
constexpr size_t kObjectBytes = kSnapshotBytes * kSnapshotCount;

static_assert(std::numeric_limits<int>::max() <= (std::numeric_limits<size_t>::max() - kHeaderBytes) / kObjectBytes);

static_assert(std::numeric_limits<float>::is_iec559 && sizeof(float) == 4uz);
static_assert(std::numeric_limits<double>::is_iec559 && sizeof(double) == 8uz);
static_assert(std::endian::native == std::endian::little);

template <typename T>
concept Serializable = (std::integral<T> && !std::same_as<std::remove_cv_t<T>, bool>) || std::floating_point<T>;

template <typename T>
concept Cursor = std::same_as<T, storage::Writer> || std::same_as<T, storage::Reader>;

template <Cursor C, typename T>
using TransferRef = std::conditional_t<std::same_as<C, storage::Writer>, const T&, T&>;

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
            case Error::kLengthMismatch:
                return "stored frame count mismatch";
            case Error::kSnapshotUnavailable:
                return "snapshot unavailable";
        }

        return "unknown error";
    }
};

constinit const ErrorCategory kErrorCategory{};

template <Serializable... Ts>
[[nodiscard]] bool TransferLE(storage::Writer& dst, const Ts&... vals) noexcept {
    return (dst.Transfer(std::as_bytes(std::span<const Ts, 1uz>{&vals, 1uz})) && ...);
}

template <Serializable... Ts>
[[nodiscard]] bool TransferLE(storage::Reader& src, Ts&... vals) noexcept {
    return (src.Transfer(std::as_writable_bytes(std::span<Ts, 1uz>{&vals, 1uz})) && ...);
}

template <Cursor C>
[[nodiscard]] bool TransferTransform(C& cursor, TransferRef<C, frame::Transform> xform) noexcept {
    return TransferLE(cursor, xform.pos.x(), xform.pos.y(), xform.scale.x(), xform.scale.y(), xform.rot);
}

template <Cursor C>
[[nodiscard]] bool TransferFields(C& cursor, TransferRef<C, double> time, TransferRef<C, frame::Offset> offset,
                                  TransferRef<C, frame::Camera> camera) noexcept {
    auto view = std::to_underlying(camera.view);
    if (!TransferLE(cursor, time, offset.pivot.x(), offset.pivot.y()) || !TransferTransform(cursor, offset.xform) ||
        !TransferLE(cursor, view) || !TransferTransform(cursor, camera.xform)) {
        return false;
    }

    if constexpr (std::same_as<C, storage::Reader>) {
        camera.view = view <= std::to_underlying(frame::Camera::View::kUser) ? static_cast<frame::Camera::View>(view)
                                                                             : frame::Camera::View::kNone;
    }

    return true;
}

[[nodiscard]] bool TransferSnapshot(storage::Writer& dst, const frame::Snapshot& snapshot) noexcept {
    return TransferFields(dst, snapshot.time(), snapshot.offset(), snapshot.camera());
}

[[nodiscard]] std::error_code Rebuild(storage::Store& store, const size_t count, const size_t len,
                                      const FILTER_PROC_VIDEO* const ctx) noexcept {
    static const auto bytes =
        storage::Writer::Encode<kObjectBytes>([](storage::Writer& dst) noexcept -> std::error_code {
            const frame::Snapshot empty{};

            for (size_t i = 0uz; i < kSnapshotCount; ++i) {
                if (!TransferSnapshot(dst, empty)) {
                    return storage::Error::kWriteFailed;
                }
            }

            return {};
        });

    if (!bytes.has_value()) {
        return bytes.error();
    }

    const auto fill = [count, len](storage::Writer& dst) noexcept -> std::error_code {
        if (!TransferLE(dst, static_cast<uint32_t>(len))) {
            return storage::Error::kWriteFailed;
        }

        for (size_t i = 0uz; i < count; ++i) {
            if (!dst.Transfer(std::span{*bytes})) {
                return storage::Error::kWriteFailed;
            }
        }

        return {};
    };

    return store.Rebuild(kHeaderBytes + (count * kObjectBytes), ctx, fill);
}
}  // namespace

std::error_code make_error_code(const Error error) noexcept { return {static_cast<int>(error), kErrorCategory}; }

std::expected<frame::Stencil, std::error_code> Instance::Update(const FILTER_PROC_VIDEO* const ctx) noexcept {
    if (ctx->object->frame_total == 1 && collection_.len() != 1uz) {
        if (const auto ec = storage_.Clear(ctx); ec != std::error_code{}) {
            collection_ = {};
            return std::unexpected(ec);
        }

        collection_.Clear();
    }

    const auto layout = Validate(ctx);

    if (!layout.has_value()) {
        return std::unexpected(layout.error());
    }

    if (collection_.len() != layout->len || collection_.size() != layout->count) {
        if (const auto ec = Init(*layout, ctx); ec != std::error_code{}) {
            return std::unexpected(ec);
        }
    }

    auto& [snapshots, last] = collection_.state(layout->idx);
    const auto frame = static_cast<int64_t>(ctx->object->origin_frame) - ctx->object->frame_s;
    const bool is_same_frame = last.has_value() && last->frame == frame;

    if (is_same_frame && last->id != ctx->object->id) {
        return std::unexpected(make_error_code(Error::kObjectIdConflict));
    }

    try {
        snapshots.resize(layout->len);
    } catch (const std::bad_alloc&) {
        return std::unexpected(std::make_error_code(std::errc::not_enough_memory));
    } catch (const std::length_error&) {
        return std::unexpected(std::make_error_code(std::errc::value_too_large));
    } catch (...) {
        return std::unexpected(make_error_code(error::generic::Error::kUnexpectedException));
    }

    const auto idx = static_cast<size_t>(std::clamp<int64_t>(frame, 0, static_cast<int64_t>(layout->len) - 1));

    auto& snapshot = snapshots[idx];

    if (!ctx->scene->is_reference_frame()) {
        const auto captured = sync::Sampler::Capture(ctx);

        if (is_same_frame) {
            if (snapshot != captured) {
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

        snapshot = captured;
        last = Identity{
            .frame = frame,
            .id = ctx->object->id,
        };

        if (idx >= 1uz && idx <= kSnapshotCount) {
            Persist((layout->idx * kSnapshotCount) + (idx - 1uz), snapshot, ctx);
        }
    }

    if (!snapshot.IsAvailable()) {
        return std::unexpected(make_error_code(Error::kSnapshotUnavailable));
    }

    return frame::Stencil{snapshots, idx};
}

size_t Instance::EstimateMemory(const size_t idx) const noexcept {
    return sizeof(Instance) + (collection_.size() * sizeof(Collection::State)) +
           (collection_.state(idx).snapshots.size() * sizeof(frame::Snapshot));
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

std::error_code Instance::Collection::Init(const Layout& layout) noexcept try {
    states_ = std::vector<State>(layout.count);
    len_ = layout.len;
    return {};
} catch (const std::bad_alloc&) {
    return std::make_error_code(std::errc::not_enough_memory);
} catch (const std::length_error&) {
    return std::make_error_code(std::errc::value_too_large);
} catch (...) {
    return make_error_code(error::generic::Error::kUnexpectedException);
}

std::error_code Instance::Init(const Layout& layout, const FILTER_PROC_VIDEO* const ctx) noexcept {
    std::error_code ec;

    if (collection_.len() == 0uz) {
        ec = Restore(layout);
        if (ec == std::error_code{}) {
            return {};
        }

        if (ec == make_error_code(Error::kLengthMismatch) || ec == make_error_code(storage::Error::kRevisionMismatch) ||
            ec == make_error_code(storage::Error::kSizeMismatch)) {
            blur::aviutl::logger::Debug(ec);
        } else if (ec == make_error_code(storage::Error::kInvalidData) ||
                   ec == make_error_code(storage::Error::kReadFailed)) {
            blur::aviutl::logger::Warn(ec);
        } else if (ec == make_error_code(storage::Error::kRevisionUnavailable)) {
            blur::aviutl::logger::Error(ec);
            return collection_.Init(layout);
        } else if (ec != make_error_code(storage::Error::kNoData)) {
            return ec;
        }
    }

    ec = collection_.Init(layout);
    if (ec != std::error_code{}) {
        return ec;
    }

    ec = Rebuild(storage_, collection_.size(), collection_.len(), ctx);
    if (ec != std::error_code{}) {
        blur::aviutl::logger::Warn(ec);
    }

    return {};
}

void Instance::Persist(const size_t idx, const frame::Snapshot& snapshot, const FILTER_PROC_VIDEO* const ctx) noexcept {
    const size_t offset = kHeaderBytes + (idx * kSnapshotBytes);
    const auto encode = [&snapshot](storage::Writer& dst) noexcept {
        return TransferSnapshot(dst, snapshot) ? std::error_code{} : make_error_code(storage::Error::kWriteFailed);
    };

    auto ec = storage_.Write<kSnapshotBytes>(offset, ctx, encode);

    if (ec == make_error_code(storage::Error::kInvalidBuffer)) {
        blur::aviutl::logger::Warn(ec);

        ec = Rebuild(storage_, collection_.size(), collection_.len(), ctx);
        if (ec == std::error_code{}) {
            ec = storage_.Write<kSnapshotBytes>(offset, ctx, encode);
        }
    }

    if (ec != std::error_code{} && ec != make_error_code(storage::Error::kUnavailable)) {
        blur::aviutl::logger::Error(ec);
    }
}

std::error_code Instance::Restore(const Layout& layout) noexcept {
    Collection restored;

    const auto decode = [&restored, &layout](storage::Reader& src) noexcept -> std::error_code {
        uint32_t len = 0u;
        if (!TransferLE(src, len)) {
            return storage::Error::kReadFailed;
        }

        if (len != layout.len) {
            return Error::kLengthMismatch;
        }

        if (const auto ec = restored.Init(layout); ec != std::error_code{}) {
            return ec;
        }

        try {
            for (size_t idx = 0uz; idx < restored.size(); ++idx) {
                auto& snapshots = restored.state(idx).snapshots;
                snapshots.resize(kSnapshotCount + 1uz);

                for (auto& snapshot : std::span{snapshots}.subspan<1uz>()) {
                    if (!TransferFields(src, snapshot.time_, snapshot.offset_, snapshot.camera_)) {
                        return storage::Error::kReadFailed;
                    }

                    if (!snapshot.IsAvailable()) {
                        snapshot = frame::Snapshot{};
                    }
                }
            }

            return {};
        } catch (const std::bad_alloc&) {
            return std::make_error_code(std::errc::not_enough_memory);
        } catch (const std::length_error&) {
            return std::make_error_code(std::errc::value_too_large);
        } catch (...) {
            return make_error_code(error::generic::Error::kUnexpectedException);
        }
    };

    const size_t size = kHeaderBytes + (layout.count * kObjectBytes);
    if (const auto ec = storage_.Restore(size, decode); ec != std::error_code{}) {
        return ec;
    }

    collection_ = std::move(restored);

    blur::aviutl::logger::Debug(L"restored cache");

    return {};
}
}  // namespace blur::object::cache
