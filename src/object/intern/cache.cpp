module;

#include <cassert>

module blur.object;

import std.compat;

import blur.aviutl;
import blur.error;
import blur.mapping;

import :cache;
import :frame;
import :storage;
import :sync;

namespace blur::object::cache {
namespace {
template <typename T>
concept Serializable =
    std::same_as<T, std::remove_cv_t<T>> && ((std::integral<T> && !std::same_as<T, bool>) || std::floating_point<T>);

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
            case Error::kUnknownObjectCount:
                return "unknown object count";
            case Error::kInvalidObjectCount:
                return "invalid object count";
            case Error::kObjectCountConflict:
                return "object count conflict";
            case Error::kObjectIdConflict:
                return "object ID conflict";
            case Error::kInvalidObjectIndex:
                return "invalid object index";
            case Error::kFrameCountMismatch:
                return "stored frame count mismatch";
            case Error::kSnapshotUnavailable:
                return "snapshot unavailable";
        }

        return "unknown error";
    }
};

constinit const ErrorCategory kErrorCategory{};

constexpr size_t kHeaderBytes = sizeof(uint32_t);
constexpr size_t kPivotBytes = 2uz * sizeof(float);
constexpr size_t kTransformBytes = 5uz * sizeof(float);
constexpr size_t kSnapshotBytes = sizeof(double) + kPivotBytes + (2uz * kTransformBytes) + sizeof(frame::Camera::View);
// Persist frames 1 and 2 so frame 0 can use a full stencil immediately after loading.
constexpr size_t kSnapshotCount = 2uz;
constexpr size_t kObjectBytes = kSnapshotBytes * kSnapshotCount;

static_assert(std::numeric_limits<int>::max() <= std::numeric_limits<size_t>::max() / kSnapshotCount);

static_assert(std::numeric_limits<float>::is_iec559 && sizeof(float) == 4uz);
static_assert(std::numeric_limits<double>::is_iec559 && sizeof(double) == 8uz);
static_assert(std::endian::native == std::endian::little);

[[nodiscard]] constexpr size_t ComputeOffset(const size_t idx) noexcept {
    constexpr size_t limit = (std::numeric_limits<size_t>::max() - kHeaderBytes) / kSnapshotBytes;
    if constexpr (std::numeric_limits<int>::max() > limit / kSnapshotCount) {
        if (idx > limit) {
            return std::numeric_limits<size_t>::max();
        }
    }

    return kHeaderBytes + (idx * kSnapshotBytes);
}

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

[[nodiscard]] bool WriteSnapshot(storage::Writer& dst, const frame::Snapshot& snapshot) noexcept {
    return TransferFields(dst, snapshot.time(), snapshot.offset(), snapshot.camera());
}
}  // namespace

std::error_code make_error_code(const Error error) noexcept { return {static_cast<int>(error), kErrorCategory}; }

Usage Instance::usage() const noexcept {
    auto result = collection_.usage();
    result.metadata += sizeof(Instance);
    return result;
}

std::expected<frame::Stencil, std::error_code> Instance::Update(const FILTER_PROC_VIDEO* const ctx) noexcept {
    const bool is_reference = ctx->scene->is_reference_frame();
    if (!is_reference && ctx->object->frame_total == 1 && !is_cleared_) {
        should_rebuild_ = false;
        collection_ = {};
        if (const auto ec = storage_.Clear(ctx); ec != std::error_code{}) {
            return std::unexpected(ec);
        }

        is_cleared_ = true;
    }

    const int frame = ctx->object->origin_frame - ctx->object->frame_s;
    const int prev_frame = identity_.has_value() ? identity_->frame : frame;

    {
        const bool should_retry = should_rebuild_ && !is_reference && ctx->object->index == 0;
        const auto layout = Validate(frame, is_reference, ctx);
        if (!layout.has_value()) {
            return std::unexpected(layout.error());
        }

        if (collection_.frames() != layout->frames || collection_.objects() != layout->objects) {
            if (const auto ec = Init(*layout, is_reference, ctx); ec != std::error_code{}) {
                return std::unexpected(ec);
            }
        } else if (should_retry && should_rebuild_) {
            const auto ec = Rebuild(ctx);
            should_rebuild_ = false;
            if (ec == std::errc::io_error) {
                collection_ = {};
                return std::unexpected(ec);
            }

            if (ec != std::error_code{}) {
                aviutl::logger::Warn(ec);
            }
        }
    }

    const auto object_idx = static_cast<size_t>(ctx->object->index);
    const auto frame_idx = static_cast<size_t>(std::clamp(frame, 0, ctx->object->frame_total - 1));
    const size_t curr = std::min(frame_idx, 2uz);
    const size_t st = frame_idx - curr;

    std::expected<frame::Stencil, std::error_code> result(std::in_place, frame::Stencil::Key{}, curr);
    auto& snapshot = result->frames_[curr];

    if (is_reference) {
        const auto ec =
            collection_.Access(object_idx, [&](const auto& access) noexcept { access.Read(st, result->frames_); });
        if (ec != std::error_code{}) {
            collection_ = {};
            return std::unexpected(ec);
        }
    } else {
        if (prev_frame != frame && frame >= 1 && prev_frame != frame - 1) {
            if (ctx->scene->id != ctx->scene->origin_id) {
                try {
                    aviutl::logger::Warn(std::format(L"non-consecutive frames; expected {}, got {}",
                                                     static_cast<int64_t>(prev_frame) + 1, frame));
                } catch (...) {
                    aviutl::logger::Warn(L"non-consecutive frames");
                }
            } else {
                aviutl::logger::Debug(L"using cached frames");
            }
        }

        snapshot = sync::Sampler::Capture(ctx);
        if (!snapshot.IsFinite()) {
            snapshot = frame::Snapshot{};
        }

        bool has_mismatch = false;
        {
            const size_t first = curr == 0uz ? 1uz : 0uz;
            const size_t second = curr == 2uz ? 1uz : 2uz;
            const auto ec = collection_.Access(object_idx, [&](const auto& access) noexcept {
                access.Read(st + first, result->frames_[first]);
                access.Read(st + second, result->frames_[second]);

                auto& slot = access.Slot(frame_idx);
                has_mismatch = identity_->is_redraw && slot.IsAvailable() && slot != snapshot;
                slot.operator=(snapshot);
            });
            if (ec != std::error_code{}) {
                collection_ = {};
                return std::unexpected(ec);
            }
        }

        if (has_mismatch) {
            aviutl::logger::Warn(L"frame data mismatch; cached frames may be outdated");
        }
    }

    if (!is_reference && frame_idx >= 1uz && frame_idx <= kSnapshotCount) {
        Persist((object_idx * kSnapshotCount) + (frame_idx - 1uz), snapshot, ctx);
    }

    if (!snapshot.IsAvailable()) {
        return std::unexpected(make_error_code(Error::kSnapshotUnavailable));
    }

    result->Select();

    return result;
}

void Instance::Collection::Accessor::Read(const size_t frame_idx, frame::Snapshot& dst) const noexcept {
    assert(object_idx_ < collection_.objects());

    if (collection_.IsInitialized(frame_idx)) {
        dst.operator=(std::span{collection_.frames_[frame_idx], collection_.objects()}[object_idx_]);
    }
}

frame::Snapshot& Instance::Collection::Accessor::Slot(const size_t frame_idx) const noexcept {
    static_assert(std::is_trivially_destructible_v<frame::Snapshot>);
    assert(frame_idx < collection_.frames());
    assert(object_idx_ < collection_.objects());

    auto*& snapshots = collection_.frames_[frame_idx];
    const size_t count = collection_.objects();
    if (snapshots == nullptr) {
        const size_t stride = count * sizeof(frame::Snapshot);
        auto& mapping = collection_.mapping_;
        const auto bytes = std::span{mapping.data(), mapping.size()}.subspan(frame_idx * stride, stride);
        snapshots = ::new (static_cast<void*>(bytes.data())) frame::Snapshot[count];
    }

    return std::span{snapshots, count}[object_idx_];
}

std::expected<Instance::Collection, std::error_code> Instance::Collection::Create(const Layout& layout) noexcept try {
    Collection result;
    {
        const uint64_t frames = layout.frames;
        const uint64_t count = frames * layout.objects;
        if (count > std::numeric_limits<size_t>::max() / sizeof(frame::Snapshot)) {
            return std::unexpected(std::make_error_code(std::errc::value_too_large));
        }

        auto file = mapping::File::Create(static_cast<size_t>(count * sizeof(frame::Snapshot)));
        if (!file.has_value()) {
            return std::unexpected(file.error());
        }

        result.mapping_ = std::move(*file);
    }

    result.objects_ = layout.objects;
    result.frames_.resize(layout.frames, nullptr);

    return result;
} catch (const std::bad_alloc&) {
    return std::unexpected(std::make_error_code(std::errc::not_enough_memory));
} catch (const std::length_error&) {
    return std::unexpected(std::make_error_code(std::errc::value_too_large));
} catch (...) {
    return std::unexpected(make_error_code(error::generic::Error::kUnexpectedException));
}

Usage Instance::Collection::usage() const noexcept {
    return {
        .metadata = frames_.capacity() * sizeof(frame::Snapshot*),
        .mapped = mapping_.size(),
    };
}

bool Instance::Collection::IsInitialized(const size_t frame_idx) const noexcept {
    return frame_idx < frames() && frames_[frame_idx] != nullptr;
}

void Instance::Collection::Invalidate(const size_t frame_idx) noexcept {
    assert(frame_idx < frames());
    frames_[frame_idx] = nullptr;
}

std::expected<Instance::Layout, std::error_code> Instance::Validate(const int frame, const bool is_reference,
                                                                    const FILTER_PROC_VIDEO* const ctx) noexcept {
    const auto& object = *ctx->object;

    if (object.frame_total < 2) {
        if (!is_reference) {
            identity_.reset();
        }

        return std::unexpected(make_error_code(Error::kTooFewFrames));
    }

    if (ctx->scene->rate <= 0 || ctx->scene->scale <= 0) {
        return std::unexpected(std::make_error_code(std::errc::invalid_argument));
    }

    const int64_t epoch = ctx->scene->rendering_id;
    if (is_reference) {
        if (object.num == 0) {
            return std::unexpected(make_error_code(Error::kUnknownObjectCount));
        }

        if (identity_.has_value() && identity_->frame == frame) {
            if (!identity_->next_idx.has_value()) {
                return std::unexpected(make_error_code(identity_->next_idx.error()));
            }

            if (identity_->id != object.id) {
                return std::unexpected(make_error_code(Error::kObjectIdConflict));
            }
        }
    } else {
        if (!identity_.has_value() || identity_->epoch != epoch) {
            bool is_redraw = false;
            if (identity_.has_value() && identity_->next_idx.has_value() && identity_->objects > 0) {
                if (*identity_->next_idx != identity_->objects) {
                    Invalidate(identity_->frame, ctx);
                } else {
                    is_redraw = identity_->frame == frame && identity_->id == object.id &&
                                identity_->objects == object.num &&
                                std::cmp_equal(collection_.frames(), object.frame_total);
                }
            }

            identity_ = Identity{
                .epoch = epoch,
                .id = object.id,
                .frame = frame,
                .objects = object.num,
                .is_redraw = is_redraw,
            };
        }

        auto& identity = *identity_;
        auto& next_idx = identity.next_idx;
        if (!next_idx.has_value()) {
            return std::unexpected(make_error_code(next_idx.error()));
        }

        const auto reject = [&](const Error error) noexcept {
            next_idx = std::unexpected(error);
            Invalidate(identity.frame, ctx);
            return std::unexpected(make_error_code(error));
        };

        if (identity.objects != object.num) {
            return reject(Error::kObjectCountConflict);
        }

        if (object.num > 0) {
            if (identity.id != object.id) {
                return reject(Error::kObjectIdConflict);
            }

            if (object.index != *next_idx || object.index >= object.num) {
                return reject(Error::kInvalidObjectIndex);
            }

            ++*next_idx;
        }
    }

    if (object.num <= 0) {
        return std::unexpected(
            make_error_code(object.num == 0 ? Error::kUnknownObjectCount : Error::kInvalidObjectCount));
    }

    if (is_reference && (object.index < 0 || object.index >= object.num)) {
        return std::unexpected(make_error_code(Error::kInvalidObjectIndex));
    }

    return Layout{
        .frames = static_cast<size_t>(object.frame_total),
        .objects = static_cast<size_t>(object.num),
    };
}

void Instance::Invalidate(const int frame, const FILTER_PROC_VIDEO* const ctx) noexcept {
    if (collection_.frames() == 0uz) {
        return;
    }

    const size_t frame_idx = std::min(static_cast<size_t>(std::max(frame, 0)), collection_.frames() - 1uz);
    if (!collection_.IsInitialized(frame_idx)) {
        return;
    }

    collection_.Invalidate(frame_idx);
    if (frame_idx >= 1uz && frame_idx <= kSnapshotCount) {
        if (const auto ec = Rebuild(ctx); ec != std::error_code{}) {
            if (ec == std::errc::io_error) {
                collection_ = {};
            }

            aviutl::logger::Warn(ec);
        }
    }
}

std::error_code Instance::Init(const Layout& layout, const bool is_reference,
                               const FILTER_PROC_VIDEO* const ctx) noexcept {
    if (!is_reference) {
        should_rebuild_ = false;
    }

    bool can_rebuild = true;
    if (!is_cleared_ && collection_.frames() == 0uz) {
        const double last_time =
            std::max(0.0, ctx->object->time_total - (static_cast<double>(ctx->scene->scale) / ctx->scene->rate));
        const auto ec = Restore(layout, last_time);
        if (ec == std::error_code{}) {
            return {};
        }

        if (ec == make_error_code(Error::kFrameCountMismatch) ||
            ec == make_error_code(storage::Error::kRevisionMismatch) ||
            ec == make_error_code(storage::Error::kSizeMismatch)) {
            aviutl::logger::Debug(ec);
        } else if (ec == make_error_code(storage::Error::kInvalidData) ||
                   ec == make_error_code(storage::Error::kReadFailed)) {
            aviutl::logger::Warn(ec);
        } else if (ec == make_error_code(storage::Error::kRevisionUnavailable)) {
            aviutl::logger::Error(ec);
            can_rebuild = false;
        } else if (ec != make_error_code(storage::Error::kNoData)) {
            return ec;
        }
    }

    if (is_reference) {
        return make_error_code(Error::kSnapshotUnavailable);
    }

    {
        auto collection = Collection::Create(layout);
        if (!collection.has_value()) {
            return collection.error();
        }

        collection_ = std::move(*collection);
    }

    is_cleared_ = false;

    if (!can_rebuild) {
        return {};
    }

    if (const auto ec = Rebuild(ctx); ec != std::error_code{}) {
        aviutl::logger::Warn(ec);
    }

    return {};
}

std::error_code Instance::Rebuild(const FILTER_PROC_VIDEO* const ctx) noexcept {
    static const auto bytes = [] noexcept {
        const auto encoded =
            storage::Writer::Encode<kObjectBytes>([](storage::Writer& dst) noexcept -> std::error_code {
                const frame::Snapshot empty{};
                for (size_t i = 0uz; i < kSnapshotCount; ++i) {
                    if (!WriteSnapshot(dst, empty)) {
                        return storage::Error::kWriteFailed;
                    }
                }

                return {};
            });
        assert(encoded.has_value());

        return *encoded;
    }();

    const auto fill = [this](storage::Writer& dst) noexcept -> std::error_code {
        if (!TransferLE(dst, static_cast<uint32_t>(collection_.frames()))) {
            return storage::Error::kWriteFailed;
        }

        if (!collection_.IsInitialized(1uz) && !collection_.IsInitialized(2uz)) {
            for (size_t object_idx = 0uz; object_idx < collection_.objects(); ++object_idx) {
                if (!dst.Transfer(std::span{bytes})) {
                    return storage::Error::kWriteFailed;
                }
            }

            return {};
        }

        for (size_t object_idx = 0uz; object_idx < collection_.objects(); ++object_idx) {
            std::array<frame::Snapshot, kSnapshotCount> snapshots{};
            if (const auto ec =
                    collection_.Access(object_idx, [&](const auto& access) noexcept { access.Read(1uz, snapshots); });
                ec != std::error_code{}) {
                return ec;
            }

            for (const auto& snapshot : snapshots) {
                if (!WriteSnapshot(dst, snapshot)) {
                    return storage::Error::kWriteFailed;
                }
            }
        }

        return {};
    };

    const auto ec = storage_.Rebuild(ComputeOffset(collection_.objects() * kSnapshotCount), ctx, fill);
    should_rebuild_ = ec == make_error_code(storage::Error::kResizeFailed) ||
                      ec == make_error_code(storage::Error::kWriteFailed) ||
                      ec == make_error_code(storage::Error::kClearFailed);

    return ec;
}

void Instance::Persist(const size_t idx, const frame::Snapshot& snapshot, const FILTER_PROC_VIDEO* const ctx) noexcept {
    auto ec = storage_.Write<kSnapshotBytes>(ComputeOffset(idx), ctx, [&snapshot](storage::Writer& dst) noexcept {
        return WriteSnapshot(dst, snapshot) ? std::error_code{} : make_error_code(storage::Error::kWriteFailed);
    });
    if (ec == std::error_code{} || ec == make_error_code(storage::Error::kUnavailable)) {
        return;
    }

    if (ec == make_error_code(storage::Error::kInvalidBuffer)) {
        aviutl::logger::Warn(ec);
        ec = Rebuild(ctx);
        if (ec == std::errc::io_error) {
            collection_ = {};
        }
    } else if (ec == make_error_code(storage::Error::kWriteFailed) ||
               ec == make_error_code(storage::Error::kClearFailed)) {
        should_rebuild_ = true;
    }

    if (ec != std::error_code{}) {
        aviutl::logger::Error(ec);
    }
}

std::error_code Instance::Restore(const Layout& layout, const double last_time) noexcept {
    Collection restored;
    {
        const auto decode = [&restored, &layout, last_time](storage::Reader& src) noexcept -> std::error_code {
            {
                uint32_t len = 0u;
                if (!TransferLE(src, len)) {
                    return storage::Error::kReadFailed;
                }

                if (len != layout.frames) {
                    return Error::kFrameCountMismatch;
                }
            }

            auto collection = Collection::Create(layout);
            if (!collection.has_value()) {
                return collection.error();
            }

            for (size_t object_idx = 0uz; object_idx < collection->objects(); ++object_idx) {
                for (size_t frame_idx = 1uz; frame_idx <= kSnapshotCount; ++frame_idx) {
                    frame::Snapshot snapshot{};
                    if (!TransferFields(src, snapshot.time_, snapshot.offset_, snapshot.camera_)) {
                        return storage::Error::kReadFailed;
                    }

                    if (frame_idx < layout.frames && snapshot.IsAvailable() && snapshot.time() <= last_time &&
                        snapshot.IsFinite()) {
                        const auto ec = collection->Access(object_idx, [&](const auto& access) noexcept {
                            access.Slot(frame_idx).operator=(snapshot);
                        });
                        if (ec != std::error_code{}) {
                            return ec;
                        }
                    }
                }
            }

            restored = std::move(*collection);

            return {};
        };

        if (const auto ec = storage_.Restore(ComputeOffset(layout.objects * kSnapshotCount), decode);
            ec != std::error_code{}) {
            return ec;
        }
    }

    collection_ = std::move(restored);
    should_rebuild_ = false;
    aviutl::logger::Debug(L"restored cache");

    return {};
}
}  // namespace blur::object::cache
